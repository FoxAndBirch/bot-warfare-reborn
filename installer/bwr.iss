; ============================================================================
; Bot Warfare Reborn (BWR) -- Inno Setup 6 Windows Installer Script
; Produces:
;   BWR_INCLUDE_MAPDATA=1 (default): BotWarfareReborn-<AppVersion>-Setup.exe      (Full)
;   BWR_INCLUDE_MAPDATA=0:           BotWarfareReborn-<AppVersion>-Core-Setup.exe (Core)
;
; Build example (from repo root after staging Portable files into StageDir):
;   ISCC.exe /DAppVersion=v1.0.0 /DStageDir=release-out\portable-stage ^
;            /DBWR_LAUNCH_MODE=option1 /DBWR_INCLUDE_MAPDATA=1 installer\bwr.iss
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

; "1" = Full installer (Core + Map Data Pack), "0" = Core-only update installer
; (preserves existing plugins\bwded\data\, nextmatch.json, and data_manifest.json).
#ifndef BWR_INCLUDE_MAPDATA
  #define BWR_INCLUDE_MAPDATA "1"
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
#if BWR_INCLUDE_MAPDATA == "1"
OutputBaseFilename=BotWarfareReborn-{#AppVersion}-Setup
#else
OutputBaseFilename=BotWarfareReborn-{#AppVersion}-Core-Setup
#endif
Compression=lzma2/ultra64
SolidCompression=yes
WizardStyle=modern
UninstallFilesDir={localappdata}\BotWarfareReborn\uninstall
UninstallDisplayName={#AppName} {#AppVersion}

[Languages]
Name: "english"; MessagesFile: "compiler:Default.isl"

[Tasks]
Name: "autoupdate"; Description: "Automatically check for updates from GitHub Releases"; GroupDescription: "Updates:"; Flags: checkedonce

[Files]
; Core GSC mod pack, bot roster, and shipped Lua UI menus
Source: "{#StageDir}\storage\iw5\z_svr_bots.iwd"; DestDir: "{app}\storage\iw5"; Flags: ignoreversion
Source: "{#StageDir}\storage\iw5\bots.txt"; DestDir: "{app}\storage\iw5"; Flags: ignoreversion skipifsourcedoesntexist
Source: "{#StageDir}\storage\iw5\ui_mp\*.lua"; DestDir: "{app}\storage\iw5\ui_mp"; Flags: ignoreversion

; Dedicated-server bundle (bwded-host.exe, bwr-updater.exe, botnav.dll.bin, bottickfix.dll.bin,
; botplay_adapter.gsc, bwded_hold.gsc, botchat.default.txt, manifest.json)
#if BWR_INCLUDE_MAPDATA == "1"
Source: "{#StageDir}\plugins\bwded\*"; DestDir: "{app}\plugins\bwded"; Flags: ignoreversion recursesubdirs createallsubdirs
#else
; Core-only upgrade: preserves existing plugins\bwded\data\, nextmatch.json, and data_manifest.json
Source: "{#StageDir}\plugins\bwded\*"; DestDir: "{app}\plugins\bwded"; Excludes: "data,data\*,data_manifest.json,nextmatch.json"; Flags: ignoreversion
#endif

#if BWR_LAUNCH_MODE == "option1"
; Option 1: Plutonium LAN Private Match launcher plugin (inactive in Online mode)
Source: "{#StageDir}\plugins\bwded.dll"; DestDir: "{app}\plugins"; Flags: ignoreversion
#endif

; Documentation & attribution
Source: "{#StageDir}\READ ME FIRST.txt"; DestDir: "{localappdata}\BotWarfareReborn"; Flags: ignoreversion
Source: "{#StageDir}\README.md"; DestDir: "{localappdata}\BotWarfareReborn"; Flags: ignoreversion
Source: "{#StageDir}\LICENSE"; DestDir: "{localappdata}\BotWarfareReborn"; Flags: ignoreversion

[Icons]
Name: "{userprograms}\{#AppName}\{#AppName} Updater"; Filename: "{app}\plugins\bwded\bwr-updater.exe"; WorkingDir: "{app}\plugins\bwded"
Name: "{userprograms}\{#AppName}\Read Me First"; Filename: "{localappdata}\BotWarfareReborn\READ ME FIRST.txt"
Name: "{userprograms}\{#AppName}\Playtest Reports Folder"; Filename: "{localappdata}\BotWarfareReborn\reports"
#if BWR_LAUNCH_MODE == "option2"
Name: "{userprograms}\{#AppName}\Launch MW3 Bot Server (LAN)"; Filename: "{app}\plugins\bwded\bwded-host.exe"; WorkingDir: "{app}\plugins\bwded"
#endif
Name: "{userprograms}\{#AppName}\Uninstall {#AppName}"; Filename: "{uninstallexe}"

[UninstallDelete]
; Clean up generated runtime logs, session state, updater metadata, and Map Data Pack on full uninstall
Type: filesandordirs; Name: "{app}\plugins\bwded\session*"
Type: filesandordirs; Name: "{app}\plugins\bwded\data"
Type: filesandordirs; Name: "{app}\plugins\bwded\data.old"
Type: filesandordirs; Name: "{app}\plugins\bwded\data.staging"
Type: filesandordirs; Name: "{app}\plugins\bwded\.map_staging"
Type: filesandordirs; Name: "{app}\plugins\bwded\.core_staging"
Type: files; Name: "{app}\plugins\bwded\data_manifest.json"
Type: files; Name: "{app}\plugins\bwded\nextmatch.json"
Type: files; Name: "{app}\plugins\bwded\arm_error.txt"
Type: files; Name: "{app}\plugins\bwded\*.log"
Type: files; Name: "{localappdata}\BotWarfareReborn\install_meta.json"
Type: files; Name: "{localappdata}\BotWarfareReborn\update_status.json"
Type: filesandordirs; Name: "{localappdata}\BotWarfareReborn\updates"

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

{ Always check MW3 and bwded-host.exe; only prompt on the Plutonium launcher during interactive installs
  so silent bwr-updater.exe --apply upgrades succeed while the launcher window stays open. }
function FindRunningGameProcess(const IncludeLauncher: Boolean): string;
begin
  Result := '';
  if IsProcessRunning('plutonium-bootstrapper-win32.exe') then
    Result := 'plutonium-bootstrapper-win32.exe'
  else if IsProcessRunning('iw5mp.exe') then
    Result := 'iw5mp.exe'
  else if IsProcessRunning('bwded-host.exe') then
    Result := 'bwded-host.exe'
  else if IncludeLauncher and IsProcessRunning('plutonium.exe') then
    Result := 'plutonium.exe'
  else if IncludeLauncher and IsProcessRunning('plutonium-launcher-win32.exe') then
    Result := 'plutonium-launcher-win32.exe';
end;

function EnsureGameClosed(const ActionLabel: string): Boolean;
var
  RunningExe: string;
  Choice: Integer;
  Ticks: Integer;
begin
  Result := True;
  if WizardSilent() then
  begin
    { Poll up to 20 seconds (80 x 250 ms) for MW3 and bwded-host.exe to exit cleanly;
      return False cleanly if still running (never loop on IDRETRY in silent mode). }
    Ticks := 0;
    RunningExe := FindRunningGameProcess(False);
    while (RunningExe <> '') and (Ticks < 80) do
    begin
      Sleep(250);
      Ticks := Ticks + 1;
      RunningExe := FindRunningGameProcess(False);
    end;
    if RunningExe <> '' then
      Result := False;
    Exit;
  end;

  RunningExe := FindRunningGameProcess(True);
  while RunningExe <> '' do
  begin
    Choice := SuppressibleMsgBox(
      'Plutonium / MW3 or Bot Server appears to be running (' + RunningExe + ').' + #13#10 + #13#10 +
      'Please close MW3 and the Plutonium launcher completely before ' + ActionLabel + ' ' +
      '{#AppName}, then click Retry.' + #13#10 + #13#10 +
      'Click Cancel to abort safely without changing any files.',
      mbError, MB_RETRYCANCEL, IDCANCEL);
    if Choice = IDCANCEL then
    begin
      Result := False;
      Exit;
    end;
    RunningExe := FindRunningGameProcess(True);
  end;
end;

function InitializeSetup(): Boolean;
begin
  Result := EnsureGameClosed('installing');
end;

function PrepareToInstall(var NeedsRestart: Boolean): string;
begin
  Result := '';
  if not EnsureGameClosed('installing') then
    Result := 'Installation cancelled because MW3 or Bot Server is still running.';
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
    ForceDirectories(ExtractFileDir(BackupPath));
    if FileCopy(BackupPath, FilePath, False) then
      DeleteFile(BackupPath);
  end;
end;

function StripLeadingV(const Ver: string): string;
begin
  Result := Ver;
  if (Length(Result) > 1) and ((Result[1] = 'v') or (Result[1] = 'V')) then
    Delete(Result, 1, 1);
end;

function JsonEscape(const S: string): string;
begin
  Result := S;
  StringChangeEx(Result, '\', '\\', True);
  StringChangeEx(Result, '"', '\"', True);
end;

{ Reads a JSON string value, properly unescaping \\ and \" so paths round-trip cleanly. }
function ReadJsonStringField(const Raw, Key: string): string;
var
  Needle: string;
  P, Len: Integer;
  Ch: Char;
begin
  Result := '';
  Needle := '"' + Key + '"';
  P := Pos(Needle, Raw);
  if P = 0 then
    Exit;
  P := P + Length(Needle);
  Len := Length(Raw);
  while (P <= Len) and ((Raw[P] = ' ') or (Raw[P] = ':') or (Raw[P] = #9)) do
    P := P + 1;
  if (P > Len) or (Raw[P] <> '"') then
    Exit;
  P := P + 1;
  while P <= Len do
  begin
    Ch := Raw[P];
    if Ch = '"' then
      Break;
    if (Ch = '\') and (P < Len) then
    begin
      P := P + 1;
      Result := Result + Raw[P];
    end
    else
      Result := Result + Ch;
    P := P + 1;
  end;
end;

procedure WriteUpdaterMetaAndPrefs();
var
  StateDir, MetaPath, PrefsPath: string;
  ExistingAnsi: AnsiString;
  ExistingText, SkippedVer, LastChecked, LastGameDir, LastAttempted, AutoStr, JsonText: string;
begin
  StateDir := ExpandConstant('{localappdata}\BotWarfareReborn');
  ForceDirectories(StateDir);
  MetaPath := StateDir + '\install_meta.json';
  SaveStringToFile(
    MetaPath,
    '{' + #10 +
    '  "install_type": "setup",' + #10 +
    '  "version": "' + JsonEscape(StripLeadingV('{#AppVersion}')) + '"' + #10 +
    '}' + #10,
    False);

  PrefsPath := StateDir + '\updater.json';
  if WizardSilent() then
  begin
    { Never overwrite existing user updater.json during silent auto-updates. }
    if FileExists(PrefsPath) then
      Exit;
    AutoStr := 'true';
    SkippedVer := '';
    LastChecked := '';
    LastGameDir := '';
    LastAttempted := '';
  end
  else
  begin
    if WizardIsTaskSelected('autoupdate') then
      AutoStr := 'true'
    else
      AutoStr := 'false';
    SkippedVer := '';
    LastChecked := '';
    LastGameDir := '';
    LastAttempted := '';
    if FileExists(PrefsPath) and LoadStringFromFile(PrefsPath, ExistingAnsi) then
    begin
      ExistingText := string(ExistingAnsi);
      SkippedVer := ReadJsonStringField(ExistingText, 'skipped_version');
      LastChecked := ReadJsonStringField(ExistingText, 'last_checked_utc');
      LastGameDir := ReadJsonStringField(ExistingText, 'last_game_dir');
      LastAttempted := ReadJsonStringField(ExistingText, 'last_attempted_apply_version');
    end;
  end;

  JsonText :=
    '{' + #10 +
    '  "auto_check": ' + AutoStr + ',' + #10 +
    '  "skipped_version": "' + JsonEscape(SkippedVer) + '",' + #10 +
    '  "last_checked_utc": "' + JsonEscape(LastChecked) + '",' + #10 +
    '  "last_game_dir": "' + JsonEscape(LastGameDir) + '",' + #10 +
    '  "last_attempted_apply_version": "' + JsonEscape(LastAttempted) + '"' + #10 +
    '}' + #10;
  SaveStringToFile(PrefsPath, JsonText, False);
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
    WriteUpdaterMetaAndPrefs();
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
