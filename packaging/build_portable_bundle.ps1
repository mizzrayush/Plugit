param(
    [string]$BuildDir = "",
    [string]$OutZip = ""
)

$ErrorActionPreference = "Stop"
$RepoRoot = Split-Path -Parent $PSScriptRoot
if ([string]::IsNullOrWhiteSpace($BuildDir)) {
    $BuildDir = Join-Path $RepoRoot "build\win-release"
}
if ([string]::IsNullOrWhiteSpace($OutZip)) {
    $OutZip = Join-Path $RepoRoot "dist\PlugitStudio-6.5.0-win64-portable.zip"
}

$stage = Join-Path ([System.IO.Path]::GetDirectoryName($OutZip)) "_portable_stage"
if (Test-Path $stage) { Remove-Item $stage -Recurse -Force }
New-Item -ItemType Directory -Path $stage, (Join-Path $stage "bin"), (Join-Path $stage "assets"), (Join-Path $stage "docs") | Out-Null

$candidates = @(
    (Join-Path $BuildDir "PlugitStudio_artefacts\RelWithDebInfo\Standalone\PlugitStudio.exe"),
    (Join-Path $BuildDir "PlugitStudio_artefacts\Release\Standalone\PlugitStudio.exe"),
    (Join-Path $BuildDir "src\app\PlugitStudio_artefacts\RelWithDebInfo\Standalone\PlugitStudio.exe")
)
$studioExe = $null
foreach ($c in $candidates) {
    if (Test-Path $c) { $studioExe = $c; break }
}
if ($null -eq $studioExe) {
    throw "PlugitStudio.exe not found under '$BuildDir'. Checked: $($candidates -join ', ')"
}
Copy-Item $studioExe (Join-Path $stage "PlugitStudio.exe")

$workerCandidates = @(
    (Join-Path $BuildDir "PlugitStudio_artefacts\RelWithDebInfo\Standalone\PlugitHostWorker.exe"),
    (Join-Path $BuildDir "PlugitStudio_artefacts\Release\Standalone\PlugitHostWorker.exe"),
    (Join-Path $BuildDir "src\host_worker\PlugitHostWorker_artefacts\RelWithDebInfo\PlugitHostWorker.exe"),
    (Join-Path $BuildDir "src\host_worker\PlugitHostWorker_artefacts\Release\PlugitHostWorker.exe")
)
$workerExe = $null
foreach ($w in $workerCandidates) {
    if (Test-Path $w) { $workerExe = $w; break }
}
if ($null -eq $workerExe) {
    throw "PlugitHostWorker.exe not found under '$BuildDir'. Checked: $($workerCandidates -join ', ')"
}
Copy-Item $workerExe (Join-Path $stage "PlugitHostWorker.exe")

$cliExe = Join-Path $BuildDir "src\cli\plugit-cli.exe"
$mcpExe = Join-Path $BuildDir "tools\plugit_mcp\plugit-mcp.exe"
if (-not (Test-Path $cliExe)) { throw "plugit-cli.exe not found at '$cliExe'" }
if (-not (Test-Path $mcpExe)) { throw "plugit-mcp.exe not found at '$mcpExe'" }
Copy-Item $cliExe (Join-Path $stage "bin\plugit-cli.exe")
Copy-Item $mcpExe (Join-Path $stage "bin\plugit-mcp.exe")

$mcpb = Join-Path $RepoRoot "tools\plugit_mcp\plugit-docs.mcpb"
if (Test-Path $mcpb) {
    Copy-Item $mcpb (Join-Path $stage "bin\plugit-docs.mcpb")
}
$showcaseDir = Join-Path $RepoRoot "assets\showcase"
if (Test-Path $showcaseDir) {
    Copy-Item $showcaseDir (Join-Path $stage "assets\showcase") -Recurse
}
$helpDir = Join-Path $RepoRoot "assets\help"
if (Test-Path $helpDir) {
    Copy-Item $helpDir (Join-Path $stage "assets\help") -Recurse
}
$siteDir = Join-Path $RepoRoot "docs\site"
if (Test-Path $siteDir) {
    Copy-Item $siteDir (Join-Path $stage "docs\site") -Recurse
}

New-Item -ItemType Directory -Path ([System.IO.Path]::GetDirectoryName($OutZip)) -Force | Out-Null
if (Test-Path $OutZip) { Remove-Item $OutZip -Force }
Compress-Archive -Path (Join-Path $stage "*") -DestinationPath $OutZip -CompressionLevel Optimal
Remove-Item $stage -Recurse -Force
Write-Host "Portable bundle created: $OutZip"
