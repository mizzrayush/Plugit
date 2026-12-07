param(
    [string]$BuildDir = "d:\MyApps\Plugit\build\win-release",
    [string]$OutZip = "d:\MyApps\Plugit\dist\PlugitStudio-6.5.0-win64-portable.zip"
)

$ErrorActionPreference = "Stop"
$stage = Join-Path ([System.IO.Path]::GetDirectoryName($OutZip)) "_portable_stage"
if (Test-Path $stage) { Remove-Item $stage -Recurse -Force }
New-Item -ItemType Directory -Path $stage, (Join-Path $stage "bin"), (Join-Path $stage "assets"), (Join-Path $stage "docs") | Out-Null

$candidates = @(
    (Join-Path $BuildDir "src\app\PlugitStudio_artefacts\RelWithDebInfo\Standalone\Plugit Studio.exe"),
    (Join-Path $BuildDir "src\app\PlugitStudio_artefacts\Release\Standalone\Plugit Studio.exe"),
    (Join-Path $BuildDir "src\app\PlugitStudio.exe")
)
foreach ($c in $candidates) {
    if (Test-Path $c) { Copy-Item $c (Join-Path $stage "PlugitStudio.exe"); break }
}

$workerCandidates = @(
    (Join-Path $BuildDir "src\host\PlugitHostWorker.exe"),
    (Join-Path $BuildDir "src\host\PlugitHostWorker_artefacts\RelWithDebInfo\PlugitHostWorker.exe")
)
foreach ($w in $workerCandidates) {
    if (Test-Path $w) { Copy-Item $w (Join-Path $stage "PlugitHostWorker.exe"); break }
}

Copy-Item (Join-Path $BuildDir "src\cli\plugit-cli.exe") (Join-Path $stage "bin\plugit-cli.exe")
Copy-Item (Join-Path $BuildDir "tools\plugit_mcp\plugit-mcp.exe") (Join-Path $stage "bin\plugit-mcp.exe")
if (Test-Path "d:\MyApps\Plugit\tools\plugit_mcp\plugit-docs.mcpb") {
    Copy-Item "d:\MyApps\Plugit\tools\plugit_mcp\plugit-docs.mcpb" (Join-Path $stage "bin\plugit-docs.mcpb")
}
if (Test-Path "d:\MyApps\Plugit\assets\showcase") {
    Copy-Item "d:\MyApps\Plugit\assets\showcase" (Join-Path $stage "assets\showcase") -Recurse
}
if (Test-Path "d:\MyApps\Plugit\assets\help") {
    Copy-Item "d:\MyApps\Plugit\assets\help" (Join-Path $stage "assets\help") -Recurse
}
if (Test-Path "d:\MyApps\Plugit\docs\site") {
    Copy-Item "d:\MyApps\Plugit\docs\site" (Join-Path $stage "docs\site") -Recurse
}

New-Item -ItemType Directory -Path ([System.IO.Path]::GetDirectoryName($OutZip)) -Force | Out-Null
if (Test-Path $OutZip) { Remove-Item $OutZip -Force }
Compress-Archive -Path (Join-Path $stage "*") -DestinationPath $OutZip -CompressionLevel Optimal
Remove-Item $stage -Recurse -Force
Write-Host "Portable bundle created: $OutZip"
