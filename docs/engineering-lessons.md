# 通用工程教训（跨主题）

> 这些是从多轮开发中反复出现、跨模块通用、且对未来改动仍有指导意义的规则。

## 1. Debug 与断言

- **`jassert` 只在 Debug 生效**（Release 里 `jassertfalse` 是 no-op）。"Release 正常、Debug 启动 int3 崩溃"是典型"假冒的正常"—— 一定要偶尔跑 Debug 暴露逻辑错误。
- 遇"Debug 启动就 int3、Release 正常"，第一反应是 grep JUCE 源码那一行的 `jassert`（多是"字段互斥/边界"没满足）。

## 2. 资源与初始化

- **资源"存在 ≠ 有效"**：判空要基于内容有效性（子文件数、扩展名匹配），不是目录存在性。旧版本残留空目录会屏蔽新内置资源（升级软件后 `%APPDATA%\Y2Kmeter\` 残留空目录同样翻车）。
- **共享大资源 seed 一次到 AppData**：三端（Standalone/VST3/AU）读共享 AppData；只装插件不装主程序时资源不会自动 seed（需文档/installer 提示）。**macOS 路径陷阱**：JUCE `userApplicationDataDirectory` 在 macOS 返回 `~/Library` 而非 `~/Library/Application Support`，必须显式拼入 `Application Support/Y2Kmeter`（与 `ThemeLibrary`/`UiPrefs`/`MilkdropModule` 对齐），对历史 `~/Library/Y2Kmeter/` 保留兜底读取或一次性无损迁移。
- **磁盘 IO / 扫盘与启动关键路径解耦**：无 GL 依赖的 9,000+ 文件遍历既不能塞进 `newOpenGLContextCreated`（阻塞首帧 GL），也不宜同步阻塞主线程构造 —— 应拆为**后台线程异步扫描 + `<0.5ms` 单步首帧快速路径 + 纯 C++ 索引对账**（见 `MilkdropPresetIndex.h` 与 `rendering-gl.md` §3）；`SystemMonitorModule` 首帧采样应直接 snap `shown = target`，消除启动瞬间的 15 帧 20Hz 缓动重绘爆发。
- **Win32 COM 后台工作线程退出铁律（`EmojiAtlas::PrebakeWorker`）**：工作线程以 `CoInitializeEx(nullptr, COINIT_MULTITHREADED)` 初始化，仅在返回 `S_OK` / `S_FALSE` 时标记需反初始化（`RPC_E_CHANGED_MODE` 绝不调 `CoUninitialize`）；**所有 `ComPtr`（D2D/DWrite/WIC 工厂、RenderTarget、Brush、Bitmap）必须在 `CoUninitialize()` 之前显式 `.Reset()` 释放**；且**严禁在消息线程（UI 线程）上调用 `CoUninitialize()`**。
- **遥测采集与工作线程收尾（`TelemetryClient` / `PluginProcessor`）**：`SendStartupPing` 在 UI 线程仅拍轻量快照（`clientId` / `hostName` / 显示器分辨率），所有 `SystemStats` OS/CPU/RAM/locale/timezone 查询与 `JSON::toString` + HTTP POST 全部下沉至常驻 `workerThread_`；析构停线程前**必须持 `queueMutex_` 置 `stopWorker_ = true`** 再 `notify_all()`，杜绝条件变量 lost-wakeup 退出死锁；`PluginProcessor` 里的 `t=5s` 遥测定时器必须以 `wrapperType != wrapperType_Standalone` 守卫，避免 Standalone 与 `Y2KStandaloneApp` 重复触发。
- **空资源就地兜底**：热路径依赖资源数组的随机访问先判空返回默认，不崩（用户宁看"不动的宠物"也不要"打开就崩"）。

## 3. 模块排他与状态

- **模块排他性判断要含脱离态缓存**：模块脱离后从 `modules` 数组移入 floatingCache，判断"是否已存在某类模块"必须同时看两个来源，否则单例资源（GL context/dylib handle）打架。
- 状态位变更需同步 UI：关键 flag 的 setter 应同时刷新依赖它的 UI 文案（`setChromeVisible` 的 early return 会吞掉文案刷新）。

## 4. 事件驱动与线程

- **事件驱动不可靠时加兜底**：mouseEnter/Exit 可能因焦点切换/多屏/DPI 变化丢失，叠加 timer 轮询、多层订阅。
- **异步事件需要计时器窗口保护**：`setBounds()` 产生的异步 WM_SIZE/mouse 事件在回调返回后才抵达，同步 `bool` 挡不住，用计数器 + timer 递减覆盖窗口期。
- **浮动态（pop-out）模块 GL 化与软件回退限流（v3.5.0 更新）**：v3.5.0 起非 MilkDrop 浮动态模块均托管独立 `OpenGLContext` + `GlDirectRenderer`（`floatingGlHosted_ == true`），不限流且外观/帧率与嵌入态完全统一；仅当 GL 不可用退回消息线程软件光栅化时，`ModulePanel::repaintFrameContent / repaintHover` 仍保持 30Hz 限流以防高频鼠标拖拽打满消息线程。新写跟随鼠标的绘制仍应统一走 `repaintHover()` 而非直接 `repaint()`。
- **绝不在正在执行的 `std::function` 回调里自覆写该回调或同步销毁顶层窗口（v3.5.0）**：如果 `panel->onPopOutClicked()` 或 `window->onDock_()` 内部立刻重新赋值同一 `std::function` 或 `erase` 销毁窗口，小对象优化（SBO）缓冲会被当场覆盖，回调返回析构局部捕获即触发 UAF / `0xc0000409 / abort()`；同时在 `WM_LBUTTONUP` 栈帧内同步销毁当前 `HWND` 也会让 JUCE `ComponentPeer` 悬空。规范：`mouseUp` / `closeButtonPressed` 先将回调按值拷贝到栈再调用；脱离窗口的停靠/关闭一律通过 `MessageManager::callAsync` + `SafePointer` 延迟到事件返回后执行，且对重复触发保持幂等。
- **跨 GL 上下文模块与离屏位图一律 `SoftwareImageType`（v3.5.0）**：模块脱离/停靠会在 Editor 与 `FloatingModuleWindow` 两个独立 `OpenGLContext` 间迁移，`OpenGLImageType` 持有裸 `OpenGLContext*`，跨上下文析构或读写必炸；同时 Windows 省略图像类型可能隐式拉起 Direct2D/COM。所有离屏缓存与静态图片（含 `sCachedLogo`、`desktopCacheImage`、`getSharedDesktopTexture` 及各模块静态层）一律显式传 `juce::SoftwareImageType{}`。
- **跨线程管理可重启 `std::thread` 必须配专属生命周期锁**：`start*Async` / `stop*` 若在解锁 `join()` 后再重新加锁赋值，并发调用会向仍 `joinable()` 的 `std::thread` 做 move-assign 触发无条件 `std::terminate()`。做法：用一把 **worker 线程自身永不获取**的 `*_lifecycle_mutex_` 串行化全部启/停/同步重扫，持锁 `join()`（绝无死锁），并在同一锁内校验原子 `shutdown` 标志再建线程（见 `PluginEditor.cpp` `milkdrop_scan_lifecycle_mutex_`）。
- **高频交互零同步 XML 序列化（`LayoutChangeCoalescer`）**：`mouseDown` / 置顶 / 连续点击路径禁止同步触发全工作区布局 XML 序列化；统一由 `LayoutChangeCoalescer` 合并延迟（200ms 节流，退出/宿主持久化前 `flushPendingLayoutChange()` 立即落盘），实测 25 模块点击延迟从 `5.26ms` 降至 `0.00ms`。
- **多 pass 皮肤（Neon Cyber / CRT）热路径禁逐点三角函数与重复堆分配**：3-pass 发光/主线/高光芯会把单次构图开销放大 3×；所有 GL 几何构建须预计算切/法向与零三角二分弧或 LUT、复用成员 scratch 缓冲并一次性 `snap->vertices.reserve(...)`；仅动态 GL 刷新的模块优先走 `overlayDirty || !requestGlFrameOnly()` 避免 60Hz 盲目软件 `CachedImage` 重绘（见 `rendering-gl.md` §1.2.1）。
- **防止追帧分析正反馈雪崩（`OscilloscopeSync::pushStereo`）**：帧耗时偶发拉长导致单次喂入大块样本（如 40ms = 2048 samples）时，必须无损写满环形样本缓冲，同时将单次 `pushStereo()` 触发的 `syncUpdate()`（4096 点 FFT）上限钳制在 **`<= 2` 次**（倒数第二 hop + 末 hop，保持 `pendingPeriodHits >= 2` 音高锁存），防止 8× FFT 追帧风暴把掉帧拖成恶性循环。
- **JUCE `CachedImageList` 指针标识、`>2Mpx` 整组件缓存与 `lowResamplingQuality` 铁律（v3.5.2）**：① `OpenGLGraphicsContext::CachedImageList` 严格按 `ImagePixelData*` 指针查表，`getClippedImage()` 每次返回新 `SubsectionPixelData` 会导致 100% 缓存击穿；② 超过 `200 万`物理像素的整组件缓存（如 4K `32MB`）只要局部脏就会触发整图 `malloc` + CPU Y-flip + `glTexImage2D`，须自动旁路直绘 GPU FBO 并由模块自持 GPU 常驻分层缓存 + 互不相交单卡 `repaint(r)`；③ `1.5×` DPI 下按 `1/scale` 缩放贴图必须设 `Graphics::lowResamplingQuality`，否则奇数坐标静默退化 10× 慢双线性路径；④ 动态数字读数不得灌入全局 `PinkXP::staticTextCache()`（防每 3–5s 打满 1024 上限清空全应用缓存），应走模块本地 `SoftwareImageType` 缓存且节流条件必须用 `&&` 而非 `||`；⑤ 叠在活跃模块上的非不透明拼豆/贴图浮层必须预烘焙物理缓存 + `clipBounds` 裁剪，严禁每帧逐元素 `Path` 光栅化锁死 `MessageManager::Lock`。
- **安装/卸载前强制退出托盘常驻进程（v3.5.2）**：软件支持收起系统托盘与关闭确认弹窗，会拦截 Inno Setup Restart Manager 的 `WM_CLOSE` 导致升级报文件占用；`Y2Kmeter_installer.iss` 在 `PrepareToInstall` / `ssInstall` / `usUninstall` 中统一用 `{sys}\tasklist.exe` + `{sys}\find.exe` + `{sys}\taskkill.exe /F /T` 精确清进程并等待 400ms 释放 DLL 句柄（macOS `build_macos_installer.sh` `preinstall` 对应 `osascript` → `pkill` 轮询 → 超时 `pkill -9`）。
- **非几何工具栏刷新与启动恢复严禁提前夹紧模块（v3.5.0 补充）**：字体异步加载、语言切换、音源列表更新等非几何刷新必须走 `ModuleWorkspace::relayoutToolbarOnly()` 而非整窗 `resized()`；Standalone 启动恢复窗口/全屏/chrome 期间必须用 `beginStartupWindowRestore()` / `endStartupWindowRestore()`（`startupRestorePending_`）保护窗口，防止半成品尺寸把全屏布局永久挤压到左上角。
- **macOS 采集器停机同步排空原则（`MacDesktopAudioCapture`）**：切换音源或停机时必须先 `stop()` 再清空 `onAudio = {}`，且 `stopCapture()` 内须经 `dispatch_sync`（配合 `dispatch_queue_set_specific` 检测防同队列自死锁）同步排空采样串行队列，杜绝已在途采样回调与清空 `onAudio` 产生并发 UAF。
- **macOS `NSApplicationDelegate` 动态追加方法须重设 delegate**：AppKit 在 `[NSApp setDelegate:]` 时缓存响应的 selector 位图，`class_addMethod` 追加 `applicationShouldHandleReopen:hasVisibleWindows:` 后必须执行 `[NSApp setDelegate:nil]; [NSApp setDelegate:delegate];` 刷新缓存（见 `MacAppLifecycle_mac.mm`）。
- **系统托盘双击防抖与销毁顺序（`Y2KTrayController`）**：Windows 双击托盘图标会先发 `WM_LBUTTONDOWN` 再发 `WM_LBUTTONDBLCLK`，需 600ms 防抖防止刚唤醒又被藏回；托盘控制器必须在 `Y2KStandaloneApp::shutdown()` 中**最先销毁**，杜绝退出后托盘残留幽灵图标；脱离态浮动模块（`floatingWindows_`）严格隔离于托盘管线之外。
- **不要给非平凡 UI 状态切换函数标注 `noexcept`**：`ModulePanel::setFloating` / `GlDirectModuleBase::setFloating` 等方法涉及组件状态/回调/资源切换，标记 `noexcept` 会让任何异常瞬间升级为 `std::terminate() → abort()`（无法被诊断层捕获）。
- **节流必须带"最后一帧补齐"**：只按时间窗口丢弃重绘，拖拽停下的瞬间会丢掉最后一次事件，UI 定格在上一帧位置（悬停十字线尤其明显）。做法是累积区域 + 一次 `juce::Timer::callAfterDelay` 补发（见 `ModulePanel::repaintHover`）。
- **头文件合并避免 MSVC include-guard 串扰**：多类合并到同一头（`AnalyserHub.h`、`ModuleWorkspace.h`），不要拆散（详见 PROJECT_OVERVIEW.md §6.1）。
- **音频线程约束**：`pushStereo`/`processBlock`/`registerLoopbackRenderTime` 必须无锁/无堆分配/无系统调用（详见 PROJECT_OVERVIEW.md §6.3）。
- **JUCE 8 Windows 标准鼠标光标隐式 Direct2D 陷阱（v3.6.0，补丁 0011）**：JUCE 8 的 `MouseCursor::DraggingHandCursor` / `CopyingCursor` 在 Windows 上通过默认 `ImageFileFormat::loadFrom` 解码内置 PNG，只要模块构造期调用 `setMouseCursor(DraggingHandCursor)` 就会隐式拉起 Direct2D/D3D11/DXGI 工厂，实测首次加模块卡顿 **`1,608 ms`**、后续每次再加卡顿 **`193 ms`**（并伴随 AMD `atidxx64.dll` 卸载死锁风险）。补丁 `0011-win-software-standard-cursors.patch` 改为直接解码进 `SoftwareImageType()`，模块构造降至 **`0.20–0.74 ms`**。
- **调色板缓存防 IEEE-754 哈希碰撞与逐像素 WCAG 抖动（v3.6.0）**：`ModulePalette.cpp` 用 `static_cast<uint64_t>(minContrast * 100.0f)` 或浅 XOR 拼键极易在高对比度双色交替调用下反复击穿缓存（每击穿一次触发 24 步 OKLCH/WCAG 迭代搜索）；应统一对浮点参数做明确量化 + SplitMix64 雪崩混合与 32–64 槽缓存，并在渲染热路径（如 `WovenScopeModule` 浅色主题、`WaveformModule` DualAccent、`StereoMapModule::makeSideRamp`）将结果预烘焙进 per-generation LUT。
- **重分析 DSP 严禁留在 UI 线程，MP3/MediaFoundation 禁止同步全文件扫描（v3.6.0）**：
  - `HarmonicPitchEngine` 改用 N/2 实数 FFT + $O(N \log N)$ FFT 自相关 YIN（替代 190 万次暴力循环，单帧 `1.085ms → 0.206ms`），并由 `HarmonicRollModule` 懒启动后台 `AsyncAnalysisWorker` 线程使 UI 线程 DSP 归零（`0.00ms`）；
  - `WinampAudioEngine` 的 `MediaFoundationAudioFormat` 改为首次解码 M4A/AAC/WMA 时才懒加载 `mfplat.dll` / `MFStartup()`；`tryProbeAudioFile()` 对 `.mp3` 走两帧连续同步校验 + Xing/Info/VBRI/CBR 头部快探测 + 64 槽进程级 `(path, size, mtime)` 探测缓存，彻底规避 JUCE `MP3AudioFormat::createReaderFor` 同步全文件扫帧阻塞 UI 线程（单首 8MB MP3 曾卡 75ms）。
- **高频滚轮缩放与配置落盘必须防抖合并（v3.6.0）**：`ModuleWorkspace` 的 `Ctrl+滚轮` 缩放走 250ms `WheelResizeUndoTimer` 合并撤销快照（且 `canUndo()` / `getUndoDepth()` 感知待提交态、`undo()`/`redo()`/事务切换前立即 flush），`WinampModule` 的 `saveStickyState()` 走 350ms `StickySaveTimer` 合并写盘并在析构前 flush，消除交互期高频 JSON/XML 同步 I/O。

## 5. 全量构建 / 枚举 / 类布局

- 枚举重编号、类布局变更、头文件时间戳未变（git 分支切换）都要求全量构建（详见 build-toolchain.md §5）。

## 6. 版本号同步

- 升版本要同步 CMakeLists（3 处）+ `.iss` + `PluginEditor.cpp`（3 处字面量）+ README 徽章 + 文档（详见 build-toolchain.md §3）。

## 7. 文本与字体

- **JUCE 的 `getBounds()` 是"行框"不是"墨迹"**：`GlyphArrangement::getBoundingBox()` / `PositionedGlyph::getBounds()` 返回 `advance 宽 × (ascent + descent)`。用它做垂直居中等于按行框居中 —— `_` 永远贴底、`*` 永远顶天。要真实墨迹必须 `PositionedGlyph::createPath(path)` 后取 `path.getBounds()`。
- **像素级手调偏移只在"单一字体"前提下成立**：`translate(0, -1)` 这类补偿是按某一套字体调的，换字体/换皮肤就变成新的偏差。跨字体统一走实测字形带（`PinkXP::FontOptics`，见 rendering-gl.md §5）。
- **"默认皮肤零回归"的做法**：把基准字体（Silkscreen）的现行视觉位置当成 0 点，其它字体向它对齐，而不是给所有字体（含默认）重新定一套绝对值。
- **内联 GLSL 着色器保持纯 ASCII**：macOS Apple OpenGL 驱动遇 UTF-8 非 ASCII 注释可导致编译失败，所有内联 shader 源码与注释一律用纯 ASCII 编写。

## 8. Winamp / WMP 自由形态皮肤引擎与 5-Tab 皮肤商店（v3.5.8，94 套 `.wmz` + 45–62 套 `.wsz`/`.zip` 实测沉淀）

### 8.1 图像解码、ZIP 懒索引与目录缓存
- **纯 CPU Windows WIC 解码替代 JUCE 8 Direct2D GPU 阻塞（v3.6.0 统一抽离 `WinWicImageLoader.h`）**：Windows 上 `juce::ImageFileFormat::loadFrom` 会隐式拉起 D2D/GPU 导致每张 PNG 阻塞 ~226ms；`WmpSkin`、`WinampSkin`、`WinampSkinMuseum`、`WorkshopBrowserWindow`、`Y2KPresetPackage` 统一复用 `source/ui/WinWicImageLoader.h` 线程局部纯 CPU `IWICImagingFactory` 直出 `SoftwareImageType`（遵循 §2 绝不在消息线程调 `CoUninitialize()`，尺寸上限 `16384` 兼容超宽精灵条）。
- **WMP 运行时渲染与脚本缓存规范（v3.6.0）**：`WmpSkinRuntime` 内置 512 槽 JS `Function` 编译缓存（`__wmpExecCache` / `__wmpEvalCache`）消除悬停/点击期每事件 `new Function(...)` 重新编译；`applyRawMaskToBuf` 复用成员 `clipBufScratch_` + 预计算 X 查找表 + 4 字节 `PixelARGB` 扫描线循环；前景贴图统一走带源子矩形的 `g.drawImage(...)` 严禁 `getClippedImage()`（防 GL `CachedImageList` 100% 击穿）；`tick()` 严格仅在动画实际推进时返回 `true` 并在 WMP 静止时退回 4Hz 心跳。
- **Winamp 矢量渲染与 30Hz 锁隔离（v3.6.0）**：`WinampVectorRenderer` 按 DPI 物理像素缓存 Main 静态外壳、完整 EQ 面板与完整 Playlist 面板并走 1:1 无缩放 `drawImageAt` 贴图；`WinampModule::timerCallback()` 仅对 Main 动态区执行 `repaint(dirtyRect)`（跳过静态外壳、EQ 面板与秒数未变的 Playlist 时间 LCD），且在 `.wsz` 加载期 `precomputeDerivedFields()` 一次性预烘焙 EQ 渐变色数组与 `76×16` 背景点阵，消除 30Hz 热路径上的数千次 `getPixelAt()` 锁表访问。
- **懒索引 ZIP + 有界 HTTP `206 Range` 远程预览 + 原子磁盘目录缓存**：加载皮肤包时严禁急切全量解压；`WMP Archive` 无现成缩略图时通过有界 `HTTP 206 Range` 仅拉取远端 `.wmz` 尾部 EOCD / Central Directory / `.wms` 与背景图提取预览；目录解析与卡片 `paint()` / `mouseMove()` 严禁逐项调用 `findChildFiles` 或 `existsAsFile()`（曾造成单次 `WMP Archive` 触发 6,600+ 次 Win32 FS 系统调用），统一走后台线程单趟 `buildLocalSkinIndex()` + 预绑定 `localFile`；在线目录落盘至 `<winampSkinsDir>/catalog_cache/*_v1.json`（互斥锁保护 + `.tmp` 原子替换），配合无闪烁静默 SWR（Stale-While-Revalidate）与手动 `Refresh`。

### 8.2 WMP Freeform `.wmz` SDK 关键陷阱（94/94 实机通过）
1. **启动视图与资源解析**：优先按 `<THEME currentViewID="...">` 选初始视图再回退首个 `<view>`；遵循官方 SDK 隐式自动加载 `<wmsBaseName>.js`（当未显式声明 `scriptFile` 时）；XML 属性出现重复 `id=` 时保留**首个非空 ID** 且空属性不得覆盖既有非空属性（`Official_Xbox_MP71`）；内置 `res://wmploc/RT_STRING/#NNNN` 完整映射表消除原始资源串 tooltip。
2. **容器 `zIndex` 与层级合成**：嵌套 `<subview>` 若显式声明 `zIndex < parent.zIndex` 须绘在父背景之下（`Official_Xbox_XP` 表框遮罩）；未蒙版的纯色 `backgroundColor` 须先于 `zIndex < 0` 子元素绘制（`Plus! Professional`）；窗口化 `<playlist>` 提升至无窗口边框贴图之上（`Catwoman`）。
3. **三阶段 `clippingImage` / `clippingColor` 蒙版规则**：显式 `clippingImage` 裁切整个容器（含 `backgroundImage=""` 空底子视图如 `US Navy`）；仅设 `clippingColor` 的混合 32 位 RGBA PNG（如 `Plus! Professional` `vis_mask_w.png`：四角不透明 `#FF00FF` + 中央椭圆原生 PNG `alpha==0` 透视窗）**只能扣掉不透明且命中 `clippingColor` 的像素（`alpha > 16 && colorMatch`）**，必须保留原生 `alpha==0` 窗口让下层 `zIndex < 0` `<effects>` 透出，并在最终合成后对同时命中 `clipKey` 与原图色键的像素收口（修净 `Hexagon` 实白外框且不伤 `Cerulean`）；无窗口 `backgroundColor="none"` 默认继承精确 `#FF00FF`（`tol=0`）色键（显式 `transparencyColor="none"` 除外）。
4. **原生增量锚定（Delta-Anchoring）**：视图先按 `minWidth` / `minHeight` 夹紧，子元素按 `designSize + delta` 响应 `stretch` / `right` / `bottom` / `center` 对齐，禁止直接粗暴拉伸至父容器边缘（否则 9-slice 平铺条被涂抹错位）。
5. **纯 C++ RFC GIF87a/89a 解码**：独立实现完整帧处置（disposal）与调色板，`delayCs <= 1` 钳制至 `20ms` 下限，准确解析 `NETSCAPE2.0` 有限循环 `maxPlays`（单次快门/开场动画播完停在末帧），并驱动悬停按钮 GIF 帧推进。
6. **QuickJS 运行时加固与安全护栏**：UTF-8 O(N) XML 解析；`openView`/`closeView` 走延迟销毁与快照遍历杜绝 `openViews_` 扩容 UAF；预处理重写 JScript 5.5 COM 索引属性赋值（`obj.gainLevels(i) = v` → `obj.gainLevels(i, v)`）；`parseJsBool` 兼容 `"true"`/`"false"` 字符串；补齐隐式 `NewState` 事件参数与 PascalCase 宿主全局别名（`Player`/`Theme`/`View`/`MediaCenter`/`EQ`/`Event`）；配 50ms 执行超时与 2048 次桥接调用熔断器；**`player.controls.play()` 在已处于 `playing` 态时必须 no-op**（根治 `Plus! Plasma Ball` 在 `PlayState_onchange` 里反复重连导致全球电台无限重新缓冲卡顿）；**彻底移除浏览器外链拉起**，所有 `launchURL`/`openURL` 均拦截，仅在用户直接点击时经 `onExternalUrlBlocked` 弹 Y2K 提示条。

### 8.3 经典 Winamp 2.x / `.wsz` 关键陷阱（45–62 套实机验证）
- **`monoster.bmp` 源与屏左右互换**：精灵图内 `STEREO` 在左（`x=0, w=29`）、`MONO` 在右（`x=29, w=27`），但经典主界面落点是 **`MONO` 在左 `(212, 41)`、`STEREO` 在右 `(239, 41)`**（内置矢量皮同步对齐）。
- **文本/区域/精灵细节**：`region.txt` 遵循 Win32 `ALTERNATE` 奇偶环绕（`path.setUsingNonZeroWinding(false)`）并跳过退化子多边形；`viscolor.txt`/`pledit.txt`/`region.txt` 统一剥离 UTF-8/UTF-16LE/BE BOM；EQ 曲线取色优先采样 `eqmain.bmp` `(115, 294, 1×19)` 渐变条并垂直桥接防断点；主栏 Shade 与播放列表右下角小时间须避让皮肤烘焙冒号（仅缺失时补绘）并同步响应剩余时间切换；Pling `.zip` 解包按浅层优先跳过 `__MACOSX/._*` 且支持深度 1 嵌套 `.wsz`/`.zip` 自动拆包。
