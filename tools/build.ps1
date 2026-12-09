<#
.SYNOPSIS
    Configure, build and test Plugit from a plain PowerShell window.

.DESCRIPTION
    A bare `cmake --build build/win-release` fails outside a Visual Studio
    developer shell with:

        juce_StandardHeader.h(66): fatal error C1083:
        Cannot open include file: 'algorithm': No such file or directory

    because cl.exe is found through the PATH shim but the MSVC include
    directories are not set. This script locates vcvars64.bat through vswhere
    (falling back to a filesystem search), imports its environment into the
    current process, then drives CMake and CTest with the same targets the
    handoff docs use.

.PARAMETER Preset
    CMake configure preset from CMakePresets.json. Defaults to win-release
    (RelWithDebInfo). The build directory is build\<Preset>.

.PARAMETER Targets
    Targets to build. Defaults to the four handoff targets:
    PlugitStudio_Standalone, plugit_tests, plugit_runtime_tests, plugit-cli.

.PARAMETER AllTargets
    Build every target instead of the default list (equivalent to a bare
    `cmake --build build\win-release`).

.PARAMETER SkipBuild
    Run tests only. Useful when the binaries are already current.

.PARAMETER SkipTests
    Build only. Useful before a manual pluginval or export run.

.PARAMETER Fresh
    Delete the build directory and configure from scratch. Irreversible for
    anything inside the build tree; requires the switch explicitly.

.PARAMETER Label
    Pass a CTest label filter, for example -Label phase7.

.PARAMETER Jobs
    Parallel job count for the build and for CTest -j. Defaults to the CMake
    and Ninja defaults when omitted.

.EXAMPLE
    .\tools\build.ps1

    Full default build, then the complete CTest suite.

.EXAMPLE
    .\tools\build.ps1 -Targets plugit_tests -Label phase7

    Build the headless test binary and run only the Phase 7 suites.

.EXAMPLE
    .\tools\build.ps1 -SkipTests -AllTargets

    Build everything, skip tests (for example before a pluginval sweep).

.NOTES
    Exit code 0 means configure, build and tests all succeeded. Any failing
    stage returns its own non-zero code.
#>
[CmdletBinding()]
param(
    [ValidateSet('win-release', 'win-debug')]
    [string]$Preset = 'win-release',

    [string[]]$Targets = @(
        'PlugitStudio_Standalone',
        'plugit_tests',
        'plugit_runtime_tests',
        'plugit-cli'
    ),

    [switch]$AllTargets,
    [switch]$SkipBuild,
    [switch]$SkipTests,
    [switch]$Fresh,
    [string]$Label = '',
    [int]$Jobs = 0
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

$repoRoot = Split-Path -Parent $PSScriptRoot
$buildDir = Join-Path $repoRoot ('build\' + $Preset)

function Write-Step([string]$Text) {
    Write-Host ''
    Write-Host "==> $Text" -ForegroundColor Cyan
}

function Stop-WithError([string]$Text) {
    Write-Host ''
    Write-Host "ERROR: $Text" -ForegroundColor Red
    exit 1
}

function Find-VcVars {
    $vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
    if (Test-Path -LiteralPath $vswhere) {
        $install = & $vswhere -latest -products * `
            -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 `
            -property installationPath 2>$null
        if ($install) {
            $candidate = Join-Path $install 'VC\Auxiliary\Build\vcvars64.bat'
            if (Test-Path -LiteralPath $candidate) {
                return $candidate
            }
        }
    }

    $roots = @(
        (Join-Path $env:ProgramFiles 'Microsoft Visual Studio'),
        (Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio')
    )
    foreach ($root in $roots) {
        if (-not (Test-Path -LiteralPath $root)) { continue }
        $hit = Get-ChildItem -LiteralPath $root -Filter 'vcvars64.bat' -Recurse -ErrorAction SilentlyContinue |
            Sort-Object -Property FullName -Descending |
            Select-Object -First 1
        if ($null -ne $hit) {
            return $hit.FullName
        }
    }

    return $null
}

function Import-MsvcEnvironment([string]$VcVarsPath) {
    Write-Step "MSVC environment: $VcVarsPath"

    # `set` after vcvars prints the full environment of the child cmd process.
    $commandLine = 'call "' + $VcVarsPath + '" >nul 2>&1 && set'
    $environmentDump = & cmd.exe /c $commandLine
    if ($LASTEXITCODE -ne 0 -or $null -eq $environmentDump) {
        Stop-WithError "vcvars64.bat failed: $VcVarsPath"
    }

    $applied = 0
    foreach ($line in $environmentDump) {
        if ($line -match '^([^=]+)=(.*)$') {
            $name = $Matches[1]
            if ($name.StartsWith('=')) { continue }   # cmd drive cwd entries
            Set-Item -Path ('env:' + $name) -Value $Matches[2]
            $applied++
        }
    }

    if (-not (Get-Command cl.exe -ErrorAction SilentlyContinue)) {
        Stop-WithError 'vcvars64 completed but cl.exe is still not on PATH.'
    }
    Write-Host "    imported $applied environment variables" -ForegroundColor DarkGray
}

# ---------------------------------------------------------------- environment

$cmakeCommand = Get-Command cmake.exe -ErrorAction SilentlyContinue
if ($null -eq $cmakeCommand) {
    Stop-WithError 'cmake.exe is not on PATH. Install CMake or open a shell where it resolves.'
}
$cmake = $cmakeCommand.Source

$ctest = Join-Path (Split-Path -Parent $cmake) 'ctest.exe'
if (-not (Test-Path -LiteralPath $ctest)) {
    $ctestCommand = Get-Command ctest.exe -ErrorAction SilentlyContinue
    if ($null -eq $ctestCommand) {
        Stop-WithError 'ctest.exe was not found next to cmake.exe and is not on PATH.'
    }
    $ctest = $ctestCommand.Source
}

if ($env:VSCMD_ARG_TGT_ARCH -eq 'x64' -and (Get-Command cl.exe -ErrorAction SilentlyContinue)) {
    Write-Step 'MSVC environment already active in this shell'
}
else {
    $vcvars = Find-VcVars
    if ($null -eq $vcvars) {
        Stop-WithError 'vcvars64.bat not found. Install the MSVC C++ build tools or run inside a developer shell.'
    }
    Import-MsvcEnvironment $vcvars
}

# -------------------------------------------------------------------- configure

if ($Fresh -and (Test-Path -LiteralPath $buildDir)) {
    Write-Step "Fresh configure: removing $buildDir"
    Remove-Item -LiteralPath $buildDir -Recurse -Force
}

$cacheFile = Join-Path $buildDir 'CMakeCache.txt'
if (-not (Test-Path -LiteralPath $cacheFile)) {
    Write-Step "Configure: cmake --preset $Preset"
    Push-Location $repoRoot
    try {
        & $cmake --preset $Preset
        if ($LASTEXITCODE -ne 0) {
            Stop-WithError "cmake configure failed (exit $LASTEXITCODE)."
        }
    }
    finally {
        Pop-Location
    }
}
else {
    Write-Host "    reusing $buildDir" -ForegroundColor DarkGray
}

$totalWatch = [System.Diagnostics.Stopwatch]::StartNew()

# ------------------------------------------------------------------------ build

if (-not $SkipBuild) {
    if ($AllTargets) {
        Write-Step "Build: all targets ($Preset)"
        $buildArguments = @('--build', $buildDir)
    }
    else {
        Write-Step ("Build: " + ($Targets -join ', '))
        $buildArguments = @('--build', $buildDir, '--target') + $Targets
    }
    if ($Jobs -gt 0) {
        $buildArguments += @('--parallel', $Jobs)
    }

    $buildWatch = [System.Diagnostics.Stopwatch]::StartNew()
    & $cmake @buildArguments
    $buildExit = $LASTEXITCODE
    $buildWatch.Stop()

    if ($buildExit -ne 0) {
        Stop-WithError "build failed (exit $buildExit) after $([int]$buildWatch.Elapsed.TotalSeconds) s."
    }
    Write-Host "    build ok in $([int]$buildWatch.Elapsed.TotalSeconds) s" -ForegroundColor Green
}

# ------------------------------------------------------------------------ tests

if (-not $SkipTests) {
    $labelText = if ([string]::IsNullOrWhiteSpace($Label)) { 'all tests' } else { "label '$Label'" }
    Write-Step "CTest: $labelText"

    $testArguments = @('--test-dir', $buildDir, '--output-on-failure')
    if (-not [string]::IsNullOrWhiteSpace($Label)) {
        $testArguments += @('-L', $Label)
    }
    if ($Jobs -gt 0) {
        $testArguments += @('--parallel', $Jobs)
    }

    $testWatch = [System.Diagnostics.Stopwatch]::StartNew()
    & $ctest @testArguments
    $testExit = $LASTEXITCODE
    $testWatch.Stop()

    if ($testExit -ne 0) {
        Stop-WithError "CTest failed (exit $testExit) after $([int]$testWatch.Elapsed.TotalSeconds) s."
    }
    Write-Host "    tests ok in $([int]$testWatch.Elapsed.TotalSeconds) s" -ForegroundColor Green
}

$totalWatch.Stop()
Write-Host ''
Write-Host "Done in $([int]$totalWatch.Elapsed.TotalSeconds) s." -ForegroundColor Green
exit 0
