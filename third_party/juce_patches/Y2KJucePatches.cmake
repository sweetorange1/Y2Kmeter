# ==========================================================
# Y2Kmeter 对 JUCE 8.0.12 的本地补丁：配置期完整性校验
#   每个补丁对应若干"文件|标记字符串"。配置时逐一检查实际使用的 JUCE 源码
#   是否含有这些标记；缺失说明 JUCE 被替换成了未打补丁的版本（例如升级 /
#   重新 clone / FetchContent 拉了原版），直接报错，避免优化静默丢失。
#   确需用原版 JUCE 构建时传 -DY2K_ALLOW_UNPATCHED_JUCE=ON（仅警告）。
#
#   新增补丁时：①把 diff 导出到本目录（编号递增）②在下表补标记 ③更新 README.md
# ==========================================================

set(Y2K_JUCE_PATCH_MARKERS
  # 0001 PopupMenu::Options::withParentAreaOverride（v2.8.6）
  "modules/juce_gui_basics/menus/juce_PopupMenu.h|withParentAreaOverride"
  # 0002 混合 DPI 多屏显示器表 / 物理几何（v2.9.9）
  "modules/juce_gui_basics/desktop/juce_Displays.cpp|Y2K patch"
  "modules/juce_gui_basics/native/juce_Windowing_windows.cpp|Y2K patch"
  # 0002b 还原 00320ecc 中随仓库发布的按原生窗口选屏逻辑，供 0012/0014/0016 使用
  "modules/juce_gui_basics/desktop/juce_Displays.h|getDisplayForComponent"
  "modules/juce_gui_basics/native/juce_Windowing_windows.cpp|Displays::getDisplayForComponent"
  # 0003 Font 比较快速路径（v3.0.2 mac 性能）
  "modules/juce_graphics/fonts/juce_Font.cpp|[Y2Kmeter patch]"
  "modules/juce_graphics/fonts/juce_FontOptions.cpp|[Y2Kmeter patch]"
  # 0004 mac GL VBO orphaning（v3.0.2 mac 性能）
  "modules/juce_opengl/opengl/juce_OpenGLGraphicsContext.cpp|[Y2Kmeter patch] VBO orphaning"
  # 0005 mac GL 组件重绘按显示器刷新合并（v3.0.2 mac 性能）
  "modules/juce_opengl/opengl/juce_OpenGLContext.h|setComponentRepaintsPacedToDisplay"
  "modules/juce_opengl/opengl/juce_OpenGLContext.cpp|pacedRepaintPending"
  # 0006 Win GL 渲染线程分段计时 + renderOpenGLPreLock 锁外钩子（Win 性能优化）
  "modules/juce_opengl/opengl/juce_OpenGLContext.h|takeRenderStats"
  "modules/juce_opengl/opengl/juce_OpenGLContext.cpp|renderOpenGLPreLock"
  "modules/juce_opengl/opengl/juce_OpenGLRenderer.h|renderOpenGLPreLock"
  # 0007 GL 渐变颜色表纹理按停靠点复用 + 跨帧保留（v3.4.x 全平台性能）
  "modules/juce_opengl/opengl/juce_OpenGLGraphicsContext.cpp|Y2K.GradientTextures"
  # 0008 mac 显式出帧也按显示器刷新合并（v3.4.x mac 性能）
  "modules/juce_opengl/opengl/juce_OpenGLContext.h|triggerRepaintPacedToDisplay"
  "modules/juce_opengl/opengl/juce_OpenGLContext.cpp|triggerRepaintPacedToDisplay"
  # 0009 Win GL 启用 PFD_SUPPORT_COMPOSITION 支撑 DWM 硬件 Alpha 真透明（v3.5.0）
  "modules/juce_opengl/native/juce_OpenGL_windows.h|kPfdSupportComposition"
  # 0010 Win GL 外部 VBlank 合并 + 独立 RenderThread + 跳过固定 2ms sleep + renderOpenGLPostComponentBuffer
  "modules/juce_opengl/opengl/juce_OpenGLRenderer.h|renderOpenGLPostComponentBuffer"
  "modules/juce_opengl/opengl/juce_OpenGLContext.h|setExternalFramePacing"
  "modules/juce_opengl/opengl/juce_OpenGLContext.h|setUseDedicatedRenderThread"
  "modules/juce_opengl/opengl/juce_OpenGLContext.cpp|renderOpenGLPostComponentBuffer"
  "modules/juce_opengl/opengl/juce_OpenGLContext.cpp|externalPacedRepaintPending"
  "modules/juce_opengl/opengl/juce_OpenGLContext.cpp|ownedRenderThread"
  # 0011 Win 标准拖拽/拷贝光标改用 SoftwareImageType，杜绝隐式拉起 Direct2D/D3D11（193ms-1.6s 卡顿）
  "modules/juce_gui_basics/native/juce_Windowing_windows.cpp|makeSoftwareCursorImage"
  # 0012 v3.6.2 Win GL DirectComposition 预乘透明交换链 + 分层窗口增量脏矩形 + QuickJS 栈/超时/内存防护 + 菜单软件后端与 CachedImage 防死锁
  "modules/juce_opengl/native/juce_OpenGL_windows.h|WinDCompGlPresenter"
  "modules/juce_opengl/opengl/juce_OpenGLContext.h|setTransparentCompositionEnabled"
  "modules/juce_gui_basics/native/juce_Windowing_windows.cpp|Y2K_DwmAlpha"
  "modules/juce_gui_basics/menus/juce_PopupMenu.cpp|getPrimaryDisplay()"
  "modules/juce_javascript/detail/juce_QuickJSHelpers.h|ScopedExecution"
  # 0013 Typeface::clearTypefaceCache() 同步懒失效 Graphics::GlyphArrangementCache，杜绝跨皮肤/跨语言切换时未锁定 <Sans-Serif> 字体命中旧字体 glyph ID 乱码
  "modules/juce_graphics/contexts/juce_GraphicsContext.cpp|y2kGlyphArrangementCacheGen"
  "modules/juce_graphics/fonts/juce_Font.cpp|y2kGlyphArrangementCacheGen"
  # 0014 混合 DPI 多屏壁纸子窗缩放绑定与负坐标父容器客户区换算（v3.7.3）
  "modules/juce_gui_basics/native/juce_Windowing_windows.cpp|y2kWallpaperMonitorScale"
  "modules/juce_opengl/opengl/juce_OpenGLContext.cpp|pinnedDisplay"
  # 0015 OpenGL 热路径零同步停顿、常驻几何缓冲、线程安全 O(1) 纹理缓存与零分配 Y-flip 上传优化（v3.7.3+）
  "modules/juce_graphics/images/juce_Image.h|Y2K.ThreadSafeImageListeners"
  "modules/juce_graphics/images/juce_Image.cpp|Y2K.ThreadSafeImageListeners"
  "modules/juce_opengl/opengl/juce_OpenGLGraphicsContext.cpp|Y2K.FastTextureCacheLRU"
  "modules/juce_opengl/opengl/juce_OpenGLGraphicsContext.cpp|Y2KContextProfileCache"
  "modules/juce_opengl/opengl/juce_OpenGLGraphicsContext.cpp|Y2KPersistentQuadBuffers"
  "modules/juce_opengl/opengl/juce_OpenGLContext.cpp|Y2K.PersistentOverlayQuad"
  "modules/juce_opengl/opengl/juce_OpenGLTexture.cpp|Y2K.FastTextureFlipScratch"
  "modules/juce_opengl/native/juce_OpenGL_windows.h|Y2K.AttachInteropRboOnce"
  "modules/juce_opengl/native/juce_OpenGL_windows.h|Y2K.SwapChainFreeDCompSurface"
  "modules/juce_opengl/opengl/juce_OpenGLContext.h|setSwapChainFreeCompositionEnabled"
  # 0016 Win32 跨 DPI 的客户区输入、拖窗与跨屏菜单锚点
  "modules/juce_gui_basics/native/juce_Windowing_windows.cpp|getDisplayForScreenAnchor"
  "modules/juce_gui_basics/desktop/juce_Displays.h|getDisplayForScreenAnchor"
  "modules/juce_gui_basics/menus/juce_PopupMenu.h|withDisplayAnchor"
  "modules/juce_gui_basics/menus/juce_PopupMenu.cpp|options.getDisplayAnchor()"
  "modules/juce_gui_basics/mouse/juce_ComponentDragger.cpp|moveToCursor (next)"
  "modules/juce_gui_basics/components/juce_Component.cpp|getClientMousePosition (*c)"
  "modules/juce_gui_basics/components/juce_Component.cpp|ScreenToClient (hwnd, &p)"
  "modules/juce_gui_basics/windows/juce_TooltipWindow.cpp|parent->getMouseXYRelative()"
  # 0017 内嵌透明菜单由皮肤绘制边缘
  "modules/juce_gui_basics/menus/juce_PopupMenu.cpp|if (options.getParentComponent() && isOpaque())"
  # 0018 VST3 per-instance UI, fractional DPI and Windows peer lifecycle
  "modules/juce_events/messages/juce_MessageManager.h|struct UICallbackContext"
  "modules/juce_events/broadcasters/juce_AsyncUpdater.cpp|uiScope (uiContext)"
  "modules/juce_events/timers/juce_Timer.h|timerUIContext"
  "modules/juce_events/timers/juce_Timer.cpp|uiScope (timer->timerUIContext)"
  "modules/juce_gui_basics/components/juce_Component.h|componentUIContext"
  "modules/juce_gui_basics/components/juce_Component.cpp|uiScope (target->getUIContext())"
  "modules/juce_gui_basics/windows/juce_ComponentPeer.cpp|uiScope (target->getUIContext())"
  "modules/juce_opengl/opengl/juce_OpenGLContext.cpp|uiScope (component.getUIContext())"
  "modules/juce_audio_plugin_client/juce_audio_plugin_client_VST3.cpp|Preserve accepted physical VST3 dimensions"
  "modules/juce_graphics/native/juce_Direct2DImage_windows.cpp|Match the Windows plug-in peer"
  "modules/juce_gui_basics/native/juce_Windowing_windows.cpp|D2D swap chain can block"
  "modules/juce_gui_basics/native/juce_VBlank_windows.cpp|VST3 only needs the output for WaitForVBlank"
  # 0019 Windows 体验版为输入和重绘保留处理机会
  "modules/juce_events/native/juce_Messaging_windows.cpp|takeWaitingUiMessage"
)

function(y2k_verify_juce_patches juce_dir)
  set(_missing "")

  foreach(_entry IN LISTS Y2K_JUCE_PATCH_MARKERS)
    string(FIND "${_entry}" "|" _sep)
    string(SUBSTRING "${_entry}" 0 ${_sep} _file)
    math(EXPR _markerStart "${_sep} + 1")
    string(SUBSTRING "${_entry}" ${_markerStart} -1 _marker)

    set(_path "${juce_dir}/${_file}")
    if (NOT EXISTS "${_path}")
      list(APPEND _missing "${_file}（文件不存在）")
      continue()
    endif()

    file(READ "${_path}" _content)
    string(FIND "${_content}" "${_marker}" _pos)
    if (_pos EQUAL -1)
      list(APPEND _missing "${_file}（缺少标记 \"${_marker}\"）")
    endif()
  endforeach()

  if (_missing)
    list(JOIN _missing "\n  " _missingText)
    set(_msg "当前 JUCE（${juce_dir}）缺少 Y2Kmeter 本地补丁：\n  ${_missingText}\n"
             "补丁文件在 third_party/juce_patches/，用法见该目录 README.md。")
    if (Y2K_ALLOW_UNPATCHED_JUCE)
      message(WARNING "${_msg}")
    else()
      message(FATAL_ERROR "${_msg}\n（确需用原版 JUCE 构建：-DY2K_ALLOW_UNPATCHED_JUCE=ON）")
    endif()
  else()
    message(STATUS "Y2K: JUCE 本地补丁校验通过")
  endif()
endfunction()
