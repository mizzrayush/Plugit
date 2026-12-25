[CmdletBinding()]
param(
    [string]$Version = "1.0.0",
    [string]$BuildPreset = "win-release",
    [string]$OutDir = "",
    [string]$StageDir = "",
    [string]$Compression = "lzma2/fast",
    [switch]$SkipBuild,
    [switch]$ExcludeSdk,
    [switch]$ExcludeDepsCache,
    [switch]$ExcludeAiModel,
    [string]$SignThumbprint = "",
    [string]$SignPfx = "",
    [string]$SignPassword = "",
    [string]$TimestampUrl = "http://timestamp.digicert.com"
)

$ErrorActionPreference = "Stop"
$RepoRoot = (Resolve-Path (Join-Path $PSScriptRoot "..")).Path
if ([string]::IsNullOrWhiteSpace($OutDir))   { $OutDir   = Join-Path $RepoRoot "dist" }
if ([string]::IsNullOrWhiteSpace($StageDir)) { $StageDir = Join-Path $RepoRoot "build\installer_stage" }
$BinBuildDir = Join-Path $RepoRoot "build\$BuildPreset"

function Write-Banner([string]$msg) {
    Write-Host "`n==> $msg" -ForegroundColor Cyan
}

# 1. Ensure icons are up to date
$IcoPath = Join-Path $RepoRoot "assets\icons\plugit_app_icon.ico"
$Png256  = Join-Path $RepoRoot "assets\icons\plugit_app_icon_256.png"
if (-not (Test-Path $IcoPath) -or -not (Test-Path $Png256)) {
    Write-Banner "Generating multi-resolution icons & wizard artwork"
    & python (Join-Path $RepoRoot "tools\generate_icons.py")
    if ($LASTEXITCODE -ne 0) { throw "generate_icons.py failed" }
}

# 2. Build Release binaries unless -SkipBuild
if (-not $SkipBuild) {
    Write-Banner "Building Plugit Studio, Host Worker, CLI & MCP Server"
    & powershell -NoProfile -ExecutionPolicy Bypass -File (Join-Path $RepoRoot "tools\build.ps1") `
        -AllTargets -SkipTests
    if ($LASTEXITCODE -ne 0) { throw "Build failed with exit code $LASTEXITCODE" }
}

# Locate built artifacts dynamically
function Find-BuiltFile([string]$Name) {
    $cand = Get-ChildItem -Path $BinBuildDir -Filter $Name -Recurse -File -ErrorAction SilentlyContinue |
        Where-Object { $_.FullName -notmatch "_deps|CMakeFiles|installer_stage" } |
        Select-Object -First 1
    if ($null -eq $cand) { throw "Built binary '$Name' not found under $BinBuildDir" }
    return $cand.FullName
}

$StudioExe = Find-BuiltFile "PlugitStudio.exe"
$WorkerExe = Find-BuiltFile "PlugitHostWorker.exe"
$CliExe    = Find-BuiltFile "plugit-cli.exe"
$McpExe    = Find-BuiltFile "plugit-mcp.exe"
$McpbFile  = Join-Path $RepoRoot "tools\plugit_mcp\plugit-docs.mcpb"

# Locate ISCC.exe (Inno Setup 6)
$Iscc = Get-Command ISCC.exe -ErrorAction SilentlyContinue | Select-Object -First 1 -ExpandProperty Source
if (-not $Iscc) {
    foreach ($p in @(
        "${env:ProgramFiles(x86)}\Inno Setup 6\ISCC.exe",
        "$env:ProgramFiles\Inno Setup 6\ISCC.exe",
        "C:\ProgramData\chocolatey\bin\ISCC.exe"
    )) {
        if (Test-Path $p) { $Iscc = $p; break }
    }
}
if (-not $Iscc) { throw "Inno Setup 6 compiler (ISCC.exe) not found. Install Inno Setup 6 first." }

# Locate VC++ Redistributable & CRT DLLs via vswhere
$VcRedistExe = $null
$VcCrtDir = $null
$VsWhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
if (Test-Path $VsWhere) {
    $VsPath = & $VsWhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
    if ($VsPath) {
        $VcRedistExe = Get-ChildItem -Path "$VsPath\VC\Redist\MSVC" -Filter "vc_redist.x64.exe" -Recurse -ErrorAction SilentlyContinue |
            Sort-Object FullName -Descending | Select-Object -First 1 -ExpandProperty FullName
        $CrtMatch = Get-ChildItem -Path "$VsPath\VC\Redist\MSVC" -Filter "msvcp140.dll" -Recurse -ErrorAction SilentlyContinue |
            Where-Object { $_.FullName -match "\\x64\\.*CRT" -and $_.FullName -notmatch "onecore" } |
            Sort-Object FullName -Descending | Select-Object -First 1
        if ($CrtMatch) { $VcCrtDir = $CrtMatch.DirectoryName }
    }
}

# 3. Stage clean installation tree
Write-Banner "Staging clean-PC package tree in $StageDir"
if (Test-Path $StageDir) { Remove-Item -Recurse -Force $StageDir }
$AppStage = Join-Path $StageDir "app"
$RedistStage = Join-Path $StageDir "redist"
$SdkStage = Join-Path $AppStage "plugit_sdk"
New-Item -ItemType Directory -Force -Path $AppStage, $RedistStage, $OutDir | Out-Null

Copy-Item $StudioExe (Join-Path $AppStage "PlugitStudio.exe")
Copy-Item $WorkerExe (Join-Path $AppStage "PlugitHostWorker.exe")
Copy-Item $CliExe    (Join-Path $AppStage "plugit-cli.exe")
Copy-Item $McpExe    (Join-Path $AppStage "plugit-mcp.exe")
$OnnxDll = Join-Path (Split-Path -Parent $StudioExe) "onnxruntime.dll"
if (Test-Path $OnnxDll) {
    Copy-Item $OnnxDll (Join-Path $AppStage "onnxruntime.dll")
    Write-Host "    bundled onnxruntime.dll"
}
if (Test-Path $McpbFile) { Copy-Item $McpbFile (Join-Path $AppStage "plugit-docs.mcpb") }

# Copy CRT fallback DLLs next to EXE + copy vc_redist.x64.exe for system-wide VC runtime install
if ($VcCrtDir) {
    foreach ($dll in @("msvcp140.dll", "msvcp140_atomic_wait.dll", "vcruntime140.dll", "vcruntime140_1.dll", "concrt140.dll")) {
        $srcDll = Join-Path $VcCrtDir $dll
        if (Test-Path $srcDll) { Copy-Item $srcDll (Join-Path $AppStage $dll) }
    }
}
if ($VcRedistExe) {
    Copy-Item $VcRedistExe (Join-Path $RedistStage "vc_redist.x64.exe")
    Write-Host "    bundled vc_redist.x64.exe"
}

# Copy runtime assets & docs cleanly (keep active model.gguf, specialist lora_*.gguf & plugit_json.gbnf; strip stray backup base models)
$ModelsStage = Join-Path $AppStage "assets\models"
if (Test-Path $ModelsStage) { Remove-Item -Recurse -Force $ModelsStage }
Copy-Item -Recurse -Force (Join-Path $RepoRoot "assets") (Join-Path $AppStage "assets")
if (Test-Path $ModelsStage) {
    if ($ExcludeAiModel) {
        Get-ChildItem -Path $ModelsStage -Filter "*.gguf" | Remove-Item -Force
    } else {
        $KeepGgufs = @("model.gguf", "lora_dsp.gguf", "lora_ui.gguf", "lora_edit.gguf", "lora_game.gguf")
        Get-ChildItem -Path $ModelsStage -Filter "*.gguf" | Where-Object { $_.Name -notin $KeepGgufs } | Remove-Item -Force
    }
}
Copy-Item (Join-Path $RepoRoot "tools\installer\EULA.txt") (Join-Path $StageDir "EULA.txt")
Copy-Item (Join-Path $RepoRoot "tools\installer\EULA.txt") (Join-Path $AppStage "LICENSE.txt")

$DocsOut = Join-Path $AppStage "docs"
New-Item -ItemType Directory -Force -Path $DocsOut | Out-Null
foreach ($docName in @("06_CUSTOM_CPP_NODE_SDK.md", "04_NODE_TAXONOMY_AND_SPEC.md", "THIRD_PARTY_NOTICES.md")) {
    $dp = Join-Path $RepoRoot "docs\$docName"
    if (Test-Path $dp) { Copy-Item $dp (Join-Path $DocsOut $docName) }
}

function Copy-CleanTree([string]$Src, [string]$Dst) {
    New-Item -ItemType Directory -Force -Path $Dst | Out-Null
    & robocopy $Src $Dst /E /XD .git build .vs CMakeFiles /XF *.obj *.pdb *.ilk *.tlog /NFL /NDL /NJH /NJS /NC /NS /NP | Out-Null
    if ($LASTEXITCODE -ge 8) { throw "robocopy failed copying $Src ($LASTEXITCODE)" }
    $global:LASTEXITCODE = 0
}

# Clean stripped C++20 Direct Export SDK + offline _deps sources
if (-not $ExcludeSdk) {
    Write-Banner "Staging Direct Export C++20 SDK"
    New-Item -ItemType Directory -Force -Path $SdkStage | Out-Null
    Copy-Item (Join-Path $RepoRoot "CMakeLists.txt") (Join-Path $SdkStage "CMakeLists.txt")
    # Ship only the exportable runtime layers (core/nodes/model/runtime) + public SDK headers/examples.
    foreach ($layer in @("core", "nodes", "model", "runtime")) {
        Copy-CleanTree (Join-Path $RepoRoot "src\$layer") (Join-Path $SdkStage "src\$layer")
    }
    Copy-CleanTree (Join-Path $RepoRoot "sdk") (Join-Path $SdkStage "sdk")

    $DepsSrc = Join-Path $BinBuildDir "_deps"
    if (-not $ExcludeDepsCache -and (Test-Path $DepsSrc)) {
        Write-Banner "Staging offline Direct Export C++ dependencies (_deps/*-src)"
        $DepsDst = Join-Path $SdkStage "_deps"
        New-Item -ItemType Directory -Force -Path $DepsDst | Out-Null
        $NeededDeps = @(
            "ara_sdk-src", "clap_juce_extensions-src", "joltphysics-src", "juce-src",
            "nlohmann_json-src", "onnxruntime-src", "quickjs-src", "rtneural-src",
            "signalsmith_linear-src", "signalsmith_stretch-src"
        )
        foreach ($depName in $NeededDeps) {
            $dPath = Join-Path $DepsSrc $depName
            if (Test-Path $dPath) {
                Copy-CleanTree $dPath (Join-Path $DepsDst $depName)
            }
        }
    }
}

# 4. Generate professional multi-page Inno Setup 6 .iss script
Write-Banner "Generating multi-page Inno Setup script"
$IssPath = Join-Path $StageDir "PlugitStudio.iss"
$SetupBaseName = "PlugitStudio-$Version-x64-Setup"
$HasVcRedist = Test-Path (Join-Path $RedistStage "vc_redist.x64.exe")

$IssLines = [System.Collections.Generic.List[string]]::new()
$IssLines.Add("; Auto-generated by tools/build_installer.ps1")
$IssLines.Add("#define AppName ""Plugit Studio""")
$IssLines.Add("#define AppVersion ""$Version""")
$IssLines.Add("#define AppPublisher ""Plugit Audio""")
$IssLines.Add("#define AppURL ""https://plugit.audio""")
$IssLines.Add("#define AppExeName ""PlugitStudio.exe""")
$IssLines.Add("")
$IssLines.Add("[Setup]")
$IssLines.Add("AppId={{7E8B6C91-3C4A-4B08-9C1E-5D9F8B772A10}")
$IssLines.Add("AppName={#AppName}")
$IssLines.Add("AppVersion={#AppVersion}")
$IssLines.Add("AppVerName={#AppName} {#AppVersion}")
$IssLines.Add("AppPublisher={#AppPublisher}")
$IssLines.Add("AppPublisherURL={#AppURL}")
$IssLines.Add("AppSupportURL={#AppURL}")
$IssLines.Add("DefaultDirName={autopf}\Plugit Studio")
$IssLines.Add("DefaultGroupName={#AppName}")
$IssLines.Add("AllowNoIcons=yes")
$IssLines.Add("DisableWelcomePage=no")
$IssLines.Add("DisableDirPage=no")
$IssLines.Add("DisableProgramGroupPage=no")
$IssLines.Add("DisableReadyPage=no")
$IssLines.Add("LicenseFile=$StageDir\EULA.txt")
$IssLines.Add("OutputDir=$OutDir")
$IssLines.Add("OutputBaseFilename=$SetupBaseName")
$IssLines.Add("SetupIconFile=$IcoPath")
$IssLines.Add("WizardImageFile=$RepoRoot\assets\icons\plugit_wizard_banner.bmp")
$IssLines.Add("WizardSmallImageFile=$RepoRoot\assets\icons\plugit_wizard_small.bmp")
$IssLines.Add("WizardStyle=modern")
$IssLines.Add("UninstallDisplayIcon={app}\{#AppExeName}")
$IssLines.Add("UninstallDisplayName={#AppName} {#AppVersion}")
$IssLines.Add("ArchitecturesAllowed=x64compatible")
$IssLines.Add("ArchitecturesInstallIn64BitMode=x64compatible")
$IssLines.Add("PrivilegesRequired=admin")
$IssLines.Add("PrivilegesRequiredOverridesAllowed=dialog")
$IssLines.Add("ChangesAssociations=yes")
$IssLines.Add("ChangesEnvironment=yes")
$IssLines.Add("Compression=$Compression")
$IssLines.Add("SolidCompression=yes")
$IssLines.Add("VersionInfoVersion=$Version.0")
$IssLines.Add("VersionInfoCompany={#AppPublisher}")
$IssLines.Add("VersionInfoDescription={#AppName} Installer")
$IssLines.Add("")
$IssLines.Add("[Languages]")
$IssLines.Add("Name: ""english""; MessagesFile: ""compiler:Default.isl""")
$IssLines.Add("")
$IssLines.Add("[Types]")
$IssLines.Add("Name: ""full""; Description: ""Full Studio + Direct Plugin Export SDK (Recommended)""")
$IssLines.Add("Name: ""studio""; Description: ""Plugit Studio + Factory Library Only""")
$IssLines.Add("Name: ""custom""; Description: ""Custom Installation""; Flags: iscustom")
$IssLines.Add("")
$IssLines.Add("[Components]")
$IssLines.Add("Name: ""core""; Description: ""Plugit Studio & Sandboxed VST3 Host Worker""; Types: full studio custom; Flags: fixed")
$IssLines.Add("Name: ""assets""; Description: ""Factory Library, Showcases, Audio Samples & 600+ Help Patches""; Types: full studio custom")
if (-not $ExcludeAiModel) {
    $IssLines.Add("Name: ""aimodel""; Description: ""Offline Local AI Model, Specialist LoRAs & JSON Grammar (assets\models)""; Types: full studio custom")
}
$IssLines.Add("Name: ""cli""; Description: ""Command-Line Exporter (plugit-cli) & Offline MCP Docs Server""; Types: full custom")
if (-not $ExcludeSdk) {
    $IssLines.Add("Name: ""sdk""; Description: ""Direct Plugin Export C++20 SDK & Offline Source Dependencies""; Types: full custom")
}
if ($HasVcRedist) {
    $IssLines.Add("Name: ""vcredist""; Description: ""Microsoft Visual C++ 2015-2022 Runtime (x64)""; Types: full studio custom")
}
$IssLines.Add("")
$IssLines.Add("[Tasks]")
$IssLines.Add("Name: ""desktopicon""; Description: ""{cm:CreateDesktopIcon}""; GroupDescription: ""{cm:AdditionalIcons}""; Flags: unchecked")
$IssLines.Add("Name: ""assocplugit""; Description: ""Associate .plugit and .plugmodpack files with Plugit Studio""; GroupDescription: ""System Integration:""")
$IssLines.Add("Name: ""addtopath""; Description: ""Add Plugit CLI tools (plugit-cli, plugit-mcp) to PATH""; GroupDescription: ""System Integration:""; Components: cli")
$IssLines.Add("")
$IssLines.Add("[Files]")
$IssLines.Add("Source: ""$AppStage\PlugitStudio.exe""; DestDir: ""{app}""; Components: core; Flags: ignoreversion")
$IssLines.Add("Source: ""$AppStage\PlugitHostWorker.exe""; DestDir: ""{app}""; Components: core; Flags: ignoreversion")
$IssLines.Add("Source: ""$AppStage\LICENSE.txt""; DestDir: ""{app}""; Components: core; Flags: ignoreversion")
$IssLines.Add("Source: ""$AppStage\docs\*""; DestDir: ""{app}\docs""; Components: core; Flags: ignoreversion recursesubdirs createallsubdirs")
$IssLines.Add("Source: ""$AppStage\*.dll""; DestDir: ""{app}""; Components: core; Flags: ignoreversion skipifsourcedoesntexist")
$IssLines.Add("Source: ""$AppStage\assets\fonts\*""; DestDir: ""{app}\assets\fonts""; Components: core; Flags: ignoreversion recursesubdirs createallsubdirs")
$IssLines.Add("Source: ""$AppStage\assets\icons\*""; DestDir: ""{app}\assets\icons""; Components: core; Flags: ignoreversion recursesubdirs createallsubdirs")
$IssLines.Add("Source: ""$AppStage\assets\help\*""; DestDir: ""{app}\assets\help""; Components: assets; Flags: ignoreversion recursesubdirs createallsubdirs")
$IssLines.Add("Source: ""$AppStage\assets\audio\*""; DestDir: ""{app}\assets\audio""; Components: assets; Flags: ignoreversion recursesubdirs createallsubdirs")
$IssLines.Add("Source: ""$AppStage\assets\onnx\*""; DestDir: ""{app}\assets\onnx""; Components: assets; Flags: ignoreversion recursesubdirs createallsubdirs skipifsourcedoesntexist")
$IssLines.Add("Source: ""$AppStage\assets\showcase\*""; DestDir: ""{app}\assets\showcase""; Components: assets; Flags: ignoreversion recursesubdirs createallsubdirs")
if (-not $ExcludeAiModel) {
    $IssLines.Add("Source: ""$AppStage\assets\models\*""; DestDir: ""{app}\assets\models""; Components: aimodel; Flags: ignoreversion nocompression recursesubdirs createallsubdirs skipifsourcedoesntexist")
}
$IssLines.Add("Source: ""$AppStage\plugit-cli.exe""; DestDir: ""{app}""; Components: cli; Flags: ignoreversion")
$IssLines.Add("Source: ""$AppStage\plugit-mcp.exe""; DestDir: ""{app}""; Components: cli; Flags: ignoreversion")
$IssLines.Add("Source: ""$AppStage\plugit-docs.mcpb""; DestDir: ""{app}""; Components: cli; Flags: ignoreversion skipifsourcedoesntexist")
if (-not $ExcludeSdk) {
    $IssLines.Add("Source: ""$SdkStage\*""; DestDir: ""{app}\plugit_sdk""; Components: sdk; Flags: ignoreversion recursesubdirs createallsubdirs")
}
if ($HasVcRedist) {
    $IssLines.Add("Source: ""$RedistStage\vc_redist.x64.exe""; DestDir: ""{tmp}""; Components: vcredist; Flags: deleteafterinstall")
}
$IssLines.Add("")
$IssLines.Add("[Icons]")
$IssLines.Add("Name: ""{group}\{#AppName}""; Filename: ""{app}\{#AppExeName}""; IconFilename: ""{app}\assets\icons\plugit_app_icon.ico""")
$IssLines.Add("Name: ""{group}\{cm:UninstallProgram,{#AppName}}""; Filename: ""{uninstallexe}""")
$IssLines.Add("Name: ""{autodesktop}\{#AppName}""; Filename: ""{app}\{#AppExeName}""; IconFilename: ""{app}\assets\icons\plugit_app_icon.ico""; Tasks: desktopicon")
$IssLines.Add("")
$IssLines.Add("[Registry]")
$IssLines.Add("; Per-install file associations (.plugit / .plugmodpack)")
$IssLines.Add("Root: HKA; Subkey: ""Software\Classes\.plugit""; ValueType: string; ValueName: """"; ValueData: ""PlugitStudio.Patch""; Flags: uninsdeletevalue; Tasks: assocplugit")
$IssLines.Add("Root: HKA; Subkey: ""Software\Classes\PlugitStudio.Patch""; ValueType: string; ValueName: """"; ValueData: ""Plugit Modular Patch""; Flags: uninsdeletekey; Tasks: assocplugit")
$IssLines.Add("Root: HKA; Subkey: ""Software\Classes\PlugitStudio.Patch\DefaultIcon""; ValueType: string; ValueName: """"; ValueData: ""{app}\assets\icons\plugit_app_icon.ico""; Tasks: assocplugit")
$IssLines.Add("Root: HKA; Subkey: ""Software\Classes\PlugitStudio.Patch\shell\open\command""; ValueType: string; ValueName: """"; ValueData: """"""{app}\{#AppExeName}"""" """"%1""""""; Tasks: assocplugit")
$IssLines.Add("Root: HKA; Subkey: ""Software\Classes\.plugmodpack""; ValueType: string; ValueName: """"; ValueData: ""PlugitStudio.ModulePack""; Flags: uninsdeletevalue; Tasks: assocplugit")
$IssLines.Add("Root: HKA; Subkey: ""Software\Classes\PlugitStudio.ModulePack""; ValueType: string; ValueName: """"; ValueData: ""Plugit Module Pack""; Flags: uninsdeletekey; Tasks: assocplugit")
$IssLines.Add("Root: HKA; Subkey: ""Software\Classes\PlugitStudio.ModulePack\DefaultIcon""; ValueType: string; ValueName: """"; ValueData: ""{app}\assets\icons\plugit_app_icon.ico""; Tasks: assocplugit")
$IssLines.Add("Root: HKA; Subkey: ""Software\Classes\PlugitStudio.ModulePack\shell\open\command""; ValueType: string; ValueName: """"; ValueData: """"""{app}\{#AppExeName}"""" """"%1""""""; Tasks: assocplugit")
$IssLines.Add("; Set PLUGIT_SDK_DIR when SDK component installed")
if (-not $ExcludeSdk) {
    $IssLines.Add("Root: HKA; Subkey: ""Environment""; ValueType: string; ValueName: ""PLUGIT_SDK_DIR""; ValueData: ""{app}\plugit_sdk""; Flags: uninsdeletevalue; Components: sdk; Check: not IsAdminInstallMode")
    $IssLines.Add("Root: HKLM; Subkey: ""SYSTEM\CurrentControlSet\Control\Session Manager\Environment""; ValueType: string; ValueName: ""PLUGIT_SDK_DIR""; ValueData: ""{app}\plugit_sdk""; Flags: uninsdeletevalue; Components: sdk; Check: IsAdminInstallMode")
}
$IssLines.Add("")
$IssLines.Add("[Run]")
if ($HasVcRedist) {
    $IssLines.Add("Filename: ""{tmp}\vc_redist.x64.exe""; Parameters: ""/install /quiet /norestart""; StatusMsg: ""Installing Microsoft Visual C++ 64-bit Runtime...""; Components: vcredist; Flags: waituntilterminated")
}
$IssLines.Add("Filename: ""{app}\{#AppExeName}""; Description: ""{cm:LaunchProgram,{#StringChange(AppName, '&', '&&')}}""; Flags: nowait postinstall skipifsilent")
$IssLines.Add("")
$IssLines.Add("[Code]")
$IssLines.Add("procedure EnvAddPath(Path: string);")
$IssLines.Add("var")
$IssLines.Add("  Paths: string;")
$IssLines.Add("  RootKey: Integer;")
$IssLines.Add("  SubKey: string;")
$IssLines.Add("begin")
$IssLines.Add("  if IsAdminInstallMode then begin")
$IssLines.Add("    RootKey := HKLM; SubKey := 'SYSTEM\CurrentControlSet\Control\Session Manager\Environment';")
$IssLines.Add("  end else begin")
$IssLines.Add("    RootKey := HKCU; SubKey := 'Environment';")
$IssLines.Add("  end;")
$IssLines.Add("  if not RegQueryStringValue(RootKey, SubKey, 'Path', Paths) then Paths := '';")
$IssLines.Add("  if Pos(';' + UpperCase(Path) + ';', ';' + UpperCase(Paths) + ';') = 0 then begin")
$IssLines.Add("    if (Paths <> '') and (Paths[Length(Paths)] <> ';') then Paths := Paths + ';';")
$IssLines.Add("    Paths := Paths + Path;")
$IssLines.Add("    RegWriteExpandStringValue(RootKey, SubKey, 'Path', Paths);")
$IssLines.Add("  end;")
$IssLines.Add("end;")
$IssLines.Add("")
$IssLines.Add("procedure EnvRemovePath(Path: string);")
$IssLines.Add("var")
$IssLines.Add("  Paths, UpperPaths, Target: string;")
$IssLines.Add("  RootKey, P, L: Integer;")
$IssLines.Add("  SubKey: string;")
$IssLines.Add("begin")
$IssLines.Add("  if IsAdminInstallMode then begin")
$IssLines.Add("    RootKey := HKLM; SubKey := 'SYSTEM\CurrentControlSet\Control\Session Manager\Environment';")
$IssLines.Add("  end else begin")
$IssLines.Add("    RootKey := HKCU; SubKey := 'Environment';")
$IssLines.Add("  end;")
$IssLines.Add("  if not RegQueryStringValue(RootKey, SubKey, 'Path', Paths) then Exit;")
$IssLines.Add("  Target := ';' + UpperCase(Path) + ';';")
$IssLines.Add("  UpperPaths := ';' + UpperCase(Paths) + ';';")
$IssLines.Add("  P := Pos(Target, UpperPaths);")
$IssLines.Add("  if P > 0 then begin")
$IssLines.Add("    L := Length(Path);")
$IssLines.Add("    if P = 1 then begin")
$IssLines.Add("      if Length(Paths) > L then Delete(Paths, 1, L + 1) else Paths := '';")
$IssLines.Add("    end else begin")
$IssLines.Add("      Delete(Paths, P - 1, L + 1);")
$IssLines.Add("    end;")
$IssLines.Add("    RegWriteExpandStringValue(RootKey, SubKey, 'Path', Paths);")
$IssLines.Add("  end;")
$IssLines.Add("end;")
$IssLines.Add("")
$IssLines.Add("procedure CurStepChanged(CurStep: TSetupStep);")
$IssLines.Add("begin")
$IssLines.Add("  if (CurStep = ssPostInstall) and WizardIsTaskSelected('addtopath') then")
$IssLines.Add("    EnvAddPath(ExpandConstant('{app}'));")
$IssLines.Add("end;")
$IssLines.Add("")
$IssLines.Add("procedure CurUninstallStepChanged(CurUninstallStep: TUninstallStep);")
$IssLines.Add("begin")
$IssLines.Add("  if CurUninstallStep = usPostUninstall then")
$IssLines.Add("    EnvRemovePath(ExpandConstant('{app}'));")
$IssLines.Add("end;")

[System.IO.File]::WriteAllLines($IssPath, $IssLines, [System.Text.UTF8Encoding]::new($false))

# 5. Compile installer via ISCC.exe
Write-Banner "Compiling Windows Setup Wizard ($SetupBaseName.exe)"
& $Iscc $IssPath
if ($LASTEXITCODE -ne 0) { throw "ISCC.exe failed with exit code $LASTEXITCODE" }

$SetupExe = Join-Path $OutDir "$SetupBaseName.exe"
if (-not (Test-Path $SetupExe)) { throw "Expected installer not found: $SetupExe" }

# 6. Optional Authenticode code signing
if (-not [string]::IsNullOrWhiteSpace($SignThumbprint) -or -not [string]::IsNullOrWhiteSpace($SignPfx)) {
    Write-Banner "Signing $SetupBaseName.exe"
    $SignTool = Get-Command signtool.exe -ErrorAction SilentlyContinue | Select-Object -First 1 -ExpandProperty Source
    if (-not $SignTool) {
        $KitRoot = "${env:ProgramFiles(x86)}\Windows Kits\10\bin"
        if (Test-Path $KitRoot) {
            $SignTool = Get-ChildItem -Path $KitRoot -Filter signtool.exe -Recurse -ErrorAction SilentlyContinue |
                Where-Object { $_.FullName -match "\\x64\\" } | Sort-Object FullName -Descending | Select-Object -First 1 -ExpandProperty FullName
        }
    }
    if (-not $SignTool) { throw "signtool.exe not found for signing" }
    $SignArgs = @("sign", "/fd", "SHA256", "/tr", $TimestampUrl, "/td", "SHA256")
    if (-not [string]::IsNullOrWhiteSpace($SignThumbprint)) { $SignArgs += @("/sha1", $SignThumbprint) }
    else {
        $SignArgs += @("/f", $SignPfx)
        if (-not [string]::IsNullOrWhiteSpace($SignPassword)) { $SignArgs += @("/p", $SignPassword) }
    }
    $SignArgs += $SetupExe
    & $SignTool @SignArgs
    if ($LASTEXITCODE -ne 0) { throw "signtool.exe failed ($LASTEXITCODE)" }
}

$SizeMB = [math]::Round((Get-Item $SetupExe).Length / 1MB, 1)
Write-Banner "DONE! Installer ready: $SetupExe ($SizeMB MB)"
