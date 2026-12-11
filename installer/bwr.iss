; ============================================================================
; Bot Warfare Reborn (BWR) -- Inno Setup 6 Windows Installer Script
; Produces: BotWarfareReborn-<AppVersion>-Setup.exe
;
; Build example (from repo root after staging Portable files into StageDir):
;   ISCC.exe /DAppVersion=1.0.0 /DStageDir=release-out\portable-stage ^
;            /DBWR_LAUNCH_MODE=option1 installer\bwr.iss
; ============================================================================

#ifndef AppVersion
  #define AppVersion "v1.0.0"
#endif

#ifndef StageDir
  #define StageDir "..\release-out\portable-stage"
#endif

; Single parameterized switch isolating the LAN Private Match launcher mode:
;   "option1" = install plugins\bwded.dll for seamless in-game Private Match launch
;   "option2" = omit plugins\bwded.dll (standalone LAN host shortcut only)
#ifndef BWR_LAUNCH_MODE
  #define BWR_LAUNCH_MODE "option1"
#endif

#define AppName "Bot Warfare Reborn"
#define AppPublisher "Bot Warfare Reborn Contributors"
#define AppURL "https://github.com/FoxAndBirch/bot-warfare-reborn"

[Setup]
AppId={{8E3A64C1-4D2B-4F8E-9C1A-5B7D2E9F1042}
AppName={#AppName}
AppVersion={#AppVersion}
AppVerName={#AppName} {#AppVersion}
AppPublisher={#AppPublisher}
AppPublisherURL={#AppURL}
AppSupportURL={#AppURL}/issues
AppUpdatesURL={#AppURL}/releases
DefaultDirName={localappdata}\Plutonium
DisableDirPage=no
DirExistsWarning=no
AppendDefaultDirName=no
UsePreviousAppDir=yes
DefaultGroupName={#AppName}
DisableProgramGroupPage=yes
PrivilegesRequired=lowest
PrivilegesRequiredOverridesAllowed=dialog
OutputDir=..\release-out
OutputBaseFilename=BotWarfareReborn-{#AppVersion}-Setup
Compression=lzma2/ultra64
SolidCompression=yes
WizardStyle=classic
#ifexist "assets\bwr-setup.ico"
SetupIconFile=assets\bwr-setup.ico
#endif
#ifexist "assets\wizard-sidebar.bmp"
WizardImageFile=assets\wizard-sidebar.bmp,assets\wizard-sidebar-150.bmp,assets\wizard-sidebar-200.bmp
WizardImageStretch=yes
WizardImageBackColor=$151814
#endif
#ifexist "assets\wizard-header.bmp"
WizardSmallImageFile=assets\wizard-header.bmp,assets\wizard-header-150.bmp,assets\wizard-header-200.bmp
#endif
UninstallFilesDir={localappdata}\BotWarfareReborn\uninstall
UninstallDisplayName={#AppName} {#AppVersion}
UninstallDisplayIcon={uninstallexe}

[Languages]
Name: "english"; MessagesFile: "compiler:Default.isl"

[Messages]
SetupWindowTitle=%1 - PC Setup
BeveledLabel=Bot Warfare Reborn // Modern Warfare 3 (IW5)
WelcomeLabel1=Welcome to [name] Setup
WelcomeLabel2=This wizard will install [name/ver] into your Plutonium IW5 (Modern Warfare 3) folder.%n%nIncludes tactical bot AI, pre-baked navigation across 59 maps, and seamless LAN Private Match support.%n%nPlease close Modern Warfare 3 and the Plutonium launcher before continuing.
FinishedHeadingLabel=Installation Complete
FinishedLabel=Bot Warfare Reborn has been installed into your Plutonium IW5 folder.%n%nLaunch Plutonium IW5 in LAN mode and start a Private Match to play with bots. Click Finish to exit Setup.

[Files]
; Core GSC mod pack, bot roster, and shipped Lua UI menus
Source: "{#StageDir}\storage\iw5\z_svr_bots.iwd"; DestDir: "{app}\storage\iw5"; Flags: ignoreversion
Source: "{#StageDir}\storage\iw5\bots.txt"; DestDir: "{app}\storage\iw5"; Flags: ignoreversion skipifsourcedoesntexist
Source: "{#StageDir}\storage\iw5\ui_mp\*.lua"; DestDir: "{app}\storage\iw5\ui_mp"; Flags: ignoreversion

; Dedicated-server bundle (bwded-host.exe, botnav.dll.bin, bottickfix.dll.bin,
; botplay_adapter.gsc, bwded_hold.gsc, manifest.json, nextmatch.json, data/*)
Source: "{#StageDir}\plugins\bwded\*"; DestDir: "{app}\plugins\bwded"; Flags: ignoreversion recursesubdirs createallsubdirs

#if BWR_LAUNCH_MODE == "option1"
; Option 1: Plutonium LAN Private Match launcher plugin (inactive in Online mode)
Source: "{#StageDir}\plugins\bwded.dll"; DestDir: "{app}\plugins"; Flags: ignoreversion
#endif

; Documentation & attribution
Source: "{#StageDir}\READ ME FIRST.txt"; DestDir: "{localappdata}\BotWarfareReborn"; Flags: ignoreversion
Source: "{#StageDir}\README.md"; DestDir: "{localappdata}\BotWarfareReborn"; Flags: ignoreversion
Source: "{#StageDir}\LICENSE"; DestDir: "{localappdata}\BotWarfareReborn"; Flags: ignoreversion

[Icons]
Name: "{userprograms}\{#AppName}\Read Me First"; Filename: "{localappdata}\BotWarfareReborn\READ ME FIRST.txt"
Name: "{userprograms}\{#AppName}\Playtest Reports Folder"; Filename: "{localappdata}\BotWarfareReborn\reports"
#if BWR_LAUNCH_MODE == "option2"
Name: "{userprograms}\{#AppName}\Launch MW3 Bot Server (LAN)"; Filename: "{app}\plugins\bwded\bwded-host.exe"; WorkingDir: "{app}\plugins\bwded"
#endif
Name: "{userprograms}\{#AppName}\Uninstall {#AppName}"; Filename: "{uninstallexe}"

[UninstallDelete]
; Clean up generated runtime logs/session state without touching unrelated Plutonium files
Type: filesandordirs; Name: "{app}\plugins\bwded\session*"
Type: files; Name: "{app}\plugins\bwded\arm_error.txt"
Type: files; Name: "{app}\plugins\bwded\*.log"

[Code]
const
  TH32CS_SNAPPROCESS = $00000002;
  INVALID_HANDLE_VALUE = $FFFFFFFF;

type
  TProcessEntry32W = record
    dwSize: DWORD;
    cntUsage: DWORD;
    th32ProcessID: DWORD;
    th32DefaultHeapID: Cardinal;
    th32ModuleID: DWORD;
    cntThreads: DWORD;
    th32ParentProcessID: DWORD;
    pcPriClassBase: Longint;
    dwFlags: DWORD;
    szExeFile: array[0..259] of WideChar;
  end;

function CreateToolhelp32Snapshot(dwFlags, th32ProcessID: DWORD): THandle;
  external 'CreateToolhelp32Snapshot@kernel32.dll stdcall';
function Process32FirstW(hSnapshot: THandle; var lppe: TProcessEntry32W): BOOL;
  external 'Process32FirstW@kernel32.dll stdcall';
function Process32NextW(hSnapshot: THandle; var lppe: TProcessEntry32W): BOOL;
  external 'Process32NextW@kernel32.dll stdcall';
function CloseHandle(hObject: THandle): BOOL;
  external 'CloseHandle@kernel32.dll stdcall';

{ Image-name-only process check via Toolhelp32 (never reads process command lines). }
function IsProcessRunning(const TargetExe: string): Boolean;
var
  Snap: THandle;
  Entry: TProcessEntry32W;
  ExeName: string;
  TargetLower: string;
  I: Integer;
begin
  Result := False;
  TargetLower := Lowercase(TargetExe);
  Snap := CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
  if Snap = INVALID_HANDLE_VALUE then
    Exit;
  try
    Entry.dwSize := SizeOf(Entry);
    if Process32FirstW(Snap, Entry) then
    begin
      repeat
        ExeName := '';
        for I := 0 to 259 do
        begin
          if Entry.szExeFile[I] = #0 then
            Break;
          ExeName := ExeName + Entry.szExeFile[I];
        end;
        if Lowercase(ExeName) = TargetLower then
        begin
          Result := True;
          Break;
        end;
        Entry.dwSize := SizeOf(Entry);
      until not Process32NextW(Snap, Entry);
    end;
  finally
    CloseHandle(Snap);
  end;
end;

function FindRunningGameProcess(): string;
begin
  Result := '';
  if IsProcessRunning('plutonium-bootstrapper-win32.exe') then
    Result := 'plutonium-bootstrapper-win32.exe'
  else if IsProcessRunning('plutonium.exe') then
    Result := 'plutonium.exe'
  else if IsProcessRunning('plutonium-launcher-win32.exe') then
    Result := 'plutonium-launcher-win32.exe'
  else if IsProcessRunning('iw5mp.exe') then
    Result := 'iw5mp.exe';
end;

function EnsureGameClosed(const ActionLabel: string): Boolean;
var
  RunningExe: string;
  Choice: Integer;
begin
  Result := True;
  RunningExe := FindRunningGameProcess();
  while RunningExe <> '' do
  begin
    Choice := MsgBox(
      'Plutonium / MW3 appears to be running (' + RunningExe + ').' + #13#10 + #13#10 +
      'Please close MW3 and the Plutonium launcher completely before ' + ActionLabel + ' ' +
      '{#AppName}, then click Retry.' + #13#10 + #13#10 +
      'Click Cancel to abort safely without changing any files.',
      mbError, MB_RETRYCANCEL);
    if Choice = IDCANCEL then
    begin
      Result := False;
      Exit;
    end;
    RunningExe := FindRunningGameProcess();
  end;
end;

function InitializeSetup(): Boolean;
begin
  Result := EnsureGameClosed('installing');
end;

procedure InitializeWizard();
begin
  { Classic 2000s PC DVD-ROM MW3 tactical header bar (TColor uses $BBGGRR) }
  WizardForm.MainPanel.Color := $1A1D18;
  WizardForm.PageNameLabel.Font.Color := $E8EEE8;
  WizardForm.PageNameLabel.Font.Style := [fsBold];
  WizardForm.PageDescriptionLabel.Font.Color := $30E87A;
end;

function PrepareToInstall(var NeedsRestart: Boolean): string;
begin
  Result := '';
  if not EnsureGameClosed('installing') then
    Result := 'Installation cancelled because Plutonium / MW3 is still running.';
end;

function ShouldSkipPage(PageID: Integer): Boolean;
begin
  { True 1-click install when Plutonium IW5 is already at the standard location. }
  Result := (PageID = wpSelectDir) and DirExists(ExpandConstant('{localappdata}\Plutonium\storage\iw5'));
end;

function NextButtonClick(CurPageID: Integer): Boolean;
var
  Iw5Dir: string;
begin
  Result := True;
  if CurPageID = wpSelectDir then
  begin
    Iw5Dir := AddBackslash(WizardDirValue) + 'storage\iw5';
    if not DirExists(Iw5Dir) then
    begin
      if MsgBox(
        'Could not find "storage\iw5" inside:' + #13#10 +
        WizardDirValue + #13#10 + #13#10 +
        'Make sure this is your Plutonium folder (usually %LOCALAPPDATA%\Plutonium) ' +
        'and that you have launched Plutonium IW5 at least once.' + #13#10 + #13#10 +
        'Continue installing to this folder anyway?',
        mbConfirmation, MB_YESNO) = IDNO then
      begin
        Result := False;
      end;
    end;
  end;
end;

procedure BackupFileOnce(const FilePath, BackupPath: string);
begin
  if FileExists(FilePath) and (not FileExists(BackupPath)) then
  begin
    ForceDirectories(ExtractFileDir(BackupPath));
    FileCopy(FilePath, BackupPath, False);
  end;
end;

procedure RestoreBackupIfPresent(const FilePath, BackupPath: string);
begin
  if FileExists(BackupPath) then
  begin
    ForceDirectories(ExtractFileDir(FilePath));
    if FileCopy(BackupPath, FilePath, False) then
      DeleteFile(BackupPath);
  end;
end;

procedure CurStepChanged(CurStep: TSetupStep);
var
  AppDir: string;
  BackupDir: string;
  MarkerPath: string;
  LobbyLua: string;
  IwdPath: string;
  HasExistingBwr: Boolean;
begin
  AppDir := AddBackslash(ExpandConstant('{app}'));
  { Save backups outside storage\iw5\ui_mp\: Plutonium executes every file in ui_mp\ regardless of extension. }
  BackupDir := AddBackslash(ExpandConstant('{localappdata}\BotWarfareReborn\backups'));
  MarkerPath := BackupDir + '.bwr-installed';

  if CurStep = ssInstall then
  begin
    { Skip pre-BWR stock backups during in-place upgrades from an existing BWR install (v1.0.0/v1.0.1+)
      so prior BWR files are never backed up as "pre-BWR stock". }
    HasExistingBwr := FileExists(AppDir + 'plugins\bwded\manifest.json') or FileExists(MarkerPath);
    if not HasExistingBwr then
    begin
      LobbyLua := AppDir + 'storage\iw5\ui_mp\menu_xboxlive_privatelobby.lua';
      BackupFileOnce(LobbyLua, BackupDir + 'menu_xboxlive_privatelobby.lua.stock');
      IwdPath := AppDir + 'storage\iw5\z_svr_bots.iwd';
      BackupFileOnce(IwdPath, BackupDir + 'z_svr_bots.iwd.bwr-backup');
    end;
  end
  else if CurStep = ssPostInstall then
  begin
    ForceDirectories(BackupDir);
    SaveStringToFile(MarkerPath, '{#AppVersion}' + #13#10, False);
  end;
end;

function InitializeUninstall(): Boolean;
begin
  Result := EnsureGameClosed('uninstalling');
end;

procedure CurUninstallStepChanged(CurUninstallStep: TUninstallStep);
var
  AppDir: string;
  BackupDir: string;
  MarkerPath: string;
  LobbyLua: string;
  IwdPath: string;
begin
  if CurUninstallStep = usPostUninstall then
  begin
    AppDir := AddBackslash(ExpandConstant('{app}'));
    BackupDir := AddBackslash(ExpandConstant('{localappdata}\BotWarfareReborn\backups'));
    MarkerPath := BackupDir + '.bwr-installed';
    LobbyLua := AppDir + 'storage\iw5\ui_mp\menu_xboxlive_privatelobby.lua';
    RestoreBackupIfPresent(LobbyLua, BackupDir + 'menu_xboxlive_privatelobby.lua.stock');
    IwdPath := AppDir + 'storage\iw5\z_svr_bots.iwd';
    RestoreBackupIfPresent(IwdPath, BackupDir + 'z_svr_bots.iwd.bwr-backup');
    if FileExists(MarkerPath) then
      DeleteFile(MarkerPath);
  end;
end;
