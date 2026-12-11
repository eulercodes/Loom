; Inno Setup script. Built by release.yml: ISCC /DAppVersion=0.1.0 packaging\windows\loom.iss
#ifndef AppVersion
  #define AppVersion "0.0.0"
#endif

[Setup]
AppId={{6D1B2C0E-5C0A-4E3F-9B7B-4C1E0A5E8F21}
AppName=Loom
AppVersion={#AppVersion}
AppPublisher=Ehsan Asgharzadeh
AppPublisherURL=https://github.com/eulercodes/loom
DefaultDirName={autopf}\Loom
DefaultGroupName=Loom
UninstallDisplayIcon={app}\Loom.exe
SetupIconFile=loom.ico
LicenseFile=..\..\LICENSE
OutputDir=..\..
OutputBaseFilename=Loom-windows-x64-setup
Compression=lzma2
SolidCompression=yes
ArchitecturesInstallIn64BitMode=x64compatible
PrivilegesRequired=lowest
PrivilegesRequiredOverridesAllowed=dialog
WizardStyle=modern

[Files]
Source: "..\..\dist\*"; DestDir: "{app}"; Flags: recursesubdirs ignoreversion

[Icons]
Name: "{group}\Loom"; Filename: "{app}\Loom.exe"
Name: "{autodesktop}\Loom"; Filename: "{app}\Loom.exe"; Tasks: desktopicon

[Tasks]
Name: "desktopicon"; Description: "Create a desktop shortcut"; Flags: unchecked

[Run]
Filename: "{app}\Loom.exe"; Description: "Launch Loom"; Flags: nowait postinstall skipifsilent
