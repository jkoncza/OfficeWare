; OfficeWare Writer Setup - installs ONLY Writer.
;
; This is the installer the Hub downloads when you click Install or
; Update on Writer. It has its own uninstaller (unins000.exe in the
; Writer folder), so the Hub can uninstall Writer on its own.
;
; Build it with Inno Setup 6 (free, jrsoftware.org/isdl.php):
;   1. Build Writer first (writer/build.bat) so writer\OfficeWareWriter.exe exists.
;   2. Open this file in Inno Setup Compiler and press Compile (F9).
;   It makes OfficeWareWriter-Setup.exe in this folder.
;
; It installs into the OfficeWare folder if OfficeWare is already
; there (read from the suite installer's registry entry), otherwise
; into C:\Program Files\OfficeWare.

#define MyAppName "OfficeWare Writer"
#define MyAppVersion "1.0.0"
#define MyAppPublisher "OfficeWare"

[Setup]
AppId={{A637B0A6-BFE0-44B6-9E22-AC770122A41E}
AppName={#MyAppName}
AppVersion={#MyAppVersion}
AppPublisher={#MyAppPublisher}
DefaultDirName={code:GetOfficeWareDir}
DefaultGroupName=OfficeWare
OutputDir=.
OutputBaseFilename=OfficeWareWriter-Setup
SetupIconFile=..\logos\writer.ico
Compression=lzma
SolidCompression=yes
PrivilegesRequired=admin
WizardStyle=modern

[Files]
Source: "..\writer\OfficeWareWriter.exe"; DestDir: "{app}\Writer"; Flags: ignoreversion
Source: "writer-version.txt"; DestDir: "{app}"; Flags: ignoreversion
Source: "..\logos\writer.ico"; DestDir: "{app}"; Flags: ignoreversion

[Icons]
Name: "{group}\OfficeWare Writer"; Filename: "{app}\Writer\OfficeWareWriter.exe"; IconFilename: "{app}\writer.ico"

[Registry]
; Double-clicking a .owdoc file opens it in Writer.
Root: HKCR; Subkey: ".owdoc"; ValueType: string; ValueName: ""; ValueData: "OfficeWareWriter.Document"; Flags: uninsdeletekey
Root: HKCR; Subkey: "OfficeWareWriter.Document"; ValueType: string; ValueName: ""; ValueData: "OfficeWare Writer Document"; Flags: uninsdeletekey
Root: HKCR; Subkey: "OfficeWareWriter.Document\DefaultIcon"; ValueType: string; ValueName: ""; ValueData: "{app}\Writer\OfficeWareWriter.exe,0"
Root: HKCR; Subkey: "OfficeWareWriter.Document\shell\open\command"; ValueType: string; ValueName: ""; ValueData: """{app}\Writer\OfficeWareWriter.exe"" ""%1"""

[Run]
Filename: "{app}\Writer\OfficeWareWriter.exe"; Description: "Open OfficeWare Writer"; Flags: postinstall nowait skipifsilent
[Code]
function GetOfficeWareDir(Param: String): String;
var
  Dir: String;
begin
  if RegQueryStringValue(HKEY_LOCAL_MACHINE,
    'SOFTWARE\Microsoft\Windows\CurrentVersion\Uninstall\{3CF470F4-CF7B-42F8-92FF-DC17A77051BC}',
    'InstallLocation', Dir) and (Dir <> '') then
    Result := Dir
  else
    Result := ExpandConstant('{pf}\OfficeWare');
end;