; ============================================================================
;  RadioSSH - Inno Setup script (bilingual English / French)
;
;  Saved as UTF-8 with a byte-order mark: without it Inno Setup may read the
;  file in the system code page, and the French accents come out garbled.
;
;  Built by build_all.bat, which stages everything in dist\ first:
;      ISCC.exe /DAppVersion=x.y.z RadioSSH.iss
;
;  The version is passed by build_all.bat, which reads it from
;  CMakeLists.txt; the value below only serves when compiled by hand.
; ============================================================================

#ifndef AppVersion
  #define AppVersion "0.0.0"
#endif
#define AppName "RadioSSH"
#define AppPublisher "RadioSSH Project"
#define AppExeName "radiossh.exe"
#define ServerExeName "radiossh-server.exe"

[Setup]
; RadioSSH's own AppId: never the one of another program of the suite.
AppId={{4ED1B67F-63E4-4CB9-9445-55081226B492}
AppName={#AppName}
AppVersion={#AppVersion}
AppVerName={#AppName} {#AppVersion}
AppPublisher={#AppPublisher}
DefaultDirName={autopf}\{#AppName}
DefaultGroupName={#AppName}
UninstallDisplayIcon={app}\{#AppExeName}
OutputDir=output
OutputBaseFilename={#AppName}-{#AppVersion}-setup
SetupIconFile=..\assets\radiossh.ico
Compression=lzma2
SolidCompression=yes
WizardStyle=modern
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
PrivilegesRequiredOverridesAllowed=dialog
LicenseFile=..\LICENSE.txt
; ConPTY, the pseudo console the server's shells run in.
MinVersion=10.0.17763

[Languages]
Name: "english"; MessagesFile: "compiler:Default.isl"
Name: "french";  MessagesFile: "compiler:Languages\French.isl"

[Tasks]
Name: "desktopicon"; Description: "{cm:CreateDesktopIcon}"; GroupDescription: "{cm:AdditionalIcons}"; Flags: unchecked

[Files]
; Everything windeployqt and build_all.bat gathered: the two programs, the
; Qt runtime and its QML modules.
Source: "dist\*"; DestDir: "{app}"; Excludes: "vc_redist.x64.exe,portable"; Flags: ignoreversion recursesubdirs createallsubdirs
#ifexist "dist\vc_redist.x64.exe"
Source: "dist\vc_redist.x64.exe"; DestDir: "{tmp}"; Flags: deleteafterinstall
#endif

[Icons]
Name: "{group}\{#AppName}"; Filename: "{app}\{#AppExeName}"; WorkingDir: "{app}"
Name: "{group}\{cm:ServerConsole}"; Filename: "{cmd}"; Parameters: "/k ""{app}\{#ServerExeName}"" --help"; WorkingDir: "{app}"
Name: "{group}\{cm:UninstallProgram,{#AppName}}"; Filename: "{uninstallexe}"
Name: "{autodesktop}\{#AppName}"; Filename: "{app}\{#AppExeName}"; WorkingDir: "{app}"; Tasks: desktopicon

[Run]
#ifexist "dist\vc_redist.x64.exe"
Filename: "{tmp}\vc_redist.x64.exe"; Parameters: "/install /quiet /norestart"; \
    StatusMsg: "{cm:InstallingRuntime}"; Flags: waituntilterminated
#endif
Filename: "{app}\{#AppExeName}"; Description: "{cm:LaunchProgram,{#AppName}}"; Flags: nowait postinstall skipifsilent

[CustomMessages]
english.InstallingRuntime=Installing the Microsoft Visual C++ runtime...
french.InstallingRuntime=Installation du runtime Microsoft Visual C++...
english.ServerConsole=RadioSSH server (command line)
french.ServerConsole=Serveur RadioSSH (ligne de commande)

; The settings (config.json, keys, accounts, direwolf.conf) live in
; %LOCALAPPDATA%\RadioSSH; the uninstaller leaves them alone, so a
; reinstall keeps them.
