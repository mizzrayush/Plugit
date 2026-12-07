; Plugit Studio Windows Commercial Installer (Inno Setup 6)
#define MyAppName "Plugit Studio"
#define MyAppVersion "6.5.0"
#define MyAppPublisher "Plugit Audio"
#define MyAppURL "https://plugit.audio"
#define MyAppExeName "PlugitStudio.exe"
#ifndef BuildDir
  #define BuildDir "..\build\win-release"
#endif

[Setup]
AppId={{8D63A9F2-4D8E-4E91-9A2B-774C1B6E2026}
AppName={#MyAppName}
AppVersion={#MyAppVersion}
AppPublisher={#MyAppPublisher}
AppPublisherURL={#MyAppURL}
DefaultDirName={autopf}\Plugit Studio
DefaultGroupName={#MyAppName}
AllowNoIcons=yes
OutputDir=..\dist
OutputBaseFilename=PlugitStudio-{#MyAppVersion}-win64-setup
Compression=lzma2/max
SolidCompression=yes
WizardStyle=modern
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
ChangesEnvironment=yes

[Languages]
Name: "english"; MessagesFile: "compiler:Default.isl"

[Tasks]
Name: "desktopicon"; Description: "{cm:CreateDesktopIcon}"; GroupDescription: "{cm:AdditionalIcons}"
Name: "addpath"; Description: "Add plugit-cli and plugit-mcp to user PATH"; GroupDescription: "Developer & AI Tools"

[Files]
Source: "{#BuildDir}\src\app\PlugitStudio_artefacts\RelWithDebInfo\Standalone\Plugit Studio.exe"; DestDir: "{app}"; DestName: "{#MyAppExeName}"; Flags: ignoreversion
Source: "{#BuildDir}\src\host\PlugitHostWorker_artefacts\Release\PlugitHostWorker.exe"; DestDir: "{app}"; Flags: ignoreversion skipifsourcedoesntexist
Source: "{#BuildDir}\src\host\PlugitHostWorker.exe"; DestDir: "{app}"; Flags: ignoreversion skipifsourcedoesntexist
Source: "{#BuildDir}\src\cli\plugit-cli.exe"; DestDir: "{app}\bin"; Flags: ignoreversion
Source: "{#BuildDir}\tools\plugit_mcp\plugit-mcp.exe"; DestDir: "{app}\bin"; Flags: ignoreversion
Source: "..\tools\plugit_mcp\plugit-docs.mcpb"; DestDir: "{app}\mcp"; Flags: ignoreversion skipifsourcedoesntexist
Source: "..\assets\help\*"; DestDir: "{app}\assets\help"; Flags: ignoreversion recursesubdirs createallsubdirs
Source: "..\assets\showcase\*"; DestDir: "{app}\assets\showcase"; Flags: ignoreversion recursesubdirs createallsubdirs
Source: "..\docs\site\*"; DestDir: "{app}\docs"; Flags: ignoreversion recursesubdirs createallsubdirs

[Icons]
Name: "{group}\{#MyAppName}"; Filename: "{app}\{#MyAppExeName}"
Name: "{group}\Static HTML Reference"; Filename: "{app}\docs\index.html"
Name: "{autodesktop}\{#MyAppName}"; Filename: "{app}\{#MyAppExeName}"; Tasks: desktopicon

[Registry]
Root: HKCU; Subkey: "Environment"; ValueType: expandsz; ValueName: "Path"; ValueData: "{olddata};{app}\bin"; Tasks: addpath; Check: NeedsAddPath(ExpandConstant('{app}\bin'))

[Run]
Filename: "{app}\{#MyAppExeName}"; Description: "{cm:LaunchProgram,{#StringChange(MyAppName, '&', '&&')}}"; Flags: nowait postinstall skipifsilent

[Code]
function NeedsAddPath(Param: string): boolean;
var
  OrigPath: string;
begin
  if not RegQueryStringValue(HKEY_CURRENT_USER, 'Environment', 'Path', OrigPath) then
  begin
    Result := True;
    exit;
  end;
  Result := Pos(';' + Param + ';', ';' + OrigPath + ';') = 0;
end;
