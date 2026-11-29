; ============================================================================
; AntGet (网络蚂蚁) — Inno Setup 6 Installer Script
;
; Brand and version macros are injected by installer/package.py directly from
; res/app_brand.h (single source of truth), with fallback defaults below so
; `iscc installer/AntGet.iss` also works standalone.
; ============================================================================

#ifndef AppName
  #define AppName "AntGet"
#endif
#ifndef AppNameZh
  #define AppNameZh "网络蚂蚁"
#endif
#ifndef AppVersion
  #define AppVersion "1.4"
#endif
#ifndef AppVersionFull
  #define AppVersionFull "1.4.0.0"
#endif
#ifndef AppExeName
  #define AppExeName "AntGet.exe"
#endif
#ifndef CliExeName
  #define CliExeName "antget-cli.exe"
#endif
#ifndef AppDataDir
  #define AppDataDir "AntGet"
#endif
#ifndef AppMutex
  #define AppMutex "Local\AntGet_SingleInstance_Mutex"
#endif
#ifndef AppPublisher
  #define AppPublisher "AntGet"
#endif
#ifndef AppURL
  #define AppURL "https://github.com/TonyWoo/AntDownloadManager"
#endif
#ifndef SourceExe
  #define SourceExe "..\build\AntGet.exe"
#endif
#ifndef SourceCliExe
  #define SourceCliExe "..\build\antget-cli.exe"
#endif
#ifndef ReadmeFile
  #define ReadmeFile "..\README.md"
#endif
#ifndef OutputDir
  #define OutputDir "..\dist"
#endif
#ifndef OutputBaseFilename
  #define OutputBaseFilename "AntGet-" + AppVersion + "-win64-setup"
#endif

[Setup]
; Permanent GUID — never change across releases so upgrades replace in-place cleanly.
AppId={{8B6E4A7D-9F2C-4E1B-B5C3-7D4A1F8E2C90}
AppName={#AppName}
AppVersion={#AppVersion}
AppVerName={#AppName} {#AppVersion}
AppPublisher={#AppPublisher}
AppPublisherURL={#AppURL}
AppSupportURL={#AppURL}
AppUpdatesURL={#AppURL}/releases
VersionInfoVersion={#AppVersionFull}
VersionInfoProductName={#AppName}
VersionInfoProductVersion={#AppVersionFull}
VersionInfoCompany={#AppPublisher}
VersionInfoDescription={#AppName} Setup

; Per-user install by default (no UAC prompt), with option to install for all users.
PrivilegesRequired=lowest
PrivilegesRequiredOverridesAllowed=dialog
DefaultDirName={autopf}\{#AppName}
DefaultGroupName={#AppName}
DisableProgramGroupPage=yes

; Windows 7 SP1+ x64 target (matching _WIN32_WINNT=0x0601 and MinGW-w64 x86_64)
MinVersion=6.1sp1
#if VER >= 0x06030000
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
#else
ArchitecturesAllowed=x64
ArchitecturesInstallIn64BitMode=x64
#endif

; Modern DPI-aware UI & branding
WizardStyle=modern
SetupIconFile=..\res\ant.ico
UninstallDisplayIcon={app}\{#AppExeName}
UninstallDisplayName={#AppName} {#AppVersion}

; Single-instance detection matching ANT_BRAND_MUTEX in res/app_brand.h
AppMutex={#AppMutex}
CloseApplications=yes
RestartApplications=no

; Refresh Shell protocol associations when registering/unregistering ed2k://
ChangesAssociations=yes
ChangesEnvironment=yes

; Bilingual language selection (auto-detect OS UI language)
ShowLanguageDialog=auto
LanguageDetectionMethod=uilanguage

; High-ratio compression & output path
SolidCompression=yes
Compression=lzma2/ultra64
OutputDir={#OutputDir}
OutputBaseFilename={#OutputBaseFilename}

[Languages]
Name: "chinesesimp"; MessagesFile: "compiler:Default.isl,ChineseSimplified.isl"
Name: "english"; MessagesFile: "compiler:Default.isl"

[CustomMessages]
chinesesimp.AdditionalTasks=附加选项：
english.AdditionalTasks=Additional options:
chinesesimp.ProtocolAssocGroup=协议关联：
english.ProtocolAssocGroup=Protocol associations:
chinesesimp.AutoStartTask=开机自动启动（静默最小化到系统托盘）
english.AutoStartTask=Launch automatically on Windows startup (minimized to tray)
chinesesimp.AddToPathTask=将安装目录添加到 PATH 环境变量（可在任意终端直接运行 antget-cli）
english.AddToPathTask=Add install folder to PATH environment variable (run antget-cli from any terminal)
chinesesimp.Ed2kAssocTask=关联 ed2k:// 电驴下载链接
english.Ed2kAssocTask=Associate ed2k:// eD2k download links
chinesesimp.ConfirmDeleteUserData=是否同时删除您的用户配置、主题偏好及任务记录？选择“否”可在重装后保留数据。
english.ConfirmDeleteUserData=Do you also want to remove your user settings, preferences, and task history? Choose "No" to keep them for future reinstalls.

[Tasks]
Name: "desktopicon"; Description: "{cm:CreateDesktopIcon}"; GroupDescription: "{cm:AdditionalIcons}"
Name: "autostart"; Description: "{cm:AutoStartTask}"; GroupDescription: "{cm:AdditionalTasks}"; Flags: unchecked
Name: "addtopath"; Description: "{cm:AddToPathTask}"; GroupDescription: "{cm:AdditionalTasks}"
Name: "ed2kassoc"; Description: "{cm:Ed2kAssocTask}"; GroupDescription: "{cm:ProtocolAssocGroup}"

[Files]
Source: "{#SourceExe}"; DestDir: "{app}"; DestName: "{#AppExeName}"; Flags: ignoreversion
Source: "{#SourceCliExe}"; DestDir: "{app}"; DestName: "{#CliExeName}"; Flags: ignoreversion
Source: "{#ReadmeFile}"; DestDir: "{app}"; DestName: "README.md"; Flags: ignoreversion

[Icons]
Name: "{autoprograms}\{#AppName}\{#AppName}"; Filename: "{app}\{#AppExeName}"
Name: "{autoprograms}\{#AppName}\{cm:UninstallProgram,{#AppName}}"; Filename: "{uninstallexe}"
Name: "{autodesktop}\{#AppName}"; Filename: "{app}\{#AppExeName}"; Tasks: desktopicon

[Registry]
; Optional auto-start on login (HKA -> HKCU in per-user mode, HKLM in all-users mode)
Root: HKA; Subkey: "Software\Microsoft\Windows\CurrentVersion\Run"; ValueType: string; ValueName: "{#AppName}"; ValueData: """{app}\{#AppExeName}"" --minimized"; Flags: uninsdeletevalue; Tasks: autostart

; Optional ed2k:// URL protocol handler registration
Root: HKA; Subkey: "Software\Classes\ed2k"; ValueType: string; ValueName: ""; ValueData: "URL:eD2k Protocol"; Flags: uninsdeletekey; Tasks: ed2kassoc
Root: HKA; Subkey: "Software\Classes\ed2k"; ValueType: string; ValueName: "URL Protocol"; ValueData: ""; Tasks: ed2kassoc
Root: HKA; Subkey: "Software\Classes\ed2k\DefaultIcon"; ValueType: string; ValueName: ""; ValueData: """{app}\{#AppExeName}"",0"; Tasks: ed2kassoc
Root: HKA; Subkey: "Software\Classes\ed2k\shell\open\command"; ValueType: string; ValueName: ""; ValueData: """{app}\{#AppExeName}"" ""%1"""; Tasks: ed2kassoc

[Run]
Filename: "{app}\{#AppExeName}"; Description: "{cm:LaunchProgram,{#StringChange(AppName, '&', '&&')}}"; Flags: nowait postinstall skipifsilent

[Code]
function HasUninstallSwitch(const SwitchName: String): Boolean;
var
  I: Integer;
begin
  Result := False;
  for I := 1 to ParamCount do
  begin
    if CompareText(ParamStr(I), SwitchName) = 0 then
    begin
      Result := True;
      Exit;
    end;
  end;
end;

function NormalizePathSeg(const S: String): String;
begin
  Result := RemoveBackslashUnlessRoot(Trim(S));
end;

function EnvRootKey: Integer;
begin
  if IsAdminInstallMode() then
    Result := HKEY_LOCAL_MACHINE
  else
    Result := HKEY_CURRENT_USER;
end;

function EnvSubKey: String;
begin
  if IsAdminInstallMode() then
    Result := 'SYSTEM\CurrentControlSet\Control\Session Manager\Environment'
  else
    Result := 'Environment';
end;

procedure EnvAddPath(const PathDir: String);
var
  NormDir, OrigPath, RemPath, Seg, CleanSeg, NewPath: String;
  P: Integer;
begin
  NormDir := NormalizePathSeg(PathDir);
  if NormDir = '' then Exit;

  if not RegQueryStringValue(EnvRootKey(), EnvSubKey(), 'Path', OrigPath) then
    OrigPath := '';

  RemPath := OrigPath;
  NewPath := '';
  while RemPath <> '' do
  begin
    P := Pos(';', RemPath);
    if P > 0 then
    begin
      Seg := Copy(RemPath, 1, P - 1);
      Delete(RemPath, 1, P);
    end
    else
    begin
      Seg := RemPath;
      RemPath := '';
    end;
    CleanSeg := NormalizePathSeg(Seg);
    if CleanSeg <> '' then
    begin
      if CompareText(CleanSeg, NormDir) = 0 then
        Exit;
      if NewPath <> '' then
        NewPath := NewPath + ';';
      NewPath := NewPath + CleanSeg;
    end;
  end;

  if NewPath <> '' then
    NewPath := NewPath + ';';
  NewPath := NewPath + NormDir;
  RegWriteExpandStringValue(EnvRootKey(), EnvSubKey(), 'Path', NewPath);
end;

procedure EnvRemovePath(const PathDir: String);
var
  NormDir, OrigPath, RemPath, Seg, CleanSeg, NewPath: String;
  P: Integer;
  Removed: Boolean;
begin
  NormDir := NormalizePathSeg(PathDir);
  if NormDir = '' then Exit;
  if not RegQueryStringValue(EnvRootKey(), EnvSubKey(), 'Path', OrigPath) then
    Exit;

  RemPath := OrigPath;
  NewPath := '';
  Removed := False;
  while RemPath <> '' do
  begin
    P := Pos(';', RemPath);
    if P > 0 then
    begin
      Seg := Copy(RemPath, 1, P - 1);
      Delete(RemPath, 1, P);
    end
    else
    begin
      Seg := RemPath;
      RemPath := '';
    end;
    CleanSeg := NormalizePathSeg(Seg);
    if CleanSeg <> '' then
    begin
      if CompareText(CleanSeg, NormDir) = 0 then
      begin
        Removed := True;
      end
      else
      begin
        if NewPath <> '' then
          NewPath := NewPath + ';';
        NewPath := NewPath + CleanSeg;
      end;
    end;
  end;

  if not Removed then Exit;
  if (NewPath = '') and (not IsAdminInstallMode()) then
    RegDeleteValue(EnvRootKey(), EnvSubKey(), 'Path')
  else
    RegWriteExpandStringValue(EnvRootKey(), EnvSubKey(), 'Path', NewPath);
end;

procedure CurStepChanged(CurStep: TSetupStep);
begin
  if (CurStep = ssPostInstall) and WizardIsTaskSelected('addtopath') then
    EnvAddPath(ExpandConstant('{app}'));
end;

procedure CurUninstallStepChanged(CurUninstallStep: TUninstallStep);
var
  DataDir: String;
  ShouldDelete: Boolean;
begin
  if CurUninstallStep = usPostUninstall then
  begin
    EnvRemovePath(ExpandConstant('{app}'));
    DataDir := ExpandConstant('{localappdata}\{#AppDataDir}');
    if DirExists(DataDir) then
    begin
      ShouldDelete := False;
      if UninstallSilent then
        ShouldDelete := HasUninstallSwitch('/PURGEDATA')
      else
        ShouldDelete := (MsgBox(CustomMessage('ConfirmDeleteUserData') + #13#10#13#10 + DataDir,
                                mbConfirmation, MB_YESNO or MB_DEFBUTTON2) = IDYES);
      if ShouldDelete then
        DelTree(DataDir, True, True, True);
    end;
  end;
end;
