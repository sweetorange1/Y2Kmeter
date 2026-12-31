# Y2Kmeter 对 JUCE 的本地补丁

项目把 JUCE 8.0.12 直接放在 `third_party/JUCE/` 里提交（vendored，不是 submodule），并在源码上打了下列补丁。补丁已经提交在 `third_party/JUCE/` 中，**正常构建什么都不用做**。本目录额外留一份按编号排列的 diff，用于：

- 升级 / 重新拉取 JUCE 时把补丁重新打上；
- 本地没有 `third_party/JUCE` 时，CMake 会通过 FetchContent 拉原版 8.0.12，并用 `PATCH_COMMAND` 自动打补丁；
- 配置期校验（`Y2KJucePatches.cmake`）：实际使用的 JUCE 缺少任何补丁标记就报错，防止优化静默丢失。确需用原版 JUCE 构建时传 `-DY2K_ALLOW_UNPATCHED_JUCE=ON`，此时只给警告。

补丁基线是原版 JUCE 8.0.12，即提交 `e4bc0b78` 时的 `third_party/JUCE`。在源码中搜索 `Y2Kmeter patch` / `Y2K patch` 可以找到所有改动点。

| 编号 | 文件 | 内容 | 引入版本 |
| --- | --- | --- | --- |
| 0001 | `juce_PopupMenu.h/.cpp` | `PopupMenu::Options::withParentAreaOverride`：菜单可以超出 userArea（AppBar 驻留条上弹出菜单的定位） | v2.8.6 |
| 0002 | `juce_Displays.cpp`、`juce_Windowing_windows.cpp` | 混合 DPI 多屏：显示器表与窗口几何按物理像素判定 | v2.9.9 |
| 0002b | `juce_Displays.h/.cpp`、`juce_PopupMenu.cpp`、`juce_Windowing_windows.cpp` | 补录 `00320ecc` 的原生窗口选屏改动，保证后续菜单及壁纸补丁可以从基线重放。 | v3.5.6 |
| 0003 | `juce_Font.cpp`、`juce_FontOptions.cpp` | Font 比较快速路径：同一共享实例直接判等；`FontOptions::tie()` 改为返回引用 tuple，不再拷贝 String / vector | v3.0.2（mac 性能） |
| 0004 | `juce_OpenGLGraphicsContext.cpp` | mac 下 VBO orphaning（先 `glBufferData(nullptr)` 再 `glBufferSubData`），避免驱动隐式同步卡顿 | v3.0.2（mac 性能） |
| 0005 | `juce_OpenGLContext.h/.cpp` | 新增 `OpenGLContext::setComponentRepaintsPacedToDisplay()`（仅 mac）：组件 repaint 合并到下一个 CVDisplayLink 刷新再出帧。显示器刷新信号超过 100ms 没来时自动退回立即渲染 | v3.0.2（mac 性能） |
| 0006 | `juce_OpenGLContext.h/.cpp`、`juce_OpenGLRenderer.h` | `OpenGLContext::takeRenderStats()`：渲染线程分段耗时（sleep / 锁等待 / renderOpenGL / paintComponent / 合成 / swap / 重绘面积）；`OpenGLRenderer::renderOpenGLPreLock()`（仅 Windows 调用）：在拿消息锁之前执行，Editor 用它在锁外渲染 projectM，让消息线程与 GL 并行 | Win 性能优化 |
| 0007 | `juce_OpenGLGraphicsContext.cpp` | 渐变填充的颜色表纹理按"颜色停靠点"复用，并挂在 OpenGLContext 的关联对象上跨帧保留（原实现每次换填充都重新生成并上传 256×1 纹理，每帧还会删光重建）。全平台生效 | v3.4.x（性能） |
| 0008 | `juce_OpenGLContext.h/.cpp` | 新增 `OpenGLContext::triggerRepaintPacedToDisplay()`：显式出帧请求也走 0005 的按刷新合并（mac）；其它平台等同 `triggerRepaint()`。Milkdrop 嵌入态逐帧出帧请求改用它 | v3.4.x（mac 性能） |
| 0009 | `juce_OpenGL_windows.h` | 像素格式启用 `PFD_SUPPORT_COMPOSITION` 并在 `wglChoosePixelFormatARB` 中优选带 Alpha 位且支持 DWM 合成的格式，支撑 Windows 真透明模式（`BackdropMode::transparent`）硬件 Alpha 合成 | v3.5.0（Win 透明性能） |
| 0010 | `juce_OpenGLRenderer.h`、`juce_OpenGLContext.h/.cpp` | Windows/非 macOS 外部 VBlank 帧合并（`setExternalFramePacing` / `flushPacedRepaint`，含 100ms 看门狗）；独立 `RenderThread` 选项（`setUseDedicatedRenderThread`，消除多窗口 VSync `SwapBuffers` 串行排队）；受控非连续上下文跳过 `renderFrame()` 固定 2ms sleep；组件层合成之后、锁外且 `swap()` 之前新增 `renderOpenGLPostComponentBuffer()` 钩子供 GL 批渲染 ToyBox 使用 | v3.5.0（60Hz 帧节奏与 ToyBox GPU 化） |
| 0011 | `juce_Windowing_windows.cpp` | Windows 下 `DraggingHandCursor` / `CopyingCursor` 直接写入 `SoftwareImageType`（替代 `ImageFileFormat::loadFrom` 隐式构造 `Direct2DImageType`），根治首次建模块 1.6s 与每次建模块/Alt 悬停 193ms 的 Direct2D/D3D11 初始化卡顿及 AMD 卸载风险 | v3.6.0（模块创建与多窗口性能优化） |
| 0012 | `juce_opengl.cpp`、`juce_OpenGL_windows.h`、`juce_OpenGLContext.h/.cpp`、`juce_Windowing_windows.cpp`、`juce_PopupMenu.cpp`、`juce_javascript*` | Windows 零拷贝 `OpenGL → DirectComposition` 预乘透明交换链（`WGL_NV_DX_interop` + `DXGI_ALPHA_MODE_PREMULTIPLIED`）与 `Y2K_DwmAlpha` 零黑底守护；`WS_EX_LAYERED` 软件窗口增量脏矩形重绘；`PopupMenu` 强制软件后端防 Direct2D 闪退；`CachedImage` 生命周期防死锁；QuickJS 动态栈顶/正则回溯超时/64MB 内存上限防护 | v3.6.2（透明高帧率零黑底与跨平台稳定性加固） |
| 0013 | `juce_GraphicsContext.cpp`、`juce_Font.cpp` | `Typeface::clearTypefaceCache()` 递增原子代次 `y2kGlyphArrangementCacheGen` 懒清空 4 个 `GlyphArrangementCache` 单例，根治 JUCE 8 动态切换皮肤/语言后未锁定 `<Sans-Serif>` 字体命中旧字体 glyph ID 导致的全局乱码 | v3.6.3（跨皮肤字体缓存一致性） |
| 0014 | `juce_Windowing_windows.cpp`、`juce_OpenGLContext.cpp` | 混合 DPI 多屏壁纸子窗 `y2kWallpaperMonitorScale` 与 `y2kAnchorMonitorPhysX/Y` 精确绑定 + 外部 `WS_CHILD` 负坐标虚拟桌面客户区换算，消除低分/异构 DPI 副屏进入壁纸模式时 OpenGL 视口仅渲染左下角与跨屏弹窗跳变 | v3.7.3（多屏壁纸与防跨屏加固） |
| 0015 | `juce_Image.h/.cpp`、`juce_OpenGLGraphicsContext.cpp`、`juce_OpenGLContext.h/.cpp`、`juce_OpenGLTexture.cpp`、`juce_OpenGL_windows.h` | `TraitsVAO::isCoreProfile()` 按 `OpenGLContext` 生命周期缓存（消除每帧 13~15 次 `glGetIntegerv` + `glGetError`）；`OverlayShaderProgram` 常驻 quad VAO/VBO 与无 `glGet*`/`glCheckFramebufferStatus` 的 `copyTexture` 合成快路径；`ShaderQuadQueue` 常驻静态 IBO + 流式 VBO 及全平台 VBO orphaning；`CachedImageList` `O(1)` 哈希表（`DummyCriticalSection` + 共享递归 `ImagePixelData::getListenerLock()` + `ThreadSafeListenerList`，杜绝扩容自死锁、多线程 UAF 与多上下文 ABBA 锁反转）+ 单调 `accessCounter` LRU（零系统时钟调用）；`OpenGLTexture::loadImage` 36 MB 封顶 `thread_local` 复用缓冲 + `Image::ARGB` 整行 `memcpy` 翻转；`WinDCompGlPresenter` `glInteropRbo` 首锁单次挂载 + 无交换链 `IDCompositionSurface` 硬件 GPU 合成模式（`setSwapChainFreeCompositionEnabled`，零 `SwapBuffers`/`IDXGISwapChain` 绕过 Steam Overlay 多窗钩子冲突） | v3.7.4（OpenGL 热路径零停顿与 Steam 多窗 GPU 直通） |
| 0016 | `juce_Windowing_windows.cpp`、`juce_Displays.h`、`juce_Component.cpp`、`juce_ComponentDragger.cpp`、`juce_PopupMenu.h/.cpp`、`juce_TooltipWindow.cpp` | 按客户区 DPI 处理跨屏鼠标与拖窗。独立菜单从控件的物理位置选屏并恢复首次 DPI 变化前的预期大小。 | v3.8.0（多屏交互） |
| 0017 | `juce_PopupMenu.cpp` | 内嵌透明菜单使用皮肤自身的轮廓，避免 JUCE 额外绘制矩形黑框。不透明菜单保持原样。 | v3.8.0（液态玻璃） |
| 0018 | events / gui_basics / opengl / graphics / VST3 | 将插件实例的外观上下文传给控件、异步消息和绘制回调。Windows 插件保持宿主接受的物理尺寸，使用 GDI 窗口和软件位图，避免额外 Direct2D 设备释放卡住。 | v3.9.0 |
| 0019 | events / Windows | 精灵房间独立体验版在连续异步回调之间优先取出有限的真实输入、重绘和定时器消息，保留 JUCE 的模态与焦点分发。 | v4.0.0 R13 |

## 升级 JUCE 时

1. 用新版 JUCE 替换 `third_party/JUCE/`。
2. 在新 JUCE 根目录执行（重复执行是安全的，已打过的补丁会跳过）：
   ```sh
   cd third_party/JUCE
   cmake -DPATCH_DIR=../juce_patches -P ../juce_patches/ApplyJucePatches.cmake
   ```
3. 有补丁打不上时，手动移植改动，然后重新导出该补丁（见下文）。
4. 重新配置 CMake，看到 `Y2K: JUCE 本地补丁校验通过` 即可。

## 新增 / 修改 JUCE 补丁时

1. 直接改 `third_party/JUCE/` 下的源码，并在改动处加 `[Y2Kmeter patch]` 注释。
2. 导出 diff，路径要相对 JUCE 根目录：
   ```sh
   git diff --relative=third_party/JUCE -- third_party/JUCE/modules/<改动文件> \
       > third_party/juce_patches/00NN-<简述>.patch
   ```
3. 在 `Y2KJucePatches.cmake` 的 `Y2K_JUCE_PATCH_MARKERS` 中补充“文件|标记”。
4. 更新上表。
5. 自检：把基线导出到临时目录，依次打全部补丁，结果应与 `third_party/JUCE/modules` 一致：
   ```sh
   mkdir -p /tmp/jb && git archive e4bc0b78 third_party/JUCE | tar -x -C /tmp/jb
   cd /tmp/jb/third_party/JUCE && cmake -DPATCH_DIR=<repo>/third_party/juce_patches -P <repo>/third_party/juce_patches/ApplyJucePatches.cmake
   diff -rq /tmp/jb/third_party/JUCE/modules <repo>/third_party/JUCE/modules
   ```
