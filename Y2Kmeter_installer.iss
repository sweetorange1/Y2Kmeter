#define MyAppName      "Y2Kmeter"
#define MyAppPublisher "iisaacbeats.cn"
#define MyAppExeName   "Y2Kmeter.exe"
#define MyPluginBundle "Y2Kmeter.vst3"
#define MyPluginBundleMilkdrop "Y2Kmeter_milkdrop.vst3"

; -----------------------------------------------------------------------
; 以下变量都可被"外层包装脚本"预先 #define 覆盖（见 Y2Kmeter_diag_installer.iss），
;   用 #ifndef 保护，保证直接编译本脚本时行为与以前完全一致。
; -----------------------------------------------------------------------
#ifndef MyAppVersion
#define MyAppVersion   "3.9.1"
#endif

; 打包产物来源目录：默认使用用户自己编译的 VS 工程输出（而非 AI 编译的 build\msvc）
#ifndef MyBuildDir
#define MyBuildDir "cmake-build-release-visual-studio"
#endif

; 构建配置名：既是 artefacts 下的配置子目录名，也是 VS 多配置生成器下的输出目录名
#ifndef MyConfig
#define MyConfig "Release"
#endif

; 安装包输出目录 / 文件名后缀 / 卸载列表里显示的版本后缀
#ifndef MyOutputDir
#define MyOutputDir "dist"
#endif
#ifndef MyOutputSuffix
#define MyOutputSuffix ""
#endif
#ifndef MyVersionSuffix
#define MyVersionSuffix ""
#endif

; -----------------------------------------------------------------------
; 安装目录说明：
;   Standalone (EXE) → {app}                               ← 由 wpSelectDir 选择
;   VST3             → 由独立向导页 Vst3DirPage 选择，默认
;                        {commoncf}\VST3\iisaacbeats.cn
; 两个组件独立安装，用户可在"选择组件"页面分别勾选，默认全选。
; -----------------------------------------------------------------------

[Setup]
AppId={{C9B9FCA5-9D58-4F34-A856-214E5F972B25}
AppName={#MyAppName}
AppVersion={#MyAppVersion}
AppVerName={#MyAppName} {#MyAppVersion}{#MyVersionSuffix}
UninstallDisplayName={#MyAppName}
AppPublisher={#MyAppPublisher}
; 主安装目录指向 EXE 组件的目标路径（VST3 组件有自己的目录页，不受此影响）
DefaultDirName={autopf64}\iisaacbeats.cn\{#MyAppName}
DefaultGroupName={#MyAppName}
OutputDir={#MyOutputDir}
OutputBaseFilename={#MyAppName}_Setup_{#MyAppVersion}{#MyOutputSuffix}_x64
Compression=lzma2/ultra64
LZMADictionarySize=98304
LZMAUseSeparateProcess=yes
SolidCompression=yes
WizardStyle=modern
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
PrivilegesRequired=admin
SetupLogging=yes
UsePreviousAppDir=no
DisableProgramGroupPage=yes
DisableDirPage=no
UninstallDisplayIcon={app}\{#MyAppExeName}
SetupIconFile=assets\icon.ico

; -----------------------------------------------------------------------
; 关键：升级安装时自动关闭占用中的 Y2Kmeter.exe，避免"旧文件未被新文件覆盖"
;   · CloseApplications=force     安装/卸载开始前强制关闭匹配到的进程
;   · RestartApplications=no      安装完成后不自动重启（用户可自行在 [Run] 中勾选启动）
; 结合 [InstallDelete] 强制先删除旧 EXE，确保旧版本 → 1.8.3 升级一定覆盖成功。
; -----------------------------------------------------------------------
CloseApplications=force
CloseApplicationsFilter=*.exe,*.dll
RestartApplications=no

[Languages]
Name: "english"; MessagesFile: "compiler:Default.isl"

; -----------------------------------------------------------------------
; 组件定义：两个独立组件，默认全选
; -----------------------------------------------------------------------
[Components]
Name: "standalone"; Description: "Standalone Application (EXE)"; Types: full compact custom; Flags: fixed
Name: "vst3";       Description: "VST3 Plugin";                   Types: full custom

; -----------------------------------------------------------------------
; 可选任务：开机自动启动（默认勾选，用户可随时取消，与软件内 AutostartHelper 同步）
; -----------------------------------------------------------------------
[Tasks]
Name: "autostart"; Description: "Start Y2Kmeter automatically when Windows starts"; GroupDescription: "Additional options:"; Components: standalone

; -----------------------------------------------------------------------
; 安装前先删除旧文件，强制覆盖安装（解决"升级后仍是旧版本"问题）
; -----------------------------------------------------------------------
[InstallDelete]
; Standalone：删除旧 EXE（若存在）
Type: files; Name: "{app}\{#MyAppExeName}"; Components: standalone
; Standalone：删除旧 VirtuPet 动画资源目录（若存在，v2.3.1 及之前为散装文件安装）
Type: filesandordirs; Name: "{app}\assets\VirtuPet"; Components: standalone
; Standalone：删除旧 Winamp 内置演示音频目录（升级清理）
Type: filesandordirs; Name: "{app}\assets\winamp_demo"; Components: standalone
; Standalone：删除旧 Milkdrop 运行时与随包 MSVC CRT（确保升级时全量覆盖）
Type: files; Name: "{app}\projectM-4.dll"; Components: standalone
Type: files; Name: "{app}\glew32.dll"; Components: standalone
Type: files; Name: "{app}\msvcp140.dll"; Components: standalone
Type: files; Name: "{app}\vcruntime140.dll"; Components: standalone
Type: files; Name: "{app}\vcruntime140_1.dll"; Components: standalone
Type: filesandordirs; Name: "{app}\assets\milkdrop_presets"; Components: standalone
Type: filesandordirs; Name: "{app}\assets\milkdrop_textures"; Components: standalone
Type: files; Name: "{app}\assets\milkdrop_presets.zip"; Components: standalone
; Standalone：清理历史遗留的调试日志（v3.0.x 起改为仅诊断构建输出，正式包不再产生）
Type: files; Name: "{app}\toy_perf_log.txt"; Components: standalone
Type: files; Name: "{app}\Y2Kmeter_debug.log"; Components: standalone
; AppData 共享目录：删除旧版散装文件（若存在，v2.3.1 及之前为直接安装），升级时统一改为 ZIP 解压
;   不绑定单一组件，确保 Standalone 或 VST3 单独/同时升级时都能清理并更新共享资源
Type: filesandordirs; Name: "{userappdata}\Y2Kmeter\milkdrop_textures"
Type: filesandordirs; Name: "{userappdata}\Y2Kmeter\milkdrop_presets"
Type: filesandordirs; Name: "{userappdata}\Y2Kmeter\VirtuPet"
Type: files; Name: "{userappdata}\Y2Kmeter\milkdrop_textures.zip"
Type: files; Name: "{userappdata}\Y2Kmeter\milkdrop_presets.zip"
Type: files; Name: "{userappdata}\Y2Kmeter\virtupet_assets.zip"; Components: vst3 standalone
Type: files; Name: "{app}\assets\virtupet_assets.zip"; Components: vst3 standalone
; VST3：删除旧 bundle 目录（若存在），用户选择的目录由 [Code] 段 GetVst3Dir 决定
Type: filesandordirs; Name: "{code:GetVst3Dir}\{#MyPluginBundle}"; Components: vst3
; VST3：删除旧 milkdrop-only bundle 目录（升级时强制覆盖）
Type: filesandordirs; Name: "{code:GetVst3Dir}\{#MyPluginBundleMilkdrop}"; Components: vst3
; VST3：删除系统默认 VST3 路径下的旧版 Milkdrop 预设/纹理（迁移至 AppData 集中存储后不再随 VST3 bundle 分发）
Type: filesandordirs; Name: "{commoncf}\VST3\iisaacbeats.cn\{#MyPluginBundle}\Contents\x86_64-win\milkdrop_presets"; Components: vst3
Type: filesandordirs; Name: "{commoncf}\VST3\iisaacbeats.cn\{#MyPluginBundle}\Contents\x86_64-win\milkdrop_textures"; Components: vst3

; -----------------------------------------------------------------------
; 卸载清理：移除 ssPostInstall 运行期解压生成的目录，避免残留 ~160+ MB 孤立文件
; -----------------------------------------------------------------------
[UninstallDelete]
Type: filesandordirs; Name: "{app}\assets\VirtuPet"
Type: filesandordirs; Name: "{userappdata}\Y2Kmeter\milkdrop_presets"
Type: filesandordirs; Name: "{userappdata}\Y2Kmeter\milkdrop_textures"
Type: filesandordirs; Name: "{userappdata}\Y2Kmeter\VirtuPet"
Type: dirifempty;     Name: "{app}\assets"
Type: dirifempty;     Name: "{userappdata}\Y2Kmeter"

; -----------------------------------------------------------------------
; 文件：按组件分别复制
; -----------------------------------------------------------------------
[Files]
; 1) 三个主二进制紧挨排在最前（均约 61 MB，含同一份 BinaryData 字体与主题 PNG），
;    配合 96 MB LZMA2 固实字典实现跨 EXE / VST3 / Milkdrop-VST3 完美去重，
;    不改任何代码与运行行为即可大幅缩小安装包体积。
Source: "{#MyBuildDir}\Y2Kmeter_artefacts\{#MyConfig}\Standalone\{#MyAppExeName}"; \
    DestDir: "{app}"; \
    Flags: ignoreversion; \
    Components: standalone
Source: "{#MyBuildDir}\Y2Kmeter_artefacts\{#MyConfig}\Standalone\y2kmeter.com"; \
    DestDir: "{app}"; \
    Flags: ignoreversion skipifsourcedoesntexist; \
    Components: standalone
Source: "SKILL.md"; \
    DestDir: "{app}"; \
    Flags: ignoreversion skipifsourcedoesntexist; \
    Components: standalone

; VST3（整个 .vst3 bundle 目录递归复制）
;   v2.3.1: 排除 milkdrop_presets/ 和 milkdrop_textures/，预设和纹理已集中存放于
;   %APPDATA%\Y2Kmeter\，Standalone 和 VST3 共享同一份，不再随 bundle 冗余分发。
; DestDir 走 [Code] 段 GetVst3Dir —— 用户在独立向导页里选择的路径
;   ⚠ Excludes 的多个模式必须用**逗号**分隔（分号会被当成单个模式，等于不排除）：
;     · *.ilk —— MSVC 增量链接数据库（link.exe 的构建中间产物，运行期无用；
;       只在没有 LTO 的 RelWithDebInfo 里产生，Release 用 LTCG 不会生成）；
;     · *.pdb / *.exp / *.lib —— 调试/链接中间产物，解析 dump 时由本机 PDB 提供；
;     · milkdrop_presets\* / milkdrop_textures\* —— 与 AppData 共享，bundle 内不携带。
Source: "{#MyBuildDir}\Y2Kmeter_artefacts\{#MyConfig}\VST3\{#MyPluginBundle}\*"; \
    DestDir: "{code:GetVst3Dir}\{#MyPluginBundle}"; \
    Flags: ignoreversion recursesubdirs createallsubdirs; \
    Excludes: "milkdrop_presets\*,milkdrop_textures\*,*.pdb,*.ilk,*.exp,*.lib"; \
    Components: vst3

; Y2Kmeter_milkdrop（Milkdrop-only VST3 变体，独立插件，与完整版同装到 VST3 目录）
;   · 预设/纹理与完整版共享 AppData，bundle 内不携带
Source: "{#MyBuildDir}\Y2Kmeter_milkdrop_artefacts\{#MyConfig}\VST3\{#MyPluginBundleMilkdrop}\*"; \
    DestDir: "{code:GetVst3Dir}\{#MyPluginBundleMilkdrop}"; \
    Flags: ignoreversion recursesubdirs createallsubdirs; \
    Excludes: "*.pdb,*.ilk,*.exp,*.lib"; \
    Components: vst3

; 2) Standalone Milkdrop 运行时 DLL（projectM 渲染库 + OpenGL 扩展加载器 + App-Local VC++ CRT；紧跟 VST3 便于 DLL 去重）
Source: "{#MyBuildDir}\Y2Kmeter_artefacts\{#MyConfig}\Standalone\projectM-4.dll"; \
    DestDir: "{app}"; \
    Flags: ignoreversion; \
    Components: standalone
Source: "{#MyBuildDir}\Y2Kmeter_artefacts\{#MyConfig}\Standalone\glew32.dll"; \
    DestDir: "{app}"; \
    Flags: ignoreversion; \
    Components: standalone
Source: "{#MyBuildDir}\Y2Kmeter_artefacts\{#MyConfig}\Standalone\msvcp140.dll"; \
    DestDir: "{app}"; \
    Flags: ignoreversion; \
    Components: standalone
Source: "{#MyBuildDir}\Y2Kmeter_artefacts\{#MyConfig}\Standalone\vcruntime140.dll"; \
    DestDir: "{app}"; \
    Flags: ignoreversion; \
    Components: standalone
Source: "{#MyBuildDir}\Y2Kmeter_artefacts\{#MyConfig}\Standalone\vcruntime140_1.dll"; \
    DestDir: "{app}"; \
    Flags: ignoreversion; \
    Components: standalone

; 3) 已压缩媒体与 ZIP 资源放最后且跳过二次压缩，避免污染固实字典并加快打包与安装速度
; Standalone Winamp 内置默认演示音频（首次打开 Winamp 预置播放列表第 1 首）
Source: "{#MyBuildDir}\Y2Kmeter_artefacts\{#MyConfig}\Standalone\assets\winamp_demo\Millennium CRT Showroom.mp3"; \
    DestDir: "{app}\assets\winamp_demo"; \
    Flags: ignoreversion nocompression; \
    Components: standalone

; VirtuPet 动画资源（打包为 ZIP 以加速安装，2652 个 PNG 文件合并为 1 个，内部路径保留 VirtuPet/ 前缀）
;   · 同时服务 Standalone 与 VST3（宿主 CWD 非安装目录时从 %APPDATA%\Y2Kmeter\VirtuPet 读取）
;   · 安装后由 [Code] CurStepChanged(ssPostInstall) 解压到 {userappdata}\Y2Kmeter（及勾选 standalone 时的 {app}\assets）
Source: "assets\virtupet_assets.zip"; \
    DestDir: "{userappdata}\Y2Kmeter"; \
    Flags: ignoreversion nocompression; \
    Components: vst3 standalone

; Milkdrop 预设（打包为单一 ZIP 以加速安装）
;   · ZIP 预置于 assets/milkdrop_presets.zip，更新预设后需重新手动打包
;   · v2.3.1: 预设集中存放于 %APPDATA%\Y2Kmeter\，Standalone 和 VST3 共享同一份
;   · v2.5.6: 不再绑定 standalone 组件，VST3 单独安装时也部署预设到 AppData
;   · 安装后由 [Code] CurStepChanged(ssPostInstall) 自动解压
Source: "assets\milkdrop_presets.zip"; \
    DestDir: "{userappdata}\Y2Kmeter"; \
    Flags: ignoreversion nocompression

; Milkdrop 纹理（打包为 ZIP 以加速安装）
;   · ZIP 预置于 assets/milkdrop_textures.zip，更新纹理后需重新手动打包
;   · v2.3.1: 纹理集中存放于 %APPDATA%\Y2Kmeter\，Standalone 和 VST3 共享同一份
;   · v2.5.6: 不再绑定 standalone 组件，VST3 单独安装时也部署纹理到 AppData
;   · 安装后由 [Code] CurStepChanged(ssPostInstall) 自动解压
Source: "assets\milkdrop_textures.zip"; \
    DestDir: "{userappdata}\Y2Kmeter"; \
    Flags: ignoreversion nocompression

; -----------------------------------------------------------------------
; 快捷方式：仅 Standalone 组件安装时创建
; -----------------------------------------------------------------------
[Icons]
Name: "{autoprograms}\{#MyAppName}"; Filename: "{app}\{#MyAppExeName}"; Components: standalone
Name: "{autodesktop}\{#MyAppName}";  Filename: "{app}\{#MyAppExeName}"; Components: standalone

; -----------------------------------------------------------------------
; 安装后启动：仅 Standalone 组件
; -----------------------------------------------------------------------
[Run]
; 安装后启动
Filename: "{app}\{#MyAppExeName}"; \
    Description: "Launch {#MyAppName}"; \
    Flags: nowait postinstall skipifsilent; \
    Components: standalone

; -----------------------------------------------------------------------
; 卸载前清理 Windows 任务栏 Jump List（避免卸载后残留指向已删除 exe 的快捷任务）
; -----------------------------------------------------------------------
[UninstallRun]
Filename: "{app}\{#MyAppExeName}"; Parameters: "--clear-jumplist"; Flags: runhidden; RunOnceId: "ClearY2KJumpList"; Components: standalone

; -----------------------------------------------------------------------
; 仅在 HKLM 记录安装向导中的开机自启默认勾选态（PrivilegesRequired=admin 严禁在 [Registry] 写 HKCU，
; 避免标准用户提权时把 Run 写进管理员账户 hive）；真实用户的 HKCU\...\Run 由应用首次在真实用户上下文
; 通过 AutostartHelper 一次性同步，且 ui.autostartUserOptOut 永远优先（升级重装绝不静默复开）。
; -----------------------------------------------------------------------
[Registry]
Root: HKLM; Subkey: "Software\{#MyAppPublisher}\{#MyAppName}"; ValueType: dword; ValueName: "InstallAutostart"; ValueData: 1; Tasks: autostart; Components: standalone; Flags: uninsdeletevalue
Root: HKLM; Subkey: "Software\{#MyAppPublisher}\{#MyAppName}"; ValueType: dword; ValueName: "InstallAutostart"; ValueData: 0; Tasks: not autostart; Components: standalone; Flags: uninsdeletevalue

; -----------------------------------------------------------------------
; 代码：
;   1) 创建 VST3 独立目录选择页（Vst3DirPage）
;   2) 只有勾选了 vst3 组件才显示该页
;   3) VST3 目录非默认路径时提示用户在 DAW 中手动添加扫描路径
;   4) GetVst3Dir() 返回用户选择的 VST3 路径（供 [Files]/[InstallDelete] 引用）
; -----------------------------------------------------------------------
[Code]
var
  Vst3DirPage:         TInputDirWizardPage;
  Vst3DirWarningShown: Boolean;

function DefaultVst3Dir: string;
begin
  Result := ExpandConstant('{commoncf}\VST3\iisaacbeats.cn');
end;

// 供 [Files] / [InstallDelete] 使用的常量函数：code:GetVst3Dir
function GetVst3Dir(Param: string): string;
begin
  if (Vst3DirPage <> nil) and (Vst3DirPage.Values[0] <> '') then
    Result := Vst3DirPage.Values[0]
  else
    Result := DefaultVst3Dir;
end;

procedure InitializeWizard;
begin
  // 新建一个"选择 VST3 安装目录"的向导页。
  //   · 锚点必须是 wpSelectComponents，不是 wpSelectDir —— 内置页顺序是
  //     SelectDir 先于 SelectComponents，所以要想"先让用户勾 VST3 组件，
  //     再决定 VST3 安装路径"，必须把该页插在 SelectComponents 之后。
  //   · 未勾选 VST3 时 ShouldSkipPage 会直接跳过此页。
  Vst3DirPage := CreateInputDirPage(
    wpSelectComponents,
    'Select VST3 Install Location',
    'Where should the VST3 plug-in be installed?',
    'The VST3 plug-in will be installed into the following folder.' + #13#10 +
    'To continue, click Next. If you would like to select a different folder, click Browse.' + #13#10#13#10 +
    'Most DAWs automatically scan the default VST3 folder:' + #13#10 +
    '    ' + DefaultVst3Dir,
    False,   // AppendDir = False —— 不在用户选择的路径后追加 AppName
    ''       // NewFolderName —— 为空，不自动创建子目录
  );
  Vst3DirPage.Add('');
  Vst3DirPage.Values[0] := DefaultVst3Dir;
end;

// 只有勾选了 vst3 组件才显示独立目录页；未勾选时直接跳过。
function ShouldSkipPage(PageID: Integer): Boolean;
begin
  Result := False;
  if (Vst3DirPage <> nil) and (PageID = Vst3DirPage.ID) then
    Result := not WizardIsComponentSelected('vst3');
end;

function NextButtonClick(CurPageID: Integer): Boolean;
var
  ChosenPath: string;
begin
  Result := True;

  // VST3 目录页：Next 时校验一下，若非默认路径则给出一次性提示
  if (Vst3DirPage <> nil) and (CurPageID = Vst3DirPage.ID) then
  begin
    ChosenPath := Vst3DirPage.Values[0];

    if (CompareText(
          RemoveBackslashUnlessRoot(ChosenPath),
          RemoveBackslashUnlessRoot(DefaultVst3Dir)
        ) <> 0) and (not Vst3DirWarningShown) then
    begin
      MsgBox(
        'You have selected a non-default VST3 folder:' + #13#10 +
        ChosenPath + #13#10#13#10 +
        'After installation, you may need to manually add this folder to your DAW''s VST3 plug-in paths and rescan, otherwise the plug-in might not be detected.',
        mbInformation, MB_OK);
      Vst3DirWarningShown := True;
    end;
  end;
end;

// ============================================================
// 安装 / 卸载前进程保护：自动检测并关闭正在运行的 Standalone 主程序（Y2Kmeter.exe）
//   · 背景：Y2Kmeter 支持「收起到系统托盘」与「关闭确认弹窗」，Inno Setup 内置的
//     CloseApplications=force（Restart Manager 发 WM_CLOSE）会被拦截而无法退出，
//     进而导致覆盖 Y2Kmeter.exe / projectM-4.dll / glew32.dll 时触发文件占用报错。
//   · 方案：使用 System32 绝对路径下的 tasklist.exe + find.exe（防 Git Bash 的 find 劫持）
//     精确检测镜像名 Y2Kmeter.exe，存在时用 taskkill /F /T /IM 强制结束进程树，
//     轮询确认进程完全退出后再额外等待 400ms 让内核释放 DLL 映射句柄。
// ============================================================
function IsStandaloneRunning: Boolean;
var
  CmdArgs, SysDir: String;
  ResultCode: Integer;
begin
  Result := False;
  SysDir := ExpandConstant('{sys}');
  CmdArgs := '/C ""' + SysDir + '\tasklist.exe" /FI "IMAGENAME eq {#MyAppExeName}" /NH 2>nul | "'
             + SysDir + '\find.exe" /I "{#MyAppExeName}" >nul"';
  if Exec(ExpandConstant('{cmd}'), CmdArgs, '', SW_HIDE, ewWaitUntilTerminated, ResultCode) then
    Result := (ResultCode = 0);
end;

function CloseRunningStandalone(const StageLabel: String): Boolean;
var
  TaskKillExe, KillArgs: String;
  ResultCode, Attempt: Integer;
begin
  if not IsStandaloneRunning then
  begin
    Result := True;
    Exit;
  end;

  Log('Detected running {#MyAppExeName} before ' + StageLabel + '; closing automatically...');
  TaskKillExe := ExpandConstant('{sys}\taskkill.exe');
  KillArgs    := '/F /T /IM "{#MyAppExeName}"';

  for Attempt := 0 to 19 do
  begin
    if (Attempt mod 4) = 0 then
    begin
      if FileExists(TaskKillExe) then
        Exec(TaskKillExe, KillArgs, '', SW_HIDE, ewWaitUntilTerminated, ResultCode)
      else
        Exec(ExpandConstant('{cmd}'), '/C taskkill ' + KillArgs + ' >nul 2>&1', '', SW_HIDE, ewWaitUntilTerminated, ResultCode);
      Log('taskkill attempt #' + IntToStr(Attempt div 4 + 1) + ' exit code=' + IntToStr(ResultCode));
    end;

    Sleep(250);
    if not IsStandaloneRunning then
    begin
      // 给 Windows 内核与安全软件留出短暂缓冲，确保 EXE / DLL 文件句柄完全释放
      Sleep(400);
      Log('{#MyAppExeName} closed cleanly before ' + StageLabel + '.');
      Result := True;
      Exit;
    end;
  end;

  Log('ERROR: {#MyAppExeName} is still running after 5s timeout (' + StageLabel + ').');
  Result := False;
end;

// 在 Inno Setup 执行 CloseApplications 检查与文件删除/覆盖之前先行关闭正在运行的 Y2Kmeter.exe
function PrepareToInstall(var NeedsRestart: Boolean): String;
begin
  Result := '';
  if not CloseRunningStandalone('install') then
  begin
    Result :=
      '{#MyAppName} ({#MyAppExeName}) is currently running and could not be closed automatically.' + #13#10#13#10 +
      'Please quit {#MyAppName} manually (right-click the system tray icon -> Quit {#MyAppName}) and try again.';
  end;
end;

// 卸载时遍历 HKEY_USERS 下全部已加载用户 hive（兼容标准用户提权输入管理员密码的场景），
// 且仅当 Run\Y2Kmeter 的值数据指向本次卸载目录 {app} 时才删除，避免误伤其他安装路径（如 Steam/便携版）。
procedure RemoveAutostartRunForAllLoadedUsers;
var
  Subkeys: TArrayOfString;
  I: Integer;
  RunKey, ValData, AppDir: String;
begin
  AppDir := Lowercase(RemoveBackslashUnlessRoot(ExpandConstant('{app}')));
  if RegGetSubkeyNames(HKEY_USERS, '', Subkeys) then
  begin
    for I := 0 to GetArrayLength(Subkeys) - 1 do
    begin
      RunKey := Subkeys[I] + '\Software\Microsoft\Windows\CurrentVersion\Run';
      if RegQueryStringValue(HKEY_USERS, RunKey, 'Y2Kmeter', ValData) then
      begin
        if (AppDir <> '') and (Pos(AppDir, Lowercase(ValData)) > 0) then
          RegDeleteValue(HKEY_USERS, RunKey, 'Y2Kmeter');
      end;
    end;
  end;
  if RegQueryStringValue(HKEY_CURRENT_USER, 'Software\Microsoft\Windows\CurrentVersion\Run', 'Y2Kmeter', ValData) then
  begin
    if (AppDir <> '') and (Pos(AppDir, Lowercase(ValData)) > 0) then
      RegDeleteValue(HKEY_CURRENT_USER, 'Software\Microsoft\Windows\CurrentVersion\Run', 'Y2Kmeter');
  end;
end;

// 卸载前自动关闭运行中的 Y2Kmeter.exe（防止报文件占用），并清理全部已加载用户 hive 中指向 {app} 的 Run 自启项
procedure CurUninstallStepChanged(CurUninstallStep: TUninstallStep);
begin
  if CurUninstallStep = usUninstall then
  begin
    CloseRunningStandalone('uninstall');
    RemoveAutostartRunForAllLoadedUsers;
  end;
end;

// ============================================================
// 通用辅助：解压 ZIP 到目标目录
//   · 优先使用 Windows 10 内置的 tar.exe（原生 C 工具，极快，自 build 17063 起所有 Win10+ 自带）
//   · tar.exe 不可用时回退到 PowerShell Expand-Archive
//   · 返回 True 表示解压成功
// ============================================================
function ExtractZip(const ZipPath, DestPath: String): Boolean;
var
  Cmd, TarExe, EscZipPath, EscDestPath: String;
  ResultCode: Integer;
begin
  Result := False;
  if not FileExists(ZipPath) then
  begin
    Log('WARNING: ZIP not found: ' + ZipPath);
    Exit;
  end;

  WizardForm.StatusLabel.Caption := 'Extracting ' + ExtractFileName(ZipPath) + ' ...';
  WizardForm.ProgressGauge.Style := npbstMarquee;

  // 确保目标目录存在
  if not DirExists(DestPath) then
    CreateDir(DestPath);

  // 策略 1：tar.exe（Windows 10+ 内置，原生速度最快，9927 文件仅需数秒）
  //   路径：C:\Windows\System32\tar.exe（所有 Win10 build 17063+ 自带）
  TarExe := ExpandConstant('{sys}\tar.exe');
  if FileExists(TarExe) then
  begin
    Cmd := '-xf "' + ZipPath + '" -C "' + DestPath + '"';
    if Exec(TarExe, Cmd, '', SW_HIDE, ewWaitUntilTerminated, ResultCode) then
    begin
      if ResultCode = 0 then
      begin
        Log('Extracted (tar): ' + ZipPath + ' -> ' + DestPath);
        DeleteFile(ZipPath);
        WizardForm.ProgressGauge.Style := npbstNormal;
        Result := True;
        Exit;
      end
      else
        Log('WARNING: tar.exe exited with code ' + IntToStr(ResultCode) + ', falling back to PowerShell');
    end
    else
      Log('WARNING: Failed to launch tar.exe, falling back to PowerShell');
  end
  else
    Log('tar.exe not found, falling back to PowerShell');

  // 策略 2：PowerShell Expand-Archive（兼容旧版 Windows / 非标环境，转义路径中的单引号防注入断裂）
  EscZipPath  := ZipPath;
  EscDestPath := DestPath;
  StringChangeEx(EscZipPath,  '''', '''''', True);
  StringChangeEx(EscDestPath, '''', '''''', True);
  Cmd := '-NoProfile -Command "Expand-Archive -LiteralPath ''' + EscZipPath + ''' -DestinationPath ''' + EscDestPath + ''' -Force"';
  if Exec('powershell.exe', Cmd, '', SW_HIDE, ewWaitUntilTerminated, ResultCode) then
  begin
    if ResultCode = 0 then
    begin
      Log('Extracted (PS): ' + ZipPath + ' -> ' + DestPath);
      DeleteFile(ZipPath);
      Result := True;
    end
    else
      Log('WARNING: PowerShell Expand-Archive exited with code ' + IntToStr(ResultCode) + ' for ' + ZipPath);
  end
  else
    Log('ERROR: Failed to launch PowerShell for ZIP extraction: ' + ZipPath);

  WizardForm.ProgressGauge.Style := npbstNormal;
  WizardForm.StatusLabel.Caption := 'Finishing installation...';
end;

// ============================================================
// ssPostInstall：文件复制完成后、[Run] 执行前，自动解压三个 ZIP
//   · milkdrop_presets.zip   → %APPDATA%\Y2Kmeter\milkdrop_presets
//   · milkdrop_textures.zip  → %APPDATA%\Y2Kmeter\milkdrop_textures
//   · virtupet_assets.zip  → {app}\assets\ (内部含 VirtuPet/ 前缀)
//   · 注意：[Run] 中的 shell 命令在不可见窗口下可能静默失败；
//     CurStepChanged(ssPostInstall) 由 Inno Setup 内部事件驱动，
//     不依赖窗口消息循环，执行时序更可靠。
// ============================================================
procedure CurStepChanged(CurStep: TSetupStep);
var
  ZipPath, DestPath, AppVirtuPetZip: String;
begin
  if CurStep = ssInstall then
  begin
    // 二次兜底：防止用户在准备页到安装页之间重新启动了 Y2Kmeter.exe
    CloseRunningStandalone('file copy');
  end
  else if CurStep = ssPostInstall then
  begin
    // ---------- 遥测授权：默认开启（已移除安装时的授权页面）----------
    RegWriteDWordValue(
      HKEY_CURRENT_USER,
      'Software\iisaacbeats\Y2Kmeter',
      'TelemetryEnabled',
      1);

    // ---------- Milkdrop 预设与纹理：始终解压到 AppData，不绑定组件 ----------
    //   v2.5.6: Standalone 和 VST3 共享 AppData 中的预设/纹理，
    //   无论用户选择安装哪些组件，均需要部署到 AppData。

    // 1) Milkdrop 预设
    ZipPath  := ExpandConstant('{userappdata}') + '\Y2Kmeter\milkdrop_presets.zip';
    DestPath := ExpandConstant('{userappdata}') + '\Y2Kmeter\milkdrop_presets';
    ExtractZip(ZipPath, DestPath);

    // 2) Milkdrop 纹理
    ZipPath  := ExpandConstant('{userappdata}') + '\Y2Kmeter\milkdrop_textures.zip';
    DestPath := ExpandConstant('{userappdata}') + '\Y2Kmeter\milkdrop_textures';
    ExtractZip(ZipPath, DestPath);

    // 3) VirtuPet 动画资源（内部含 VirtuPet/ 前缀）：
    //    始终解压到 %APPDATA%\Y2Kmeter\VirtuPet 供 VST3/Standalone 共享；
    //    若同时勾选了 standalone，先复制一份解压到 {app}\assets\VirtuPet 保持本地目录结构一致。
    ZipPath := ExpandConstant('{userappdata}') + '\Y2Kmeter\virtupet_assets.zip';
    if WizardIsComponentSelected('standalone') and FileExists(ZipPath) then
    begin
      ForceDirectories(ExpandConstant('{app}\assets'));
      AppVirtuPetZip := ExpandConstant('{app}\assets\virtupet_assets.zip');
      if FileCopy(ZipPath, AppVirtuPetZip, False) then
        ExtractZip(AppVirtuPetZip, ExpandConstant('{app}\assets'));
    end;
    if WizardIsComponentSelected('vst3') or WizardIsComponentSelected('standalone') then
    begin
      DestPath := ExpandConstant('{userappdata}') + '\Y2Kmeter';
      ExtractZip(ZipPath, DestPath);
    end;
  end;
end;