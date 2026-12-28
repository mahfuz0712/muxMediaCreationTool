; Inno Setup script. Defines passed by the workflow: /DAppVersion=1.2.3 /DSourceDir=<deployed dir> /DOutDir=<dir>
#ifndef AppVersion
  #define AppVersion "0.0.0"
#endif
[Setup]
AppId={{6B1E5C0A-4C7E-4B8A-9B7E-5D5C0E4F7A11}
AppName=MUX Media Creation Tool
AppVersion={#AppVersion}
AppPublisher=MUXOS Project
DefaultDirName={autopf}\MUX Media Creation Tool
DefaultGroupName=MUX Media Creation Tool
OutputDir={#OutDir}
OutputBaseFilename=muxMediaCreationTool-x86-64-{#AppVersion}
Compression=lzma2
SolidCompression=yes
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
PrivilegesRequired=admin
WizardStyle=modern
UninstallDisplayIcon={app}\MuxMediaCreationTool.exe
[Files]
Source: "{#SourceDir}\*"; DestDir: "{app}"; Flags: recursesubdirs createallsubdirs ignoreversion
[Icons]
Name: "{group}\MUX Media Creation Tool"; Filename: "{app}\MuxMediaCreationTool.exe"
Name: "{autodesktop}\MUX Media Creation Tool"; Filename: "{app}\MuxMediaCreationTool.exe"; Tasks: desktopicon
[Tasks]
Name: "desktopicon"; Description: "Create a desktop shortcut"; Flags: unchecked
[Run]
Filename: "{app}\MuxMediaCreationTool.exe"; Description: "Start MUX Media Creation Tool"; Flags: nowait postinstall skipifsilent
