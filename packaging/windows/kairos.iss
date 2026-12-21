; The Kairos installer for Windows (Inno Setup 6).
;
; Build it after "cmake --install":
;   cmake --install build-release --prefix stage
;   iscc /DAppVersion=0.1.0 /DStageDir=..\..\stage packaging\windows\kairos.iss
; The setup file goes to dist\.

#ifndef AppVersion
  #define AppVersion "0.0.0"
#endif
#ifndef StageDir
  #define StageDir "..\..\stage"
#endif

[Setup]
; The AppId identifies Kairos for updates and uninstall: never change it.
AppId={{3C0CAC6D-5CF4-43C6-A986-75D1CFA370F7}
AppName=Kairos
AppVersion={#AppVersion}
AppVerName=Kairos {#AppVersion}
AppPublisher=Ujaan Mukherjee
AppPublisherURL=https://github.com/KireinaR/kairos
AppSupportURL=https://github.com/KireinaR/kairos/issues
DefaultDirName={autopf}\Kairos
DisableProgramGroupPage=yes
LicenseFile=..\..\LICENSE
; Administrator rights: Program Files, the system PATH, and Kairos itself
; needs them to lock the GPU clock.
PrivilegesRequired=admin
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
; Tell running programs that the PATH changed.
ChangesEnvironment=yes
OutputDir=..\..\dist
OutputBaseFilename=kairos-{#AppVersion}-windows-x64-setup
Compression=lzma2
SolidCompression=yes
WizardStyle=modern
SetupIconFile=kairos.ico
UninstallDisplayIcon={app}\kairos.ico
UninstallDisplayName=Kairos {#AppVersion}

[Tasks]
Name: "addtopath"; Description: "Add Kairos to the system PATH (to run ""kairos"" in any terminal)"

[Files]
; Everything that "cmake --install" put in the stage folder, except the scripts
; of the zip package (this installer does their work).
Source: "{#StageDir}\*"; DestDir: "{app}"; Flags: recursesubdirs ignoreversion; \
  Excludes: "install.cmd,install.ps1,uninstall.ps1"

Source: "kairos.ico"; DestDir: "{app}"; Flags: ignoreversion

[UninstallRun]
; A locked clock is reset first, so it does not stay after Kairos is gone.
Filename: "{app}\bin\kairos.exe"; Parameters: "reset"; Flags: runhidden waituntilterminated; \
  RunOnceId: "KairosReset"

[Run]
Filename: "{app}\README.md"; Description: "Open the README"; Flags: postinstall shellexec skipifsilent unchecked

[Messages]
FinishedLabel=Kairos is installed. Open a new terminal as administrator and run "kairos status". Then calibrate once: kairos calibrate -- llama-bench -m <model.gguf> -ngl 99 -p 0 -n 256 -r 3

[Code]
const
  EnvKey = 'SYSTEM\CurrentControlSet\Control\Session Manager\Environment';

{ The system PATH is changed in the registry, as it is. The entries stay
  unexpanded (%VARS% stay), and nothing is cut: there is no length limit. }

function PathHas(Path, Dir: string): Boolean;
begin
  Result := Pos(';' + Uppercase(Dir) + ';', ';' + Uppercase(Path) + ';') > 0;
end;

procedure AddToPath(Dir: string);
var
  Path: string;
begin
  if not RegQueryStringValue(HKLM, EnvKey, 'Path', Path) then Path := '';
  if PathHas(Path, Dir) then Exit;
  if (Path <> '') and (Path[Length(Path)] <> ';') then Path := Path + ';';
  RegWriteExpandStringValue(HKLM, EnvKey, 'Path', Path + Dir);
end;

procedure RemoveFromPath(Dir: string);
var
  Path: string;
  P: Integer;
begin
  if not RegQueryStringValue(HKLM, EnvKey, 'Path', Path) then Exit;
  Path := ';' + Path + ';';
  P := Pos(';' + Uppercase(Dir) + ';', Uppercase(Path));
  if P = 0 then Exit;
  Delete(Path, P, Length(Dir) + 1);         { ";<dir>" }
  Path := Copy(Path, 2, Length(Path) - 2);  { the added ';' at both ends }
  RegWriteExpandStringValue(HKLM, EnvKey, 'Path', Path);
end;

procedure CurStepChanged(CurStep: TSetupStep);
begin
  if (CurStep = ssPostInstall) and WizardIsTaskSelected('addtopath') then
    AddToPath(ExpandConstant('{app}\bin'));
end;

procedure CurUninstallStepChanged(CurUninstallStep: TUninstallStep);
begin
  { Removed also if the task was not selected: then it is not there. }
  if CurUninstallStep = usPostUninstall then
    RemoveFromPath(ExpandConstant('{app}\bin'));
end;
