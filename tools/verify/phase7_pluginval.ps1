# Phase 7 pluginval gate (ADR-013).
# Runs pluginval Strictness Level 10 on each Phase 7 exported binary.
# Exits 0 only when every binary passes.
param(
    [Parameter(Mandatory = $true, Position = 0, ValueFromRemainingArguments = $true)]
    [string[]]$PluginPaths,

    [string]$PluginVal = "",

    [int]$StrictnessLevel = 10
)

$ErrorActionPreference = "Stop"

if ([string]::IsNullOrWhiteSpace($PluginVal)) {
    $PluginVal = Join-Path $PSScriptRoot "..\pluginval\pluginval.exe"
}

if (-not (Test-Path -LiteralPath $PluginVal)) {
    Write-Host "pluginval not found: $PluginVal"
    exit 2
}

$failed = 0
foreach ($path in $PluginPaths) {
    if (-not (Test-Path -LiteralPath $path)) {
        Write-Host "MISSING BINARY: $path"
        $failed++
        continue
    }

    Write-Host "== pluginval L$StrictnessLevel : $path"
    $output = (& $PluginVal --strictness-level $StrictnessLevel --validate $path 2>&1 | Out-String)
    Write-Host $output

    # pluginval is a GUI-subsystem binary, so $LASTEXITCODE can be empty. In that
    # case the printed verdict is the only signal, so check it as well.
    $exitCode = $LASTEXITCODE
    if ($null -ne $exitCode -and $exitCode -ne 0) {
        Write-Host "FAILED: $path (exit $exitCode)"
        $failed++
    }
    elseif ($output -match "FAILED") {
        Write-Host "FAILED: $path (pluginval reported FAILED)"
        $failed++
    }
}

if ($failed -gt 0) {
    Write-Host "$failed Phase 7 pluginval gate(s) failed."
    exit 1
}

Write-Host "All Phase 7 pluginval gates passed."
exit 0
