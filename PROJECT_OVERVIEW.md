
# Y2Kmeter 项目全景简介（AI 上下文导航文档）

> 本文档是为 AI 助手上下文初始化设计的项目导航说明。**按需查阅即可**：找到"改哪个文件、调哪个类、走哪条数据流"就够了。
>
> **开发过程的易错点 / 约束 / 已知限制已提炼为面向 AI 的知识库 [docs/](docs/INDEX.md)**（构建、渲染 GL、窗口布局、分析模块、UI 功能、通用教训六个主题），本文只保留理解项目现状所需的内容。
>
> **Steam 渠道相关内容（成就 / 云存档 / 独立 build-steam 流水线）单独维护在 [STEAM_OVERVIEW.md](STEAM_OVERVIEW.md)**，本文不重复；涉及 `source/steam/`、`Y2K_STEAM_BUILD`、`dist-steam/` 的改动先看那份文档。
>
> **项目性质（读本文档前先明确这是什么软件）**
>
> Y2Kmeter 是一个**开源（GPL-3.0）、免费分发**的音频分析 / 计量插件，发行形态为 Windows / macOS 的
> VST3 + AU 插件，以及配套的 Standalone 桌面版。它属于纯 **读取 → 计算 → 绘图** 型软件：
>
> - 只对送进来的音频样本做数学运算，把结果绘制成表盘、瀑布图与时序曲线；
> - 不处理、不修改、不输出音频（插件模式下是纯分析器，不改变被分析的声音）；
> - 不在用户不知情的前提下保存音频内容 —— 只有用户主动使用录制类功能并导出时，才会写入用户自己选定的文件。
>
> Standalone 桌面版唯一涉及系统资源的行为，是读取声卡"当前正在播放"的音频，效果等同于把一台
> 硬件分析仪并联在扬声器线上（Windows：WASAPI Loopback 公开接口；macOS：ScreenCaptureKit 的音频输出流）。
> 所有系统交互都通过操作系统公开发布的 API 完成，**不含驱动、内核组件或常驻服务，也不读取、不修改其他程序内部的数据**。
>
> v3.3 起的「电脑状态」模块额外**只读**系统公开的性能计数器（CPU / GPU / 内存 / 磁盘 / 网络 / 电池），CPU 温度仅在用户自己运行 HWiNFO / LibreHardwareMonitor 时读取它们**主动公开**的共享数据；模块未添加或不可见时不做任何采集。
>
> **联网行为只有两项，共用安装时的一个授权项（默认关闭；关闭时程序不发起任何网络请求）**：
> ① 启动时查询一次是否有新版本；② 在用户同意后发送一次不含身份信息的版本与环境统计。
>
> **给 AI 的阅读方式（重要）**
>
> 本文档 700+ 行、约 60 KB，**不要一次性整篇读入上下文**（既慢又浪费预算）。推荐做法：
>
> 1. 先读 §1「项目概述」+ §7「常见修改场景速查」，通常就够定位了；
> 2. 需要细节时用 `read_file` 的 `offset` / `limit` 按章节读，单次 ≤200 行；
> 3. 再往下才进 `docs/` 对应主题文档（见 [docs/INDEX.md](docs/INDEX.md) 的"何时读"列）。
> 4. 新会话开场可直接粘贴 [docs/AI_START_PROMPT.md](docs/AI_START_PROMPT.md) 的话术，一次带齐上述约定。
>
> 目标是"改哪个文件、调哪个类、走哪条数据流"，不需要通读全文。

---

## 1. 项目概述

### 1.1 项目定位
- **产品名**：`Y2Kmeter` （版本：`3.9.1`）
- **产品形态**：一款 **音频分析仪/音频计量插件**（纯分析，不产生音频输出的插件模式），带有强烈的 **Y2K / Windows 95-98-XP 像素复古粉色（Pink XP）** 视觉主题。
- **产品分类**：`VST3_CATEGORIES = "Analyzer" "Fx"`（DAW 分类中会被识别为分析仪）。
- **发行形态**（在 [CMakeLists.txt](/I:/Y2KMeter/CMakeLists.txt) 中通过 `juce_add_plugin` 定义）：
  - **Windows**：`VST3` + `Standalone` 独立应用
  - **macOS**：`VST3` + `Standalone` + `AU`
  - **BundleID / VST3 Plug ID**：`cn.iisaacbeats.Y2Kmeter`
- **开源协议**：GPL-3.0（详见 [LICENSE](/I:/Y2KMeter/LICENSE)）。

### 1.2 主要功能一览

**① 音频分析与计量**（可组合模块见 §3.4；v3.1 起响度 / 示波器 / 相位 / 动态四类各合并为一个模块；由 `AnalyserHub` 的 6 路分析统一驱动、按引用计数按需启用）

> **v3.1 模块控制面板**：每个模块标题栏有齿轮按钮，点开在模块内展开可收起的参数抽屉（显示项、样式、速度、FFT scale、频段染色、齿音阈值等）；**收起时模块外观与旧版一致**，旧存档与布局预设照常加载。示波器 / 波形历史去掉 Freeze 按钮：示波器**按住画布慢放 50 倍**，波形历史**按住画布完全冻结**，松手都直接回实时。详见 [docs/analysis-modules.md](docs/analysis-modules.md) §7。

> **v3.2 本轮变更**（细节见 [docs/analysis-modules.md](docs/analysis-modules.md) §7.1 / §7.6 / §7.12 ~ §7.15）：
> · 频段染色改成 **MiniMeters Stereometer 式三路点云**（低 `#E60045` / 中 `#665AFF` / 高 `#00FFFF`，默认分频 200 / 2000 Hz，每次开启染色即复位分频点），示波器与立体声场共用；散点新增**点大小 / 消失速度**，立体声场三路各一条**独立残影**（GL 多层 FBO）。
> · VU 表盘扩到**六种**（半圆 / 复古扇形 / 横向刻度条 / LED 梯柱 / 极简游标 / 镜像刻度），全部跟随主题色；半圆仍是旧存档默认。
> · 抽屉：**点外部自动收起**（同时只允许开一个）、滚动条主题化、emoji 绘制排除抽屉区域（层级在面板之下）。
> · 频谱补回 **Slope** 参数（0–12 dB/oct，默认 4.5 = 旧 SLOPE 开关"开"）；语谱图接入**按住冻结**并补音名读数；波形历史 / 语谱图 / 立体声频段图按住时读数**跟随鼠标**。
> · 修掉三个渲染问题：语谱图低速滚动的明暗闪烁（子列偏移）、动态模块 Crest 历史的毛刺闪烁（列相位锁定）、X-Y / 李萨如标尺环放大后画到邻居模块（GL 几何自裁）。
> · 悬停说明整体校对（响度补 RMS / 真峰值、各模块补新增参数与抽屉位置）。

> **v3.3 本轮变更**（细节见 [docs/analysis-modules.md](docs/analysis-modules.md) §8）：
> · 新增 **电脑状态模块**（`systemMonitor`）：把系统的公开性能计数器绘制成卡片环形表 / 任务管理器式横条 / 历史曲线 / 紧凑读数四种样式，项目开关、单位、刷新间隔、历史跨度可调。数据层在 `source/system/SystemStats`（后台线程 + 进程内共享，模块不可见时停止采样），全部走操作系统公开 API，**不含驱动、不联网、不读取其他程序内部数据**；指标口径、采样层设计与已知限制见 [docs/analysis-modules.md](docs/analysis-modules.md) §8。
> · 新增 **小工具模块**（`utility`）：计算器 / 取色器 / 秒表 / 倒计时 / 音频换算（BPM↔毫秒含附点三连音 + TAP 测速、音名↔频率、dB↔倍数、采样↔毫秒）/ 时钟 / 便签；各工具内容独立存档，秒表与倒计时按绝对时间戳跨会话继续。
> · 注册链路（枚举追加 `systemMonitor` / `utility`，含字符串、显示名、工厂、添加菜单、性能计数、CMake 源与 Windows 系统库）与 `i18n/zh-CN.lang`（约 180 条新文案）已同步。

> **v3.4 本轮变更**（细节见 §4.6 与 §1.2 ④）：
> · 视觉风格从 3 种扩到 **8 种**：新增 **玻璃**（窗口内模拟毛玻璃，全部不透明绘制）/ **霓虹赛博**（合成波桌面 + 灯管描边 + 彩色辉光）/ **CRT 终端**（磷光单色 + 扫描线 + 暗角）/ **Win11 Fluent**（Mica 桌面 + 细描边 + 小控件大圆角；模块外框仍直角）/ **绿幕**（见下）。`SkinId` 按整数持久化，只追加不重排，旧存档零影响。
> · 新增 **绿幕风格**（`greenScreen`）：给视频创作者录屏抠像 —— 桌面 / 工作区 / 工具栏 / 标题栏 / 模块外壳未悬停时纯绿 `#00FF00`，鼠标悬停处恢复显示；支持的模块（Milkdrop / 示波器 / 波形 / 频谱 / 语谱图 / 3D 语谱 / 响度）覆写 `getChromaKeyCanvas()` 只保留数据图形与数值读数，网格 / 坐标刻度 / 图例全部不画，其它模块未悬停时整块纯绿。
> · 新增 **按风格切换字体**：每种风格一套英文字体（Silkscreen / Exo 2 / Inter / Nunito / Orbitron / VT323 / Open Sans），中文界面在像素复古 / CRT 下沿用语言包像素字，其余风格改用 Noto Sans SC。字体全部 SIL OFL 1.1，资源在 `ttf/skin/`（独立 binary data target `Y2KSkinFontData`，许可证 `ttf/skin/licenses/`）。

> **v3.4.1 本轮变更**（细节见 §4.6、§7 与 [docs/rendering-gl.md](docs/rendering-gl.md) §5）：
> · 新增 **跨字体文本光学排版** `PinkXP::FontOptics`（`getFontOptics / opticalNudge / fitFontToHeight`）：把所有"控件内单行文本"从 JUCE 的**行框居中**改成**字形带居中**。拉丁字体（英文界面）对齐像素复古的现行位置（默认皮肤零回归）；CJK 字体（中文界面）按方块字墨迹精确居中；另按控件高度夹紧字号上限（VT323 这类高行框字体不再撑破按钮）。接入 `SymbolGlyphs::drawText` / `drawButtonText` / `drawLabel` / ComboBox / 菜单 / 抽屉 / `drawPinkTitleBar` / Editor 抬头。
> · 图标字符按**真实轮廓墨迹**居中（`SymbolGlyphs::drawIconGlyph`）：`GlyphArrangement::getBoundingBox` 返回的是行框不是墨迹，必须走 `PositionedGlyph::createPath` + `Path::getBounds()`；修复 `_` 贴底、`*` 顶天、模块抬头 `×` 偏移。
> · 模块抬头 / Editor 抬头的文字改为对齐"位图内的文字排版框"（去掉旧的 CJK 手工 +1 补偿）。
> · **点击模块内部也置顶**：`ModulePanel` 挂深层鼠标监听（`ChildClickToFront`），子组件（计算器按钮 / 便签输入框 / Milkdrop 控制栏 / 抽屉控件）吃掉 `mouseDown` 时补一次 `toFront(false)` + `onBroughtToFront`。
> · **霓虹赛博抬头提亮**：底色不再往纯黑混（会失饱和 → 发灰发脏），改 HSV 压明度 + 拉饱和，`magenta → pink` 纵向渐变（55% / 80% / 102%）+ 上下近白灯芯与 bloom；新增 `PinkXP::titleBarDividerColour()`（霓虹下标题栏下沿换成灯管亮色，让光漏进内容区；其它风格仍为 `dark`），标题文字在霓虹下不再画深色投影。

> **v3.4.3 本轮变更**（"全屏：全部模块"预设加模块后掉到 30fps + 主题栏 / 全屏四个 bug；细节见 [docs/rendering-gl.md](docs/rendering-gl.md) §1.1 与 [docs/window-layout.md](docs/window-layout.md)）：
> · **帧率**：全屏密排布局下，新加的电脑状态 / 小工具模块被自动摆在每帧刷新的模块上方 → 组件层"连带重绘"让它们整块重画。新增 `y2k::ui::setGlSafeImageCache()`（低频组件整组件位图缓存，仅 GL 合成目标生效、缓存为软件 Image 不持 GL 资源）；电脑状态模块的自适应字号加结果缓存、环形表分段合并描边；JUCE 补丁 0007（渐变颜色表纹理按停靠点复用 + 跨帧保留）、0008（Milkdrop 的显式出帧请求也按显示器刷新合并）；`chromeFrame` 1px 外框改 4 次 `fillRect`；`PinkXP::interpolateOkLab` 加快速路径（两端 OKLab 缓存 + 输出查表，逐值一致）。实测 GL 42~54 → 59~60fps，进程 CPU 103% → 75%。
> · **bug1**：`ThemeSwatchBar` 右侧留内边距并按可用宽度递减色票数量（预设色票优先让位、其次"我的主题"、最后才是"+"与 SKIN），窄窗口下 SKIN 按钮不再被右侧控制区挡住。
> · **bug2**：SKIN 菜单与右侧 ComboBox 下拉统一走 `PinkXP::withFullScreenMenuArea()` —— stick 驻留 / mac 原生全屏 / 控件不在 userArea 内时把菜单允许区域放宽到整块显示器，菜单重新贴着按钮展开。
> · **bug3**：mac 原生全屏中退出时，窗口几何改存"当前（全屏）几何"（与布局坐标同尺寸），并在启动且本次要进全屏时跳过旧的小窗口几何 —— 修复"重开后模块全挤到上方"。
> · **bug4**：从全屏磁贴预设切到非全屏预设时先退出原生全屏（异步轮询到真正离开全屏），并统一放开 Editor / 顶层窗口的 resizeLimits，预设尺寸不再被夹回整屏。

> **v3.4.3 后续补充**（三个小 bug，版本号不变）：
> · **位图缓存随外观失效**：`PinkXP` 新增 `getAppearanceGeneration()`（主题 / 皮肤 / 自定义配色任一变化 +1，挂在主题广播里），整组件位图缓存比对它 —— 修复"电脑状态模块抬头颜色不随预设变化（内容区在动、抬头区没被标脏，一直贴着旧缓存）"。**凡是"画一次复用"的缓存都应并入这个代次**（见 [docs/rendering-gl.md](docs/rendering-gl.md) §1.1）。
> · **按钮字体可强制英文 UI 字体**：组件属性 `y2k.iconFont`（`drawButtonText` / `getTextButtonWidthToFitText` 都认）。计算器全部按钮启用 —— 中文界面下 `C` / 数字 / `x` 原来落在没有粗体的中文字体上，与 `+ - = / %` 这些走 iconFont 的符号按钮粗细不一致。
> · **预设色票收纳**：`ThemeSwatchBar` 装不下全部官方预设时，在最后一个可见色票右侧显示"…"按钮，点开是全部预设的菜单（条目用该预设代表色作文字色）—— 任何窗口宽度都能选到每一个预设。判定收敛在 `presetStartX/presetAvailWidth/presetOverflowVisible` 三处，宽度优先级仍是 `SKIN > "+" > … > 我的主题 > 预设色票`。

> **v3.4.5 本轮变更**（两个严重 bug）：
> · **Milkdrop 控制台点一下就消失**：`ModuleWorkspace` 的 `onBroughtToFront` 原来无条件 `clearMilkdropFocus(modules)`，把**刚被点击的那一块**也一起失焦。v3.4.1 的 `ChildClickToFront` 深层鼠标监听在目标 `mouseDown` **之后**才触发，于是"点控制台按钮"= 先置 `pressedOverlayBtn_`、再立刻被 `setFocusVisual(false)` 清空并隐藏控制栏 —— 表现为嵌入态点视频区看不到控制台、点抬头能弹出来但按钮点不动且一按就消失（脱离态不在 `modules` 里，所以正常）。现在 `clearMilkdropFocus` 接受 `except` 参数，`onBroughtToFront` 传入被置顶的 `&p` 跳过自己；画布空白处点击仍清全部。见 `source/ui/ModuleWorkspace.cpp`。
> · **Load 存档重启后界面毫无变化**（Standalone）：`handleImportSettings` 只做了 `copyFileTo` 物理覆盖，但内存里的 `PropertiesFile` 仍是**导入前**的旧运行时状态 —— 退出路径上 `StandalonePluginHolder` 析构的 `saveAudioDeviceState()`、`ach::detach()`、`appProperties.saveIfNeeded()` 都会把整份内存属性表写回磁盘 → 刚导入的存档被旧进程原样盖回。现在拷贝成功后立刻 `props->reload()`，随后的善后写入只补 `audioSetup` 等本机键，存档内容不再丢失。

> **v3.5.8 本轮变更**（Winamp & WMP 自由形态双引擎 + 5-Tab 在线皮肤商店 + 托盘与交互精修；细节见 [docs/engineering-lessons.md](docs/engineering-lessons.md) §8、[docs/window-layout.md](docs/window-layout.md) §6.4、[docs/ui-features.md](docs/ui-features.md) §7）：
> · **WMP Freeform `.wmz` 自由形态皮肤引擎（`WmpSkin.*` / `WmpSkinRuntime.*`）**：原生解析 `.wms` XML + 嵌入 QuickJS JScript 运行时 + 纯 C++ RFC GIF87a/89a 动画解码 + 纯 CPU Windows WIC PNG/BMP 极速解码（`13.3s → 13ms`）+ 9-slice 增量锚定与 3 阶段 `clippingImage`/`clippingColor` 蒙版（完美保留混合 32 位 RGBA PNG 原生 `alpha==0` 视窗如 `Plus! Professional` 居中可视化）+ `player.controls.play()` 播放中防重连（根治 `Plus! Plasma Ball` 全球电台重缓冲循环）+ 彻底拦截 `launchURL`/`openURL` 浏览器外链并弹 Y2K 提示条（`已屏蔽网站跳转`）；94 套真实 `.wmz` 压测 **94/94 100% 通过、0 紫边泄漏、0 异常**。
> · **Classic Winamp 2.x / `.wsz` / `.zip` 完整对齐（`WinampModule.*` / `WinampSkin.*` / `WinampVectorRenderer.*`）**：校准 `monoster.bmp` 与矢量皮 `MONO`/`STEREO` 左右位置、`eqmain.bmp` 曲线渐变采样、Shade / Playlist 烘焙冒号避让与剩余时间、Clutterbar 按下态、`playpaus.bmp` 工作/缓冲 LED、键盘 `S`/`R` 快捷键、`region.txt` `ALTERNATE` 奇偶裁切、UTF-8/16 BOM 剥离与 Pling 嵌套 `.wsz`/`.zip` 自动拆包（45 套真实 `.wsz`/`.zip` **45/45 100% 通过**）。
> · **5-Tab 在线皮肤商店与极速持久化缓存（`WinampSkinMuseum.*` / `WinampSkinBrowser.*`）**：升级为 `Winamp Classic`（含 2,477 套服务端 FTS 异形筛选）/ `WMP Classic` / `WMP Archive`（3 合集并发去重 + `HTTP 206 Range` 远端懒预览）/ `Pling OSS` / `Local Cache`；4 路并发 `.part` 续传下载器 + 25s 看门狗 + 多卡进度条与防抢占；`catalog_cache/*_v1.json` 原子磁盘缓存 + 无闪烁静默 SWR + 单趟本地索引（消除 6,600+ Win32 FS 调用）+ 底部手动 **`Refresh`（刷新）** 按钮。
> · **Standalone 托盘、任务栏最小化与全局 `Alt+拖拽`（`StandaloneClosePolicy.h` / `Y2KTrayController.h`）**：Winamp 浮窗支持原生 OS 任务栏最小化并防护 `-32000` 坐标哨兵；按住 `Alt` 可在任意模块/Winamp 集群任意处整体拖拽；关闭主窗且 Winamp 运行时自动藏主窗保播放，系统托盘合并为单个动态 `Launch Winamp / Close Winamp` 切换项并按活跃屏居中弹出。

> **v3.5.0 本轮变更**（社区 PR 合入 + 全模块风格工艺重构 + 正交真透明/绿幕 + 布局预设重做 + 浮动态全量 GL 化）：
> · **社区 PR 贡献**：合入 `@StageGuard`（[PR #8](https://github.com/sweetorange1/Y2Kmeter/pull/8)）的 Standalone Windows 10 2004+ 定向程序音频采集（`AppAudioTargets.h/.cpp` + `WasapiLoopbackCapture` 进程树回环 + 高采样率 `SilencePacer` 追赶修复 + 采集线程原子错误处理，详见 §5.2.1）；吸纳 `@Chillizu`（[PR #7](https://github.com/sweetorange1/Y2Kmeter/pull/7)）示波器关闭 `Auto zoom` 时清空周期峰值统计状态改进。
> · **视觉风格 × 全模块工艺深度耦合（`SkinCraft.h/.cpp`）**：建立 6 套正交视觉皮肤（像素复古 / 千禧金属 / 现代简约（合并原 Win11 Fluent）/ 玻璃 / 霓虹赛博 / CRT 终端）与全部 16 类存活模块（CPU 与 GL 双路径）的统一工艺映射；清除像素复古模式下人为添加锯齿的平滑圆弧/曲线与 3D 语谱图白色虚线，修复 3D 语谱图山脊轮廓线（`showRidges`）实效。
> · **正交背景模式（`BackdropMode`：Normal / Green Screen / Transparent）**：从 `SkinId` 拆出至 SKIN 二级子菜单，绿幕与真透明直接继承当前视觉皮肤的仪表工艺；Windows 真透明模式由 `WS_EX_LAYERED` 软合成改为 **DWM 硬件 Alpha**（`DwmEnableBlurBehindWindow` + JUCE 补丁 0009 `PFD_SUPPORT_COMPOSITION` + GL FBO 0 `glClearColor(0,0,0,0)`），彻底消除全屏 ~10fps 性能崩塌与立体声场卡死。
> · **核心模块重构与精修**：VU 表重构为**指针式（4 样式，`VuNeedleRenderer.inl`）+ 横向条形（5 样式，`VuBarRenderer.inl`）双家族**，新增 Mono / Stereo L/R（单表同轴双针）/ Left / Right 四声道模式；频谱消除能量幕逐列渐变风暴；波形历史改 O(新增列) 列主序预乘环形纹理增量 `TexRowPatch`（根治大窗与脱离卡死）、消除 1×1 白点边缘、提亮音高模式着色、用 `Symmetric` 开关取代原 `Outline`；参数面板（`ModuleControlDrawer`）升级为 3 级智能外部弹出面板；清理已废弃的空壳 `EqModule`。
> · **场景化布局预设重构**：删除历史旧预设，重构为 4 分组 14 套常规预设 + 4 套 Stick 吸附条（全覆盖 16 类存活模块、零重叠、含 `Stereo Map` 正式入组）。
> · **浮动态（pop-out 窗口）全量迁移 OpenGL（`GlDirectRenderer.h`）**：16 类非 MilkDrop 浮动态模块与主窗口共享 `GlDirectRenderer` + 独立 `OpenGLContext` + Windows DWM 硬件透明，解除 30Hz 浮动态限流，达成脱离/嵌入外观与帧率 100% 统一；并彻底修复 `Spectrogram 3D` 脱离↔回停偶发 `0xc0000409 / abort()` 闪退（回调栈拷贝 + `callAsync` 异步毁窗、`clearContentComponent()`、禁跨上下文 `OpenGLImageType`、GL detach 原子守卫）。

> **v3.5.0 性能与启动专项补充**（不升版本号；细节见 §6.6、[docs/rendering-gl.md](docs/rendering-gl.md) §1.3–§1.4 / §3、[docs/ui-features.md](docs/ui-features.md) §1–§2）：
> · **60Hz 稳态帧节奏 + ToyBox GPU 批渲染**：新增 JUCE 补丁 **0010**（Windows 外部 VBlank 帧合并 `setExternalFramePacing`/`flushPacedRepaint`、跳过受控非连续上下文 2ms 固定 sleep、独立 `RenderThread` 隔离多窗口 VSync swap、`renderOpenGLPostComponentBuffer()` 锁外合成后钩子）+ `VBlankPacer.h`（1ms 抖动容差相位累加器，消除 60Hz 屏 VSync 量化掉至 30fps 悬崖）+ `GlToyRenderer.h`/`ToyGlTypes.h`（单次 GL draw call 批绘全部自由 emoji/光晕，4K 400 emoji 仅 `0.024ms` GPU / `0.030ms` CPU，60Hz 4K 压测稳锁 `60.0/s`、`degraded=0`）；配合 `LayoutChangeCoalescer`（200ms 合并）消除 `mouseDown` 同步 XML 序列化。
> · **脱离/停靠零闪屏**：`FloatingModuleWindow` 引入子级 `GlHostComponent` + Windows `DWMWA_CLOAK`/`CloakRevealTimer` 首帧遮罩 + `glPreserveActiveOnClose_` + `ModuleZOrder.h`。
> · **启动顺滑度优化（不触碰音频启动）**：`EmojiAtlas` 迁移至低优先级后台 `PrebakeWorker` + 3 套按字号复用的 Win32 D2D/WIC COM 靶（291 字形烘焙 `1250ms → 402ms` 且 UI 线程 `0ms` 阻塞）；MilkDrop 9,921 预设改后台异步扫描 + `<0.5ms` 单步首帧 + `MilkdropPresetIndex.h` 索引对账 + 无嵌入模块时按需懒初始化 `projectM` + 嵌入态跳过无效 30Hz `repaint()`；全量离屏位图与静态 `1280px` 预缩 `sCachedLogo` 统一 `SoftwareImageType`；`ModuleWorkspace` 懒建 `PalettePanel` + `BitmapData` 画布点阵绘制；`VirtuPetModule::ScopedDeferInitialRoleLoad` 消除存档恢复双次 PNG 解码；`SystemMonitorModule` 首帧采样直接 snap；`TelemetryClient` 后台化 `SystemStats` 采集与 `PluginProcessor` Standalone `t=5s` 重复遥测去重。
> · **霓虹赛博 / 多风格示波器与共享 GL 图元优化**：新增纯 C++17 `source/ui/modules/OscilloscopeGeom.h`（`eps=0.12px` 保峰亚像素抽稀 + 零三角单位法向二分弧，每通道单次预计算跨 Glow/Main/Core 共享、保留 2-pass 主线抗闪与 `0.00px` 峰值精度）；`GlDirectModule.cpp` 全部 `appendDisc` / `appendRoundedQuad` / `appendStyledPolyline` 切零三角 LUT/二分；`GlDirectRenderer.h` 新增 4KB 桶 VBO 容量复用 + `GL_STREAM_DRAW` orphaning；`OscilloscopeModule` & `StereoFieldModule` 接入 `requestGlFrameOnly()`（`overlayDirty` 守卫）+ `PhaseModule` 预 `reserve`；`OscilloscopeSync::pushStereo()` 追帧 `syncUpdate()` 封顶 `<=2` 次防 FFT 掉帧雪崩。Release+LTO 实测 4 示波器霓虹赛博 CPU 提速 **5.7×–8.4×**（谐波 `17.97 → 2.15ms/f`、白噪 `41.90 → 7.31ms/f`）、VBO 带宽减半、`OscilloscopeSync` 40ms 突波提速 **3.8×**。
> · **单元测试与离线压测**：新增 `tests/perf_pacing_test.cpp`（`VBlankPacer` / `MilkdropPresetIndex` / `DegradationController` / `OscilloscopeGeom` / `OscilloscopeSync` / `PerlerBeadRaster`）、`tests/toybox_bench.cpp`（RTX 4K GPU 批渲染 / D2D 复用 / 布局 XML 合并 / 4 示波器霓虹赛博 / 全 6 皮肤 GPU + `GlOpacityPass` 基准）与 `tests/perf_audit_bench.cpp`（拼豆 / 4K 全屏电脑状态 / 全 6 皮肤 × 13 主题 × 3 背景 234 组合无头基准），CTest 5 套全绿。

> **v3.5.2 性能与安装包专项补充**（不升版本号；细节见 [docs/rendering-gl.md](docs/rendering-gl.md) §1.1、[docs/engineering-lessons.md](docs/engineering-lessons.md) §4）：
> · **根治拼豆叠模块卡死**：新增纯 C++17 `source/ui/PerlerBeadRaster.h`（4×4 超采样 SDF 空心豆）与物理分辨率 `SoftwareImageType` 缓存，将 `PerlerImageLayer` 从 `0.5–4.8s`/帧（锁死主线程）压降至 `<0.9ms` 局部裁剪贴图（25×–117× 裁剪提速 / >600× 无裁剪提速）。
> · **根治 4K 全屏电脑状态模块掉帧**：取消冗余 10Hz 中间缓动改 5Hz 轻轮询严格对齐 1Hz 硬件采样，拆分为互不相交单卡 `repaint(r)` + GPU 常驻三层缓存（`staticBackdropImage_` `Image::RGB` + 单卡 `ringCache_` + 1Hz `historyCache_` + 紧致 `infoBarTextCache_`）；修复 `GlSafeComponentImageCache` 临时 `getClippedImage()` 击穿 `CachedImageList` 陷阱并在 `>2Mpx` 自动旁路直通 GPU FBO（消除 `18ms`/帧 32MB CPU Y-flip + `glTexImage2D`），CRT 超大画面改 `<400B` 平铺纹理单 Draw Call（GPU 仅 2 quad vs 679），浮窗 GL 纹理缓存提至 `32M` 像素。
> · **全 6 皮肤 × 13 主题 × 4 背景全量提速**：`SkinCraft.cpp` 接入 `colourToOkLabCached`/`linearToSrgb8Fast` + 32 槽 WCAG/OKLCH 缓存（浅色双强调主题颜色计算提速 `5.1×–23.3×`）与集中式 `drawCanvasFinishOverlay`/`drawMeterCell` `SoftwareImageType` LRU 缓存；`ModulePanel::paint` 对不透明模块跳过 `contentBounds` 内 `drawRaised` 过绘；修复 `Loudness`/`Dynamics` `||` 绕过节流清空全局 `staticTextCache()` Bug 并补齐物理 DPI `Image::RGB` 静态层（含 `VuMeterModule` 全 16 键静态表盘 + 静音门控）；`PhaseModule` 接入 `requestGlFrameOnly()`；`GlOpacityPass` 去 17 次 `glGet*` 回读（242×–303×）；`PalettePanel` 拖拽合并 30Hz；234 组合横扫最重项仅 `3.45ms`、RTX 5060 全 6 皮肤 GPU `0.73–1.57ms`。
> · **Win / macOS 安装包进程保护**：`Y2Kmeter_installer.iss` 在 `PrepareToInstall` / `ssInstall` / `usUninstall` 经 System32 `tasklist` + `taskkill /F /T` 自动关闭托盘常驻 `Y2Kmeter.exe` 并缓冲 400ms 释放 DLL 句柄（并统一 `WizardIsComponentSelected`）；`build_macos_installer.sh` `preinstall` 增强为 `osascript` → `pkill` 轮询 → 超时 `pkill -9` 兜底。

> **v3.5.0 收尾体验与跨平台专项补充**（不升版本号；细节见 [docs/analysis-modules.md](docs/analysis-modules.md) §7.16、[docs/window-layout.md](docs/window-layout.md) §6 / §6.3、[docs/ui-features.md](docs/ui-features.md) §4、[docs/rendering-gl.md](docs/rendering-gl.md) §1.2.1 / §3）：
> · **示波器波形重构与慢放抗闪**：新增 `source/analysis/OscilloscopeSync.h`（256 样本步进加权 4096 点 FFT 自相关 + McLeod NSDF `[fs/2000, fs/30]` + 亚样本正向过零锁定 + 最多 4 周期自适应折叠），默认模式改为 **Waveform + Pitch（音高）+ Multi（多周期）**，并支持 **Single（单周期）** 与 **Recent（实时）**；以真连续 X 采样点 + 2-pass 胶囊 AA（`appendCapsulePolylineGl`）及 `GlDirectModuleBase::appendStyledPolyline` 急弯圆帽根治慢放锐峰明暗闪烁。
> · **VU 指针全幅表盘 & 3D 语谱图精简**：4 款指针式 VU 表盘（Studio / Vintage / Dual arc / Retro warm）改为 100% 撑满 `getContentBounds()`（零外侧留白沟槽）；3D 语谱图移除 `shaper` 参数，统一 Classic 模式（旧存档 `shaper` 键静默忽略）。
> · **底部控制栏优先级重排**：右侧按优先级 L→R 重排为 `[FFT 大小] | [增益] | [FPS] | [网格] | [吸附 载入 保存 布局预设] | [语言] | [音源] | [隐藏]`，窄窗优先将 `FFT 大小`/`增益` 收进 `More`，`吸附` 并入语言左侧统一布局区，动态紧凑测宽 + 对称 `5|2|5` 分隔符；启动异步字形加载完毕自动跑 `relayoutToolbarOnly()`。
> · **Windows 全屏退出/重启防模块挤压**：新增 `ModuleWorkspace::relayoutToolbarOnly()` 与 `Editor::beginStartupWindowRestore()` / `endStartupWindowRestore()`（`startupRestorePending_`），全屏预设与手动全屏重启时完整保留模块几何，不再被提前夹进左上角。
> · **Standalone 系统托盘与单实例唤醒**：新增 `source/standalone/Y2KTrayController.h`（Win HiDPI `icon.ico` / macOS 菜单栏模板图标），默认 `ui.minimizeToTray=false`、`ui.closeToTray=true`、`ui.trayHintShown` 一次性气泡提示；**脱离态浮动模块（`floatingWindows_`）严格隔离于托盘管线之外**，0 浮窗时智能待机停采；单实例 `anotherInstanceStarted()` 唤醒 + `--y2k-restart-wait` 自重启放行；Stick AppBar 暂挂重贴边与真透明/全屏/托盘退出 bounds 保护。
> · **macOS v3.5.0 全面适配**：新增 `source/standalone/MacAppLifecycle.h/.mm`（Dock 重开唤醒 `applicationShouldHandleReopen:` 与原生 `NSStatusBarButton` tooltip）+ `setMacMainMenu` 空菜单；`MacDesktopAudioCapture` `stop()`-先于-`onAudio={}` + `dispatch_sync` 排空队列；`nativeFullScreen` 异步轮询覆盖启动/Undo/Hide/Backdrop；浮窗防递归透明 peer 重建 & VST3/AU 透明 GL 保留；Milkdrop 纯 ASCII GLSL 1.50、`~/Library/Application Support/Y2Kmeter/milkdrop_presets[_like]` 统一路径及旧路径无损迁移、Retina 2× 截帧、`aPos` 绑定与 `glGetError` 清排；`NoteTool` 改用 `PinkXP::getNoteFont`（`Hiragino Sans GB` CJK 回退）；`GlDirectRenderer` / `GlToyRenderer` unpack/FBO/sRGB 守卫；`CMakeLists.txt` 纳入 `Y2Kmeter_AU` LTO/PGO 与 ATS `PlistBuddy` `/bin/sh -c` 封装。

> **v3.4.2 本轮变更**（调色工作室 × 视觉风格；细节见 §4.6）：
> · **官方预设下只改桌面纹理 / 标题图标不再跳色**：旧逻辑任何改动都会走 `applyThemeFromSpec`（双色反推 + OKLCH 生成器 + 护栏）→ 整套手工配色被近似色替换。现在预设起步时面板处于"只改装饰"模式，纹理 / 图标经 `PinkXP::applyPresetDecor` 写成**预设装饰覆盖**（`PresetDecor`，只换 `desktopPattern` / `titleIconText`，配色原样）；一旦改了色相 / 明暗 / 滑条 / 和谐 / 角色 / 随机 / 粘贴等配色参数才转为生成器主题。对比 / 还原会连同打开时的装饰覆盖一起恢复。持久化：Standalone `ui.presetPattern` / `ui.presetIcon`、插件态 `presetPattern` / `presetIcon`（-1 / 缺键 = 预设原样）。
> · **桌面纹理在所有风格下生效**（绿幕除外）：`drawDesktop` 把纹理抽成 `drawDesktopPatternLayer`，各风格先画自己的底色 / 氛围，再按风格质感叠加用户选择的纹理（千禧金属 = 蚀刻、现代 / Fluent = 低对比压纹、玻璃 = 光团下的透出纹理、霓虹 = 地平线以上的灯管色图案（替代旧固定星点）、CRT = 扫描线下的磷光余辉）。像素复古与旧版逐像素一致；`kDesktopPatternVersion` 升到 4。
> · **霓虹抬头不再发黑**：去掉所有压明度，颜色只取调色工作室的 **Accent**（上沿 / 中段）与 **Accent2**（下沿 = Accent→Accent2 的 OKLab 40% 混色），灯芯 / bloom / 标题栏下沿亮缝（`titleBarDividerColour`）同源。

- **响度计量**：ITU-R BS.1770-4（LUFS-M 瞬时 / LUFS-S 短时 / LUFS-I 积分，含 -70 LUFS 绝对门限 + 相对门限 + 静音自动重置）
- **电平表**：RMS L/R、True Peak L/R（4× 过采样插值）
- **动态范围**：Peak / RMS / Crest / Short-term DR / Integrated DR
- **相位分析**：相关度 Correlation / 宽度 Width / 平衡 Balance / Goniometer 相位图
- **频谱分析**：对数轴 20Hz~20kHz、双路 FFT（2048 主路 + 8192 低频路）
- **示波器**：Waveform / X-Y / Lissajous 李萨如图
- **持续滚动瀑布波形**（Waveform）
- **频谱瀑布图**（Spectrogram 像素方格风格 / Spectrogram 3D 三维曲面）
- **VU 表**（v3.5.0 重构为双家族：指针式 4 样式 Studio / Vintage / Dual arc / Retro warm + 横向条形 5 样式 Studio bar / LED blocks / LED ladder / Mirrored / Minimal；Mono / Stereo L/R（单表同轴双针）/ L / R 四声道模式 + LED 信号灯 + 背光与多套配色）
- **声像雷达**（Stereo Field，半圆雷达，幅度驱动声像位置）
- **频谱声像图**（Stereo Map，按频率逐段对比 L/R：PAN 轴 ±1 声像偏向（上=L / 中=居中 / 下=R），MONO 轴为**倒置的单声道保留量**（上=100% 干净 / 下=50% 满幅抵消）；v3.5.0 已正式纳入布局预设）
- **实时节拍 / 音乐调性**（Tempo / Key：BPM + 大调 / 自然小调 / 和声小调 / 旋律小调 + 关系调 + 可解释置信度；工作线程分析，未加载模块时完全不运行）

> v3.1 起，实时 LUFS / 真峰值 / 相位相关 / 相位平衡 / 动态 Meters / DR / Crest 已作为"项目开关"并入响度 / 相位 / 动态模块，复用同一路分析结果，后端零新增计算。旧存档里的这些类型字符串仍可加载。

**② Milkdrop 可视化**（libprojectM 4 原生 OpenGL）

- 预设浏览（←→ 切换 / 空格随机 + 随机去重），本地 9000+ 个预设
- **预设收藏库（Like）**：收藏 / 取消收藏 / 内置库 ↔ 收藏库切换，状态持久化
- **后处理效果面板**：38 个开关型效果（invert / 万花镜 / 漩涡 / 鱼眼 / 像素化 / 故障 / 色调分离 / 复古 / 灰度 / 边缘 / 暗角 / 隧道 / 水波 / 融化 / 噪声 / 镜像 / 破碎 / 螺旋 / 扭转 / 色散 / 霓虹 / 热成像 / 酸性 / VHS / CRT / 双色调 / 泛光 / 二值化 / 棱镜等）
- **color 面板**（整体染色）、**tweak 面板**（uv 几何畸变 + 万花镜对称）、**wave 面板**（简单波形样式编辑）
- 脱离 / 浮动窗口渲染、内部降采样、wave 参数持久化
- macOS 专属性能治理：num_inst / GetPixel / wavecode_samples 自动归一化（防高开销预设拖垮帧率）

**③ VirtuPet 电子宠物**

- 音频信号驱动的像素电子宠物，完整生命周期状态机（孵化蛋 / 觅食 / 睡眠 / 生病 / 生命值耗尽），随机蛋样式、巡逻 / 说话 / 跳跃行为

**③-b 桌面辅助模块（v3.3，不参与音频分析）**

- **电脑状态**（`systemMonitor`）：把系统公开的性能计数器画成四种样式（卡片环形表 / 任务管理器式横条 / 历史曲线 / 紧凑读数），项目、单位、刷新间隔、历史跨度可调。**只读**操作系统公开计数器，不含驱动、不联网、只在模块可见时采样；指标口径与实现见 [docs/analysis-modules.md](docs/analysis-modules.md) §8。
- **小工具**（`utility`）：计算器 / 取色器（Windows 拖动吸管实时放大取色，macOS 系统取色放大镜）/ 秒表（计圈）/ 倒计时（到点闪烁 + 提示音）/ 音频换算（BPM ↔ 毫秒含附点三连音 + TAP 测速、音名 ↔ 频率、dB ↔ 倍数、采样 ↔ 毫秒）/ 时钟（数字 / 指针）/ 便签；每个工具的内容独立保存。

**④ 主题与视觉系统**（Y2K / Pink XP 像素复古风）

- **12 个手工调校预设主题**（数据驱动、外观零回归）：糖果粉 / 星空深蓝 / 赛博紫 / 橘色波普 / 水蓝珠光 / 苏打绿 / 丛林绿 / Windows XP 经典 / 红黑暗夜 / 纯黑灰（OLED 友好）/ 纯白灰 / 黑粉（默认主题）
- **调色板重构（v2.10）**：左下角「Palette Studio」面板 —— 色相环 + 明暗（Dark/Light/Auto）+ 氛围 + 和谐方式 + 随机；`OKLCH` 感知均匀色彩空间 + Recipe 配方 + WCAG 对比度护栏（自动修复可读性）；支持 7 个语义角色微调（自动/手动锁定）、撤销/重做（40 步）、A/B 对比、迷你预览卡、质量徽章
- **我的主题**（自定义 = 一等公民）：可命名保存 ≤24 套（独立存档到 `%APPDATA%\Y2Kmeter.themeLibrary.xml`，Load 存档只合并、不覆盖）、重命名/删除/排序、分享码（`Y2KT1-xxxx` ≤80 字符）复制/粘贴、`.y2kpalette` 文件导入导出、桌面纹理（7 种）+ 标题图标（8 候选）自选、恢复默认（Reset）
- **7 种桌面纹理**：棋盘格 / 像素星星 / 网格扫描线 / 大圆点 / 泡泡 / 斜条纹 / 爱心
- **视觉风格（Skin，与颜色主题正交，v3.5.0 深度耦合全模块工艺）**：主题色票条 `+` 右侧的 `SKIN` 按钮切换 **6 套视觉皮肤** —— 像素复古（默认，1998-2002 硬件像素工艺）/ 千禧金属（拉丝金属 + 铬质渐变 + 镜面高光）/ 现代简约（演播室极简 1px 细描边 + 微圆角，原 Win11 Fluent 已合并至此并兼容旧存档）/ 玻璃（窗口内模拟毛玻璃，全部不透明绘制）/ 霓虹赛博（合成波桌面 + 灯管描边 + 彩色辉光）/ CRT 终端（磷光单色 + 扫描线 + 暗角）。通过 `SkinCraft.h/.cpp` 统一驱动外壳与全部 16 类模块的材质、表盘、网格与光效，颜色仍取当前主题；桌面纹理在所有风格下都生效（绿幕 / 真透明除外）。
- **风格字体**：6 套皮肤各配英文字体（Silkscreen / Exo 2 / Inter / Nunito / Orbitron / VT323，`PinkXPStyle.cpp` 的 `skinFontSpec`）；中文界面在像素复古 / CRT 下沿用语言包像素字 ChillBitmap，其余风格改用 Noto Sans SC。切风格 → Editor 主题回调发现 `activeTypefaceStale()` → 异步走 `applyLanguageChange()` 换字体 + 重排。字体资源在 `ttf/skin/`（`Y2KSkinFontData`，SIL OFL 1.1）。
- **正交背景模式（`BackdropMode`，v3.5.0 从 `SkinId` 拆出）**：位于 `SKIN` 菜单下的二级子选项区，提供 **正常（Normal）/ 绿幕（Green Screen）/ 真透明（Transparent）** 三档，直接继承用户当前选中的视觉风格仪表工艺（旧存档 `skinId=7` 自动映射为 `BackdropMode::greenScreen`）。绿幕与透明下桌面 / 工具栏 / 标题栏 / 模块外壳在鼠标未悬停时变为纯绿 `#00FF00` 或全透明（Windows 真透明走 DWM 硬件 Alpha，见 `docs/rendering-gl.md` §1.2），悬停处自动显现操作界面；支持的数据画布保留图形与读数、隐藏网格与图例。
- 拖入图片生成「拼豆像素画」贴到桌面背景

**⑤ 布局预设**（v3.5.0 重构：4 分组 14 套常规预设 + 4 套 Stick 吸附条）

- **日常与桌面**：默认工作区（`Default Workspace`）/ 紧凑迷你条（`Compact Mini Bar`）/ 桌面状态伴侣（`Desktop Companion`）/ 顶部任务条（`Top Dock Bar`）/ 底部任务条（`Bottom Dock Bar`）
- **混音与音频分析**：混音工作台（`Mixing Console`）/ 母带与广播响度（`Mastering & Broadcast`）/ 人声与播客录制（`Vocal & Podcast`）/ DJ 节拍与调性（`DJ & Beat Analysis`）
- **视觉与直播**：直播 / OBS 挂件（`Stream / OBS Overlay`，适配绿幕/透明）/ 音乐视觉 MV（`Music Visualizer (MV)`）/ 沉浸 MilkDrop（`Pure MilkDrop`）
- **全屏指挥台**：全屏频谱与声场精析（`Full: Deep Analysis`，10 模块声学分析墙）/ 全屏全模块工作台（`Full: All-in-One`，17 块无缝密排覆盖全部 16 类功能模块）
- **Stick 驻留态吸附条**（仅 Stick 驻留态显示，条高 250px）：`Bar: Classic` / `Bar: Mixing` / `Bar: Visuals` / `Bar: Desk Companion`

**⑥ 桌面集成（Standalone 专属）**

- 音频源选择：麦克风 / 桌面系统音频采集（macOS 走 ScreenCaptureKit、Windows 走 WASAPI Loopback）/ **定向程序音频采集**（仅 Windows 10 2004+：Source 下拉的 "App Audio Capture" 子菜单里列出此刻正在出声的程序，其余程序收在末尾的 "All Apps" 二级子菜单，选中后只采该程序连同其子进程的声音，同 OBS 的 Application Audio Capture；详见 §5.2.1）
- 无边框窗口 + 自定义标题栏（关闭 / 置顶 / 最小化 / 布局锁定 / 双击标题栏全屏）
- **系统托盘常驻与单实例唤醒**（`Y2KTrayController.h` + macOS `MacAppLifecycle`）：默认关闭最小化到托盘（`ui.closeToTray=true`）、最小化走任务栏/Dock（`ui.minimizeToTray=false`），托盘右键菜单可随时切换；脱离态浮动模块完全独立于托盘管线，无浮窗时智能待机停采；二次启动或点击 macOS Dock 自动唤醒主窗口（导入存档自重启走 `--y2k-restart-wait`）
- 模块脱离 / 停靠（浮动窗口）、预设导出 / 导入（Save / Load）
- 版本更新检查、可选的匿名环境统计（安装时授权，默认关闭）、新手引导（右键添加 VirtuPet → 播放音频孵化）

### 1.3 技术栈
| 项目 | 版本 / 说明 |
| --- | --- |
| 语言 | C++17（`CMAKE_CXX_STANDARD 17`，`CXX_EXTENSIONS OFF`） |
| 框架 | **JUCE 8.0.12**（通过 `FetchContent` 自动拉取） |
| DSP | `juce::dsp`（FFT、Windowing） |
| GPU | `juce::juce_opengl`（Editor 挂 `OpenGLContext`，绘制走 GPU）；Milkdrop 模块使用 libprojectM 4 native OpenGL（架构与避坑见 [docs/rendering-gl.md](docs/rendering-gl.md)） |
| 构建 | CMake ≥ 3.22 |
| Windows CRT | 强制静态 CRT（`MultiThreaded`，避免依赖 VC_redist） |
| macOS 语言扩展 | Objective-C++（`.mm` 文件，用于读取 ScreenCaptureKit 的桌面音频输出流） |
| 安装器 | Inno Setup（[Y2Kmeter_installer.iss](/I:/Y2KMeter/Y2Kmeter_installer.iss)） |
| 字体 | `Silkscreen-Regular.ttf`（像素英文字体，通过 `juce_add_binary_data` 打包）；风格字体 `ttf/skin/*`（`Y2KSkinFontData`，SIL OFL 1.1） |
| 项目性能特性 | 支持 **LTO/IPO** + **PGO**（`Y2K_ENABLE_LTO`、`Y2K_PGO_MODE`）|
| 特殊宏 | `Y2K_ENABLE_PERF_COUNTERS=0`（发布版关闭性能计数）、`JUCE_USE_CUSTOM_PLUGIN_STANDALONE_APP=1`（用自定义 Standalone 外壳）、`Y2K_ENABLE_LOGGING`（仅 RelWithDebInfo 定义，见 §1.4） |

---

### 1.4 日志输出方案（开发约定）

**现状**：正式发布包（Release / Debug / MinSizeRel）**不产生任何日志文件**，也不执行日志字符串拼接；只有 **RelWithDebInfo** 构建才会启用日志并落盘。

**实现机制**（编译器开关 + 宏）：

1. `CMakeLists.txt` 中通过生成器表达式定义编译宏：
   ```cmake
   $<$<CONFIG:RelWithDebInfo>:Y2K_ENABLE_LOGGING=1>
   ```
2. [`source/Y2KLogging.h`](/I:/Y2KMeter/source/Y2KLogging.h) 定义 `Y2K_LOG(msg)` 宏：
   - 定义 `Y2K_ENABLE_LOGGING` 时 → 展开为 `juce::Logger::writeToLog(msg)`；
   - 未定义时 → 展开为 `((void)0)`，参数里的字符串拼接 / `juce::String` 构造在**预处理阶段即被丢弃**，零运行时开销。
3. Standalone 应用在 [`Y2KStandaloneApp.cpp`](/I:/Y2KMeter/source/standalone/Y2KStandaloneApp.cpp) 的 `initialise()` 中仅当 `Y2K_ENABLE_LOGGING` 定义时才挂载 `juce::FileLogger`（输出到 exe 同目录 `Y2Kmeter_debug.log`），`shutdown()` 对称卸载；相关代码全部用 `#ifdef Y2K_ENABLE_LOGGING` 包裹。

**后续开发如何加日志**：

- 直接调用 `Y2K_LOG("前缀 + " + juce::String(value));`，**不要**再直接写 `juce::Logger::writeToLog(...)`（否则脱离宏控制，Release 包也会产生字符串拼接）。
- `Y2K_LOG` 参数必须是纯字符串/拼接表达式，**禁止含副作用**（如会修改状态的函数调用），否则关闭日志的构建中副作用会被一并删除。
- 已使用 `Y2K_LOG` 的调用点：`UpdateChecker.cpp`、`Y2KStandaloneApp.cpp`、`MilkdropModule.cpp`、`ProjectMApi.cpp`、`UpdateDialog.cpp`。

### 1.5 现场诊断日志（`source/diag/Y2KDiagLog.h`，v3.0.x）

**为什么单独再做一套**：`Y2K_LOG` 只在 RelWithDebInfo 编译期开启，正式发出去的 Release 包**根本不含日志代码**，用户现场出问题（如"所有 GL 模块卡死"）时无法让用户自己产日志。本模块是**运行时开关**的诊断日志，Release 包也编译，默认关闭。

**开关**（任一即可）：

1. **RelWithDebInfo 构建自动开启**（`shouldEnable()` 里判 `Y2K_ENABLE_LOGGING`，
   该宏只在本工程的 RelWithDebInfo 配置定义）→ 打 RelWithDebInfo 安装包即"带日志的包"，
   Release 安装包不含任何日志输出（`toy_perf_log.txt` / `Y2Kmeter_debug.log` 同样只在
   RelWithDebInfo 编译）；
2. 显式打开（Release 也要日志时）：`cmake ... -DY2K_DIAG_LOG_DEFAULT_ON=ON`；
3. 环境变量 `Y2K_DIAG_LOG=1`（`0/off` 可强制关闭）；
4. exe 同目录或 `<用户数据目录>/Y2Kmeter/` 下放一个 `Y2Kmeter_diag_on.txt` 空文件。

`Y2K_DIAG_VERBOSE=1` 额外每 5 s 打印一次全部 GL 直渲染模块状态。

**产物**：`<桌面>/Y2Kmeter_Diag/`（桌面不可写回退文档/用户数据目录）

| 文件 | 内容 |
| --- | --- |
| `Y2Kmeter_diag_*.log` | 主日志：环境信息（OS/CPU/内存/多屏 DPI/是否远程桌面）、GL vendor/renderer/version/GLSL、上下文创建/attach/detach、每 5 s 的出帧与耗时摘要、慢操作告警 |
| `Y2Kmeter_hang_*.dmp` | 卡死瞬间的 Minidump（Windows，最多 3 份），配合构建 PDB 可直接看所有线程调用栈 |
| `Y2Kmeter_snapshot_*.txt` | 手动快照（`Ctrl/⌘ + Shift + D` 或 `reportNow()`） |
| `README_请把这个文件夹发给开发者.txt` | 给非技术用户的回收说明 |

**卡死定位机制**（全自动，不需要用户操作）：

1. `y2k::diag::setPhase("...")` 在 GL 线程每个大步骤前后打标记（projectM 渲染、FBO blit、`glTexImage2D`、`glReadPixels`、各模块的 snapshot 锁等待与绘制分支……）。日志里"最后一次 phase"就是卡住的位置。
2. 心跳通道 `GlFrame / UiMessage / Dispatch / Audio`：看门狗线程每 250 ms 检查，GL 5 s、UI 4 s 无心跳即判停摆，自动输出 `STALL` 报告（各线程 phase、通道空闲时长、Editor 尺寸/DPI/attach 状态、全部 GL 直渲染模块的可见性/顶点数/纹理与 FBO 尺寸/构建与渲染耗时）+ Minidump。
3. `attach` 后 10 s 仍无 `newOpenGLContextCreated` → 单独告警（驱动创建上下文卡死 / 远程桌面软件渲染）。
4. GL 线程每次 `renderOpenGL` 末尾查一次 `glGetError`，异常限流记录。

**编码约定**：

- 高频路径只允许 `heartbeat()` / `setPhase()`（原子写）与 `addFrameSample()` 这类累加，**禁止**直接 `write()` 拼字符串。
- 一律用宏 `Y2K_DIAG / Y2K_DIAGC / Y2K_DIAG_PHASE / Y2K_DIAG_SLOW`，关闭时参数表达式完全不求值（零开销）。
- `writeCritical` 会立即 flush，仅用于上下文创建/销毁、STALL、会话头等"崩了也必须留下"的事件。

**出包**（两套并行，互不影响）：

| 包 | 构建配置 / 目录 | 脚本 | 产物 |
| --- | --- | --- | --- |
| 正式包 | `Release` / `cmake-build-release-visual-studio` | `build_installer.bat` | `dist/Y2Kmeter_Setup_<ver>_x64.exe` |
| 诊断包 | `RelWithDebInfo` / `cmake-build-relwithdebinfo-visual-studio-ninja` | `build_installer_diag.bat` | `dist/Y2Kmeter_Setup_<ver>_Diag_x64.exe` |

- 两个 `.iss` 的关系：`Y2Kmeter_diag_installer.iss` 只定义 `MyConfig/MyBuildDir/MyOutputSuffix/MyVersionSuffix` 后 `#include "Y2Kmeter_installer.iss"`，安装逻辑（组件页、VST3 目录页、预设解压、AppId 覆盖安装）完全共用；主脚本里所有可变项都用 `#ifndef` 保护，默认值保持原来的 Release 行为。
- 诊断构建的 configure 必须带 `-DY2K_DIAG_LOG_DEFAULT_ON=ON`，否则打出来的包不写日志（`build_installer_diag.bat` 会检查 `CMakeCache.txt` 并在为 OFF 时二次确认）。
- 诊断包产物带 `Y2Kmeter.pdb`：用户回传的 `.dmp` 只能靠同一次构建的 PDB 解析，**打包后不要再重新编译**。

---

## 2. 核心分层架构

```
┌────────────────────────────────────────────────────────────────┐
│  Standalone 外壳（source/standalone）                            │
│    Y2KStandaloneApp / WasapiLoopbackCapture / MacDesktopCapture │
│    · 无边框 Y2K 窗口 / 系统输出 Loopback 读取                     │
├────────────────────────────────────────────────────────────────┤
│  Plugin 层                                                       │
│    Y2KmeterAudioProcessor  (PluginProcessor.h/cpp)              │
│      ↑ 音频线程 processBlock 拉数据                              │
│    Y2KmeterAudioProcessorEditor (PluginEditor.h/cpp)            │
│      ↑ UI 线程 承载 ModuleWorkspace                              │
├────────────────────────────────────────────────────────────────┤
│  Analysis 层（source/analysis）                                  │
│    AnalyserHub —— 中央调度枢纽                                   │
│      · LoudnessMeter / PhaseCorrelator / DynamicRangeMeter      │
│      · 主/低频双路 FFT + 立体声示波器环形缓冲                     │
│      · Kind 引用计数（按需计算）+ FrameSnapshot（一帧一份）       │
├────────────────────────────────────────────────────────────────┤
│  UI 框架层（source/ui）                                          │
│    ModuleWorkspace —— 所有分析模块的拖拽工作区                   │
│    ModulePanel     —— 所有模块的基类（像素窗口外观）              │
│    PinkXPStyle     —— 主题系统 + LookAndFeel                    │
│    UiFrameClock    —— 自适应帧率的 UI 时钟                       │
├────────────────────────────────────────────────────────────────┤
│  Modules 层（source/ui/modules）                                 │
│    LoudnessModule / OscilloscopeModule / SpectrumModule /       │
│    PhaseModule / DynamicsModule / WaveformModule /              │
│    SpectrogramModule / Spectrogram3DModule / VuMeterModule /    │
│    StereoField / StereoMap / VirtuPetModule                     │
│    （v3.1：响度 / 示波器 / 相位 / 动态各自合并为单一模块，          │
│     旧细分类型仅作存档别名保留；每个模块有齿轮「控制面板」）        │
├────────────────────────────────────────────────────────────────┤
│  Perf 层（source/perf）                                          │
│    PerformanceCounterSystem —— 性能计数系统（默认关闭）           │
└────────────────────────────────────────────────────────────────┘
```

### 2.1 关键调用关系
1. **音频入口 → 分析**：`Y2KmeterAudioProcessor::processBlock` → `AnalyserHub::pushStereo` → 分发到 6 路：`Oscilloscope / Spectrum / Loudness / Phase / Dynamics / MusicAnalysis`。前 5 路在音频线程内联计算；`MusicAnalysis` 只做降混 + 写入有界环形缓冲，真正的 FFT / 自相关 / chroma 在独立工作线程。
2. **UI 拉分析结果**：`AnalyserHub` 内部 `FrameDispatcher` 在 UI 线程按目标频率（FPS 按钮 30/60/120/无上限）组装 `FrameSnapshot`，通过 `FrameListener::onFrame(frame)` 派发给所有订阅的模块。v2.9 起由 Editor 的 vblank 同步时钟驱动（§4.2），与显示器刷新同相。
3. **模块的 UI 生命周期**：模块继承 `ModulePanel + AnalyserHub::FrameListener`，构造时 `hub.retain(Kind::xxx)` + `hub.addFrameListener(this)`，析构时对称 release + remove。**未加载的模块 → 引用计数为 0 → `pushStereo` 自动跳过对应计算路径**。
4. **Standalone 音频源**：`Y2KStandaloneApp` 通过 `WasapiLoopbackCapture`（Win）或 `MacDesktopAudioCapture`（macOS 使用 ScreenCaptureKit）获取"系统外放音频"，直接 push 到 `AnalyserHub`（不走 `processBlock`）。DAW 场景则由宿主经 `processBlock` 送入。

---

## 3. 代码结构说明

### 3.1 根目录关键文件
| 文件 | 作用 |
| --- | --- |
| [CMakeLists.txt](/I:/Y2KMeter/CMakeLists.txt) | CMake 主构建脚本；含 macOS 图标流水线、字体打包、平台条件源、LTO/PGO |
| [CMakePresets.json](/I:/Y2KMeter/CMakePresets.json) | CMake 预设集合（含 clangd 用的 Ninja preset） |
| [PluginProcessor.h/.cpp](/I:/Y2KMeter/PluginProcessor.h) | 顶层 `AudioProcessor`；持有 `AnalyserHub` 与状态持久化逻辑 |
| [PluginEditor.h/.cpp](/I:/Y2KMeter/PluginEditor.h) | 顶层 `AudioProcessorEditor`；Pink XP 外壳 + 自画标题栏 + `ModuleWorkspace` 托管 |
| [Y2Kmeter_installer.iss](/I:/Y2KMeter/Y2Kmeter_installer.iss) | Windows Inno Setup 安装器脚本 |
| [assets/](/I:/Y2KMeter/assets) | Logo、图标、VirtuPet 精灵图（角色 20 只 × 33 动作 + 蛋 8 款） |
| [ttf/](/I:/Y2KMeter/ttf) | 打包用像素字体 |

### 3.2 `source/analysis`（音频分析）
| 文件 | 类 / 关键实现 |
| --- | --- |
| [AnalyserHub.h](/I:/Y2KMeter/source/analysis/AnalyserHub.h) | `LoudnessMeter` / `PhaseCorrelator` / `DynamicRangeMeter` / `AnalyserHub`（**注意**：为了避免 MSVC include-guard 串扰，四个类都塞进了同一个头，实现分散在各自 cpp）|
| [AnalyserHub.cpp](/I:/Y2KMeter/source/analysis/AnalyserHub.cpp) | `AnalyserHub::pushStereo` 主路+低频路双 FFT、`FrameDispatcher` 内部 Timer、Kind 引用计数、FrameSnapshot 组装与广播 |
| [LoudnessMeter.cpp](/I:/Y2KMeter/source/analysis/LoudnessMeter.cpp) | K-weighting 双级 IIR + 400ms 动量 LUFS、3s 短期、全程积分（含相对门限）、100ms RMS、4× 过采样 True Peak |
| [PhaseCorrelator.cpp](/I:/Y2KMeter/source/analysis/PhaseCorrelator.cpp) | EMA 滑动窗计算 correlation / width / balance |
| [DynamicRangeMeter.cpp](/I:/Y2KMeter/source/analysis/DynamicRangeMeter.cpp) | 100ms 块统计 + top-20% 分位 short-DR / integrated-DR |
| [music/RealFft.h/.cpp](/I:/Y2KMeter/source/analysis/music/RealFft.cpp) | `RealFft`：极简 radix-2 FFT（纯 C++，不依赖 JUCE，供测试目标直接链接） |
| [music/TempoEstimator.h/.cpp](/I:/Y2KMeter/source/analysis/music/TempoEstimator.cpp) | `TempoEstimator`：46ms/25% hop 分帧 → 24 对数带谱通量 → 8s 包络归一化自相关 + 谐波梳状 + 对数正态速度先验 → 三候选中值 + 八度迟滞 + 置信度 |
| [music/KeyEstimator.h/.cpp](/I:/Y2KMeter/source/analysis/music/KeyEstimator.cpp) | `KeyEstimator`：186ms/25% hop 分帧 → 55Hz–5kHz bin 折 12 音级 chroma → 20s 滑动窗口 → KK 轮廓 Pearson 相关（大调 / 自然 / 和声 / 旋律小调共 48 候选）+ 关系调迟滞 + 置信度 |
| [music/MusicAnalysisEngine.h/.cpp](/I:/Y2KMeter/source/analysis/music/MusicAnalysisEngine.cpp) | 音频线程降混 + 无锁 SPSC 环形缓冲（131072 采样）；工作线程 `juce::Thread` 消费并发布 `Result`；**首次订阅才分配缓冲/建线程**，无模块时零资源 |
| [music/MusicAnalysisTypes.h](/I:/Y2KMeter/source/analysis/music/MusicAnalysisTypes.h) | `Result` / `Status` / `Mode` / `KeySpelling`（按调式选常用拼写）/ `RelativeKey`（关系调）—— 纯 C++，供 UI 与测试共用 |
| [FreqScale.h](/I:/Y2KMeter/source/analysis/FreqScale.h) | **v3.1** `y2k::fscale`：log / mel / linear 频率轴正反映射（"FFT scale"），Hub 取样与 UI 坐标共用，纯 C++ |
| [BandSplit.h](/I:/Y2KMeter/source/analysis/BandSplit.h) | **v3.1** `y2k::bands::BandSplitter`：LR4 三频段分离（默认 200 / 2000 Hz，可调）→ 三路独立 L/R 信号；显示层每路一层纯色点云（低红 / 中蓝紫 / 高青，同 MiniMeters Stereometer），仅开启染色时计算，纯 C++ |
| [OscHistory.h](/I:/Y2KMeter/source/analysis/OscHistory.h) | **v3.1** 示波器样本长环形历史（2^18），按住慢放用，仅按住期间分配 / 录制 |
| [OscilloscopeSync.h](/I:/Y2KMeter/source/analysis/OscilloscopeSync.h) | **v3.5.0 补充** 示波器连续音高同步引擎（纯头文件、UI 线程零锁运行）：256 样本步进加权 4096 点 FFT 自相关 + McLeod NSDF `[fs/2000, fs/30]` + 亚样本正向过零锁定 + 最多 4 周期自适应折叠；单次 `pushStereo()` 无损吃满样本并将追帧 `syncUpdate()` 封顶 `<=2` 次防滞后雪崩 |
| [SibilanceDetector.h/.cpp](/I:/Y2KMeter/source/analysis/SibilanceDetector.h) | 齿音检测（5–12 kHz 带通 + 包络 + 迟滞门限）；v3.1 起阈值可设（`setThresholdDb`，默认 -35 dB），供波形历史使用 |

### 3.3 `source/ui`（UI 框架）
| 文件 | 关键内容 |
| --- | --- |
| [ModuleWorkspace.h](/I:/Y2KMeter/source/ui/ModuleWorkspace.h) | `ModuleType` 枚举 / `ModulePanel` 基类 / `ModuleWorkspace` 主类 / `ThemeSwatchBar` / `HideChromeButton`（**同一个头包含多个类**，同样为避免 MSVC 串扰）|
| [ModuleWorkspace.cpp](/I:/Y2KMeter/source/ui/ModuleWorkspace.cpp) | 拖拽 / 网格吸附 / 布局持久化 / 拼豆图片 / 底部 toolbar / 添加菜单 / 鼠标事件 |
| [ModulePanel.cpp](/I:/Y2KMeter/source/ui/ModulePanel.cpp) | 各模块统一的像素窗口：标题栏 + 齿轮（控制面板）/ 弹出 / 关闭按钮 + 边缘/角拖拽缩放 + 右下 CPU 小字 |
| [ModuleControlDrawer.h/.cpp](/I:/Y2KMeter/source/ui/ModuleControlDrawer.h) | **v3.1 / v3.5 外部弹出**模块控制面板抽屉：3 级智能外部落位（工作区侧边 → 临时独立窗口 → 兜底内嵌），由 `ModulePanel::buildParamDefs()` 参数表动态生成控件，自己不存状态 |
| [GlDirectModule.h/.cpp](/I:/Y2KMeter/source/ui/GlDirectModule.h) + [GlDirectRenderer.h](/I:/Y2KMeter/source/ui/GlDirectRenderer.h) | **v2.9.4 / v3.5 统一嵌入+浮动 GL 管线**：`GlDirectModuleBase` 供模块产出 GL 快照与增量纹理补丁；`GlDirectRenderer` 按 GL 上下文实例化，由 `Editor` 与 `FloatingModuleWindow` 共用，实现脱离/嵌入外观与帧率 100% 统一 |
| [VBlankPacer.h](/I:/Y2KMeter/source/ui/VBlankPacer.h) + [ModuleZOrder.h](/I:/Y2KMeter/source/ui/ModuleZOrder.h) + [MilkdropPresetIndex.h](/I:/Y2KMeter/source/ui/MilkdropPresetIndex.h) | **v3.5.0 性能与框架纯 C++17 辅助头**（零 JUCE 依赖，供单测直接覆盖）：1ms 抖动容差 60Hz VBlank 相位累加节拍器、多模块/浮窗 Z-order 协调、Milkdrop 后台异步扫描预设索引对账 |
| [toys/GlToyRenderer.h](/I:/Y2KMeter/source/ui/toys/GlToyRenderer.h) + [toys/ToyGlTypes.h](/I:/Y2KMeter/source/ui/toys/ToyGlTypes.h) | **v3.5.0 ToyBox GPU 批渲染**：在 JUCE 补丁 0010 `renderOpenGLPostComponentBuffer()`（组件层合成后、锁外、swap 前）以单次 draw call 批绘全部自由 emoji/光晕，与 `ToyKit.*` 通过无锁 POD 解耦 |
| [SkinCraft.h/.cpp](/I:/Y2KMeter/source/ui/SkinCraft.h) | **v3.5** 跨模块视觉风格工艺引擎：`SkinTokens`（纯数据工艺令牌表，CPU + GL 共用）与 `Craft::*` 原语，七种风格复用六种表盘、灯块、网格和凹槽绘制工艺 |
| [HoldSlowMo.h](/I:/Y2KMeter/source/ui/HoldSlowMo.h) | **v3.1** 按住交互共享状态机（示波器 = 慢放 50 倍 / 波形历史、语谱图 = 完全冻结，松手回实时；频谱保留自己的实现） |
| [ModulePanel.h](/I:/Y2KMeter/source/ui/ModulePanel.h) | **只是一个兼容 shim**，内部只 `#include "source/ui/ModuleWorkspace.h"` |
| [PinkXPStyle.h/.cpp](/I:/Y2KMeter/source/ui/PinkXPStyle.h) | 主题系统（12 预设 + 生成器 custom）+ 6 皮肤（`SkinId`）+ 正交背景模式（`BackdropMode`）+ 19 色槽位 + 扩展槽（`accent2`/`chartRamp[8]`/`danger`/`warn`/`ok`）+ OKLab 渐变采样 + 桌面纹理 + `FontOptics` + `PinkXPLookAndFeel` |
| [source/ui/palette/](/I:/Y2KMeter/source/ui/palette/) | 调色板重构模块：`OkLchUtils`（OKLCH/色域裁剪/WCAG）、`ThemeSpec`（意图参数+分享码）、`PaletteGenerator`（Recipe+护栏，纯 C++）、`ThemeLibrary`（我的主题）、`PalettePanel`（新面板 UI） |
| [UiFrameClock.h/.cpp](/I:/Y2KMeter/source/ui/UiFrameClock.h) | 统一 UI 帧时钟（阶段1性能改造，目前尚未强制接线，主流数据流仍走 `AnalyserHub::FrameDispatcher`） |
| [HoverHelp.h/.cpp](/I:/Y2KMeter/source/ui/HoverHelp.h) | 悬停提示：`y2k::help` 文案库（模块详细说明 / 全局开关持久化）+ `Y2KTooltipWindow`（统一解析控件 / 模块 / 自绘按钮提示，仪表内容区静止才弹出）；绘制在 `PinkXPLookAndFeel::drawTooltip`（详见 [docs/ui-features.md](docs/ui-features.md)） |
| [UiPrefs.h/.cpp](/I:/Y2KMeter/source/ui/UiPrefs.h) | 应用级 UI 偏好（`Y2Kmeter.uiPrefs.xml`：界面语言 / 悬停提示开关），独立于布局与预设 |
| [../i18n/Localisation.h/.cpp](/I:/Y2KMeter/source/i18n/Localisation.h) | 界面国际化 `y2k::i18n` / `y2k::tr` / `y2k::trf`：语言包（`i18n/*.lang`）注册与合并、查表翻译（精确 / 数字模板 / 逐行）、按语言字体、运行时切换广播（详见 [docs/ui-features.md](docs/ui-features.md)） |

#### 风格菜单和旧预设兼容

- 新装默认像素经典（`pixelClassic=8`），使用原来的黑粉配色、硬斜面、选定的图标和像素互动。原版两个桌面仍使用 `pinkXP=0` 和 `pixelVariant=0/1`，菜单上合称 Windows 经典。两类共用像素 Logo、仪表工艺和字体资源。菜单顺序与存储编号分离，禁止直接用风格编号索引 Logo 数组。
- 两个 Windows 子款共用 Toybox 的选框、淡黄提示条和收回反馈。模块读数取自点击时的仪表数据。空白处的选框不截获点击，图标共用桌面图集。独立的像素经典保留原有粒子、轨迹和动画。
- `SkinVariantMenu.h` 只给当前风格及其生效子款打勾。菜单和弹框左右键都按同一顺序选择风格，两个子菜单各占两项。“配套改变颜色”默认开启，仅在用户主动切到有配色方案的款式时执行。配套色和内置配色的映射在 `palette/SkinPalettes.h`。读档、工坊、短口令和撤销都保留原配色。
- `ModuleWorkspace::PresetRestoreBanner` 共用一个位置显示布局、风格或短口令操作。连续用箭头浏览风格时，只保存进入前的一份风格和调色快照，独立于布局历史。还原会恢复当时的配色、内置装饰和两个子款记忆。手动改色、加载新预设、关闭或超时会结束浏览。相关测试见 `tests/obs_overlay_p06_test.cpp` 的 T5.8 至 T5.11g。
- `PinkXP::restoreSavedSkin` 在旧数据明确指定 Windows 经典（旧名像素复古）或千禧金属、缺少有效子款时选首款。未携带风格的导入保留用户当前风格和子款。
- 独立版存档的 `ui.followThemeIcon`、插件状态和工坊 `ThemeSnippet` 的 `followThemeIcon` 记录图标模式。1 跟随风格，0 手选，缺失或 -1 走旧版推断。短口令扩展字段保持可选。图标编号和跟随模式分别保留。
- 旧内置配色有 `presetIcon` 覆盖时保留手选，编号 0 也有效。旧自定义配色只存结果，无法区分主动选中同一个图标与沿用默认值，按内置配色、纹理和图标推断。仅本机启动迁移读取旧版显式偏好。
- 后续新增字段要同时检查旧 `.settings`、宿主工程、工坊包和短口令。回归用例见 `tests/full_v37_p11_regression_test.cpp` 的 T13、T16 及 `workshop_test.cpp`、`shortcode_workshop_test.cpp`，覆盖缺字段、显式选择、部分导入与新格式往返。

### 3.4 `source/ui/modules`（分析模块 UI）
每个模块都是 `ModulePanel + AnalyserHub::FrameListener` 双继承。

| 文件 | 模块 | 数据源 |
| --- | --- | --- |
| [LoudnessModule.h/.cpp](/I:/Y2KMeter/source/ui/modules/LoudnessModule.h) | `LoudnessModule`（**v3.1 合并**原 实时 LUFS / 真峰值 / 响度主表：项目开关 M / S / I / TP / RMS + 样式「灯条 / 数字读数」） | `Loudness` |
| [OscilloscopeModule.h/.cpp](/I:/Y2KMeter/source/ui/modules/OscilloscopeModule.h) + [OscilloscopeGeom.h](/I:/Y2KMeter/source/ui/modules/OscilloscopeGeom.h) | `OscilloscopeModule`（**v3.5.0 补充**：默认 **Waveform + Pitch 音高同步 + Multi 多周期**，支持 **Single 单周期** 与 **Recent 实时**，由 `OscilloscopeSync.h` 驱动 + `OscilloscopeGeom.h` 保峰亚像素抽稀/零三角二分弧/2-pass 胶囊 AA 兼顾慢放抗闪与多风格高性能 + `requestGlFrameOnly()`；亦含 X-Y / 李萨如 + 三频段点云染色 + 自动缩放标尺环 + 按住慢放 50 倍） | `Oscilloscope` |
| [SpectrumModule.h/.cpp](/I:/Y2KMeter/source/ui/modules/SpectrumModule.h) | `SpectrumModule`（频谱 + peak hold；**v3.1** 顶部四按钮（Peak / Sharp / 曲线 / 通道）搬进控制面板，另加 **FFT scale**（log / mel / linear）与 **Slope**（0–12 dB/oct，默认 4.5，0 = 关闭）；按住画布 = 慢放，悬停读数按追加音名） | `Spectrum` |
| [PhaseModule.h/.cpp](/I:/Y2KMeter/source/ui/modules/PhaseModule.h) | `PhaseModule`（Goniometer + Correlation Dial + Width/Balance Bar；**v3.1 合并**原相位相关 / 相位平衡：四个项目可独立开关，相位图 / 条形各有样式；按启用项动态订阅 Phase / Oscilloscope） | `Phase` + `Oscilloscope` |
| [DynamicsModule.h/.cpp](/I:/Y2KMeter/source/ui/modules/DynamicsModule.h) | `DynamicsModule`（Peak/RMS 柱 + DR short / integrated + Crest 值 + Crest 历史；**v3.1 合并**原 DynamicsMeters / DR / Crest：六个项目可独立开关，读数样式，历史跨度 1–35 s 可调且持久化） | `Dynamics` |
| [WaveformModule.h/.cpp](/I:/Y2KMeter/source/ui/modules/WaveformModule.h) | `WaveformModule`（滚动瀑布波形；**v3.5** 重写为 O(新增列) 列主序预乘环形纹理 + 增量 `TexRowPatch` 上传，消除大窗/脱离卡死与 1×1 白点边缘；音高着色提亮至 `chartRamp[0.42..1.0]` + 亮度下限；用 `Symmetric` 对称开关取代原 `Outline`；支持 Pitch/Loudness/Sibilance、双声道分轨、齿音阈值、按住冻结） | `Oscilloscope` |
| [WovenScopeModule.h/.cpp](/I:/Y2KMeter/source/ui/modules/WovenScopeModule.h) | `WovenScopeModule`（**v3.5.4 社区 PR #10 新增**：一体式滚动波形历史 + 可叠加多股编织示波器；支持 3 槽叠织 Trail/Band/Cycle/Stereo、对称螺旋反转、Crisp/Smooth/Loom Head 中缝过渡与画布直接拖动比例、Theme/OLED/Pitch 配色；Bars 绝对列号刚体分组 + Solid 无缝连续包络带 + `renderToLogical` 逻辑域抗闪渲染，默认关闭自动增益） | `Oscilloscope`（Pitch 模式按需订阅 `Spectrum`） |
| [SpectrogramModule.h/.cpp](/I:/Y2KMeter/source/ui/modules/SpectrogramModule.h) | `SpectrogramModule`（像素方格频谱瀑布图，双路 FFT 合成；控制面板支持滚动方向 上/下/左/右、shaper、速度、颜色、FFT scale；按住画布完全冻结，悬停读数追加音名） | `Spectrum` |
| [Spectrogram3DModule.h/.cpp](/I:/Y2KMeter/source/ui/modules/Spectrogram3DModule.h) | `Spectrogram3DModule`（3D 频谱山峰曲面图，已接入 `GlDirectModuleBase` + 纯 `SoftwareImageType` CPU 回退；v3.5 修复山脊轮廓线开关实效、移除像素风格白色虚线与 `shaper` 参数（统一 Classic，旧存档忽略 `shaper`）、修复脱离↔回停偶发闪退） | `Spectrum` |
| [FineSplitModules.h/.cpp](/I:/Y2KMeter/source/ui/modules/FineSplitModules.h) + [VuNeedleRenderer.inl](/I:/Y2KMeter/source/ui/modules/VuNeedleRenderer.inl) + [VuBarRenderer.inl](/I:/Y2KMeter/source/ui/modules/VuBarRenderer.inl) | `VuMeterModule`（**v3.5 双家族重构**：指针式 4 样式 Studio / Vintage / Dual arc / Retro warm（已全幅撑满 `getContentBounds()` 零外侧留白）+ 条形 5 样式 Studio bar / LED blocks / LED ladder / Mirrored / Minimal；支持 Mono / Stereo L/R（指针式为单表同轴双针）/ Left / Right 四声道模式、5 套配色与背光）。**v3.1：原 `LufsRealtime` / `TruePeak` / `PhaseCorrelation` / `PhaseBalance` / `DynamicsMeters` / `DynamicsDr` / `DynamicsCrest` 已并入 Loudness / Phase / Dynamics 模块，仅保留枚举作为旧存档别名** | 视模块而定 |
| [StereoFieldModule.h/.cpp](/I:/Y2KMeter/source/ui/modules/StereoFieldModule.h) | `StereoFieldModule`（v2.7.0 新增：半圆雷达声像指示，`peak=max(|L|,|R|)` 驱动径向距离、`balance=(|R|-|L|)/(|L|+|R|)` 驱动方向；自动缩放 + 渐隐残影 + 频段染色三路独立 FBO 残影；v3.5 接入全皮肤工艺与 DWM 真透明修复） | `Oscilloscope` |
| [StereoMapModule.h/.cpp](/I:/Y2KMeter/source/ui/modules/StereoMapModule.h) | `StereoMapModule`（**v3.5 已正式入组预设**：`PAN` 按频率对比 L/R 频谱、纵轴声像偏向 ±1（上 L 下 R）；`MONO` 显示切单声道保留量，**上下倒置**（顶 = 100% 干净、底 = 50% 满幅抵消）；支持 FFT scale、Curve/Fill/Columns、峰值保持、按住慢放与悬停音名读数；GL 直渲染 + CPU 回退双路径） | `Spectrum`（L/R 分路 + mid 单声道路） |
| [TempoKeyModule.h/.cpp](/I:/Y2KMeter/source/ui/modules/TempoKeyModule.h) | `TempoKeyModule`（**v2.9.9 补充**：BPM 大字 + 调性大字 + 关系调副行 + 置信度条；START/STOP/RESET（未启动时 RESET 会自动 START，连续 3 s 无信号自动 reset）；点击 BPM 列弹 `x2 / /2` 气泡、点击 KEY 列弹 7 个音名气泡（复用 Toybox readout bubble）；字号按实测字宽收缩，窄尺寸不裁字） | `MusicAnalysis` |
| [VirtuPetModule.h/.cpp](/I:/Y2KMeter/source/ui/modules/VirtuPetModule.h) | `VirtuPetModule`（宠物状态机 + 精灵图动画） | `Loudness`（用信号强度驱动饥饿/健康）|
| [SystemMonitorModule.h/.cpp](/I:/Y2KMeter/source/ui/modules/SystemMonitorModule.h) | `SystemMonitorModule`（**v3.3** 电脑状态：CPU / 温度 / GPU / 内存 / 显存 / 磁盘 / 网络 / 电池，四种样式；悬停温度显示数据来源与读不到时的解决办法） | `y2k::sys::Sampler`（[source/system/SystemStats.h](/I:/Y2KMeter/source/system/SystemStats.h)，后台线程，不走 AnalyserHub）|
| [UtilityModule.h/.cpp](/I:/Y2KMeter/source/ui/modules/UtilityModule.h) + [UtilityTools.h/.cpp](/I:/Y2KMeter/source/ui/modules/UtilityTools.h) | `UtilityModule`（**v3.3** 小工具：计算器 / 取色器 / 秒表 / 倒计时 / 音频换算 / 时钟 / 便签；工具视图 `y2k::util::ToolView`，屏幕取色 `ScreenColourSampler`(.cpp / _mac.mm)） | — |
| [WinampModule.h/.cpp](/I:/Y2KMeter/source/ui/modules/WinampModule.h) + [winamp/](/I:/Y2KMeter/source/ui/modules/winamp) | `WinampModule`（**仅 Standalone 独立版开放，单实例，v3.5.8 升级双引擎**；经典 Winamp 2.x 三联体 `.wsz`/`.zip`（`region.txt` 异形裁切、10 段真音频 EQ、可伸缩播放列表、全球网络电台）+ WMP Freeform `.wmz` 自由形态皮肤引擎（`WmpSkin.*` / `WmpSkinRuntime.*`、QuickJS、RFC GIF、WIC 解码、外链拦截 Y2K 提示条）；内置 5-Tab 在线皮肤商店（`Winamp Classic` / `WMP Classic` / `WMP Archive` / `Pling OSS` / `Local Cache`）、原子磁盘目录缓存 + SWR + 4 路并发 `.part` 续传下载；独立 0 输入/2 输出 `AudioDeviceManager` 发声并自然联动系统 Loopback 全套仪表；VST3/AU 插件态三层拦截隐藏） | 独立输出设备（不占 `AnalyserHub` 写路径） |
| [MilkdropModule.h/.cpp](/I:/Y2KMeter/source/ui/modules/MilkdropModule.h) | `MilkdropModule`（v2.5.2：Editor GL 上下文渲染 → offscreen FBO + 跨 FBO blit 零拷贝管线，~60fps 无遮盖 + auto 轮播 + 预设跳转 + 分辨率缩放 1:1/1:2/1:4；GLView 支持浮动态独立 OpenGLContext；新增 Standalone 脱离/浮动/停靠/置顶/布局持久化；archive v2.2.4：PBO 异步回读 + Triple-buffer 无锁帧传输；v2.6.1：color 面板 RGB+Bright 四行滑块 + effects 面板 invert/shadows 纯开关 + 脱离模式 FBO 渲染路径修复；**v2.6.5：效果系统架构重构（注册表驱动 + efftop/effbottom 分类）+ 38 个后处理效果（含第三批 19 个实验性效果）+ effects 面板动态网格布局**；**v2.6.6：wave 样式编辑面板（mode/X/Y/R/G/B/A/Mys 滑块 + dots/thick/add/bright 开关）+ 预设文本改写机制**；**v2.6.7：tweak 面板重构为后处理 uv 几何畸变（7 浮点 zoom/rot/warp/dx/dy/sx/sy + 3 整数万花镜 kaleido/fold_x/fold_y 滑块）+ 实时生效不重载预设**；**v2.7.1：预设收藏库 like（右下角爱心收藏/双向箭头切换 + 双向索引记忆 + 随机去重）**） | `Oscilloscope`（立体声 PCM 推流 → `bass`/`mid`/`treb` 变量调制视觉效果）|
| [MilkdropVisualState.h](/I:/Y2KMeter/source/ui/modules/MilkdropVisualState.h) | `MilkdropVisualState`（v2.6.1 新增，v2.6.5 扩展：Milkdrop 后处理全局视觉状态结构体，`tint_r/g/b` + `brightness` + 38 个开关效果字段 + `isNeutral()`；v2.6.7 新增 `offset` 成员承载 tweak 后处理 uv 畸变；由 Editor 全局共享并持久化到 Processor host state） | — |
| [MilkdropEffect.h](/I:/Y2KMeter/source/ui/modules/MilkdropEffect.h) | `MilkdropEffect`（v2.6.5 新增，header-only：`MilkdropEffectId` 枚举 + `MilkdropEffectDef` 元数据 + `GetMilkdropEffectDefs()` 注册表；驱动 effects 面板 UI 动态生成与 shader uniform 传递） | — |
| [MilkdropWaveState.h](/I:/Y2KMeter/source/ui/modules/MilkdropWaveState.h) | `MilkdropWaveState`（v2.6.6 新增，header-only：Milkdrop 简单波形样式覆盖状态结构体 + 16 种 `wave_mode` 名称表 + `GetWaveModeName()` + `ReplaceWaveKeyValue()`/`ApplyWaveParamsToPresetText()` 预设文本改写函数；全局共享并持久化到 Processor host state） | — |
| [MilkdropVisualOffsetState.h](/I:/Y2KMeter/source/ui/modules/MilkdropVisualOffsetState.h) | `MilkdropVisualOffsetState`（v2.6.7 新增，header-only：tweak 后处理 uv 几何畸变数据载体，7 个浮点 `value[]` + 3 个整数 `ivalue[]` + `isNeutral()`/`reset()` + `GetVisualOffsetParams()`/`GetVisualOffsetIntParams()` 元数据；作为 `MilkdropVisualState::offset` 成员随视觉状态每帧传递到 `MilkdropTintPass`） | — |

### 3.5 `source/standalone`（Standalone App）
| 文件 | 作用 |
| --- | --- |
| [Y2KStandaloneApp.cpp](/I:/Y2KMeter/source/standalone/Y2KStandaloneApp.cpp) | 自实现 `juce::JUCEApplication` + `Y2KMainWindow`（DocumentWindow）替换 JUCE 内建的 `StandaloneFilterApp`；单实例唤醒（`--y2k-restart-wait` 自重启放行）+ 系统托盘状态机与智能待机 + 启动窗口恢复保护 + 绑定 Loopback 音源 |
| [Y2KTrayController.h](/I:/Y2KMeter/source/standalone/Y2KTrayController.h) + [StandaloneClosePolicy.h](/I:/Y2KMeter/source/standalone/StandaloneClosePolicy.h) | **v3.5.0 / v3.5.8** Standalone 专属系统托盘控制器与关闭策略（头文件实现，零污染 VST3/AU）：Win HiDPI `icon.ico` / macOS 菜单栏模板图标、600ms 双击防抖、右键菜单（Show/Hide、单个动态 `Launch Winamp / Close Winamp` 切换项、Always on Top、Minimize/Close to Tray、Quit）、Winamp 活跃时关闭主窗藏入托盘保播放与首次隐藏气泡提示 |
| [MacAppLifecycle.h](/I:/Y2KMeter/source/standalone/MacAppLifecycle.h) + [MacAppLifecycle_mac.mm](/I:/Y2KMeter/source/standalone/MacAppLifecycle_mac.mm) | **v3.5.0 补充** macOS Standalone 专属 AppKit 生命周期辅助（非 macOS 为空实现，不引入 `JuceHeader.h`）：动态挂接 `applicationShouldHandleReopen:hasVisibleWindows:` 支持点击 Dock/Spotlight 唤醒托盘主窗，以及补设原生 `NSStatusBarButton` tooltip |
| [WasapiLoopbackCapture.h/.cpp](/I:/Y2KMeter/source/standalone/WasapiLoopbackCapture.h) | Windows：裸 WASAPI 回环采集器，输出统一立体声 float32。两种目标共用一条采集循环：① 整机输出（默认）= 默认播放端点 + `AUDCLNT_STREAMFLAGS_LOOPBACK`；② 定向程序（`setTargetProcess("chrome.exe")`）= 进程级回环（`ActivateAudioInterfaceAsync` + `PROCESS_LOOPBACK_MODE_INCLUDE_TARGET_PROCESS_TREE`），目标没在运行时进入"等待"并持续输出静音，启动后自动接上 |
| [AppAudioTargets.h/.cpp](/I:/Y2KMeter/source/standalone/AppAudioTargets.h) | Windows：定向程序采集的目标枚举 / 解析（`y2k::appaudio`）。`listCapturableApps()` 返回全量列表（音频会话 + 可见顶层窗口），每项带 `isActive`（有 Active 状态的音频会话 = 此刻正在出声），按 exe 去重、解析到同名进程树根、显示名取版本资源 FileDescription；`resolveTargetProcessId()` 把 exe 名解析成当前该采的 PID。非 Windows 为空实现 |
| [MacDesktopAudioCapture.h/.mm](/I:/Y2KMeter/source/standalone/MacDesktopAudioCapture.h) | macOS：`ScreenCaptureKit` 获取桌面音频（Objective-C++）；`stop()` 通过 `dispatch_sync`（带 `dispatch_queue_set_specific` 防自死锁）同步排空采样队列后再清理，杜绝与主线程重置 `onAudio` 竞争 |
| [AudioDumpRecorder.h/.cpp](/I:/Y2KMeter/source/standalone/AudioDumpRecorder.h) | **仅 macOS**，通过环境变量 `Y2KM_AUDIO_DUMP` 系列开启，把音频原样落盘做调试 |

### 3.6 `source/perf`
| 文件 | 作用 |
| --- | --- |
| [PerformanceCounterSystem.h/.cpp](/I:/Y2KMeter/source/perf/PerformanceCounterSystem.h) | 全局性能计数系统（发布版 `Y2K_ENABLE_PERF_COUNTERS=0` 关闭）；提供 `ScopedPerfTimer`、`ScopedLockWaitMeasure` 用于性能计时 |

---

## 4. 关键类 / 接口清单

### 4.1 `Y2KmeterAudioProcessor`（[PluginProcessor.h](/I:/Y2KMeter/PluginProcessor.h)）
- 音频线程接口：`prepareToPlay`、`processBlock`、`releaseResources`。
- 关键成员：`std::unique_ptr<AnalyserHub> analyserHub;`（**pimpl 隐藏**，头文件里只前向声明）。
- 状态持久化（`getStateInformation` / `setStateInformation`）：
  - 顶层 XML 根 `<PBEQ_State>`，含 `analysisInputGainDb`、`editorW/editorH` 属性；
  - 子节点 `<PBEQ_Layout>` 承载 `ModuleWorkspace` 布局（模块位置 / 拼豆图 / 主题 / FPS 等）。
  - Milkdrop 相关属性直接挂顶层：`milkdropTintR/G/B`、`milkdropBrightness`、`milkdropInvert/Shadows/...` 等效果开关、`milkdropWaveXxx` 波形覆盖、`milkdropOffsetXxx`（tweak uv 畸变），以及 **v2.7.1 新增的 `milkdropUseLikeLibrary`**（收藏库切换状态，`std::atomic<bool>` 持久化）。
- 分析开关：`setAnalysisActive(false)` 时 `processBlock` 完全跳过分析（UI 不可见时用）。
- CPU 负载：`getCpuLoad()` 供每个模块右下角显示；Loopback 路径用 `registerLoopbackRenderTime` 通道回填。
- 分析前置增益：`setAnalysisInputGainDb / getAnalysisInputGainLinear`（-10 ~ +36 dB），只作用于分析路径，不改变透传输出。
- **P4 flush 回调**：`flushPendingUiStateBeforeSave`（Editor 注册；`getStateInformation` 前 flush 掉 workspace 的 debounce 布局变更）。

### 4.2 `AnalyserHub`（[AnalyserHub.h](/I:/Y2KMeter/source/analysis/AnalyserHub.h)）
- **枚举** `AnalyserHub::Kind`：`Oscilloscope=0 / Spectrum=1 / Loudness=2 / Phase=3 / Dynamics=4 / MusicAnalysis=5 / NumKinds=6`。
- **MusicAnalysis 生命周期（v2.9.9 补充）**：`retain(Kind::MusicAnalysis)` 的 0→1 会调用 `musicEngine.setActive(true)`（分配环形缓冲 + 启动工作线程），`release` 到 0 时 `setActive(false)` 停线程；未加载 Tempo/Key 模块的实例不建线程、不分配缓冲、音频线程零开销。`pushStereo` 只做 `(L+R)/2` 入队，FFT/自相关/chroma 全部在工作线程。
- **引用计数** `retain(Kind)` / `release(Kind)` / `isActive(Kind)` —— UI 线程调用；`pushStereo` 里读原子决定是否跳过某路计算。
- **FrameSnapshot**：一帧一份聚合数据（`activeMask`、`tickCount`、示波器 L/R 2048 样本、频谱 mag 1024/4096、Loudness/Phase/Dynamics 快照）。
- **FrameDispatcher**（pimpl）：`startFrameDispatcher(hz)` 设定目标频率（上限 120Hz）。v2.9 起支持**外部帧时钟**：Editor 挂 `juce::VBlankAttachment` 后调用 `setExternalFrameClock(true)`，内部 Timer 停转，改由 Editor 在每个 vblank（按 FPS 上限抽稀后）调用 `dispatchFrameNow(ts)` —— 分发与显示器刷新同相；vblank 停摆（显示器休眠/远程桌面）由 Editor 10Hz 看门狗切回 Timer。`FrameSnapshot` 新增 `timeSec/dtSec` 供模块做帧率无关动画，快照本身走 4 槽复用池（不再每帧 37KB make_shared）。
- **模块订阅**：`addFrameListener(listener)` / `removeFrameListener`；每帧 UI 线程回调 `onFrame(const FrameSnapshot&)`。
- **兼容旧接口**：`getOscilloscopeSnapshot / getSpectrumSnapshot / getSpectrumMagnitudes(Lo) / getSpectrumMagnitudesBlended`。
- **L/R 分路频谱（未发布，为 Stereo Map 新增）**：`getSpectrumMagnitudesBlendedLR(destL, destR, numPoints, fMin, fMax)` —— 与 `getSpectrumMagnitudesBlended` 同一频率轴/带宽聚合逻辑，仅数据源改为 `magDataL` / `magDataR`。代价是主 FFT 由单路变三路（mid + L + R，共用同一个 `fft` 实例和窗函数，环形 FIFO 各一份）。
- **常量**：`fftOrder=11 (2048)`，`fftOrderLo=13 (8192)`，`spectrumXoverHz=500Hz`，`oscilloscopeBufferSize=2048`，`spectrumBins=160`。

### 4.3 `Y2KmeterAudioProcessorEditor`（[PluginEditor.h](/I:/Y2KMeter/PluginEditor.h)）
- 关键子成员：`std::unique_ptr<ModuleWorkspace> workspace;`（pimpl 前向声明）。
- 双形态区分：`const bool isPluginHost;`（VST3/AU/AAX/LV2 → true；Standalone → false）。
  - **插件模式**下：不画自画标题栏、不接管窗口拖拽 / 关闭 / 置顶，隐藏"信号源"下拉与布局预设（保留 Save/Load）。
  - **Standalone 模式**下：完整 Y2K 外壳（标题栏 + 三按钮 + 无边框窗口拖拽 + 系统 Loopback）。
- **GPU**：类末尾持有 `juce::OpenGLContext openGLContext;`，构造末尾 `attachTo(*this)`，析构起始 `detach()`。
- **FPS 上限（封顶语义）**：FPS 按钮选择 30/60/120/无上限；`applyAdaptiveFrameRate` 仅保证 FrameDispatcher 目标频率与上限一致，不再动态降档。v2.9 起上限由 vblank 抽稀实现（上限 ≥ 显示器刷新率时每帧分发 = 跟随刷新率）。
- **真实帧率统计（v2.9）**：FPS 标签以 GL 线程实际出帧数（`renderOpenGL` 里 `glFrameCounter`）为准，而非分发次数 —— GL 跟不上时多次 repaint 会被合并，分发数不变但屏幕实际掉帧，旧统计会把掉帧"藏"起来。
- **持久化协作**：Editor 构造时读 `Processor.getSavedLayoutXml` 恢复布局；`workspace->onLayoutChanged` → 写回 Processor。
- **Windows Direct2D 处理**：首次 `visibilityChanged` 时通过 `renderingEngineConfigured` flag 强制切换到软光栅/GDI，避免 AMD `atidxx64.dll` 卸载死锁（详见头文件相关注释）。
- **Chrome 隐藏态**：Hide 按钮收缩窗口；实现"幂等化" —— Hide 前完整快照 bounds 与 resizeLimits，Show 时直接 setBounds 回快照，避免累积漂移。
- **双击标题栏切换全屏**（v1.8.2 新增，v2.6.0 后按平台拆分）：`mouseDoubleClick` 中命中 `getTitleBarBounds()` 且避开按钮与标题文字热区后，走 `toggleFakeFullScreen()` —— **macOS** 调用 `rw->setFullScreen(!isFullScreen())` 进入系统原生全屏（独立 Space、隐藏菜单栏/Dock）；**Windows** 保留 v2.5.8 的伪最大化（setBounds 到 userArea，避免覆盖任务栏及 PopupMenu Z 序遮挡）。仅 Standalone 非 chrome 隐藏态下生效，插件宿主模式不接管。切换前先把 `draggingWindow=false` 复位，避免上一帧 `mouseDown` 启动的 `windowDragger` 残留拖拽态。
- **布局锁定按钮 L**（v1.8.3 新增）：位于顶栏「最小化 _」按钮左侧，从右到左依次为 `× / * / _ / L`。点击切换 `layoutLocked`，同步 `ModuleWorkspace::setLayoutLocked` 与 Processor `setLayoutLocked`（XML 属性 `layoutLocked="1"` 序列化）。锁定时：
  - 顶层窗口通过 `setResizeLimits(cur, cur, cur, cur)` 冻结尺寸（**不用 `setResizable(false, ...)`，那会重建 native 窗口导致闪现**），Editor 双击标题栏切全屏仍可用（因为 fullscreen 不走 resize limits）。
  - Editor::mouseDown 在锁定态跳过 `windowDragger.startDraggingComponent`，即无法拖动窗口。
  - 关键接口：`isLayoutLocked() / handleLockClicked() / applyLayoutLocked(locked, initial)` + 构造期延迟 flag `pendingLockApplyOnAttach`（顶层窗口尺寸未就绪时先记账，`visibilityChanged` 时再应用，避免构造期 assert）。
- 顶部三按钮几何：`getCloseButtonBounds / getPinButtonBounds / getMinimiseButtonBounds`；chrome 隐藏态特殊：`getFloatingCloseButtonBounds`。
- **VirtuPet 保活**：只有当工作区存在 VirtuPet 模块时，Editor 才 `hub.retain(Kind::Loudness)` 保持信号驱动状态机。
- **Milkdrop 收藏库桥接（v2.7.1 新增）**：`IsMilkdropUseLikeLibrary` / `RequestMilkdropToggleLibrary` / `ToggleMilkdropLibraryState` / `SetMilkdropUseLikeLibrary` / `RequestMilkdropUnlinkReload` / `HasMilkdropLikedPresets` / `GetMilkdropCurrentPresetFilePath`；`renderOpenGL` 消费库切换与取消收藏重扫请求，维护双向索引记忆 `milkdrop_builtin_preset_index_ / milkdrop_like_preset_index_`。

### 4.4 `ModuleWorkspace`（[ModuleWorkspace.h](/I:/Y2KMeter/source/ui/ModuleWorkspace.h)）
- **模块工厂**：`setModuleFactory(f)`，Editor 侧会按 `ModuleType` 构造具体 `ModulePanel` 派生类（见 [PluginEditor.cpp](/I:/Y2KMeter/PluginEditor.cpp) 的 `createModule`）。
- **底部 Toolbar 组件**（自左至右，v3.5.0 补充优先级排布）：`ThemeSwatchBar` → 右侧 `[FFT 大小] | [增益] | [FPS] | [网格] | [吸附 载入 保存 布局预设] | [语言] | [音源] | [隐藏]`（窄窗下 `FFT 大小` 与 `增益` 优先折叠进 `More` 溢出栏，`吸附` 已并入语言左侧的统一布局区，区块间以 `toolbarDividerXs` / `overflowDividerXs` 绘对称 `5|2|5` 竖线分隔符；非几何类工具栏刷新统一走 `relayoutToolbarOnly()` 避免误夹紧模块）。
- **布局预设** `LayoutPreset`（v3.5.0 场景化重构，全部采用存活模块、零重叠）：
  - **日常与桌面**：`defaultGrid=1`（默认双行工作区）、`horizontalFull=2` / `horizontalBottom=3`（顶/底部 250px 任务条）、`compactMiniBar=4`（960×248 精简浮动条）、`desktopCompanion=5`（系统监控 + 时钟 + 便签 + 频谱/VU/波形 + MilkDrop）。
  - **混音与音频分析**：`mixingConsole=6`（双行均衡监听）、`masteringBroadcast=7`（母带与广播响度合规）、`vocalPodcast=8`（齿音波形 + 录音机 + 响度 + 复古 VU + 调性 + 秒表）、`djBeatLive=9`（BPM/调性 + 双声道波形 + 双针 VU + 频谱 + 雷达 + 3D 语谱）。
  - **视觉与直播**：`streamOverlay=10`（1200×280 极简横排，适配绿幕 / 真透明）、`musicVisualizerMv=11`（全屏：顶部仪表条 + 下方超大 MilkDrop）、`onlyMilkdrop=12`（全屏单模块 MilkDrop）。
  - **全屏指挥台**：`fullDeepAnalysis=13`（10 模块工程级声学分析墙）、`fullAllInOne=14`（17 块无缝密排覆盖全部 16 类功能模块）。
  - **Stick 驻留态吸附条**（仅 stick 模式显示，条高 250px）：`Bar: Classic (2/3)` / `stickBarMixing=15` / `stickBarVisuals=16` / `stickBarDesk=17`；应用后回写 `setStickPresetLabel()`。
  - 全屏类预设（11/12/13/14）统一走 `applyLayoutPreset` 全屏几何与 `resizeLimits` 管理（详见 `docs/window-layout.md` §6.1），切换预设保留当前养着的 VirtuPet 到右下角。
- **拼豆像素画（PerlerImage）**：拖入图片 → 按 `cellSize`（默认 4，范围 1..15）降采样 + 每格取原图平均色 → 生成像素画 → 作为 canvas 底图；每张贴画对应一个 `PerlerImageLayer` 子 Component 与模块**同 z-order 层级**。
- **P4 debounce**：`LayoutChangeCoalescer`（16ms 单发计时器），大量小改动只派发 1 次 `onLayoutChanged`。
- **hit-test 挖洞**：`setHitTestHoles`，chrome 隐藏态下让浮层按钮的鼠标事件冒泡回 Editor。
- **Add-Menu Hover 预览**：右键/双击空白区弹菜单，hover 到某模块名时在鼠标位置绘制半透明预览快照，缓存已渲染的 `Image`。
- **音频源下拉**（Standalone）：`setAudioSourceItems(items, selectedId)`，回调 `onAudioSourceChanged(sourceId, isLoopback)`。
- **布局锁定态**（v1.8.3 新增）：`setLayoutLocked(bool) / isLayoutLocked()`。锁定时 `mouseDown / mouseDoubleClick / isInterestedInFileDrag` 三处早退 —— 拼豆贴画拖动/缩放/删除/滑块、右键或双击空白弹「添加模块」菜单、拖入图片文件添加贴画等**入口全部禁用**，但主题切换、Save/Load、FPS/GAIN/Source/Hide toolbar 保持可用。子模块层面：`ModulePanel` 与 `VirtuPetModule` 各自的 `mouseMove/mouseDown` 通过匿名 namespace 里的 `isPanelLayoutLocked` 辅助函数上溯查询顶层锁定态，锁定时跳过 resize/move 启动、关闭 × 按钮点击也失效（视觉上不高亮）。

### 4.5 `ModulePanel`（[ModuleWorkspace.h](/I:/Y2KMeter/source/ui/ModuleWorkspace.h)）
- 派生类通过 `paintContent` / `layoutContent` 定制绘制与布局；基类负责标题栏/关闭按钮/拖拽缩放/CPU 小字。
- 尺寸约束：`minSize`（默认 64×64）与 `defaultSize`（每个派生类通过 `setDefaultSize` 声明）。
- `isVisuallyActiveInWorkspace()`：判断模块是否真的在 workspace 可见区，用于跳过重绘。
- **控制面板（v3.1）**：`setControlPanelEnabled(true)` 使标题栏出现齿轮；模块覆写 `buildParamDefs / getParamValue / setParamValue`，由 `ModuleControlDrawer` 生成控件；`refreshControlPanel()` 在外部改参数后同步；`ParamDef.id` 即存档键。详见 [docs/analysis-modules.md](docs/analysis-modules.md) §7。
- **退役类型迁移（v3.1）**：`isRetiredModuleType()` / `resolveRetiredModuleType(type, seedOut)`（`ModuleWorkspace.cpp`）把旧细分类型映射成存活类型 + 外观种子；`Editor::createModule` 是唯一漏斗。`restoreModuleSpecificState` 一律"缺键不覆盖"。
- `setSoftwarePaintTarget(bool) / isSoftwarePaintTarget()`（v2.9.9 补充）：声明"本次绘制目标是软件 Image"（如 `createComponentSnapshot` 的 hover 预览）。绘制内部持有 GL 纹理 Image 缓存的模块（目前只有 `Spectrogram3DModule`）必须读这个标志并回退软件 Image，否则 macOS 必崩 —— 详见 [docs/rendering-gl.md](docs/rendering-gl.md)「GL Image 消费规则」。

### 4.6 `PinkXP`（[PinkXPStyle.h](/I:/Y2KMeter/source/ui/PinkXPStyle.h)）
- **13 个主题槽**（`ThemeId` 只追加不重排，保护旧存档）：12 个手工调校预设（数据驱动原值）+ `custom`（=11，生成器主题）。默认主题 `blackPink`。
- **调色板重构 API（S2）**：`applyThemeFromSpec(spec, name)` / `applyUserTheme(spec, name)` / `getCurrentThemeSpec()` —— 模块仍读 `PinkXP::pinkXXX` 等 19 槽位符号，映射层保证兼容；扩展槽 `accent2` / `chartRamp[8]` / `danger` / `warn` / `ok`。
- **预设装饰覆盖**：`PresetDecor { active, id, pattern, titleIconIndex }` + `getPresetDecor / setPresetDecor / applyPresetDecor / titleIconIndexOf`。只替换官方预设的 `desktopPattern` / `titleIconText`，配色不经生成器；`getCurrentTheme()` 对登记的预设返回叠加覆盖后的副本。覆盖只属于登记的那个预设：`applyTheme(其它 id)` / `applyThemeFromSpec` 时自动失效。启动 / 读工程需在 `applyTheme` **之前**调 `setPresetDecor`。生成器主题下 `applyPresetDecor` 只改其 spec 的 pattern / titleIcon（配色同样不变）。标题图标候选 8 个（`kTitleIconCandidates`，与 `PalettePanel` 的 `kTitleIcons` 同序）。
- **图表渐变（A3/S4）**：`sampleChartRamp(t)` / `interpolateOkLab(a, b, t)` 在 OKLab 空间插值；Spectrogram / Spectrum / Waveform / Oscilloscope 已改用 `chartRamp`。
- **主题订阅**：`subscribeThemeChanged(cb) → token`，用于组件切主题时刷新缓存的颜色。
- **桌面纹理共享缓存**：`getSharedDesktopTexture(w,h)` 跨实例复用（多插件实例共用同一张 Image），主题切换时 `invalidateDesktopTextureCache()`。
- **两种字体接口**：`getFont(h)` 有 1.5x 放大（正文），并叠加全局 UI 密度缩放 `uiScale()`（低分辨率下更紧凑）；`getAxisFont(h)` 保持原大小（坐标轴刻度专用，不缩放）。
- **文本光学排版（v3.4.1）**：`FontOptics` + `getFontOptics(font)` / `opticalNudge(font)` / `fitFontToHeight(font, maxH)`。JUCE 的 `drawText(centred)` 按**行框**（ascent+descent）居中，各字体墨迹在行框里的位置不同 → 同控件换皮肤后文字漂 0.5~2px。这里按"字形带"（拉丁：`H` 大写高 + `g` 下伸墨迹一半；CJK：`国` 的实测墨迹）居中：**拉丁字体对齐 Silkscreen 基准（像素复古零回归），CJK 字体精确居中**；度量在运行时实测并按 `(typeface, 高度)` 缓存。图标字符走 `SymbolGlyphs::drawIconGlyph`（按 `Path` 轮廓墨迹居中）。注意 `GlyphArrangement::getBoundingBox` / `PositionedGlyph::getBounds` 返回的是**行框**不是墨迹，取墨迹必须 `createPath` + `Path::getBounds()`。
- **UI 密度缩放（v2.7.5 新增）**：`uiScale() / ui(px) / setUiScale() / uiScaleForDisplay(userArea)` —— 按屏幕逻辑分辨率自动分级（0.75~1.0），统一缩放标题栏 / 工具栏 / 模块 chrome 尺寸与正文字号，解决低分辨率屏幕上"非仪表部分过大、仪表区被压缩"的问题；支持多屏跨屏自动校准。
- **悬停标尺公共辅助（v2.7.0 新增）**：`formatFreqHz(hz)` 格式化频率读数（`<1kHz → "xxx Hz"`，`≥1kHz → "x.x kHz"`）；`noteNameForHz(hz)` 频率 → 音名（十二平均律 A4 = 440 Hz，如 `"A4"`，越界返回空串）；`drawHoverRuler(g, canvas, pos, readout)` 在仪表区绘制十字线 + 鼠标右上方读数框（自动越界回退），供频谱类/时序类模块复用。
- **默认主题（v2.7.0 变更）**：全局默认主题由 `winXP` 改为 `blackPink`（首次无存档启动时的缺省配色）。
- **视觉风格（Skin）与正交背景模式（BackdropMode，v3.5.0 重构）**：`SkinId`（`pinkXP=0 / chrome=1 / modern=2 / glass=3 / neon=4 / crt=5 / pixelClassic=8`；历史值 `fluent=6` 兼容映射至 `modern`，`greenScreen=7` 兼容迁移至 `BackdropMode::greenScreen`，按整数持久化且**只追加不重排**）+ `BackdropMode`（`normal=0 / greenScreen=1 / transparent=2`）。`SkinCraft.h/.cpp` 提供纯数据 `SkinTokens` 令牌表与 `Craft::*` 工艺原语，让七个风格分类复用六种绘制工艺，覆盖模块外壳与 CPU / GL 两条绘制路径（外框总厚仍保持 2px 直角）。`applySkin` / `applyBackdropMode` 会失效桌面纹理、递增 `getAppearanceGeneration()` 并走 `notifyThemeSubscribers()`。持久化：Standalone `ui.skinId`、插件态 `skinId`（缺键不覆盖）；背景模式**不落盘**，每次启动一律回到 `normal`（旧存档残留的 `ui.backdropMode` / `backdropMode` 读取时忽略，Standalone 下次保存时清除；旧 `skinId=7` 仅迁移为 `pinkXP` 皮肤）。

---

## 5. 业务逻辑流程

### 5.1 音频 → 分析 → UI 数据流

```mermaid
flowchart LR
    A[Host / Loopback] -->|processBlock or push| B[Y2KmeterAudioProcessor]
    B --> C[AnalyserHub.pushStereo]
    C -->|Kind refCount>0| D1[Oscilloscope 环形]
    C --> D2[Spectrum 主FFT+低频FFT]
    C --> D3[LoudnessMeter K-weight]
    C --> D4[PhaseCorrelator EMA]
    C --> D5[DynamicRangeMeter 100ms]
    D1 & D2 & D3 & D4 & D5 --> E[FrameDispatcher timerCallback]
    E -->|构造 FrameSnapshot 30/60Hz| F[latestFrame + fanout]
    F -->|onFrame| G[各 Module 的重绘]
```

**关键点**：
1. `pushStereo` 每次调用只做**引用计数 > 0** 的路径。
2. `FrameDispatcher` 是 UI 线程 `juce::Timer`；每 tick 拉取所有活跃 Kind 的最新快照 → 组装 `FrameSnapshot` → 通过 `SpinLock` 原子发布到 `latestFrame`（`shared_ptr<const FrameSnapshot>`）→ 依次调 `frameListeners[i]->onFrame(frame)`。
3. 每个模块的 `onFrame` 里通常只做数据缓存 + `repaint(dirty)`，重绘节流由 `lastRepaintMs` 或 `tickCount % N` 控制。

### 5.2 Standalone 启动流程（[Y2KStandaloneApp.cpp](/I:/Y2KMeter/source/standalone/Y2KStandaloneApp.cpp)）

```
main
 → START_JUCE_APPLICATION(Y2KStandaloneApp)
 → 单实例检查：moreThanOneInstanceAllowed()=false（导入重启附带 --y2k-restart-wait 放行）；
    二次启动走 anotherInstanceStarted() 唤醒托盘/后台主窗
 → Y2KStandaloneApp::initialise:
     1. 加载 PropertiesFile / .settings（含 ui.minimizeToTray / ui.closeToTray / ui.trayHintShown）
     2. 创建 Y2KmeterAudioProcessor
     3. new Y2KMainWindow（DocumentWindow，addToDesktop=false, 底色=纯黑）
     4. Editor = processor.createEditor()（挂载 Editor OpenGLContext）
     5. setContentNonOwned(editor) + editor->beginStartupWindowRestore()（暂挂模块越界夹紧）
     6. 从 settings 恢复：主题、FPS、窗口位置/尺寸、alwaysOnTop；初始化 Y2KTrayController
        （macOS 同步 setMacMainMenu 空菜单 + installDockReopenHandler Dock 唤醒钩子）
     7. addToDesktop() + setVisible(true)（同步执行，黑色底色与暗黑主题无缝衔接，无闪屏）
     8. callAsync 恢复全屏 / chromeVisible / stick 会话，完成后调 editor->endStartupWindowRestore()
     9. 启动 WasapiLoopbackCapture（Win）/ MacDesktopAudioCapture（macOS）
    10. onAudio callback → hub.pushStereo + processor.registerLoopbackRenderTime
 → shutdown:
     1. 卸载 Dock 钩子 & 最先销毁 Y2KTrayController（防托盘幽灵图标）
     2. 先 stop() 采集器（Win thread join / macOS dispatch_sync 排空队列），再清空 onAudio
     3. deleteEditorImmediately
     4. delete processor
     5. 保存 settings（托盘直接 Quit 时保留隐藏前有效 bounds）
```

### 5.2.1 Standalone 音频源（Source 下拉）

`sourceId` 是音频源的稳定标识，同时也是 settings 里 `audio.sourceId` 的持久化值：

| sourceId | 含义 | 实现 |
| --- | --- | --- |
| `input:default` | 麦克风 / 默认输入设备 | Win `WasapiLoopbackCapture`（`defaultInput`）/ 其他平台 JUCE `AudioDeviceManager` → `processBlock` |
| `input:device:<端点 ID>` | 指定的输入设备（**仅 Windows**） | 同上，`setCaptureMode` 的 `target` 传端点 ID |
| `loopback:default` | 整机输出 | Win `WasapiLoopbackCapture`（端点回环）/ macOS `MacDesktopAudioCapture` / 其他平台虚拟回环输入设备 |
| `loopback:device:<端点 ID>` | 指定播放设备的输出（**仅 Windows**） | `WasapiLoopbackCapture`（端点回环），`target` 传端点 ID |
| `app:<exe 文件名>` | 定向程序（如 `app:chrome.exe`，**仅 Windows 10 2004+**） | `WasapiLoopbackCapture::setTargetProcess` → 进程级回环 |

指定设备的要点（仅 Windows）：

- **入口**：音源面板的「系统输出」「麦克风」按钮各弹出一个设备菜单，第一项 `Default (设备名)` 跟随系统默认设备，其后每个设备一项。宿主没给这两个菜单（`ModuleWorkspace::kOutputSourceMenu` / `kMicSourceMenu`）填条目时（macOS / Linux），按钮保持原样：点一下直接选默认设备。
- **指定的设备不在就等它，不改采别的设备**：与定向程序同一原则。采集线程输出静音并每 1 秒重试，插回后自动接上；期间面板显示 "Waiting for device"（`isWaitingForTarget()`）。只有设备在、流却建不起来才弹窗。
- **端点 ID 要核对方向**（`IMMEndpoint::GetDataFlow`）：ID 来自存档，不能让一个播放设备的选择打开麦克风。
- 设备列表只在面板 / 菜单弹出前枚举（`WasapiLoopbackCapture::listEndpoints`）；设备名另存 `audio.deviceDisplayName`，设备没插时用它显示。

定向程序采集的要点（改这块前必读）：

- **目标用 exe 文件名而不是 PID**：PID 每次启动都变，exe 名可跨重启持久化。显示名另存 `audio.appDisplayName`（程序没开时读不到版本信息）。
- **解析到同名进程树根 + `INCLUDE_TARGET_PROCESS_TREE`**：Chrome / Electron 的声音由子进程发出，直接采子进程会漏、采根进程才全。
- **目标没在运行不算失败**：采集线程进入"等待"（按真实墙钟每 1 秒重新解析一次目标），期间按墙钟节奏输出静音（表头归零、波形照滚）；程序启动 / 重启后自动接上。首次建流期间若目标进程恰好退出也平滑转入等待；非常规采样率被拒时自动回退 48 kHz 重试。只有系统不支持、或存活进程建不起流才算 `start()` 失败 → 弹窗并回退到 `loopback:default`。
- **进程级回环的虚拟设备不支持 `GetMixFormat`**（`E_NOTIMPL`）：格式由我们指定（float32 立体声，采样率取默认播放端点，与整机回环一致 → 两种模式切换不触发下游重新 `prepare`）。
- **激活回调必须实现 `IAgileObject`**：`ActivateAudioInterfaceAsync` 在系统工作线程回调，缺这个标记会封送失败。`ProcessLoopbackActivation` 用 WRL 的 `RuntimeClass<ClassicCom, FtmBase, ...>` 实现（与微软示例同一写法）。
- **程序列表只在下拉弹出前刷新**（`ModuleWorkspace::onAudioSourceListRequested` → Standalone 里重新调 `appaudio::listCapturableApps()`），平时零开销；当前目标即使已退出也保留一项。下拉条目 ID = `audioSourceItems` 下标 + 1，取选中项统一用 `getSelectedId() - 1`。程序列表收在 "App Audio Capture" 子菜单里（`AudioSourceItem::submenuPath` 是子菜单路径（`StringArray`，逐级一个名字），相邻的同路径项归一个子菜单，同一子菜单的条目必须连续添加；子菜单名同时是翻译键；当前选中项在子菜单里时标题也打勾；`sourceId` 为空的条目是灰显提示行，用于"当前没有程序在播放声音"）。
- **程序列表的口径是"Active 会话"，不是"有会话"**：音频会话建立后只要进程活着就一直是 Inactive、不会过期（实测流全部释放后直到进程退出才 Expired），所以按"未过期会话"列会把 QQ / Discord / Steam 这类开过一次音频就再没出声的程序全列出来。EarTrumpet 源码（`AudioDeviceSessionCollection` / `AudioDeviceSession.State`）本身并不按"是否在出声"过滤，只剔除 Expired / 已断开（`OnSessionDisconnected`、进程退出）/ 被迁到别的设备的会话，而且这些状态是它常驻后台靠事件累积出来的，一次性快照拿不到；所以这里不照搬它，改用 `AudioSessionStateActive` 作为快照下"真正有音频活动"的判据。没在出声的程序（暂停中的播放器、只发提示音的程序、还没碰过音频的程序）不进主列表，统一收在末尾的 "All Apps" 二级子菜单里。
- 整机回环与定向程序共用同一个采集器对象、同一条 `onAudio` → `AnalyserHub::pushStereo` 链路；换目标时先 `stop()`（同步 join）再 `setTargetProcess()`，不要在采集线程运行期间改 `onAudio`。

### 5.3 布局持久化流程

```
用户操作模块（拖动 / 缩放 / 添加 / 删除 / 拼豆图）
  → ModulePanel 或 ModuleWorkspace notifyLayoutChanged
  → LayoutChangeCoalescer.startTimer(16ms)     // 抑动合并
  → 16ms 后 dispatchLayoutChangeNow
  → workspace.onLayoutChanged 回调
  → Editor 里 processor.setSavedLayoutXml(xml)
  → 之后 host 调 getStateInformation 时会先触发 flushPendingUiStateBeforeSave 强制立刻 flush
  → getStateInformation 序列化到 host state
```

> 附：v1.8.3 起 XML 根节点新增 `layoutLocked="1"` 属性（true 才写出，false 或缺省视为未锁）。反序列化在 `Y2KmeterAudioProcessor::setStateInformation` 里；Editor 构造末尾会调 `applyLayoutLocked(processor.getLayoutLocked(), initial=true)` 恢复初始态，若顶层窗口尺寸尚未就绪则延迟到 `visibilityChanged` 应用。

### 5.4 主题切换流程（调色板重构 v2.10）

```
预设主题切换：
  用户点 ThemeSwatchBar 预设色票
  → PinkXP::applyTheme(id)（数据驱动原值，不经过生成器，视觉零回归）
  → 19 槽位 + chartRamp（回退 pink 阶梯）写入全局
  → invalidateDesktopTextureCache() → ThemeChangedCallback 全组件重绘

调色面板（Palette Studio）实时预览：
  点预览方块 / "+" → PalettePanel::show()
  → 快照当前主题（还原点）+ spec = getCurrentThemeSpec()（预设则从 Accent/Background fit）
  → 色相环/明暗/氛围/和谐/随机 → spec 变化 → 16ms 节流 → PinkXP::applyThemeFromSpec(spec, "Custom")
  → 内部：ThemeSpec → PaletteGenerator（OKLCH Recipe + 护栏）→ Theme(19+扩展槽) → commitTheme
  → 撤销/重做 40 步；A/B 按住临时回到快照；Revert 回打开前主题
  → 关闭面板保留当前效果（未命名 Custom）；「Apply & Save」命名存入 ThemeLibrary

自定义主题持久化（颜色存档独立）：
  主题库有独立的用户级文件：<userAppData>/Y2Kmeter.themeLibrary.xml
    → ThemeLibrary 的每次增删改（save/rename/remove/move）都立即落盘，
      与任何 .settings 存档 / 宿主工程无关 —— Load 新存档不会清空用户自己的颜色主题。
  启动/加载存档时只做合并（ThemeLibrary::mergeFromXmlString）：
    → 存档里的 themeLib 与内存库取并集（同名同色去重，同名不同色自动改名追加）

  Standalone 启动 → ThemeLibrary::ensureLoadedFromLibraryFile()
                   → mergeFromSettings(ui.themeLibrary)   ← 旧用户首次升级即完成迁移
  Standalone 退出 → saveUiAndAudioState() 仍把库写回 ui.themeLibrary（让导出的存档带上主题）
  Standalone Load 预设 → 覆盖 .settings 并重启 → 下次启动按上面两条"合并"，用户主题不丢

  VST3（R19）：
    getStateInformation → themeId / themeName / themeSpec / themeLib 写入 <PBEQ_State>
    setStateInformation → 主题库走 mergeFromXmlString（不再 loadFromXmlString 清空），
                          插件态恢复（Standalone 跳过，避免与 ui.* 双写冲突）
```

---

## 6. 特殊约定与注意事项

### 6.1 头文件合并（**极其重要**）
项目里存在几处"多个类合并到同一个头文件"的**违反常规的做法**，原因是 **避免 MSVC 多文件同批编译时的 include-guard 跨 TU 串扰问题**：

- [source/analysis/AnalyserHub.h](/I:/Y2KMeter/source/analysis/AnalyserHub.h) 里同时定义了 `LoudnessMeter`、`PhaseCorrelator`、`DynamicRangeMeter`、`AnalyserHub`。
- [source/ui/ModuleWorkspace.h](/I:/Y2KMeter/source/ui/ModuleWorkspace.h) 里同时定义了 `ModuleType` / `ModulePanel` / `ModuleWorkspace` / `ThemeSwatchBar` / `HideChromeButton`。
- [source/ui/ModulePanel.h](/I:/Y2KMeter/source/ui/ModulePanel.h) 只是**兼容 shim**，唯一作用是 `#include "source/ui/ModuleWorkspace.h"`。

⚠️ **修改建议**：不要拆散这些头；如需在头里前置声明多个类、或者需要新增强关联的类，请合并到同一头。

### 6.2 pimpl 前向声明约定
- `Y2KmeterAudioProcessor` 的 `analyserHub` 成员：**头里只前向声明** `class AnalyserHub;`，完整定义只在 cpp 中出现。
- `Y2KmeterAudioProcessorEditor` 的 `workspace` 成员同样处理。
- `AnalyserHub` 的 `FrameDispatcher` 也是 pimpl，隔离 `juce::Timer` 依赖。

### 6.3 音频线程约束
- `pushStereo`、`processBlock`、`registerLoopbackRenderTime` 必须**无锁 / 无堆分配 / 无系统调用**。
- 重要设计：
  - 分析前置增益临时缓冲 `analysisGainBufferStereo/Mono` 在 `prepareToPlay` 里预分配，`processBlock` 只 `setSize` 兜底。
  - 用户改增益 → `pendingLoudnessReset.store(true)` → 音频线程下一帧消费并 `resetLoudness()`（避免 UI 线程碰 loudness 内部积分器）。
  - 快照发布走 `SpinLock` + `shared_ptr swap`（MSVC C++17 下 `std::atomic<shared_ptr>` 不可用）。

### 6.4 平台差异
- **Windows**：
  - 强制静态 CRT（`MultiThreaded` / `MultiThreadedDebug`）—— 干净 Win10/11 免装 VC redist。
  - 首次 Editor 可用时 **强制关闭 Direct2D 渲染**（切软光栅/GDI），避免 AMD 显卡驱动在 DLL 卸载时的 loader lock 死锁。
  - Standalone Loopback 用裸 WASAPI + `AUDCLNT_STREAMFLAGS_LOOPBACK`；定向程序采集用进程级回环（Windows 10 2004 / build 19041 起，旧系统下拉里不出现程序列表）。
  - 链接 `ole32 / uuid / avrt / mmdevapi / version`（后两者：`ActivateAudioInterfaceAsync`、读 exe 版本资源做显示名）。
- **macOS**：
  - 启用 Objective-C++（`enable_language(OBJCXX)`），编译 `.mm` 文件（`MacDesktopAudioCapture.mm`、`MacAppLifecycle_mac.mm`、`ScreenColourSampler_mac.mm` 等）。
  - 桌面音频走 `ScreenCaptureKit`（macOS 13+）；链接 `ScreenCaptureKit / AVFoundation / CoreMedia / Foundation`；停机先 `stop()`（`dispatch_sync` 排空采样队列）再清空 `onAudio`。
  - Standalone 生命周期：`setMacMainMenu` 置空菜单 + `MacAppLifecycle_mac.mm` 挂接 `applicationShouldHandleReopen:hasVisibleWindows:` 支持点击 Dock 唤醒托盘主窗，并为菜单栏 `NSStatusBarButton` 补设原生 tooltip。
  - 持久化资源路径：`~/Library/Application Support/Y2Kmeter/`（显式拼入 `Application Support`，对历史 `~/Library/Y2Kmeter/milkdrop_presets[_like]` 保留兜底读取与一次性无损迁移收藏库）；`NoteTool` 便签走 `PinkXP::getNoteFont()`（`Hiragino Sans GB` 非 PingFang CJK 回退）。
  - macOS 图标流水线：`assets/icon.ico` → sips 解码 PNG → `scripts/macos_iconize.m` 渲染圆角 squircle → iconutil 打包 `Icon.icns`。
  - VirtuPet 精灵图运行期从 bundle `Contents/Resources/assets/VirtuPet/` 读取（构建时 `POST_BUILD` 由 CMake 复制到 `.vst3` 与 `.app`）。
  - 额外构建 AU 插件（`Y2Kmeter_AU` 已纳入 LTO/PGO，ATS `PlistBuddy` 注入走 `/bin/sh -c`）；`AudioDumpRecorder` 通过环境变量 `Y2KM_AUDIO_DUMP*` 开启调试转储。

### 6.5 GPU / OpenGL

**v2.3.1 最终架构**（参见 [GPU_ARCHITECTURE_DESIGN.md](/I:/Y2KMeter/docs/GPU_ARCHITECTURE_DESIGN.md)）：

- Editor 类末尾持有 `juce::OpenGLContext openGLContext`，**必须放在类末尾**（保证反向析构顺序时最先 detach）。
- 构造末尾 `openGLContext.attachTo(*this)`，析构最开始显式 `detach()` 兜底。
- Editor 实现 `juce::OpenGLRenderer`，在 `renderOpenGL()` 中完成所有 GPU 模块渲染。
- projectM 使用 `openglRenderFrameFbo(fbo_id)` 渲染到独立 offscreen FBO，再跨 FBO `glBlitFramebuffer` 搬运到各模块在 FBO 0（CachedImage）上的正确位置。
- ★ **永远不在非透明模式 clear FBO 0**（CachedImage 合成面）——clear 会破坏 JUCE 已合成的所有组件 UI；仅在 `BackdropMode::transparent` 真透明模式下于合成前清 `glClearColor(0, 0, 0, 0)`，配合 Windows DWM 硬件透明（`DwmEnableBlurBehindWindow` + 补丁 0009 `PFD_SUPPORT_COMPOSITION`）实现全速每像素 Alpha 合成。
- **浮动态全量 GL 化与零闪屏（v3.5.0）**：`GlDirectRenderer`（`source/ui/GlDirectRenderer.h`）从 Editor 抽离为按上下文独立实例，`FloatingModuleWindow` 经子级 `GlHostComponent` 挂载独立 `OpenGLContext`（`setUseDedicatedRenderThread(true)`）+ Windows `DWMWA_CLOAK`/`CloakRevealTimer` 首帧遮罩 + `glPreserveActiveOnClose_`，与主窗口共用统一 GL 管线与 DWM 真透明；所有离屏位图缓存（含 `sCachedLogo`、`desktopCacheImage`、`getSharedDesktopTexture` 及各模块）一律显式使用 `SoftwareImageType`（严禁 `OpenGLImageType`），停靠/关闭一律经 `MessageManager::callAsync` + `SafePointer` + `clearContentComponent()` 异步安全收尾。
- **ToyBox GPU 批渲染与 Windows 帧合并（v3.5.0 补丁 0010）**：主 Editor 启用 `setExternalFramePacing(true)` 并由 `VBlankPacer` 统一 `flushPacedRepaint()`；`GlToyRenderer` 在 `renderOpenGLPostComponentBuffer()`（组件层之后、锁外、swap 之前）单次批绘全部 ToyBox 粒子。
- 插件宿主与 Standalone **共用**，宿主下 JUCE 会为 Editor 创建 GL 子层不影响宿主窗口其余部分。
- 坐标系统：`getLocalPoint(milk, point)` 纯组件树遍历 + `openGLContext.getRenderingScale()` DPI 缩放 + Y-flip。
- ★ **vendored JUCE 有本地补丁**（含 mac GL 的 VBO orphaning、repaint 按显示器刷新合并、Font 比较快速路径、渐变纹理跨帧复用等），补丁清单 / 升级流程见 [third_party/juce_patches/README.md](third_party/juce_patches/README.md)；改 JUCE 源码必须同步导出补丁并补配置期校验标记（否则 CMake 配置会报错）。
- ★ **组件层每次 repaint 都会让脏区内所有组件按 z 序重画**（不是只画发起者）—— 低频组件压在每帧刷新的模块上就会被"陪着"每帧整块重画。规则与可用工具（`y2k::ui::setGlSafeImageCache`、静态文字位图、`fillRect` 代替 `drawRect`、渐变复用）见 [docs/rendering-gl.md](docs/rendering-gl.md) §1.1。**新增低频模块 / 新增带渐变的皮肤时务必按该节自查。**
- ★ **`OpenGLContext::getCurrentContext() != nullptr` 不等于"绘制目标是 GL 目标"**。GL 渲染线程上跑的任何离屏软件绘制（`createComponentSnapshot` 等）也同样满足这个判断。`OpenGLImageType` 的 Image 只能被 GL 上下文消费，画进软件 Image 在 macOS 会越界读崩溃（Windows 不炸）—— 见 [docs/rendering-gl.md](docs/rendering-gl.md)「GL Image 消费规则」。

### 6.6 性能优化点

> **v2.9 性能优化轮（目标：跑满 120fps 不掉帧）重写本节。**
> 历史策略（`lastRepaintMs` 毫秒节流 + `tickCount % N` 分频 + DPI×倍率）**已全部移除** ——
> 这些节流把各模块锁在 30~60fps，与 120fps 目标直接冲突，且节流常量随 DPI 缩放、
> 与刷新率拍频，是帧率不稳定的元凶之一。

**帧调度层**
- 帧分发由 **vblank 对齐时钟**驱动（见 §4.2 / §4.3）：数据更新 → repaint → GL 合成与显示器刷新同相，
  消除旧 `startTimerHz(120)`（实际 8ms = 125Hz）与 120Hz 刷新之间的 5Hz 拍频（每 200ms 一次双更/空更抖动）。
- **v2.9.1 修正**：v2.9 首版把分发完全押在 vblank 回调上，但 JUCE Windows VBlankThread 通过
  AsyncUpdater 派发事件、消息线程繁忙时会**直接丢弃**回调（`flagPaintPending` 合并），而 GL 渲染
  线程持锁执行 `renderOpenGL` + `paintComponent` 又周期性阻塞消息线程 → 负反馈把分发锁死到 ~30fps。
  修复：vblank 只提供相位参考，采用 **vblank 时间信用（credit）模型** —— 每个回调把真实间隔累加进
  credit，满一个目标间隔就消费并分发（144Hz 显示器限 120fps 的 6/5 分频由余量自动实现、被吞的
  回调由 credit 自动追帧）；同时启动**兜底 Timer**（周期=目标间隔），墙钟判据下 vblank 被吞期间
  分发频率仍不低于上限；两入口共用 `lastDispatchWallMs` 去重。vblank 停摆（显示器休眠/远程桌面）
  由 10Hz 看门狗切回 Hub 内部 Timer。
- 每个分发帧都允许 repaint；**不再有模块级硬编码节流**。负载上限统一由用户的 FPS 按钮（封顶语义）控制。
- 掉帧可观测性：FPS 标签统计 GL 实际出帧数（§4.3），掉一帧就能看到 119/120 而不是自欺的"120"。
  注意：若显示器物理刷新率低于上限（如 60Hz 屏设 120fps），标签会如实显示 60 —— 旧版显示的是
  "分发次数"（虚高 ~100），新版显示真实出帧。

**帧率无关动画（[FramePacing.h](/I:/Y2KMeter/source/ui/FramePacing.h)）**
- 所有"每帧系数"按 **120Hz 标定**（= 旧版默认分发率，换算后 120Hz 下观感与旧版一致），
  用 `alphaForDt / stepForDt / framesToSec` 按 `frame.dtSec` 换算。已覆盖：Dynamics（平滑/峰值保持/
  Crest 历史带）、Loudness、Phase、Spectrum（曲线平滑）、FineSplit 全族
  （LUFS/TruePeak/PhaseBalance/DynamicsMeters/DR 的平滑、闪烁、心跳相位、TP 保持）、
  StereoField（残影衰减）、DynamicsCrest（历史带按 30 样本/秒时间推进，修复 120Hz 下
  "20s 跨度实际只有 5 秒"的旧 bug）。
- VuMeter 由自有 60Hz Timer 驱动改为 **onFrame 驱动弹道 + repaint**（可达 120fps），
  Timer 降级为 10Hz 兜底（onFrame 断流 >100ms 时主动拉最新帧）。

**模块级开销削减**
- `SpectrumModule`：旧"每帧新建整张 ARGB Image → 软件光栅化全部内容 → 整图写入纹理"的缓存
  改为**静态层缓存**（底衬/网格/坐标文字，按物理像素渲染，尺寸/DPI/主题色变化才重建，GL 复用纹理）
  + 曲线每帧直接画。
- `DynamicsCrestModule`：历史曲线 Path 抽稀到绘图区像素宽度（1050 点 → ~几百点），
  Path 复用成员缓冲，填充路径直接 `fill = p` 复用。
- `renderOpenGL`（Editor）：Milkdrop 静音 PCM 用静态只读数组（免 120Hz 下每帧 16KB 堆分配清零），
  组件树遍历的 `std::function` 递归改泛型递归 lambda（免类型擦除/堆分配）。
- FrameSnapshot 组装走复用池 + 成员 scratch vector，fanout 零分配。

**保留的既有优化（仍然有效）**
- 模块**按需计算**：`hub.retain(Kind)` / `release(Kind)` 引用计数为 0 时 `pushStereo` 跳过对应分析。
- `AnalysisActive`：宿主折叠/隐藏时跳过整段分析。
- 各模块静态层/离屏 Image 缓存：Loudness、Oscilloscope、Spectrogram、Spectrogram3D（P2/P3）等。
- Spectrogram3D `magToIdx` LUT、`depthPalettes` 预计算、`cached3DImage.clear()` 复用。

**60Hz 帧节奏、ToyBox GPU 化与启动顺滑度（v3.5.0 专项轮）**
- **60Hz 稳态锁帧**：JUCE 补丁 **0010**（Windows 外部 VBlank 帧合并、跳过受控非连续上下文 2ms 固定 sleep、独立 `RenderThread` 隔离浮窗/MilkDrop VSync、`renderOpenGLPostComponentBuffer()` 锁外后合成钩子）+ `VBlankPacer.h`（1ms 抖动容差相位累加），彻底消除 60Hz 屏 VSync 量化掉帧（4K@60Hz 实测 399 颗活跃 emoji 稳锁 `60.0/s`、`degraded=0`）。
- **ToyBox GPU 批渲染与零主线程预烘**：`GlToyRenderer` 单次 draw call 替代 `ToyOverlay` 软件重绘（4K@400 emoji `0.024ms` GPU / `0.030ms` CPU）；`EmojiAtlas::PrebakeWorker`（低优先级后台线程 + 3 套复用 D2D/WIC 靶）将 291 字形预烘从 `1250ms` 压至 `402ms` 且主线程阻塞 `0ms`。
- **启动关键路径去阻塞**：MilkDrop 9,921 预设改后台异步扫描 + `<0.5ms` 首帧快速加载 + `MilkdropPresetIndex.h` 索引对账 + 无嵌入模块时懒初始化 `projectM` + 嵌入态跳过 30Hz 无效 `repaint()`；`sCachedLogo` 静态预缩至 `1280px`；`ModuleWorkspace` 懒建 `PalettePanel` + `BitmapData` 画布点阵 + `LayoutChangeCoalescer` 200ms 合并；`VirtuPetModule::ScopedDeferInitialRoleLoad` 单次解码；`SystemMonitorModule` 首帧 snap；`TelemetryClient` 后台化采集 + Standalone `t=5s` 去重。
- **多风格 GL 图元与示波器提速**：`OscilloscopeGeom.h`（保峰亚像素抽稀 + 零三角法向二分弧 + 单次预计算复用 scratch）、`GlDirectModule.cpp` 零三角 LUT/二分图元、`GlDirectRenderer.h` 4KB 桶 VBO `GL_STREAM_DRAW` orphaning、`OscilloscopeModule`/`StereoFieldModule` `requestGlFrameOnly()` 与 `OscilloscopeSync` 追帧 `<=2` 次上限，4 示波器霓虹赛博 CPU 降载 **5.7×–8.4×**、VBO 带宽减半。

**已知边界（后续可继续优化）**
- 补丁 0006 + 0010 已将 projectM 预渲染/预设切换与 ToyBox GPU 批渲染迁出 `MessageManager::Lock`，主线程仅在组件层脏区光栅化与 `GlDirectModule` 快照拷贝时持锁；JUCE 2D 路径/描边在 CPU 软件光栅化，复杂动态 Path 仍是组件重绘成本主体。

**组件层（v3.4.3 mac 性能轮）**
- 认清了一条容易被忽略的成本：JUCE 组件层是**按脏区重画区域内的所有组件**，不是"只画发起 repaint 的那个模块"。密排全屏布局里，低频模块叠在每帧刷新的模块上就会每帧整块重画。对策（详见 [docs/rendering-gl.md](docs/rendering-gl.md) §1.1）：
  - `y2k::ui::setGlSafeImageCache()`：低频组件（电脑状态 / 小工具 / 悬停提示）整组件位图缓存；
  - 静态文字位图 `PinkXP::drawCachedText`（设备分辨率、单次 blit）、自适应字号结果缓存；
  - `chromeFrame` 的 1px 外框用 4 次 `fillRect`（`drawRect` 在 GL 下走 EdgeTable + 裁剪求交）；
  - JUCE 补丁 0007：渐变颜色表纹理按停靠点复用并跨帧保留（新皮肤大量使用渐变）；
  - JUCE 补丁 0008：Milkdrop 的显式出帧请求也参与"按显示器刷新合并"，避免 60Hz 屏跑 ~80fps；
  - `PinkXP::interpolateOkLab` 快速路径：两端颜色 OKLab 结果线程本地缓存 + 输出 linear→sRGB8 查表（与原公式逐值一致，实测 200 万组随机色 0 差异）。

### 6.7 编译期宏
| 宏 | 默认值 | 作用 |
| --- | --- | --- |
| `Y2K_ENABLE_PERF_COUNTERS` | 0（发布） | 关闭性能计数系统；`ScopedPerfTimer` / `recordEvent` 变 no-op |
| `JUCE_USE_CUSTOM_PLUGIN_STANDALONE_APP` | 1 | 关闭 JUCE 内建 StandaloneFilterApp，改用 `Y2KStandaloneApp` |
| `JUCE_PLUGINHOST_ARA` / `JUCE_PLUGINHOST_LV2` | 0 | 关闭 ARA/LV2 宿主集成，减小二进制 |
| `JUCE_VST3_CAN_REPLACE_VST2` | 0 | 不做 VST2 兼容 |
| `Y2K_ENABLE_LTO` | ON | Release 启用 LTO/IPO |
| `Y2K_PGO_MODE` | OFF | 可切 GENERATE / USE 做 PGO |

### 6.8 版本号 / Bundle ID 一致性
- CMake 里 `project(Y2Kmeter VERSION x.y.z)` 与 `juce_add_plugin(... VERSION x.y.z)`（[CMakeLists.txt](/I:/Y2KMeter/CMakeLists.txt) 共 3 处 `VERSION`，当前 `3.9.1`）**必须一致**，任何版本号变更都要同步 [Y2Kmeter_installer.iss](/I:/Y2KMeter/Y2Kmeter_installer.iss) 里的版本字段，**同时**修改 [PluginEditor.cpp](/I:/Y2KMeter/PluginEditor.cpp) 里 3 处 `"vx.y.z"` 字面量（`getStringWidth` 一处，含 debug/正式两变体；`versionText` 两处）、[WinampSkinMuseum.cpp](/I:/Y2KMeter/source/ui/modules/winamp/WinampSkinMuseum.cpp) / [WinampMediaSources.cpp](/I:/Y2KMeter/source/ui/modules/winamp/WinampMediaSources.cpp) 中的 `User-Agent: Y2Kmeter/x.y.z`，以及 [README.md](/I:/Y2KMeter/README.md) 的版本徽章。
- `BUNDLE_ID = cn.iisaacbeats.Y2Kmeter` **不要改**，改了会导致所有用户 DAW 里的插件实例丢失识别。

### 6.9 VirtuPet 资源约定
- 精灵图目录：[assets/VirtuPet/](/I:/Y2KMeter/assets/VirtuPet)
  - `role/` 原始角色大图（20 只）
  - `role_cut_by_xlsx_40x40/{RoleName}/` 每只角色 33 个动作切图（40×40 像素）
  - `egg/` + `egg_38x38/` 8 款蛋（4 帧孵化动画）
- 运行时通过 `VirtuPetModule::findVirtuPetSubDir` 定位，优先 macOS bundle → 兜底源仓库路径。

### 6.10 存在但已废弃/预留的符号
- `SpectrumOverviewModule_REMOVED`：空壳，**不要引用**。
- `UiFrameClock`：源码已入库但当前**未强制接线**（模块仍走 `AnalyserHub::FrameDispatcher`）。作为后续统一节拍器的迁移目标存在。

---

## 7. 常见修改场景速查

| 场景 | 首选修改点 |
| --- | --- |
| 新增一种分析计算 | `AnalyserHub` 里加 `Kind`、加 pushStereo 分支、加 FrameSnapshot 字段 |
| 新增一个模块类型 | 1) `ModuleWorkspace.h` 的 `ModuleType` 枚举扩展；2) `moduleTypeToString`/`stringToModuleType`（含向后兼容旧字符串→新类型映射）；3) `getModuleDisplayName`；4) `PluginEditor.cpp` 的 `createModule` 工厂加 case + `availableTypes` 补录；5) `PerformanceCounterSystem.cpp` 的 `moduleTypeNameById` 追加条目（ID 按枚举序数编排）；6) `CMakeLists.txt` 加新 `.h/.cpp`；7) `PROJECT_OVERVIEW.md` 同步更新。**若删除旧类型，参见 [docs/analysis-modules.md](docs/analysis-modules.md)「新模块注册清单」** |
| 给模块加/改参数（控制面板） | 覆写 `buildParamDefs / getParamValue / setParamValue`，存档读写用"缺键不覆盖"，默认值 = 旧外观；`ParamDef.id` 即存档键不能改名；文案补 `i18n/zh-CN.lang`。步骤见 [docs/analysis-modules.md](docs/analysis-modules.md) §7.11 |
| 合并 / 退役一个模块类型 | `ModuleType` 枚举保留不删；`ModuleWorkspace.cpp` 的 `isRetiredModuleType` + `resolveRetiredModuleType` 登记"旧类型 → 存活类型 + 外观种子"；从 `availableTypes` 移除。预设表无需改，都经 `createModule` |
| 改频率轴刻度 | `source/analysis/FreqScale.h`（唯一事实来源）；Hub 取样函数 `scale` 参数 + UI 坐标换算要同步 |
| 加一个主题 | `PinkXPStyle.h` `ThemeId` 加枚举；`PinkXPStyle.cpp` `getAllThemes()` 追加 `Theme` 结构；`ThemeSwatchBar` 会自动展现（宽度不足时按 `visiblePresetCount/visibleUserCount` 自动少显示几个色票，**不要**改成横向滚动挤掉 SKIN 按钮） |
| 底部主题栏（`ThemeSwatchBar`）加控件 | 宽度优先级是 SKIN > "+" > "我的主题" > 预设色票，右侧还有 `kBarRightPad` 内边距。新控件必须并入 `reservedTailWidth()` 一起算，否则窄窗口下会被右侧控制区挡住（v3.4.3 bug1） |
| 调整全屏磁贴预设（13/14） | `PluginEditor.cpp` 的 `kFull*Tiles` 表（参考画布 2560×1328，自动归一化到实际 canvas）+ `applyFullScreenTilePreset()`（mac 会 `setFullScreen(true)` 并锁死 resizeLimits）。**切到非全屏预设时必须先退出原生全屏**（`applyLayoutPreset` 已处理，见 bug4），任何新的"改窗口尺寸"入口都要先放开 resizeLimits；启动恢复全程由 `beginStartupWindowRestore()`/`endStartupWindowRestore()` 保护 |
| 改底部右侧控制栏布局/折叠优先级 | `ModuleWorkspace.cpp` `resized()` 与 `relayoutToolbarOnly()`（优先级 L→R：`FFT | 增益 | FPS | 网格 | 吸附/载入/保存/布局预设 | 语言 | 音源 | 隐藏`，`toolbarDividerXs`/`overflowDividerXs` 对称 `5|2|5` 分隔符）；非几何刷新必须走 `relayoutToolbarOnly()` |
| 调示波器波形音高同步 / 抗闪折线 | 同步引擎 `source/analysis/OscilloscopeSync.h`（256 步进 4096 FFT + McLeod NSDF + 过零锁定 + 4 周期折叠）；绘制 `OscilloscopeModule.cpp`（`buildWaveSamplePoints` + `appendCapsulePolylineGl`）与 `GlDirectModule.cpp`（`appendStyledPolyline` 急弯圆帽） |
| 改 Standalone 系统托盘 / 单实例唤醒 | `source/standalone/Y2KTrayController.h` + `Y2KStandaloneApp.cpp`（`ui.minimizeToTray`/`ui.closeToTray`/`ui.trayHintShown`、脱离浮窗隔离、0 浮窗待机、`--y2k-restart-wait`）+ macOS `MacAppLifecycle.h/.mm` |
| 加一种视觉风格（Skin） | `PinkXPStyle.h` `SkinId` 末尾追加；`getAllSkins()` / `skinFromInt()` 追加；在 §4.6 列出的分派点（含 GL `appendSunkenFrame`）各补一个分支；`skinFontSpec` 补字体；显示名进 `i18n/zh-CN.lang`；SKIN 菜单自动列出 |
| 让模块支持绿幕 | 覆写 `getChromaKeyCanvas()` 返回数据画布；画布背景（CPU `drawBackground` + GL `appendSunkenFrame` 已自动）画纯绿，网格 / 刻度 / 图例在 `PinkXP::isChromaKeySkin()` 下跳过；静态层缓存键并入风格 |
| 换字体 | `CMakeLists.txt` 的 `Y2KM_FONT_EN_SRC` / `Y2KM_SKIN_FONT_FILES`；`PinkXP::skinFontSpec` / `chooseActiveFont` |
| 调文本 / 图标的垂直位置、字号上限 | `PinkXP::FontOptics`（`getFontOptics` / `opticalNudge` / `fitFontToHeight`，`PinkXPStyle.cpp`）：所有控件内单行文字按"字形带"光学居中（拉丁字体对齐像素复古基准、CJK 字体精确居中），图标字符用 `SymbolGlyphs::drawIconGlyph`（墨迹包围盒居中） |
| 自定义主题持久化 | 保存：`Y2KStandaloneApp::saveUiAndAudioState()` 写 `ui.customPrimary`/`ui.customSecondary`；加载：`initialise()` 1.15) 分支检测 `ThemeId::custom` → 读回 `Colour::fromString()` → `applyCustomTheme()` |
| 修改音频前置增益范围 | `PluginProcessor.cpp` 的 `clampGainDb`（当前 -10..+36 dB）+ `ModuleWorkspace` 里 gainSlider 的 setRange |
| 调 FPS 分档策略 | [PluginEditor.cpp](/I:/Y2KMeter/PluginEditor.cpp) 的 `applyAdaptiveFrameRate` |
| 改布局持久化 XML 结构 | `Y2KmeterAudioProcessor::getStateInformation` + `ModuleWorkspace::saveLayoutTree/loadLayoutFromTree` |
| Standalone 启动时初始化 | [Y2KStandaloneApp.cpp](/I:/Y2KMeter/source/standalone/Y2KStandaloneApp.cpp) 的 `initialise()`（1.15) 主题恢复 / 恢复 FPS / 恢复 Loopback 选择等散落于此）|
| Auto-Hide 智能隐藏调试 | 状态机在 [`PluginEditor.cpp`](/I:/Y2KMeter/PluginEditor.cpp) 的 `onChromeVisibleChanged` 回调；鼠标事件转发在 [`ModuleWorkspace.cpp`](/I:/Y2KMeter/source/ui/ModuleWorkspace.cpp) 的 `mouseMove`/`mouseExit`。UI 层级架构与 auto-hide 关键机制见 [docs/window-layout.md](docs/window-layout.md) |

---

## 8. 附：目录树（简化版）

```
Y2Kmeter/
├── CMakeLists.txt                 ─ 主构建脚本（版本号 / JUCE 引入 / 平台条件源 / LTO/PGO）
├── CMakePresets.json              ─ CMake 预设集合
├── PluginProcessor.h/.cpp         ─ 顶层 AudioProcessor（AnalyserHub + 状态持久化）
├── PluginEditor.h/.cpp            ─ 顶层 Editor（Pink XP 外壳 + 自画标题栏 + GL 合成）
├── Y2Kmeter_installer.iss         ─ Windows Inno Setup 安装器（diag / diagrel 为 #include 变体）
├── build_installer.bat            ─ Release 打包脚本（诊断包 build_installer_diag.bat）
├── build_macos_installer.sh       ─ macOS 打包脚本
├── README.md / PROJECT_OVERVIEW.md / STEAM_OVERVIEW.md / LICENSE / docs/（AI 开发须知知识库）
├── assets/                        ─ 图标 / VirtuPet 精灵图 / Milkdrop 预设（9000+）
├── ttf/                           ─ 打包用像素字体（Silkscreen）
├── i18n/                          ─ 语言包（*.lang，中英文）
├── scripts/                       ─ macOS 图标流水线等辅助脚本
├── tests/                         ─ 单元测试与离线基准（RealFft / Tempo / Key / Palette / Toy / Param / perf_pacing / toybox_bench）
├── third_party/                   ─ vendored JUCE 8.0.12 + juce_patches/（本地补丁 0001~0010）
└── source/
    ├── Y2KLogging.h               ─ 编译期日志开关宏 Y2K_LOG（§1.4）
    ├── analysis/                  ─ AnalyserHub + 6 路分析器 + OscilloscopeSync + music/（BPM / 调性）
    ├── system/                    ─ v3.3 电脑状态采样（SystemStats：只读 OS 公开计数器，不含驱动）
    ├── ui/                        ─ ModuleWorkspace / ModulePanel / PinkXPStyle / UiFrameClock / HoverHelp / UiPrefs
    │   ├── modules/               ─ 各分析模块 UI（含 Milkdrop / VirtuPet / TempoKey / Recorder / StereoField / StereoMap）
    │   ├── palette/               ─ 调色板重构（OkLch / ThemeSpec / PaletteGenerator / ThemeLibrary / PalettePanel）
    │   └── toys/                  ─ Toybox 玩具盒互动系统
    ├── standalone/                ─ Y2KStandaloneApp + Y2KTrayController + MacAppLifecycle + WASAPI / ScreenCaptureKit 音频读取
    ├── i18n/                      ─ 国际化运行时（Localisation / tr / trf）
    ├── diag/                      ─ 运行时诊断日志 Y2KDiagLog（§1.5）
    ├── network/                   ─ 更新检查 / 环境统计
    ├── steam/                     ─ Steam 集成（成就 / 云存档，见 STEAM_OVERVIEW.md）
    └── perf/                      ─ 性能计数系统（发布版关闭）
```

---

