; OfficeWare Setup - installs the OfficeWare Hub.
;
; This is the one installer people need. It gives them the Hub, and
; the Hub installs the apps (Writer, and later Sheets and Presenter).
; That is what makes per-app uninstall work: each app has its own
; installer (writer.iss, and later sheets.iss) with its own
; uninstaller, so the Hub can install and uninstall each app alone.
;
; Build it with Inno Setup 6 (free, jrsoftware.org/isdl.php):
;   1. Build the Hub first (hub/build.bat) so hub\OfficeWare.exe exists.
;   2. Open this file in Inno Setup Compiler and press Compile (F9).
;   It makes OfficeWare-Setup.exe in this folder.
;
; Running it again upgrades the Hub in place. The Hub also downloads
; this same Setup.exe when a new OfficeWare version is out.

#define MyAppName "OfficeWare"
#define MyAppVersion "1.0.0"
#define MyAppPublisher "OfficeWare"

[Setup]
AppId={{3CF470F4-CF7B-42F8-92FF-DC17A77051BC}
AppName={#MyAppName}
AppVersion={#MyAppVersion}
AppPublisher={#MyAppPublisher}
DefaultDirName={pf}\OfficeWare
DefaultGroupName=OfficeWare
OutputDir=.
OutputBaseFilename=OfficeWare-Setup
SetupIconFile=..\logos\officeware.ico
Compression=lzma
SolidCompression=yes
PrivilegesRequired=admin
WizardStyle=modern

[Files]
Source: "..\hub\OfficeWare.exe"; DestDir: "{app}"; Flags: ignoreversion
Source: "..\logos\officeware.ico"; DestDir: "{app}"; Flags: ignoreversion
Source: "..\logos\writer.ico"; DestDir: "{app}"; Flags: ignoreversion
Source: "..\logos\sheets.ico"; DestDir: "{app}"; Flags: ignoreversion
Source: "..\logos\presenter.ico"; DestDir: "{app}"; Flags: ignoreversion
Source: "officeware-version.txt"; DestDir: "{app}"; Flags: ignoreversion

[Icons]
Name: "{group}\OfficeWare"; Filename: "{app}\OfficeWare.exe"; IconFilename: "{app}\officeware.ico"
Name: "{commondesktop}\OfficeWare"; Filename: "{app}\OfficeWare.exe"; IconFilename: "{app}\officeware.ico"; Tasks: desktopicon

[Tasks]
Name: "desktopicon"; Description: "{cm:CreateDesktopIcon}"; GroupDescription: "{cm:AdditionalIcons}"; Flags: unchecked

[Run]
Filename: "{app}\OfficeWare.exe"; Description: "Open OfficeWare"; Flags: postinstall nowait skipifsilent
