#define MyAppName "Trichrome Lab"
#define MyAppVersion "0.6"
#define MyAppLabel MyAppName + " " + MyAppVersion
#define MyAppExeName MyAppName + ".exe"

[Setup]
; Stable identity, distinct from both the 0.3 and pre-release installs.
AppId={{A465FFB9-F903-43FB-A7F1-DF5CEE43FC74}
AppName={#MyAppName}
AppVersion={#MyAppVersion}
AppVerName={#MyAppLabel}
AppPublisher=Trichrome Lab
AppPublisherURL=https://github.com/qq15024675796-gif/Trichrome-Lab-Releases
AppSupportURL=https://github.com/qq15024675796-gif/Trichrome-Lab-Releases/issues
AppUpdatesURL=https://github.com/qq15024675796-gif/Trichrome-Lab-Releases/releases/latest
VersionInfoVersion={#MyAppVersion}.0.0
VersionInfoCompany=Trichrome Lab
VersionInfoDescription=Trichrome Lab Windows Installer
VersionInfoProductName=Trichrome Lab
VersionInfoProductVersion={#MyAppVersion}.0.0
DefaultDirName={%LOCALAPPDATA}\Programs\{#MyAppLabel}
DefaultGroupName={#MyAppLabel}
DisableProgramGroupPage=yes
PrivilegesRequired=lowest
SetupArchitecture=x64
MinVersion=10.0.17763
OutputDir=..\dist-windows-{#MyAppVersion}
OutputBaseFilename=Trichrome-Lab-{#MyAppVersion}-Windows-x64-Setup
SetupIconFile=AppIcon.ico
UninstallDisplayIcon={app}\{#MyAppExeName}
LicenseFile=app\LICENSE
Compression=lzma2/max
SolidCompression=yes
WizardStyle=modern
CloseApplications=yes
RestartApplications=no
AppMutex=TrichromeLab.Application
UsePreviousAppDir=yes
UsePreviousTasks=yes
CreateUninstallRegKey=yes
Uninstallable=yes

[Languages]
Name: "english"; MessagesFile: "compiler:Default.isl"
Name: "chinesesimplified"; MessagesFile: "compiler:Languages\ChineseSimplified.isl"

[Tasks]
Name: "desktopicon"; Description: "{cm:CreateDesktopIcon}"; GroupDescription: "{cm:AdditionalIcons}"; Flags: unchecked

[Files]
Source: "app\*"; DestDir: "{app}"; Flags: ignoreversion recursesubdirs createallsubdirs

[Icons]
Name: "{autoprograms}\{#MyAppLabel}"; Filename: "{app}\{#MyAppExeName}"; WorkingDir: "{app}"
Name: "{autodesktop}\{#MyAppLabel}"; Filename: "{app}\{#MyAppExeName}"; WorkingDir: "{app}"; Tasks: desktopicon

[Run]
Filename: "{app}\{#MyAppExeName}"; Description: "{cm:LaunchProgram,{#StringChange(MyAppName, '&', '&&')}}"; Flags: nowait postinstall skipifsilent
