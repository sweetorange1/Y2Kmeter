cmake_minimum_required(VERSION 3.22)

# ==========================================================
# MSVC 静态 CRT 策略（必须在 project() 之前启用 CMP0091）
#   · 目的：让最终 exe 不再依赖 VCRUNTIME140.dll / MSVCP140.dll / UCRT 等
#     "Visual C++ 可再发行包"（VC_redist.x64.exe）里的系统 DLL。
#   · 效果：把 exe 发给任何一台干净的 Win10/Win11 x64 电脑都能直接双击运行，
#     不会再出现"启动画面转一下就消失"（缺少 VCRUNTIME*.dll 的静默失败）。
#   · 代价：exe 体积大约 +2~3 MB；CRT 不再随 Windows Update 打补丁，
#     对于这种桌面工具类应用完全可以接受。
#   · 作用域：必须放在任何 project() / FetchContent / add_subdirectory 之前，
#     这样 JUCE / grid_plugin / BinaryData 等所有子 target 都会被统一策略链接。
# ==========================================================
if (POLICY CMP0091)
  cmake_policy(SET CMP0091 NEW)
endif()
set(CMAKE_POLICY_DEFAULT_CMP0091 NEW)
# Release / RelWithDebInfo / MinSizeRel → 静态链接 CRT（/MT），
# 便于把最终 exe 发给任何一台干净的 Win10/Win11 x64 电脑而不依赖 VCRUNTIME*.dll。
# Debug → 动态链接 CRT（/MDd），本地调试专用，不需要静态发布；
#   踩坑记录一：VS 2026 Preview（MSVC 14.51.x）下 libcpmtd.lib（Debug 静态 C++ 标准库）
#     会引用 debug UCRT 的 _free_dbg / _malloc_dbg / _CrtDbgReport / _CrtSetDbgFlag /
#     _CrtDumpMemoryLeaks 等符号，但这些符号所在的 libucrtd.lib / libvcruntimed.lib
#     在部分 SDK 组合下并未安装或版本对不齐，触发 LNK2001/LNK2019 大批链接失败。
#     动态链接（ucrtbased.dll + vcruntime140d.dll + msvcp140d.dll）后本地机器的
#     Windows SDK 会一并提供这些 DLL，Debug 构建就不再报错。
#   踩坑记录二：不能使用 generator expression（例如 "MultiThreaded$<$<CONFIG:Debug>:DebugDLL>"），
#     因为 JUCE 的 juceaide 是通过 execute_process(cmake -B ...) 单独启动的子 configure，
#     它不会去展开顶层项目的 $<CONFIG:...> 生成器表达式，结果 juceaide 依然按默认走 /MTd
#     依旧触发 libcpmtd.lib 的链接错误。这里必须根据 CMAKE_BUILD_TYPE 直接给出裸字符串。
if (NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE "Release" CACHE STRING "" FORCE)
endif()
if (CMAKE_BUILD_TYPE STREQUAL "Debug")
  set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreadedDebugDLL" CACHE STRING "" FORCE)
else()
  set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded" CACHE STRING "" FORCE)
endif()

# ==========================================================
# macOS 分发策略：最低系统版本 + Universal Binary（Intel + Apple Silicon）
#   · 必须放在 project() 之前，否则 JUCE 与所有子 target 会各自继承 SDK 默认值，
#     产出的 LC_BUILD_VERSION.minos 会被动跟随本机 SDK（例如 15.0），
#     导致低于 15.0 的 mac 用户无法启动。
#
#   · CMAKE_OSX_DEPLOYMENT_TARGET = 12.3
#     取值理由：桌面（系统）音频采集依赖 ScreenCaptureKit，SCStream / SCShareableContent
#     两个符号自 macOS 12.3 引入。低于 12.3 会 dlopen 失败或链接期就报错。
#     虽然 MacDesktopAudioCapture.mm 内部实际用到的 SCStreamOutputTypeAudio 需要
#     macOS 13.0，但代码已经用 @available(macOS 13.0, *) 做了 runtime gate，
#     12.3 ~ 12.7 的用户主程序可正常启动，只是桌面音频功能会明确提示需要 13.0+。
#
#   · CMAKE_OSX_ARCHITECTURES = "x86_64;arm64"
#     产出 Universal Binary，Intel Mac 与 Apple Silicon（M1/M2/M3/M4）均原生运行，
#     不再需要 Rosetta 2 转译。附带的 libprojectM-4*.dylib 本身已经是 Universal，
#     切成 Universal 之后加载时会自动选中匹配架构切片。
# ==========================================================
if (APPLE)
  if (NOT DEFINED CMAKE_OSX_DEPLOYMENT_TARGET OR CMAKE_OSX_DEPLOYMENT_TARGET STREQUAL "")
    set(CMAKE_OSX_DEPLOYMENT_TARGET "12.3" CACHE STRING
        "macOS minimum deployment target (12.3 = ScreenCaptureKit floor)" FORCE)
  endif()
  if (NOT DEFINED CMAKE_OSX_ARCHITECTURES OR CMAKE_OSX_ARCHITECTURES STREQUAL "")
    set(CMAKE_OSX_ARCHITECTURES "x86_64;arm64" CACHE STRING
        "Build Universal Binary for both Intel and Apple Silicon" FORCE)
  endif()
  message(STATUS "[macOS] Deployment target: ${CMAKE_OSX_DEPLOYMENT_TARGET}")
  message(STATUS "[macOS] Architectures    : ${CMAKE_OSX_ARCHITECTURES}")
endif()

project(Y2Kmeter VERSION 4.0.0 LANGUAGES C CXX)

option(Y2K_INSTALL_PLUGINS "Copy plugins and runtime libraries to system plugin directories" ON)
option(Y2K_PETJAM_INTEGRATED "Enable the VirtuPet playtest in the native workspace (private profile)" OFF)
if (Y2K_PETJAM_INTEGRATED)
  add_compile_definitions(Y2K_PETJAM_INTEGRATED=1)
endif()
option(Y2K_LIVE_VISUAL_PREVIEW "Open a separate standalone profile with the live visuals layout" OFF)
if (Y2K_LIVE_VISUAL_PREVIEW)
    set_property(SOURCE source/standalone/Y2KStandaloneApp.cpp APPEND PROPERTY COMPILE_DEFINITIONS Y2K_LIVE_VISUAL_PREVIEW=1)
endif()

# ==========================================================
# Steam 构建开关（默认 OFF，绝不影响官网 / Inno Setup 流水线）
#   · OFF（默认）：不编译 Steamworks 后端、不链接 steam_api64.lib、
#     产物不含任何 Steam 导入 → 没有 steam_api64.dll 的机器也能正常启动。
#   · ON：只给 Y2Kmeter_Standalone 编入真实 Steamworks 后端（成就），
#     必须配合独立的 binaryDir（见 CMakePresets 的 steam preset），
#     **绝不能**在 cmake-build-release-visual-studio/ 里打开。
#   · Windows: build_steam.ps1 / macOS: build_steam_macos.sh
# ==========================================================
option(Y2K_STEAM_BUILD "Build the Steam version (achievements + cloud). Never enable for installer builds." OFF)

# ==========================================================
# v2.9.2：帧耗时统计日志（仅开发者诊断构建，默认 OFF）
#   开启方式：cmake ... -DY2K_ENABLE_FRAME_PERF_LOG=ON
#   关闭时零开销、不产生任何产物，不影响对外 Release 版本。
# ==========================================================
option(Y2K_ENABLE_FRAME_PERF_LOG "Enable per-frame perf log dump (dev diagnostics only)" OFF)
if (Y2K_ENABLE_FRAME_PERF_LOG)
    add_compile_definitions(Y2K_ENABLE_FRAME_PERF_LOG=1)
endif()

# ==========================================================
# 运行时诊断日志（现场排查用，v3.0.x）
#   · 与上面的 FRAME_PERF_LOG 不同：这套日志在**正式 Release** 里也编译进来，
#     但默认关闭（关闭时每个埋点只做一次原子读，零开销）。
#   · 给用户发"诊断包"时打开本开关，程序启动即自动在桌面
#     Y2Kmeter_Diag 目录下写日志，卡死时自动输出状态报告 + Minidump。
#   · 也可以不改构建：设环境变量 Y2K_DIAG_LOG=1，或在 exe 同目录放一个
#     名为 Y2Kmeter_diag_on.txt 的空文件。
# ==========================================================
option(Y2K_DIAG_LOG_DEFAULT_ON "Enable runtime diagnostics log by default (customer diagnostic build)" OFF)
if (Y2K_DIAG_LOG_DEFAULT_ON)
    add_compile_definitions(Y2K_DIAG_LOG_DEFAULT=1)
endif()

# ==========================================================
# macOS 平台：启用 Objective-C++ 语言
#   · MacDesktopAudioCapture.mm 走 ScreenCaptureKit 做桌面音频采集，
#     必须经由 Objective-C++ 编译才能解析 @interface / NSObject 等语法。
#   · 仅在 APPLE 分支启用，不影响 Windows 与 Linux 构建。
# ==========================================================
if (APPLE)
  enable_language(OBJCXX)
endif()

# 让 Ninja/Makefile 生成 compile_commands.json，供 clangd 精确读取
# include path、宏定义和 JUCE 生成头路径。Visual Studio 生成器会忽略该文件生成，
# 所以仓库里额外提供了 clangd-msvc preset 使用 Ninja。
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# 当外部环境设置了 CMAKE_GENERATOR_PLATFORM 但未设置 CMAKE_GENERATOR 时，
# CMake 在 VS CustomBuild 阶段会反复打印警告。
if (DEFINED ENV{CMAKE_GENERATOR_PLATFORM} AND NOT DEFINED ENV{CMAKE_GENERATOR})
  message(WARNING
    "检测到环境变量 CMAKE_GENERATOR_PLATFORM=$ENV{CMAKE_GENERATOR_PLATFORM}，"
    "但未设置 CMAKE_GENERATOR。"
    "建议移除该环境变量，或在 configure 阶段显式指定 -G 与 -A，"
    "以避免构建阶段重复警告。"
  )
endif()

set(CMAKE_CXX_STANDARD 17)  
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# ==========================================================
# AddressSanitizer（仅开发者诊断，默认 OFF）
#   · 开启时自动关闭 LTO（两者不兼容）；
#   · 建议配合独立构建目录使用（如 build/skill-verify-asan）。
# ==========================================================
option(Y2K_ENABLE_ASAN "Enable AddressSanitizer (dev diagnostics only)" OFF)
if (Y2K_ENABLE_ASAN AND MSVC)
  add_compile_options(/fsanitize=address)
  add_link_options(/fsanitize=address)
  set(Y2K_ENABLE_LTO OFF)
endif()

# ==========================================================
# Release 性能优化开关
#   · LTO/IPO：默认启用，只影响 Release / RelWithDebInfo / MinSizeRel。
#   · PGO：两阶段流程，默认关闭；通过 preset 切换 GENERATE / USE。
#     1) Y2K_PGO_MODE=GENERATE 构建并运行典型场景，生成 profile 数据。
#     2) Y2K_PGO_MODE=USE      使用同一份 profile 数据重新构建发布版。
# ==========================================================
option(Y2K_ENABLE_LTO "Enable link-time optimization for release builds" ON)

set(Y2K_PGO_MODE "OFF" CACHE STRING "PGO mode: OFF, GENERATE, USE")
set_property(CACHE Y2K_PGO_MODE PROPERTY STRINGS OFF GENERATE USE)
string(TOUPPER "${Y2K_PGO_MODE}" Y2K_PGO_MODE)
set(Y2K_PGO_MODE "${Y2K_PGO_MODE}" CACHE STRING "PGO mode: OFF, GENERATE, USE" FORCE)

set(Y2K_PGO_DATA_DIR "${CMAKE_BINARY_DIR}/pgo" CACHE PATH
    "Directory used to write/read profile-guided optimization data")

set(Y2K_VALID_PGO_MODES OFF GENERATE USE)
if (NOT Y2K_PGO_MODE IN_LIST Y2K_VALID_PGO_MODES)
  message(FATAL_ERROR "Y2K_PGO_MODE must be OFF, GENERATE, or USE; got '${Y2K_PGO_MODE}'")
endif()

if (DEFINED FETCHCONTENT_SOURCE_DIR_JUCE
    AND NOT FETCHCONTENT_SOURCE_DIR_JUCE STREQUAL ""
    AND NOT EXISTS "${FETCHCONTENT_SOURCE_DIR_JUCE}/CMakeLists.txt")
  message(WARNING
    "FETCHCONTENT_SOURCE_DIR_JUCE='${FETCHCONTENT_SOURCE_DIR_JUCE}' does not look like a JUCE checkout "
    "(missing CMakeLists.txt). Ignoring this override so FetchContent can populate JUCE.")
  unset(FETCHCONTENT_SOURCE_DIR_JUCE CACHE)
  unset(FETCHCONTENT_SOURCE_DIR_JUCE)
endif()

include(FetchContent)

# clangd 的专用 Ninja 配置需要 compile_commands.json，但 JUCE 默认会在配置期
# 递归再开一个子 CMake/Ninja 去单独构建 juceaide。Windows 上如果 PATH 里同时有
# MinGW，这个子配置很容易重新选回 gcc/g++，导致 JUCE 直接以 "MinGW is not
# supported" 失败。这里改为在当前工具链里直接构建 helper tool，避免递归子配置
# 的编译器漂移。
#
# 注意：此 workaround 只适用于 Windows。
#   · 默认分支（OFF）：JUCE 在 *配置阶段* 通过 execute_process 递归子 CMake 把
#     juceaide 立即编出来并以 IMPORTED target 形式暴露，juce_add_plugin 在配置
#     阶段调用 juceaide 生成图标 / plist 时文件已存在。
#   · 强开 ON：juceaide 变成主构建图里的普通 target，只在 build 阶段才会被编译；
#     但 juce_add_plugin 仍然在 *配置阶段* 就去执行 juceaide，于是会抛出
#     "juceaide was imported, but it doesn't exist!"。
# 因此在 macOS / Linux 上必须保持默认 OFF，只有 Windows 需要这个强制覆盖。
if (WIN32)
  set(JUCE_BUILD_HELPER_TOOLS ON CACHE BOOL
      "Build JUCE helper tools in the current configure pass" FORCE)
endif()

# ==========================================================
# 本地 JUCE 检出自动检测
#   如果 third_party/JUCE 目录存在（用户手动 clone 了一份 JUCE 8.0.12），
#   则优先使用本地副本，避免每次 CMake 配置都从 GitHub 重新拉取。
#   若要强制使用远程版本，传 -DFETCHCONTENT_SOURCE_DIR_JUCE="" 即可。
# ==========================================================
if (NOT DEFINED FETCHCONTENT_SOURCE_DIR_JUCE OR FETCHCONTENT_SOURCE_DIR_JUCE STREQUAL "")
  set(_Y2K_LOCAL_JUCE "${CMAKE_CURRENT_SOURCE_DIR}/third_party/JUCE")
  if (EXISTS "${_Y2K_LOCAL_JUCE}/CMakeLists.txt")
    set(FETCHCONTENT_SOURCE_DIR_JUCE "${_Y2K_LOCAL_JUCE}"
        CACHE PATH "Local JUCE checkout" FORCE)
    message(STATUS "Y2K: 使用本地 JUCE → ${_Y2K_LOCAL_JUCE}")
  endif()
  unset(_Y2K_LOCAL_JUCE)
endif()

# ==========================================================
# JUCE 本地补丁（third_party/juce_patches/，说明见该目录 README.md）
#   · 使用仓库内 third_party/JUCE（默认）：补丁已直接提交在源码里；
#   · 走 FetchContent 拉原版 8.0.12：PATCH_COMMAND 自动按顺序打补丁
#     （本地源码目录覆盖时 CMake 不执行 PATCH_COMMAND，不会重复打）；
#   · 无论哪条路径，配置期都校验补丁标记，缺失直接报错，防止优化静默丢失。
# ==========================================================
set(Y2K_JUCE_PATCH_DIR "${CMAKE_CURRENT_SOURCE_DIR}/third_party/juce_patches")
option(Y2K_ALLOW_UNPATCHED_JUCE "允许使用未打 Y2Kmeter 补丁的 JUCE（仅警告）" OFF)
include("${Y2K_JUCE_PATCH_DIR}/Y2KJucePatches.cmake")

FetchContent_Declare(
        juce
        GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
        GIT_TAG 8.0.12
        UPDATE_DISCONNECTED TRUE
        PATCH_COMMAND "${CMAKE_COMMAND}" -DPATCH_DIR=${Y2K_JUCE_PATCH_DIR}
                      -P "${Y2K_JUCE_PATCH_DIR}/ApplyJucePatches.cmake"
)
FetchContent_MakeAvailable(juce)
y2k_verify_juce_patches("${juce_SOURCE_DIR}")

if (TARGET juceaide AND NOT TARGET juce::juceaide)
  add_executable(juce::juceaide ALIAS juceaide)
endif()

# ==========================================================
# 覆盖 juceaide 的 MSVC_RUNTIME_LIBRARY
#   · JUCE 官方在 extras/Build/juceaide/CMakeLists.txt 里对 juceaide
#     硬编码：set_target_properties(juceaide PROPERTIES MSVC_RUNTIME_LIBRARY "MultiThreaded")
#     即"Release 静态 CRT (/MT)"。
#   · 而 CMake 在 Debug 配置下会自动给编译加 -D_DEBUG，STL 头因此选择 debug 版本，
#     用到 debug UCRT 符号（_free_dbg / _malloc_dbg / _CrtDbgReport /
#     _CrtDumpMemoryLeaks / _CrtSetDbgFlag）；但 /MT 链的是 release 静态 UCRT
#     libucrt.lib，符号缺失 → 大批 LNK2001/LNK2019。
#   · 修复：把 juceaide 的属性显式覆盖为与本项目一致的运行库
#       Debug   → MultiThreadedDebugDLL (/MDd)
#       非 Debug → MultiThreaded (/MT)
#     必须用 target property（优先级 > CMAKE_MSVC_RUNTIME_LIBRARY 全局默认）。
if (WIN32 AND TARGET juceaide)
  if (CMAKE_BUILD_TYPE STREQUAL "Debug")
    set_target_properties(juceaide PROPERTIES MSVC_RUNTIME_LIBRARY "MultiThreadedDebugDLL")
  else()
    set_target_properties(juceaide PROPERTIES MSVC_RUNTIME_LIBRARY "MultiThreaded")
  endif()
endif()

# add_subdirectory(grid_plugin)

# ==========================================================
# macOS 图标流水线（仅 APPLE 分支执行，Windows 无影响）
#   · Windows Standalone 使用 assets/icon.ico（app_icon.rc 嵌入 EXE）
#   · macOS 同样以 assets/icon.ico 为源：
#       1) 先用 sips 把 .ico 解码成中间 PNG
#       2) 交给 scripts/macos_iconize.m 渲染成 1024×1024 圆角 squircle 模板
#       3) sips 缩多尺寸 → iconutil 打包成 Icon.icns
#   · 产物仅供 JUCE ICON_BIG/ICON_SMALL 与 Dock/Finder 图标使用。
# ==========================================================
set(Y2KM_ICON_PLUGIN_ARGS)
set(Y2KM_PLUGIN_FORMATS VST3 Standalone)
if (APPLE)
  # 仅 macOS 构建 AU 插件；Windows/Linux 维持原有格式不变
  list(APPEND Y2KM_PLUGIN_FORMATS AU)

  set(Y2KM_MACOS_RES_DIR "${CMAKE_CURRENT_BINARY_DIR}/resources")
  file(MAKE_DIRECTORY "${Y2KM_MACOS_RES_DIR}")

  set(Y2KM_ICON_ICO_SRC  "${CMAKE_CURRENT_SOURCE_DIR}/assets/icon.ico")
  set(Y2KM_ICON_PNG_DST  "${Y2KM_MACOS_RES_DIR}/icon.png")
  if (NOT EXISTS "${Y2KM_ICON_ICO_SRC}")
    message(FATAL_ERROR "缺少图标资源：${Y2KM_ICON_ICO_SRC}")
  endif()

  # ----------------------------------------------------------------
  # Step 0: 把 icon.ico 解码成 PNG（中间产物，给后续 iconize 用）
  # ----------------------------------------------------------------
  set(Y2KM_ICON_DECODED_PNG "${Y2KM_MACOS_RES_DIR}/icon_decoded.png")
  execute_process(
    COMMAND /usr/bin/sips -s format png "${Y2KM_ICON_ICO_SRC}" --out "${Y2KM_ICON_DECODED_PNG}"
    RESULT_VARIABLE Y2KM_ICON_DECODE_RESULT
    OUTPUT_QUIET
    ERROR_QUIET
  )
  if (NOT Y2KM_ICON_DECODE_RESULT EQUAL 0)
    message(FATAL_ERROR "sips 无法把 ${Y2KM_ICON_ICO_SRC} 解码成 PNG")
  endif()

  # ----------------------------------------------------------------
  # Step 1: 编译 scripts/macos_iconize.m（Objective-C + CoreGraphics）
  # ----------------------------------------------------------------
  set(Y2KM_ICONIZE_SRC "${CMAKE_CURRENT_SOURCE_DIR}/scripts/macos_iconize.m")
  set(Y2KM_ICONIZE_BIN "${Y2KM_MACOS_RES_DIR}/macos_iconize")

  if (NOT EXISTS "${Y2KM_ICONIZE_SRC}")
    message(FATAL_ERROR "缺少工具源码：${Y2KM_ICONIZE_SRC}")
  endif()

  # ----------------------------------------------------------------
  # 图标变更自动重建：把 icon.ico / macos_iconize.m 登记为 configure 依赖。
  #   下方图标生成均为 configure 阶段的 execute_process（JUCE 的 juceaide
  #   macicon 也依赖 configure 期生成的 icon.png），换图标后若不重新 configure，
  #   增量 build 不会重新生成、程序仍带旧图标。CMAKE_CONFIGURE_DEPENDS 让
  #   Makefiles / Ninja 在下次 build 开始时检测到这两个文件变化就自动重跑
  #   configure，无需手动清构建目录或重新 configure。
  # ----------------------------------------------------------------
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
    "${Y2KM_ICON_ICO_SRC}" "${Y2KM_ICONIZE_SRC}")

  execute_process(
    COMMAND /usr/bin/clang
            -framework AppKit
            -framework CoreGraphics
            -framework ImageIO
            -framework CoreFoundation
            -framework Foundation
            -fobjc-arc
            -O2
            "${Y2KM_ICONIZE_SRC}"
            -o "${Y2KM_ICONIZE_BIN}"
    RESULT_VARIABLE Y2KM_ICONIZE_BUILD_RESULT
    OUTPUT_VARIABLE Y2KM_ICONIZE_BUILD_STDOUT
    ERROR_VARIABLE  Y2KM_ICONIZE_BUILD_STDERR
  )
  if (NOT Y2KM_ICONIZE_BUILD_RESULT EQUAL 0)
    message(FATAL_ERROR
      "编译 scripts/macos_iconize.m 失败：\n${Y2KM_ICONIZE_BUILD_STDERR}")
  endif()

  # ----------------------------------------------------------------
  # Step 2: 把解码后的 PNG 渲染成 1024×1024 圆角 squircle 模板
  # ----------------------------------------------------------------
  set(Y2KM_ICON_TEMPLATE_PNG "${Y2KM_MACOS_RES_DIR}/icon_macos_template.png")
  execute_process(
    COMMAND "${Y2KM_ICONIZE_BIN}"
            "${Y2KM_ICON_DECODED_PNG}"
            "${Y2KM_ICON_TEMPLATE_PNG}"
    RESULT_VARIABLE Y2KM_ICONIZE_RUN_RESULT
    OUTPUT_VARIABLE Y2KM_ICONIZE_RUN_STDOUT
    ERROR_VARIABLE  Y2KM_ICONIZE_RUN_STDERR
  )
  if (NOT Y2KM_ICONIZE_RUN_RESULT EQUAL 0)
    message(FATAL_ERROR
      "运行 macos_iconize 失败：\n${Y2KM_ICONIZE_RUN_STDERR}")
  endif()

  execute_process(
    COMMAND /usr/bin/sips -s format png "${Y2KM_ICON_TEMPLATE_PNG}" --out "${Y2KM_ICON_PNG_DST}"
    RESULT_VARIABLE Y2KM_ICON_CONVERT_RESULT
    OUTPUT_QUIET
    ERROR_QUIET
  )
  if (NOT Y2KM_ICON_CONVERT_RESULT EQUAL 0)
    message(FATAL_ERROR "sips 无法从模板图生成 icon.png")
  endif()

  # ----------------------------------------------------------------
  # Step 3: 从圆角模板图生成标准 macOS 多分辨率 Icon.icns
  # ----------------------------------------------------------------
  set(Y2KM_ICONSET_DIR "${Y2KM_MACOS_RES_DIR}/Icon.iconset")
  set(Y2KM_ICON_ICNS_DST "${Y2KM_MACOS_RES_DIR}/Icon.icns")
  file(REMOVE_RECURSE "${Y2KM_ICONSET_DIR}")
  file(MAKE_DIRECTORY "${Y2KM_ICONSET_DIR}")

  foreach(_sz 16 32 128 256 512)
    math(EXPR _sz2 "${_sz} * 2")

    execute_process(
      COMMAND /usr/bin/sips -z ${_sz} ${_sz} "${Y2KM_ICON_TEMPLATE_PNG}" --out "${Y2KM_ICONSET_DIR}/icon_${_sz}x${_sz}.png"
      RESULT_VARIABLE Y2KM_ICONSET_RESIZE_RESULT
      OUTPUT_QUIET
      ERROR_QUIET
    )
    if (NOT Y2KM_ICONSET_RESIZE_RESULT EQUAL 0)
      message(FATAL_ERROR "生成 icon_${_sz}x${_sz}.png 失败")
    endif()

    execute_process(
      COMMAND /usr/bin/sips -z ${_sz2} ${_sz2} "${Y2KM_ICON_TEMPLATE_PNG}" --out "${Y2KM_ICONSET_DIR}/icon_${_sz}x${_sz}@2x.png"
      RESULT_VARIABLE Y2KM_ICONSET_RESIZE2_RESULT
      OUTPUT_QUIET
      ERROR_QUIET
    )
    if (NOT Y2KM_ICONSET_RESIZE2_RESULT EQUAL 0)
      message(FATAL_ERROR "生成 icon_${_sz}x${_sz}@2x.png 失败")
    endif()
  endforeach()

  execute_process(
    COMMAND /usr/bin/iconutil -c icns "${Y2KM_ICONSET_DIR}" -o "${Y2KM_ICON_ICNS_DST}"
    RESULT_VARIABLE Y2KM_ICONUTIL_RESULT
    OUTPUT_QUIET
    ERROR_QUIET
  )
  if (NOT Y2KM_ICONUTIL_RESULT EQUAL 0)
    message(FATAL_ERROR "生成 ${Y2KM_ICON_ICNS_DST} 失败（iconutil）")
  endif()

  list(APPEND Y2KM_ICON_PLUGIN_ARGS
    ICON_BIG "${Y2KM_ICON_PNG_DST}"
    ICON_SMALL "${Y2KM_ICON_PNG_DST}"
  )
endif()

# On macOS the finished bundle needs projectM, assets and a signature first.
# Defer JUCE's copy step so no incomplete plug-in is ever installed.
set(Y2KM_COPY_AFTER_BUILD ${Y2K_INSTALL_PLUGINS})
if (APPLE)
  set(Y2KM_COPY_AFTER_BUILD OFF)
endif()

juce_add_plugin(
Y2Kmeter
        PRODUCT_NAME "Y2Kmeter"
        # 显式声明插件显示名，避免部分 DAW 使用 target name 作为显示名导致不一致
        PLUGIN_NAME "Y2Kmeter"
        # 反写域名作为 bundle ID / VST3 Plug Identifier，保证在 DAW 里稳定识别
        # （升级版本或改 COMPANY_NAME 都不会换 ID，用户工程里的插件实例不会丢）
        BUNDLE_ID "cn.iisaacbeats.Y2Kmeter"
        VERSION 4.0.0
        COMPANY_NAME "iisaacbeats.cn"
        PLUGIN_MANUFACTURER_CODE Y2KM
        PLUGIN_CODE Y2Km
        FORMATS ${Y2KM_PLUGIN_FORMATS}
        # macOS 下 Y2KM_ICON_PLUGIN_ARGS 展开为 ICON_BIG/ICON_SMALL，其它平台为空，不影响 Windows。
        ${Y2KM_ICON_PLUGIN_ARGS}
        # 本插件是纯分析表（频谱 / LUFS / 示波器 / 相位 / 动态等），
        # 对应 VST3 SDK 的 Analyzer 类别，让 DAW 的 FX 分类浏览器正确归类。
        VST3_CATEGORIES "Analyzer" "Fx"
        IS_SYNTH FALSE
        NEEDS_MIDI_INPUT FALSE
        NEEDS_MIDI_OUTPUT FALSE
        # 注：Milkdrop 模块自 2.0.4 起改用 libprojectM（native OpenGL），
        # 因此不再声明 NEEDS_WEBVIEW2；相关的 juce_gui_extra + WebBrowser 依赖
        # 已经从下方 target_compile_definitions 中移除。projectM DLL 通过
        # LoadLibrary 动态加载，见 source/ui/modules/ProjectMApi.cpp。
        VST3_AUTO_MANIFEST FALSE
        COPY_PLUGIN_AFTER_BUILD ${Y2KM_COPY_AFTER_BUILD}
        # Used only for user-selected input. System audio uses ScreenCaptureKit
        # and its own usage description on the Standalone target below.
        MICROPHONE_PERMISSION_ENABLED TRUE
        MICROPHONE_PERMISSION_TEXT "Y2Kmeter 需要访问麦克风或音频输入设备，才能对输入信号进行电平/频谱/相位等实时分析。"
)

juce_generate_juce_header(Y2Kmeter)

# ==========================================================
# Y2Kmeter_milkdrop —— Milkdrop-only 插件变体
#   整个窗口 = 单个满屏 Milkdrop 实时可视化模块（VST3；macOS 额外 AU）。
#   与 Y2Kmeter 共享同一批源码，通过 Y2KMETER_MILKDROP_ONLY 编译宏区分行为。
#   仅作为插件形态存在（不进宿主 Standalone，故不生成 Standalone 目标）。
# ==========================================================
set(Y2KM_MILKDROP_FORMATS VST3)
if (APPLE)
  list(APPEND Y2KM_MILKDROP_FORMATS AU)
endif()

juce_add_plugin(
Y2Kmeter_milkdrop
        PRODUCT_NAME "Y2Kmeter_milkdrop"
        PLUGIN_NAME "Y2Kmeter_milkdrop"
        # 独立 bundle ID，避免与完整版 Y2Kmeter 冲突（宿主内可同时加载两个插件）
        BUNDLE_ID "cn.iisaacbeats.Y2KmeterMilkdrop"
        VERSION 4.0.0
        COMPANY_NAME "iisaacbeats.cn"
        PLUGIN_MANUFACTURER_CODE Y2KM
        PLUGIN_CODE Y2Kd
        FORMATS ${Y2KM_MILKDROP_FORMATS}
        # macOS 下展开为 ICON_BIG/ICON_SMALL，其它平台为空
        ${Y2KM_ICON_PLUGIN_ARGS}
        VST3_CATEGORIES "Analyzer" "Fx"
        IS_SYNTH FALSE
        NEEDS_MIDI_INPUT FALSE
        NEEDS_MIDI_OUTPUT FALSE
        VST3_AUTO_MANIFEST FALSE
        COPY_PLUGIN_AFTER_BUILD ${Y2KM_COPY_AFTER_BUILD}
)

juce_generate_juce_header(Y2Kmeter_milkdrop)

# JUCE 的 rcfile 命令读取 Info.txt，却只声明了图标依赖。
# 增量构建也要在版本变化后更新 Windows 的文件版本和产品版本。
if (WIN32)
  foreach (plugin IN ITEMS Y2Kmeter Y2Kmeter_milkdrop)
    if (TARGET ${plugin}_rc_lib)
      get_target_property(rc_dir ${plugin} JUCE_GENERATED_SOURCES_DIRECTORY)
      get_target_property(rc_info ${plugin} JUCE_INFO_FILE)
      add_custom_command(OUTPUT "${rc_dir}/${plugin}_resources.rc" APPEND
                         DEPENDS "${rc_info}")
    endif()
  endforeach()
endif()

# 构建 Y2Kmeter_All（JUCE 为完整版生成的聚合 target，见 JUCEUtils.cmake 的
# add_custom_target(${target}_All)）时，顺带把 milkdrop 变体也一并编译，
# 避免后续版本漏编该插件。add_dependencies 只让 Y2Kmeter_All 在构建前额外
# 构建 milkdrop 的聚合 target，不改变其它 target 的依赖，两插件相互独立。
if (TARGET Y2Kmeter_All AND TARGET Y2Kmeter_milkdrop_All)
  add_dependencies(Y2Kmeter_All Y2Kmeter_milkdrop_All)
endif()

# 字体资源打包：
#   - SilkscreenRegular.ttf ← Silkscreen 像素英文字体
set(Y2KM_RES_DIR "${CMAKE_CURRENT_BINARY_DIR}/resources")
file(MAKE_DIRECTORY "${Y2KM_RES_DIR}")

set(Y2KM_FONT_EN_SRC "${CMAKE_CURRENT_SOURCE_DIR}/ttf/Silkscreen-Regular.ttf")
set(Y2KM_LOGO_SRC "${CMAKE_CURRENT_SOURCE_DIR}/assets/logo.png")

if (NOT EXISTS "${Y2KM_FONT_EN_SRC}")
  message(FATAL_ERROR "缺少字体资源：${Y2KM_FONT_EN_SRC}")
endif()
if (NOT EXISTS "${Y2KM_LOGO_SRC}")
  message(FATAL_ERROR "缺少图片资源：${Y2KM_LOGO_SRC}")
endif()

configure_file("${Y2KM_FONT_EN_SRC}" "${Y2KM_RES_DIR}/SilkscreenRegular.ttf" COPYONLY)

# Logo 图片
configure_file("${Y2KM_LOGO_SRC}" "${Y2KM_RES_DIR}/logo.png" COPYONLY)

# Keep the library name stable for the standalone, both plug-ins and test probes.
# A generic BinaryData.h from an older build may precede JUCE's generated path.
set(Y2KM_WORKSPACE_LOGOS)
foreach(_style IN ITEMS pixel chrome modern glass neon crt
        blueberry_md midnight_vcd dolphin_deck purikura b1_rave flip_phone air_pop mini_dv redline_02)
  set(_logo "${CMAKE_CURRENT_SOURCE_DIR}/assets/workspace_logos/workspace_${_style}.png")
  if(NOT EXISTS "${_logo}")
    message(FATAL_ERROR "Missing workspace logo: ${_logo}")
  endif()
  list(APPEND Y2KM_WORKSPACE_LOGOS "${_logo}")
endforeach()

juce_add_binary_data(Y2Kmeter_BinaryData
  HEADER_NAME Y2KmeterAssets.h
  NAMESPACE   Y2KmeterAssets
  SOURCES
    "${Y2KM_RES_DIR}/SilkscreenRegular.ttf"
    "${Y2KM_RES_DIR}/logo.png"
    ${Y2KM_WORKSPACE_LOGOS}
)

# ==========================================================
# 界面国际化资源（y2k::i18n，见 source/i18n/Localisation.h）
#   · i18n/*.lang —— 语言包（UTF-8 文本，键 = 英文源文案）。新增语言只需往
#     i18n/ 目录放一个 <code>.lang 文件，CONFIGURE_DEPENDS 让 CMake 自动重新
#     glob，不必改任何 C++ 代码；
#   · 语言包 @font 引用的字体一并打进这里（中文：ChillBitmap_16px.ttf）。
#   独立成一个 binary data target：字体 12 MB，与 Y2Kmeter_BinaryData 分开后
#   改动英文资源 / logo 不会触发这份大文件重新生成与编译。
# ==========================================================
file(GLOB Y2KM_I18N_LANG_FILES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/i18n/*.lang")
set(Y2KM_FONT_ZH_SRC "${CMAKE_CURRENT_SOURCE_DIR}/ttf/ChillBitmap_16px.ttf")
if (NOT EXISTS "${Y2KM_FONT_ZH_SRC}")
  message(FATAL_ERROR "缺少中文字体资源：${Y2KM_FONT_ZH_SRC}")
endif()
if (NOT Y2KM_I18N_LANG_FILES)
  message(FATAL_ERROR "缺少语言包：${CMAKE_CURRENT_SOURCE_DIR}/i18n/*.lang")
endif()

juce_add_binary_data(Y2KI18nData
  HEADER_NAME Y2KI18nData.h
  NAMESPACE   Y2KI18nData
  SOURCES
    ${Y2KM_I18N_LANG_FILES}
    "${Y2KM_FONT_ZH_SRC}"
)

# ==========================================================
# 风格字体、标题与控件中文子集。中文正文保留原有字库。
#   全部为 SIL Open Font License 1.1，
#   许可证原文见 ttf/skin/licenses/。
#   独立 binary data target（Noto Sans SC ~8 MB），改动其它资源不会触发它重新生成。
#   C++ 侧引用：Y2KSkinFontData::Inter_ttf 等（见 PinkXPStyle.cpp skinFontSpec）。
# ==========================================================
set(Y2KM_SKIN_FONT_DIR "${CMAKE_CURRENT_SOURCE_DIR}/ttf/skin")
set(Y2KM_SKIN_FONT_FILES
  "${Y2KM_SKIN_FONT_DIR}/Inter.ttf"
  "${Y2KM_SKIN_FONT_DIR}/Nunito.ttf"
  "${Y2KM_SKIN_FONT_DIR}/Orbitron.ttf"
  "${Y2KM_SKIN_FONT_DIR}/Exo2.ttf"
  "${Y2KM_SKIN_FONT_DIR}/VT323.ttf"
  "${Y2KM_SKIN_FONT_DIR}/NotoSansSC.otf"
  "${Y2KM_SKIN_FONT_DIR}/Audiowide.ttf"
  "${Y2KM_SKIN_FONT_DIR}/BarlowSemiCondensed.ttf"
  "${Y2KM_SKIN_FONT_DIR}/Y2KMeterRound.ttf"
  "${Y2KM_SKIN_FONT_DIR}/Y2KMeterCondensed.ttf"
  "${Y2KM_SKIN_FONT_DIR}/Y2KMeterTech.ttf"
)
foreach(_y2k_font IN LISTS Y2KM_SKIN_FONT_FILES)
  if (NOT EXISTS "${_y2k_font}")
    message(FATAL_ERROR "缺少风格字体资源：${_y2k_font}")
  endif()
endforeach()

juce_add_binary_data(Y2KSkinFontData
  HEADER_NAME Y2KSkinFontData.h
  NAMESPACE   Y2KSkinFontData
  SOURCES
    ${Y2KM_SKIN_FONT_FILES}
)

# ==========================================================
# libprojectM (Milkdrop 模块运行时依赖，LGPL-2.1-or-later)
#   · third_party/projectm/bin/*.dll      —— Windows：运行时通过 LoadLibraryW 显式加载
#   · third_party/projectm/bin/macos/*.dylib —— macOS：运行时通过 dlopen 显式加载
#   · third_party/projectm/include        —— C API 头文件，仅用于类型定义 /
#     函数指针 typedef；不会在链接期依赖任何 .lib / .dylib
#   · 见 source/ui/modules/ProjectMApi.{h,cpp}
# ==========================================================
set(Y2KM_PROJECTM_DIR     "${CMAKE_CURRENT_SOURCE_DIR}/third_party/projectm")
set(Y2KM_PROJECTM_INCLUDE "${Y2KM_PROJECTM_DIR}/include")
set(Y2KM_PROJECTM_BIN     "${Y2KM_PROJECTM_DIR}/bin")
set(Y2KM_PROJECTM_BIN_MACOS "${Y2KM_PROJECTM_DIR}/bin/macos")
set(Y2KM_MILKDROP_PRESETS "${CMAKE_CURRENT_SOURCE_DIR}/assets/milkdrop_presets")
set(Y2KM_MILKDROP_TEXTURES "${CMAKE_CURRENT_SOURCE_DIR}/assets/milkdrop_textures")
if (NOT EXISTS "${Y2KM_PROJECTM_INCLUDE}/projectM-4/projectM.h")
  message(FATAL_ERROR "缺少 libprojectM 头文件：${Y2KM_PROJECTM_INCLUDE}/projectM-4/projectM.h\n"
                      "请参考 third_party/projectm/README.md 重新拉取。")
endif()
if (WIN32 AND NOT EXISTS "${Y2KM_PROJECTM_BIN}/projectM-4.dll")
  message(FATAL_ERROR "缺少 libprojectM 运行时：${Y2KM_PROJECTM_BIN}/projectM-4.dll\n"
                      "请参考 third_party/projectm/README.md 重新拉取。")
endif()
if (WIN32)
  foreach(_crt_dll IN ITEMS msvcp140.dll vcruntime140.dll vcruntime140_1.dll)
    if (NOT EXISTS "${Y2KM_PROJECTM_BIN}/${_crt_dll}")
      message(FATAL_ERROR "缺少随包分发的 MSVC CRT 运行时：${Y2KM_PROJECTM_BIN}/${_crt_dll}")
    endif()
  endforeach()
endif()
if (APPLE AND NOT EXISTS "${Y2KM_PROJECTM_BIN_MACOS}/libprojectM-4.dylib")
  message(FATAL_ERROR "缺少 libprojectM macOS 运行时：${Y2KM_PROJECTM_BIN_MACOS}/libprojectM-4.dylib\n"
                      "请从源码编译 projectM 4 并将 libprojectM-4.dylib 放入 third_party/projectm/bin/macos/。\n"
                      "参考：cmake -S <projectm-src> -B <build> -DBUILD_SHARED_LIBS=ON -DCMAKE_OSX_ARCHITECTURES='x86_64;arm64' && cmake --install <build> --prefix <install>")
endif()

set(Y2KM_COMMON_COMPILE_DEFS
    JUCE_VST3_CAN_REPLACE_VST2=0
    # 关闭 JUCE 内置的 ARA / LV2 宿主集成。
    #   · 本项目既不作为 ARA/LV2 宿主、也不作为 ARA 插件运行，
    #     保留这些默认开关只会让 juce_audio_processors 多编一批
    #     我们完全用不到的符号（尤其 ARA 会拖入 ARA SDK 搜索路径）。
    #   · 跨平台（Win/macOS）都生效：把编译期体积和启动时
    #     "是否存在这些 runtime 挂载点" 的分支收敛掉。
    JUCE_PLUGINHOST_ARA=0
    JUCE_PLUGINHOST_LV2=0
    # 外网发布版默认关闭性能计数系统（导出 + 运行时统计计算）
    # 目的是尽可能减少冗余统计开销，把算力留给真实音频/绘制路径。
    Y2K_ENABLE_PERF_COUNTERS=0
    # 日志开关：仅在 RelWithDebInfo 配置下定义 Y2K_ENABLE_LOGGING。
    #   · 对应 source/Y2KLogging.h 里的 Y2K_LOG 宏；Release / Debug /
    #     MinSizeRel 下宏展开为空，彻底消除日志字符串拼接与 FileLogger 开销。
    #   · RelWithDebInfo 用于排查 Release 场景问题，需要保留诊断日志。
    $<$<CONFIG:RelWithDebInfo>:Y2K_ENABLE_LOGGING=1>
    # 关闭 JUCE 默认的 StandaloneFilterApp / StandaloneFilterWindow，
    # 转而使用我们自定义的 source/standalone/Y2KStandaloneApp.cpp（无边框 Y2K 外壳）
    JUCE_USE_CUSTOM_PLUGIN_STANDALONE_APP=1
    # Winamp 播放器模块：启用内置软件 MP3 解码器（跨 Win/macOS 与 WAV/FLAC/OGG/AIFF/M4A 互补）
    JUCE_USE_MP3AUDIOFORMAT=1
    # Milkdrop 模块现在使用 libprojectM（native OpenGL）而不是 WebView2；
    # 因此不再启用 JUCE_WEB_BROWSER。如果未来其他模块需要，可以按需重新打开。
)

target_compile_definitions(Y2Kmeter PUBLIC ${Y2KM_COMMON_COMPILE_DEFS})
target_compile_definitions(Y2Kmeter_milkdrop PUBLIC ${Y2KM_COMMON_COMPILE_DEFS})
# Milkdrop-only 变体：Editor 只显示单个满屏 Milkdrop 模块（VST3/AU）。
target_compile_definitions(Y2Kmeter_milkdrop PRIVATE Y2KMETER_MILKDROP_ONLY=1)

# MSVC: 强制按 UTF-8 解析源码，支持中文注释与字符串
if (MSVC)
  target_compile_options(Y2Kmeter PRIVATE /utf-8)
  target_compile_options(Y2Kmeter_milkdrop PRIVATE /utf-8)
endif()

set(Y2KM_PLUGIN_SOURCES
  PluginProcessor.cpp
  PluginProcessor.h
  PluginEditor.cpp
  PluginEditor.h

  # === 音频分析层（Phase B / D）===
  source/analysis/LoudnessMeter.h
  source/analysis/LoudnessMeter.cpp
  source/analysis/AnalyserHub.h
  source/analysis/AnalyserHub.cpp
  source/analysis/PhaseCorrelator.cpp
  source/analysis/DynamicRangeMeter.cpp
  # 音高（chroma）跟踪：Waveform 的 PITCH 染色（纯 C++，不依赖 JUCE）
  source/analysis/PitchTracker.h
  source/analysis/PitchTracker.cpp
  # 齿音检测：带通 + 包络 + 迟滞门限
  source/analysis/SibilanceDetector.h
  source/analysis/SibilanceDetector.cpp
  # v2.9.9 补充：录音机后端（pre-gain 原始输入 → 32-bit float WAV）
  source/analysis/AudioRecorder.h
  source/analysis/RecorderMonitor.h
  source/analysis/AudioRecorder.cpp
  # 扒谱模块钢琴键纯正弦波发声核心（零 JUCE 依赖，无锁音频线程安全）
  source/analysis/PianoSineSynth.h
  # 多分辨率单帧解析重分配语谱图引擎（纯 C++17，零 JUCE 依赖）
  source/analysis/MultiResSpectrogramEngine.h

  # === 实时 BPM / 调性分析（v3.1）===
  #   music/ 下除 MusicAnalysisEngine 外全部是纯 C++（不依赖 JUCE），
  #   供 tests/music_analysis_test.cpp 直接链接。
  source/analysis/music/MusicAnalysisTypes.h
  source/analysis/music/RealFft.h
  source/analysis/music/RealFft.cpp
  source/analysis/music/TempoEstimator.h
  source/analysis/music/TempoEstimator.cpp
  source/analysis/music/KeyEstimator.h
  source/analysis/music/KeyEstimator.cpp
  source/analysis/music/MusicAnalysisEngine.h
  source/analysis/music/MusicAnalysisEngine.cpp

  # === 性能计数系统 ===
  source/perf/PerformanceCounterSystem.h
  source/perf/PerformanceCounterSystem.cpp
  # v2.9.2：帧耗时统计日志（Y2K_ENABLE_FRAME_PERF_LOG 宏隔离，默认不编译内容）
  source/perf/FramePerfLog.h
  source/perf/FramePerfLog.cpp
  # v3.0.x：运行时诊断日志（现场排查：GL 卡死报告 / 看门狗 / Minidump）
  source/diag/Y2KDiagLog.h
  source/diag/Y2KDiagLog.cpp

  # === 模块化 UI 框架 ===

  source/ui/PinkXPStyle.h
  source/ui/PinkXPStyle.cpp
  source/ui/Millennium.cpp
  source/ui/Millennium.h
  source/ui/MillenniumGlyphs.h
  source/ui/MillenniumGlyphs.cpp
  source/ui/SkinCraft.h
  source/ui/SkinCraft.cpp
  source/ui/LiquidGlass.h
  source/ui/LiquidGlass.cpp
  source/ui/AcidMetal.h
  source/ui/AcidMetal.cpp
  source/ui/MetalGlint.h
  source/ui/PixelDesktop.h
  source/ui/PixelDesktop.cpp
  source/ui/Paper.h
  source/ui/Paper.cpp
  source/ui/SignalChrome.h
  source/ui/SignalChrome.cpp
  source/ui/SkinVariantMenu.h
  source/ui/ModulePanel.h
  source/ui/ModulePanel.cpp
  # 模块控制面板（v3.1 参数系统）：齿轮按钮展开的覆盖式参数抽屉
  source/ui/ModuleControlDrawer.h
  source/ui/ModuleSettingsLayout.h
  source/ui/ModuleControlDrawer.cpp
  source/ui/ModuleWorkspace.h
  source/ui/ModuleWorkspace.cpp
  source/ui/TitlePlayback.cpp
  source/ui/WindowTools.cpp
  source/ui/GlobalSettings.cpp
  source/ui/AppearancePanel.cpp
  source/ui/AppearancePanel.h
  source/ui/AppearanceLayout.h
  source/ui/ResponsiveLayoutSolver.h
  source/ui/PresetAccordionPopup.h
  source/ui/PresetAccordionPopup.cpp
  source/ui/ModuleStickyBackup.h
  source/ui/ModuleStickyBackup.cpp
  source/ui/PerlerBeadRaster.h
  source/ui/ModuleZOrder.h
  source/ui/VBlankPacer.h
  source/ui/MilkdropPresetIndex.h
  source/ui/MilkdropMacPresets.h
  source/ui/MilkdropLibrary.h
  source/ui/MilkdropPresetTagTable.h
  source/ui/MilkdropPresetTags.h
  # 悬停提示（HoverHelp）：按钮 / 仪表模块详细说明 + Pink XP 风格提示窗口
  source/ui/HoverHelp.h
  source/ui/HoverHelp.cpp
  # 5 秒首启场景 4 选 1 向导 + 四赛道定制新手引导
  source/ui/OnboardingFlow.h
  source/ui/OnboardingFlow.cpp
  source/ui/WelcomeInput.h
  source/ui/WelcomePanel.h
  source/ui/WelcomePanel.cpp
  source/ui/StyleThumbnail.h
  # Steam 老用户温和邀评非模态底条（运行期经 y2k::steam 隔离，非 Steam / VST3 零符号）
  source/ui/SteamReviewBanner.h
  source/ui/SteamReviewBanner.cpp
  # P02 桌面常驻三件套 + Steam 双轨自启（零插件污染、零 Steam 头泄漏）
  source/ui/SteamResidentHandoffDialog.h
  source/ui/SteamResidentHandoffDialog.cpp
  source/standalone/AutostartHelper.h
  source/standalone/PowerThrottleController.h
  source/standalone/PowerThrottleController.cpp
  source/standalone/WindowsWallpaperHost.h
  source/standalone/WindowsWallpaperHost.cpp
  # 进程级 UI 偏好（悬停提示开关 / 界面语言），独立于布局与预设
  source/ui/UiPrefs.h
  source/ui/UiPrefs.cpp
  # 界面国际化：语言包注册表 / 运行时切换 / 翻译查表（语言包见 i18n/*.lang）
  source/i18n/Localisation.h
  source/i18n/Localisation.cpp
  # v2.9.4：GL 直渲染统一框架（Spectrogram3D / Oscilloscope / OscilloscopeWave 基类）
  source/ui/GlDirectRenderer.h
  source/ui/GlDirectModule.h
  source/ui/GlDirectModule.cpp
  # === Toybox 点击解压互动（v3.0.0）===
  source/ui/toys/ToySkinRig.h
  source/ui/toys/ToyPhysics.h
  source/ui/toys/ToyGlTypes.h
  source/ui/toys/GlToyRenderer.h
  source/ui/toys/ToyKit.h
  source/ui/toys/ToyKit.cpp
  source/ui/toys/ToyEmoji.cpp
  source/ui/toys/ToyCanvasFx.cpp
  source/ui/toys/ToyModuleFx.cpp
  source/ui/toys/ToyTheme.cpp
  source/ui/toys/fx/ToyFx_Oscilloscope.cpp
  source/ui/toys/fx/ToyFx_WaveOsc.cpp
  source/ui/toys/fx/ToyFx_SpectrumFamily.cpp
  source/ui/toys/fx/ToyFx_StageMedia.cpp
  source/ui/toys/fx/ToyFx_StereoPhase.cpp
  source/ui/toys/fx/ToyFx_MetersAudio.cpp
  source/ui/toys/fx/ToyFx_MusicSysUtil.cpp
  # === 调色板重构（Palette Redesign）：OKLCH 生成器 + 新面板 + 主题库 ===
  source/ui/palette/OkLchUtils.h
  source/ui/palette/ThemeSpec.h
  source/ui/palette/ThemeSpec.cpp
  source/ui/palette/PaletteGenerator.h
  source/ui/palette/SkinPalettes.h
  source/ui/palette/PaletteGenerator.cpp
  source/ui/palette/ModulePalette.h
  source/ui/palette/ModulePalette.cpp
  source/ui/palette/PalettePanel.h
  source/ui/palette/PalettePanel.cpp
  source/ui/palette/ThemeLibrary.h
  source/ui/palette/ThemeLibrary.cpp
  # Milkdrop-only 宿主自动化参数定义（仅 milkdrop 变体使用，完整版不编译其内容）
  source/ui/MilkdropParamIds.h
  # 阶段1 性能改造：统一 UI 帧时钟节拍器（支持自适应降频）
  #   · 当前不强制接线，各模块仍旧在 AnalyserHub::startFrameDispatcher 的
  #     驱动下 onFrame 重绘；但源文件先入库，便于后续分阶段迁移。
  source/ui/UiFrameClock.h
  source/ui/UiFrameClock.cpp

  # === 自定义弹窗组件 ===
  source/ui/UpdateDialog.h
  source/ui/UpdateDialog.cpp
  source/ui/WorkshopBrowserWindow.h
  source/ui/WorkshopBrowserWindow.cpp
  source/ui/ShortCodeInputDialog.h
  source/ui/ShortCodeInputDialog.cpp

  # === 便携预设包（脱敏/校验/跨分辨率热应用/16:9 预览卡/一键桌搭短口令，零 Steam 依赖）===
  source/preset/Y2KPresetPackage.h
  source/preset/Y2KPresetPackage.cpp
  source/preset/DeskShortCode.h
  source/preset/DeskShortCode.cpp
  source/preset/Y2KWorkshopWeb.h
  source/preset/Y2KWorkshopWeb.cpp
  # P06: 9:16 竖屏工程录屏套框 + 极简 OBS 采集帮助弹窗
  source/preset/VerticalFramePresets.h
  source/preset/VerticalFramePresets.cpp
  source/ui/ObsGuideDialog.h
  source/ui/ObsGuideDialog.cpp
  # P09: 3 秒极速桌搭分享卡（纯 CPU 合成器 + 跨平台原生位图剪贴板 + 预览导出弹窗，零 Steam 依赖）
  source/ui/ClipboardImage.h
  source/ui/ClipboardImage.cpp
  source/ui/ShareCardRenderer.h
  source/ui/ShareCardRenderer.cpp
  source/ui/ShareCardDialog.h
  source/ui/ShareCardDialog.cpp

  # P08: 所见即所得「一键导出 Beat 视觉 MV」（离线步进渲染 + 原生硬件 MP4 编码，零 FFmpeg / 零 Steam 依赖）
  source/export/Mp4VideoEncoder.h
  source/export/BackgroundVideoReader.h
  source/export/OfflineVideoExporter.h
  source/export/OfflineVideoExporter.cpp
  source/cli/AiVideoCli.h
  source/cli/AiVideoCli.cpp
  source/ui/ExportVideoDialog.h
  source/ui/ExportVideoDialog.cpp

  # === 分析模块 ===
  source/ui/modules/LoudnessModule.h
  source/ui/modules/LoudnessModule.cpp
  source/ui/modules/MeterWidgets.h
source/ui/modules/OscilloscopeModule.h
source/ui/modules/OscilloscopeModule.cpp
  source/ui/HoldSlowMo.h
  source/analysis/BandSplit.h
  source/analysis/OscHistory.h
  source/analysis/OscilloscopeSync.h
  source/ui/modules/OscilloscopeGeom.h
  source/ui/modules/SpectrumModule.h
  source/ui/modules/SpectrumModule.cpp
  source/ui/modules/PhaseModule.h
  source/ui/modules/PhaseModule.cpp
  source/ui/modules/DynamicsModule.h
  source/ui/modules/DynamicsModule.cpp
  source/ui/modules/FineSplitModules.h
  source/ui/modules/FineSplitModules.cpp
  source/ui/modules/VuBarRenderer.inl
  source/ui/modules/VuNeedleRenderer.inl
  source/ui/modules/WaveformModule.h
  source/ui/modules/WaveformModule.cpp
  source/ui/modules/WovenScopeModule.h
  source/ui/modules/WovenScopeModule.cpp
  source/analysis/HarmonicPitchEngine.h
  source/ui/modules/LabRenderUtils.h
  source/ui/modules/HarmonicRollModule.h
  source/ui/modules/HarmonicRollModule.cpp
  source/ui/modules/VisualStageModule.h
  source/ui/modules/VisualStageModule.cpp
  source/ui/modules/SpectrogramModule.h
  source/ui/modules/SpectrogramModule.cpp
  source/ui/modules/Spectrogram3DModule.h
  source/ui/modules/Spectrogram3DModule.cpp
  source/ui/modules/StereoFieldModule.h
  source/ui/modules/StereoFieldModule.cpp
  source/ui/modules/StereoMapModule.h
  source/ui/modules/StereoMapModule.cpp
  source/ui/modules/TempoKeyModule.h
  source/ui/modules/TempoKeyModule.cpp
  # v2.9.9 补充：录音机模块（红点按钮 + 录制计时）
  source/ui/modules/RecorderModule.h
  source/ui/modules/RecorderDisplay.inl
  source/ui/modules/RecorderModule.cpp
  # v3.3：电脑状态模块 + 系统状态采集层（Windows：PDH / DXGI / D3DKMT / NVML /
  #   HWiNFO 共享内存 / LHM WMI；macOS：mach / IOKit；所需系统库由源文件内
  #   #pragma comment 链接，均为系统自带公开 API，无驱动）
  source/system/SystemStats.h
  source/system/SystemStats.cpp
  source/system/SystemStatsWin.cpp
  source/system/SystemStatsMac.cpp
  source/ui/modules/SystemMonitorModule.h
  source/ui/modules/SystemMonitorModule.cpp
  # P03：系统「正在播放」歌名/封面联动（Windows SMTC / macOS NowPlaying，融合进 Winamp 4th 磁吸专辑封面仓）
  source/system/SystemMediaInfo.h
  source/system/SystemMediaInfo.cpp
  source/system/SystemMediaInfo_win.cpp
  # P05：录屏美学「歌曲信息铭牌 / Track Card」（Standalone + VST3/AU 双端）
  source/ui/modules/TrackCardModule.h
  source/ui/modules/TrackCardModule.cpp
  source/ui/modules/LiveVisualModule.cpp
  source/ui/modules/LiquidChromeModule.cpp
  source/ui/modules/StereoSpeakersModule.cpp
  source/analysis/BandDynamics.h
  # v3.3：小工具模块（计算器 / 取色器 / 秒表 / 倒计时 / 音频换算 / 时钟 / 便签）
  source/ui/modules/UtilityModule.h
  source/ui/modules/UtilityModule.cpp
  source/ui/modules/UtilityTools.h
  source/ui/modules/UtilityTools.cpp
  source/ui/modules/ScreenColourSampler.h
  source/ui/modules/ScreenColourSampler.cpp
  # Winamp 经典播放器模块（仅 Standalone 独立版开放：3 段经典界面 + 10 段 EQ + .wsz 联网换肤 + 歌单中心与全球电台）
  source/ui/modules/winamp/WinampRadioStream.h
  source/ui/modules/winamp/WinampRadioStream.cpp
  source/ui/modules/winamp/WinampAudioEngine.h
  source/ui/modules/winamp/WinampAudioEngine.cpp
  source/ui/modules/winamp/WinampMediaSources.h
  source/ui/modules/winamp/WinampMediaSources.cpp
  source/ui/modules/winamp/WinampPlaylistHub.h
  source/ui/modules/winamp/WinampPlaylistHub.cpp
  source/ui/modules/winamp/WinampDockLayout.h
  source/ui/modules/winamp/WinampDockLayout.cpp
  source/ui/modules/winamp/WinampSkin.h
  source/ui/modules/winamp/WinampSkin.cpp
  source/ui/modules/winamp/WmpSkin.h
  source/ui/modules/winamp/WmpSkin.cpp
  source/ui/modules/winamp/WmpSkinRuntime.h
  source/ui/modules/winamp/WmpSkinRuntime.cpp
  source/ui/modules/winamp/WinampSkinMuseum.h
  source/ui/modules/winamp/WinampSkinMuseum.cpp
  source/ui/modules/winamp/WinampSkinBrowser.h
  source/ui/modules/winamp/WinampSkinBrowser.cpp
  source/ui/modules/winamp/WinampVectorRenderer.h
  source/ui/modules/winamp/WinampVectorRenderer.cpp
  source/ui/modules/WinampModule.h
  source/ui/modules/WinampModule.cpp
  source/ui/modules/VirtuPetModule.h
  source/ui/modules/VirtuPetModule.cpp
  source/ui/modules/VirtuPetDex.h
  source/ui/modules/VirtuPetDex.cpp
  source/ui/modules/MilkdropModule.h
  source/ui/modules/MilkdropModule.cpp
  source/ui/modules/ProjectMApi.h
  source/ui/modules/ProjectMApi.cpp

  # === Standalone 自定义入口（仅 Standalone 构建时启用，内部已用宏保护）===

  source/standalone/Y2KStandaloneApp.cpp
  source/standalone/Y2KTrayController.h
  source/standalone/TaskbarBackdropIntegration.h
  source/standalone/TaskbarBackdropIntegration.cpp
  source/standalone/ClickThroughNoticeDialog.h
  source/standalone/CloseActionDialog.h
  source/standalone/GlobalClickThroughHotkey.h
  source/standalone/MacAppLifecycle.h
  source/ui/GlOpacityPass.h
  source/ui/BackdropMenuWidgets.h
  source/ui/WindowClickThrough.h
  source/ui/WindowsFullScreenGuard.h
  source/ui/WinStickDesktopIcons.h
  source/ui/WinStickDesktopIcons.cpp
  source/ui/WinBorderlessEdgeResizer.h
  source/ui/AlwaysAboveMainGuard.h
  source/standalone/WasapiLoopbackCapture.h
  source/standalone/WasapiLoopbackCapture.cpp
  # 定向程序音频采集（Application Audio Capture）的目标枚举：
  #   音频会话 + 顶层窗口 → Source 下拉里的程序列表；非 Windows 为空实现
  source/standalone/AppAudioTargets.h
  source/standalone/AppAudioTargets.cpp

  source/network/Version.h
  source/network/Version.cpp
  source/network/TelemetryClient.h
  source/network/TelemetryClient.cpp
  source/network/UpdateChecker.h
  source/network/UpdateChecker.cpp

  # === Steam 薄封装（成就）===
  #   · Y2KSteam.h/.cpp：只持有后端函数表，零 Steamworks 依赖 → 进共享清单安全。
  #   · Y2KAchievements.h/.cpp：成就触发逻辑 + 跨会话累计值。
  #   · 真实 Steamworks 后端 Y2KSteamSteamworks.cpp **不**在这里 —— 它只被
  #     Y2K_STEAM_BUILD=ON 时的 Y2Kmeter_Standalone 单独编译（见文件末尾
  #     的 Steamworks 段），保证 VST3 目标永远链接不到 Steam。
  source/steam/Y2KSteam.h
  source/steam/Y2KSteam.cpp
  source/steam/Y2KWorkshop.h
  source/steam/Y2KWorkshop.cpp
  source/steam/Y2KAchievements.h
  source/steam/Y2KAchievements.cpp
)

if (Y2K_PETJAM_INTEGRATED)
  list(APPEND Y2KM_PLUGIN_SOURCES
    source/ui/modules/petjam/OrbitPinball.cpp
    source/ui/modules/petjam/PetRoomMotion.cpp
    source/ui/modules/petjam/PetRoomPlay.cpp
    source/ui/modules/petjam/PetRoomProps.cpp
    source/ui/modules/petjam/PetShop.cpp
    source/ui/modules/petjam/GinjiArt.cpp
    source/ui/modules/petjam/PetJamHost.cpp)
endif()
target_sources(Y2Kmeter PRIVATE ${Y2KM_PLUGIN_SOURCES})
target_sources(Y2Kmeter_milkdrop PRIVATE ${Y2KM_PLUGIN_SOURCES})

# ==========================================================
# macOS 专属源文件：桌面音频采集 + 音频转储调试 + Milkdrop 子窗口绑定
#   · MacDesktopAudioCapture.h/.mm —— ScreenCaptureKit 桌面音频采集
#   · AudioDumpRecorder.h/.cpp     —— macOS Standalone 调试用音频转储
#   · MilkdropModule_mac.h/.mm     —— overlay NSWindow 绑定为父窗口子窗口
#   · Windows 构建中完全不编译这些文件，保持主干零影响。
# ==========================================================
if (APPLE)
  set(Y2KM_PLUGIN_SOURCES_APPLE
    source/standalone/MacDesktopAudioCapture.h
    source/standalone/MacDesktopAudioCapture.mm
    source/standalone/MacAppLifecycle_mac.mm
    source/system/SystemMediaInfo_mac.mm
    source/ui/ClipboardImage_mac.mm
    source/ui/MacImageDecode_mac.mm
    source/export/Mp4VideoEncoder_mac.mm
    source/export/BackgroundVideoReader_mac.mm
    source/standalone/AudioDumpRecorder.h
    source/standalone/AudioDumpRecorder.cpp
    source/ui/modules/MilkdropModule_mac.h
    source/ui/modules/MilkdropModule_mac.mm
    # v3.3：小工具取色器 —— 系统取色放大镜 NSColorSampler（AppKit，无需屏幕录制授权）
    source/ui/modules/ScreenColourSampler_mac.mm
  )
  target_sources(Y2Kmeter PRIVATE ${Y2KM_PLUGIN_SOURCES_APPLE})
  target_sources(Y2Kmeter_milkdrop PRIVATE ${Y2KM_PLUGIN_SOURCES_APPLE})
endif()

target_include_directories(Y2Kmeter PRIVATE
  ${CMAKE_CURRENT_SOURCE_DIR}
  ${Y2KM_PROJECTM_INCLUDE}
)

target_include_directories(Y2Kmeter_milkdrop PRIVATE
  ${CMAKE_CURRENT_SOURCE_DIR}
  ${Y2KM_PROJECTM_INCLUDE}
)

set(Y2KM_COMMON_LINK_LIBS
  Y2Kmeter_BinaryData
  Y2KI18nData
  Y2KSkinFontData
  juce::juce_audio_utils
  juce::juce_dsp
  juce::juce_javascript
  # GPU 合成层：Editor 里挂 juce::OpenGLContext 后，整个绘制管线会被翻译
  # 成 GL 批次在 GPU 上执行。
  #   · Windows：JUCE 为 Editor 的 HWND 创建一个 GL 子窗口，底层走系统 OpenGL
  #     / 硬件驱动（或 ANGLE 回退到 D3D）。
  #   · macOS：JUCE 走 NSOpenGLContext，Apple Silicon 下底层走 Metal。
  #   软光栅路径下的 fillCGRect / drawGlyphs / fillPath / strokePath 等 CPU
  #   热点消失，主线程只剩 draw 批次组装与提交。Standalone 与 VST3 共用同
  #   一个 Editor，两种形态都受益。
  juce::juce_opengl
)

if (Y2K_PETJAM_INTEGRATED)
  juce_add_binary_data(Y2KOrbitArt
    HEADER_NAME OrbitArt.h
    NAMESPACE   Y2KOrbitArt
    SOURCES
      source/ui/modules/petjam/art/FlightDeck.png
      source/ui/modules/petjam/art/FlightCabin.png
  )
  list(APPEND Y2KM_COMMON_LINK_LIBS Y2KOrbitArt)
endif()

target_link_libraries(Y2Kmeter PRIVATE ${Y2KM_COMMON_LINK_LIBS})
target_link_libraries(Y2Kmeter_milkdrop PRIVATE ${Y2KM_COMMON_LINK_LIBS})

# Windows 下 WASAPI Loopback 采集（source/standalone/WasapiLoopbackCapture.cpp）所需系统库：
#   · ole32 / uuid —— CoCreateInstance / IID_IMMDeviceEnumerator 等 COM 符号
#   · avrt         —— AvSetMmThreadCharacteristics（把采集线程提升为 Pro Audio 优先级，
#                      减少 loopback 丢帧；未启用 loopback 时不会调用，纯开销 0）
#   · mmdevapi     —— ActivateAudioInterfaceAsync（定向程序采集 = 进程级回环的激活入口）
#   · version      —— GetFileVersionInfo（读 exe 的 FileDescription 作为程序显示名，
#                      见 source/standalone/AppAudioTargets.cpp）
#   两者都是系统自带 DLL（Win8+ / 全版本），不引入新的分发依赖。
if (WIN32)
  set(Y2KM_PLUGIN_SOURCES_WIN
    source/export/Mp4VideoEncoder_win.cpp
    source/export/BackgroundVideoReader_win.cpp
  )
  target_sources(Y2Kmeter PRIVATE ${Y2KM_PLUGIN_SOURCES_WIN})
  target_sources(Y2Kmeter_milkdrop PRIVATE ${Y2KM_PLUGIN_SOURCES_WIN})

  target_link_libraries(Y2Kmeter PRIVATE ole32 uuid avrt mmdevapi version)
  target_link_libraries(Y2Kmeter_milkdrop PRIVATE ole32 uuid avrt mmdevapi version)
  # v3.3 电脑状态模块：PDH 性能计数器 / DXGI 显卡枚举 / WMI（读取用户自行运行的
  #   LibreHardwareMonitor 温度）。源文件里也有 #pragma comment，这里显式列出便于审阅。
  # P01 遥测插件异步请求：winhttp
  # P08 原生 Windows Media Foundation H.264 + AAC 硬件 MP4 编码：mfplat / mfreadwrite / mfuuid / mf
  target_link_libraries(Y2Kmeter PRIVATE pdh dxgi wbemuuid oleaut32 winhttp mfplat mfreadwrite mfuuid mf)
  target_link_libraries(Y2Kmeter_milkdrop PRIVATE pdh dxgi wbemuuid oleaut32 winhttp mfplat mfreadwrite mfuuid mf)
endif()

# ==========================================================
# macOS 下 MacDesktopAudioCapture.mm 所需系统 framework
#   · ScreenCaptureKit —— 桌面 / 系统音频采集入口
#   · AVFoundation     —— 音频格式描述、设备管理
#   · CoreMedia        —— CMSampleBuffer / CMFormatDescription
#   · Foundation       —— NSObject / NSArray / Dispatch 等基础运行时
#   · 仅 APPLE 分支链接，Windows 不涉及任何变更。
# ==========================================================
if (APPLE)
  target_link_libraries(Y2Kmeter PRIVATE
    "-framework ScreenCaptureKit"
    "-framework AVFoundation"
    "-framework CoreMedia"
    "-framework CoreVideo"
    "-framework Foundation"
    "-framework Carbon"
    "-framework ImageIO"
  )
  target_link_libraries(Y2Kmeter_milkdrop PRIVATE
    "-framework ScreenCaptureKit"
    "-framework AVFoundation"
    "-framework CoreMedia"
    "-framework CoreVideo"
    "-framework Foundation"
    "-framework Carbon"
    "-framework ImageIO"
  )
endif()

# ==========================================================
# MSVC 调试信息策略：/Z7（把调试符号打进 .obj，不生成共享 PDB）
#   · 原因：在 CLion + CMake + 多线程 /MP 编译下，
#     多个 cl.exe 同时写同一个 Y2Kmeter_SharedCode.pdb 极易触发
#     C1090 "PDB API 调用失败，错误代码 3"（mspdbsrv.exe 竞争 / 文件占用）
#   · /Z7 等价于 /Zi 的调试体验，区别只是把 DWARF-like 调试段嵌入每个 .obj，
#     Linker 汇总时再生成可调试的 .exe / .pdb，不需要编译期共享 PDB
#   · 仅在 MSVC 下生效；其它工具链完全不受影响
# ==========================================================
if (MSVC)
  target_compile_options(Y2Kmeter PRIVATE /MP)
  target_compile_options(Y2Kmeter_milkdrop PRIVATE /MP)

  target_compile_options(Y2Kmeter PRIVATE
    $<$<CONFIG:Debug>:/Z7>
    $<$<CONFIG:RelWithDebInfo>:/Z7>
  )
  target_compile_options(Y2Kmeter_milkdrop PRIVATE
    $<$<CONFIG:Debug>:/Z7>
    $<$<CONFIG:RelWithDebInfo>:/Z7>
  )

  target_compile_options(Y2Kmeter PRIVATE
    $<$<CONFIG:Release>:/O2 /Ob3 /Oi /Ot /Gy /Gw>
  )
  target_compile_options(Y2Kmeter_milkdrop PRIVATE
    $<$<CONFIG:Release>:/O2 /Ob3 /Oi /Ot /Gy /Gw>
  )

  target_link_options(Y2Kmeter PRIVATE
    $<$<CONFIG:Release>:/OPT:REF /OPT:ICF>
  )
  target_link_options(Y2Kmeter_milkdrop PRIVATE
    $<$<CONFIG:Release>:/OPT:REF /OPT:ICF>
  )

endif()

# ==========================================================
# LTO / PGO 应用到插件本体与 JUCE 生成的格式 target
# ==========================================================
set(Y2K_IPO_SUPPORTED FALSE)
if (Y2K_ENABLE_LTO)
  include(CheckIPOSupported)
  check_ipo_supported(RESULT Y2K_IPO_SUPPORTED OUTPUT Y2K_IPO_ERROR LANGUAGES CXX)
  if (Y2K_IPO_SUPPORTED)
    message(STATUS "Y2Kmeter: LTO/IPO enabled for Release and MinSizeRel (RelWithDebInfo excluded for faster dev builds)")
  else()
    message(WARNING "Y2Kmeter: LTO/IPO requested but not supported by this toolchain: ${Y2K_IPO_ERROR}")
  endif()
endif()

function(y2k_apply_release_lto target_name)
  if (NOT TARGET "${target_name}")
    return()
  endif()

  if (Y2K_ENABLE_LTO AND Y2K_IPO_SUPPORTED)
    # 只在 Release / MinSizeRel 开 LTO；RelWithDebInfo 是日常开发/排障配置，
    # LTO（/GL + /LTCG）会拖慢编译与链接，开发迭代应关闭。
    set_property(TARGET "${target_name}" PROPERTY INTERPROCEDURAL_OPTIMIZATION_RELEASE TRUE)
    set_property(TARGET "${target_name}" PROPERTY INTERPROCEDURAL_OPTIMIZATION_MINSIZEREL TRUE)
  endif()
endfunction()

function(y2k_apply_release_pgo target_name)
  if (NOT TARGET "${target_name}" OR Y2K_PGO_MODE STREQUAL "OFF")
    return()
  endif()

  file(MAKE_DIRECTORY "${Y2K_PGO_DATA_DIR}")

  if (CMAKE_CXX_COMPILER_ID STREQUAL "MSVC")
    set(_pgd_file "${Y2K_PGO_DATA_DIR}/${target_name}.pgd")

    # MSVC PGO is link-time PGO, so force /GL + /LTCG on the trained Release target.
    target_compile_options("${target_name}" PRIVATE
      $<$<CONFIG:Release>:/GL>
    )
    target_link_options("${target_name}" PRIVATE
      $<$<CONFIG:Release>:/LTCG>
    )

    if (Y2K_PGO_MODE STREQUAL "GENERATE")
      target_link_options("${target_name}" PRIVATE
        $<$<CONFIG:Release>:/GENPROFILE:PGD=${_pgd_file}>
      )
    elseif (Y2K_PGO_MODE STREQUAL "USE")
      target_link_options("${target_name}" PRIVATE
        $<$<CONFIG:Release>:/USEPROFILE:PGD=${_pgd_file}>
      )
    endif()
  elseif (CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
    if (Y2K_PGO_MODE STREQUAL "GENERATE")
      target_compile_options("${target_name}" PRIVATE
        $<$<CONFIG:Release>:-fprofile-generate=${Y2K_PGO_DATA_DIR}>
      )
      target_link_options("${target_name}" PRIVATE
        $<$<CONFIG:Release>:-fprofile-generate=${Y2K_PGO_DATA_DIR}>
      )
    elseif (Y2K_PGO_MODE STREQUAL "USE")
      target_compile_options("${target_name}" PRIVATE
        $<$<CONFIG:Release>:-fprofile-use=${Y2K_PGO_DATA_DIR}>
        $<$<CONFIG:Release>:-fprofile-correction>
      )
      target_link_options("${target_name}" PRIVATE
        $<$<CONFIG:Release>:-fprofile-use=${Y2K_PGO_DATA_DIR}>
      )
    endif()
  else()
    message(WARNING
      "Y2Kmeter: Y2K_PGO_MODE=${Y2K_PGO_MODE} was requested, "
      "but automatic PGO flags are only configured for MSVC and GNU compilers.")
  endif()
endfunction()

foreach(_y2k_target IN ITEMS
    Y2Kmeter
    Y2Kmeter_SharedCode
    Y2Kmeter_VST3
    Y2Kmeter_AU
    Y2Kmeter_Standalone
    Y2Kmeter_milkdrop
    Y2Kmeter_milkdrop_SharedCode
    Y2Kmeter_milkdrop_VST3
    Y2Kmeter_milkdrop_AU)
  y2k_apply_release_lto("${_y2k_target}")
  y2k_apply_release_pgo("${_y2k_target}")
endforeach()

# ==========================================================
# Standalone EXE 图标（Windows）
#   · 通过一个独立的 .rc 把 assets/icon.ico 作为 EXE 的主图标嵌入。
#   · juce_add_plugin 的 ICON_BIG/ICON_SMALL 需要 png，这里我们已有 .ico，
#     所以绕过 JUCE，直接把 .rc 编译成 .res 再链接。
#   · 关键：不使用 target_sources 直接添加 .rc 文件，因为 CMake 会把它
#     当作 RC 源文件并把 target 的所有 INCLUDE_DIRECTORIES 作为 /I 参数
#     传给 rc.exe。JUCE 模块 + VST3 SDK 路径极多，命令行轻松超过 32767
#     字符上限，触发 NMAKE U1095（rc.exe 命令过长）。
#   · 改为用自定义命令以最小参数（仅 /fo 输出路径）调用 rc.exe，.res
#     结果直接作为链接输入，完全绕过命令行长度的限制。
#   · 不影响 VST3 / AAX 等其它格式的构建；非 Windows 平台上此段静默跳过。
#   · JUCE 默认生成的 Y2Kmeter_resources.rc（VERSION_INFO）与本 RC 并存，
#     互相不干扰（ID 不冲突）。
# ==========================================================
if (WIN32 AND TARGET Y2Kmeter_Standalone)
  set(Y2KM_APP_ICON_RC  "${CMAKE_CURRENT_SOURCE_DIR}/assets/app_icon.rc")
  set(Y2KM_APP_ICON_RES "${CMAKE_CURRENT_BINARY_DIR}/app_icon.res")
  set(Y2KM_APP_ICON_ICO "${CMAKE_CURRENT_SOURCE_DIR}/assets/icon.ico")

  add_custom_command(
    OUTPUT "${Y2KM_APP_ICON_RES}"
    COMMAND "${CMAKE_RC_COMPILER}" /nologo /fo "${Y2KM_APP_ICON_RES}" "${Y2KM_APP_ICON_RC}"
    DEPENDS "${Y2KM_APP_ICON_RC}" "${Y2KM_APP_ICON_ICO}"
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/assets"
    COMMENT "Compiling Windows resource (app icon)"
    VERBATIM
  )

  # EXTERNAL_OBJECT 告诉 CMake 这个 .res 已经是编译好的对象文件，
  # 应直接作为链接器输入（而非再次编译），确保图标正确嵌入 EXE。
  set_source_files_properties("${Y2KM_APP_ICON_RES}" PROPERTIES
    EXTERNAL_OBJECT TRUE
    GENERATED TRUE
  )
  target_sources(Y2Kmeter_Standalone PRIVATE "${Y2KM_APP_ICON_RES}")
endif()

# ==========================================================
# Steamworks（仅 Y2K_STEAM_BUILD=ON，Windows / macOS，仅 Standalone）
#
#   隔离保证：
#     · 默认构建不进入本块 → 不编译后端、不链接 steam_api64.lib、
#       产物不产生任何 Steam 导入（可在没有 steam_api64.dll 的机器上启动）。
#     · 只有 Y2Kmeter_Standalone 获得 Y2K_STEAM 宏与后端源码；
#       Y2Kmeter / Y2Kmeter_milkdrop（VST3/AU 共享代码）完全不参与，
#       因此插件宿主里永远不会加载 Steam DLL。
#     · 共享代码里的成就埋点通过 y2k::steam 的函数表转发：未注册后端时
#       全部走空实现，所以"没有 Steam 后端"与"Steam 不可用"是同一条代码路径。
#
#   SDK 路径处理：
#     官方 SDK 常放在含中文的目录（如 I:/Steam相关/SteamSdk）。MSVC 的链接器
#     对非 ASCII 路径偶发解析失败，因此这里把用得到的头文件 / .lib / .dll
#     先复制到 ${CMAKE_BINARY_DIR}/steam_sdk（纯 ASCII）再使用。
# ==========================================================
if (APPLE)
  # Reusing a bundle across channels can leave stale SDK files under Contents.
  if (DEFINED Y2KM_MAC_STEAM_TREE AND
      ((Y2KM_MAC_STEAM_TREE AND NOT Y2K_STEAM_BUILD) OR
       (NOT Y2KM_MAC_STEAM_TREE AND Y2K_STEAM_BUILD)))
    message(FATAL_ERROR "Use separate macOS build directories for Steam and the installer.")
  endif()
  set(Y2KM_MAC_STEAM_TREE "${Y2K_STEAM_BUILD}" CACHE INTERNAL "macOS Steam channel")
endif()
if (Y2K_STEAM_BUILD)
  if (NOT WIN32 AND NOT CMAKE_SYSTEM_NAME STREQUAL "Darwin")
    message(FATAL_ERROR "Y2K_STEAM_BUILD supports Windows and macOS only")
  endif()
  if (NOT TARGET Y2Kmeter_Standalone)
    message(FATAL_ERROR "Y2K_STEAM_BUILD 需要 Y2Kmeter_Standalone 目标")
  endif()

  set(Y2KM_STEAM_SDK "" CACHE PATH "Steamworks SDK 根目录（含 public/ 与 redistributable_bin/）")
  if (Y2KM_STEAM_SDK STREQUAL "" AND WIN32)
    set(Y2KM_STEAM_SDK "I:/Steam相关/SteamSdk")
  elseif (Y2KM_STEAM_SDK STREQUAL "")
    set(Y2KM_STEAM_SDK "$ENV{Y2KM_STEAM_SDK}")
  endif()

  set(_steam_src_inc "${Y2KM_STEAM_SDK}/public/steam")
  if (APPLE)
    # Valve ships both slices with install name @loader_path/libsteam_api.dylib.
    set(_steam_inc "${Y2KM_STEAM_SDK}/public")
    set(_steam_lib "${Y2KM_STEAM_SDK}/redistributable_bin/osx/libsteam_api.dylib")
    if (NOT EXISTS "${_steam_src_inc}/steam_api.h" OR NOT EXISTS "${_steam_lib}")
      message(FATAL_ERROR "Set Y2KM_STEAM_SDK to the SDK containing public/steam and redistributable_bin/osx")
    endif()
    execute_process(COMMAND /usr/bin/lipo "${_steam_lib}" -verify_arch ${CMAKE_OSX_ARCHITECTURES}
                    COMMAND_ERROR_IS_FATAL ANY)
    set_property(TARGET Y2Kmeter_Standalone PROPERTY SKIP_BUILD_RPATH TRUE)
  else()
    set(_steam_src_lib "${Y2KM_STEAM_SDK}/redistributable_bin/win64/steam_api64.lib")
    set(_steam_src_dll "${Y2KM_STEAM_SDK}/redistributable_bin/win64/steam_api64.dll")

    foreach(_f "${_steam_src_inc}/steam_api.h" "${_steam_src_lib}" "${_steam_src_dll}")
      if (NOT EXISTS "${_f}")
        message(FATAL_ERROR
          "Steamworks SDK 文件缺失：${_f}\n"
          "请检查 -DY2KM_STEAM_SDK=<SDK 根目录>（当前 '${Y2KM_STEAM_SDK}'）")
      endif()
    endforeach()

    # ---- 复制到 ASCII 暂存目录（构建目录内，不进产物）----
    set(_steam_stage "${CMAKE_BINARY_DIR}/steam_sdk")
    file(MAKE_DIRECTORY "${_steam_stage}/public" "${_steam_stage}/lib")
    # copy_directory 复制的是"目录内容"，结果固定为 <stage>/public/steam/*.h，
    #   与官方 SDK 的 #include <steam/steam_api.h> 路径一致。
    execute_process(
      COMMAND "${CMAKE_COMMAND}" -E copy_directory "${_steam_src_inc}" "${_steam_stage}/public/steam"
      RESULT_VARIABLE _steam_copy_result)
    if (NOT _steam_copy_result EQUAL 0)
      message(FATAL_ERROR "复制 Steamworks 头文件失败：${_steam_src_inc}")
    endif()
    file(COPY "${_steam_src_lib}" "${_steam_src_dll}" DESTINATION "${_steam_stage}/lib")

    set(_steam_inc "${_steam_stage}/public")
    set(_steam_lib "${_steam_stage}/lib/steam_api64.lib")
    set(_steam_dll "${_steam_stage}/lib/steam_api64.dll")
  endif()

  target_compile_definitions(Y2Kmeter_Standalone PRIVATE Y2K_STEAM=1)
  target_include_directories(Y2Kmeter_Standalone PRIVATE "${_steam_inc}")

  # 本目标会编译 source/steam/Y2KSteamSteamworks.cpp（含中文注释），
  #   必须显式按 UTF-8 解析，避免 MSVC 按本地 ANSI 代码页误读注释。
  #   /wd4828：官方 SDK 的部分头文件里带有非 UTF-8 字节（Latin-1 注释），
  #     /utf-8 下会对它们报 C4828 警告；这些内容只在注释里，直接静音。
  if (MSVC)
    target_compile_options(Y2Kmeter_Standalone PRIVATE /utf-8 /wd4828)
  endif()

  # 真实后端只在这里出现：静态初始化阶段把函数表注册给 y2k::steam / y2k::steam::workshop
  target_sources(Y2Kmeter_Standalone PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/source/steam/Y2KSteamSteamworks.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/source/steam/Y2KWorkshopSteamworks.cpp"
  )

  target_link_libraries(Y2Kmeter_Standalone PRIVATE "${_steam_lib}")

  if (APPLE)
    add_custom_command(TARGET Y2Kmeter_Standalone POST_BUILD
      COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${_steam_lib}"
              "$<TARGET_FILE_DIR:Y2Kmeter_Standalone>/libsteam_api.dylib"
      COMMENT "Y2Kmeter[Steam]: embed Steamworks beside the macOS executable"
      VERBATIM)
  else()
    add_custom_command(TARGET Y2Kmeter_Standalone POST_BUILD
      COMMAND ${CMAKE_COMMAND} -E copy_if_different "${_steam_dll}"
              "$<TARGET_FILE_DIR:Y2Kmeter_Standalone>/steam_api64.dll"
      COMMENT "Y2Kmeter[Steam]: copy steam_api64.dll"
      VERBATIM
    )

    # 开发期专用：steam_appid.txt 放在构建产物目录，便于脱离 Steam 客户端调试。
    #   ★ 只存在于 build-steam 产物目录，build_steam.ps1 打包时会显式排除。
    set(Y2KM_STEAM_APPID_TXT "${CMAKE_CURRENT_SOURCE_DIR}/cmake/steam_appid.txt")
    if (EXISTS "${Y2KM_STEAM_APPID_TXT}")
      add_custom_command(TARGET Y2Kmeter_Standalone POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different "${Y2KM_STEAM_APPID_TXT}"
                "$<TARGET_FILE_DIR:Y2Kmeter_Standalone>/steam_appid.txt"
        COMMENT "Y2Kmeter[Steam]: write dev-only steam_appid.txt (never shipped)"
        VERBATIM
      )
    endif()
  endif()

  message(STATUS "Y2Kmeter: Steam build ENABLED  (SDK: ${Y2KM_STEAM_SDK})")
  message(STATUS "Y2Kmeter: Steam backend target  = Y2Kmeter_Standalone only")
else()
  message(STATUS "Y2Kmeter: Steam build disabled (normal installer build)")
endif()

# ==========================================================
# Standalone Dock 图标（macOS）
#   · 显式绑定 Icon.icns，避免仅靠生成流程隐式注入导致部分构建产物图标缺失。
#   · 仅 APPLE 分支执行，Windows 构建无感知。
# ==========================================================
if (APPLE AND TARGET Y2Kmeter_Standalone)
  set_target_properties(Y2Kmeter_Standalone PROPERTIES
    MACOSX_BUNDLE_ICON_FILE "Icon.icns"
  )

  # 注入 ATS（App Transport Security）例外：允许 iisaacbeats.cn 的 HTTPS 连接
  # 即使在开发/非签名构建或 VPN SSL 中间人环境下也不被 NSURLSession 拦截。
  # 仅针对该单个域名放行，不影响其他 HTTPS 连接。
  # 注意：VERBATIM 会将 2>/dev/null || true 转义成字面参数，必须经由 /bin/sh -c 执行，
  # 并将 Info.plist 路径作为 $1 传入，兼容含空格/中文的构建路径且保证增量构建幂等。
  set(_y2km_ats_script
    "PLIST=\"$1\"; /usr/libexec/PlistBuddy -c 'Add :NSAppTransportSecurity dict' \"$PLIST\" 2>/dev/null || true; /usr/libexec/PlistBuddy -c 'Add :NSAppTransportSecurity:NSExceptionDomains dict' \"$PLIST\" 2>/dev/null || true; /usr/libexec/PlistBuddy -c 'Add :NSAppTransportSecurity:NSExceptionDomains:iisaacbeats.cn dict' \"$PLIST\" 2>/dev/null || true; /usr/libexec/PlistBuddy -c 'Add :NSAppTransportSecurity:NSExceptionDomains:iisaacbeats.cn:NSExceptionAllowsInsecureHTTPLoads bool true' \"$PLIST\" 2>/dev/null || true; /usr/libexec/PlistBuddy -c 'Add :NSAppTransportSecurity:NSExceptionDomains:iisaacbeats.cn:NSIncludesSubdomains bool true' \"$PLIST\" 2>/dev/null || true; /usr/libexec/PlistBuddy -c 'Add :NSAppTransportSecurity:NSExceptionDomains:iisaacbeats.cn:NSTemporaryExceptionAllowsInsecureHTTPLoads bool true' \"$PLIST\" 2>/dev/null || true")
  add_custom_command(TARGET Y2Kmeter_Standalone POST_BUILD
    COMMAND /usr/bin/plutil -replace NSScreenCaptureUsageDescription -string
      "Y2Kmeter analyzes the audio playing on your Mac. It does not save screen images."
      "$<TARGET_BUNDLE_DIR:Y2Kmeter_Standalone>/Contents/Info.plist"
    COMMAND /bin/sh -c "${_y2km_ats_script}" _
      "$<TARGET_BUNDLE_DIR:Y2Kmeter_Standalone>/Contents/Info.plist"
    COMMENT "Y2Kmeter[Standalone]: inject ATS exception for iisaacbeats.cn"
    VERBATIM
  )
endif()

# ==========================================================
# VirtuPet 模块的动画 / 蛋资源打包（macOS）
#   · 运行时查找逻辑（VirtuPetModule.cpp 中的 findVirtuPetSubDir）会优先从
#     本 bundle 的 Contents/Resources/assets/VirtuPet 读取，因此构建数 bundle
#     后需要把源仓库 assets/VirtuPet 同步进去。
#   · Windows：使用 ZIP 压缩包 + 安装后解压方式（Y2Kmeter_installer.iss 处理），
#     避免 Inno Setup 逐个复制 2652 个 PNG 导致的性能问题。
#   · macOS：保持散装文件拷贝进 .app Bundle。
#     macOS 使用自包含 Bundle 体系 + DMG 镜像，不存在 Windows Inno Setup 的
#     "大量零散文件拖慢安装"问题；且 Bundle 内文件由 Finder 直接管理，无需
#     运行时解压步骤。如需后续迁移为 ZIP 方案，需同步修改 VirtuPetModule.cpp
#     添加首次启动时的 ZIP 解压逻辑。
#   · Windows / Linux：暂按源仓库 / 运行目录兜底（Y2Kmeter_installer.iss 另行处理），
#     这里的 bundle 路径模式只适用于 macOS .app / .vst3。
# ==========================================================
if (APPLE)
  set(Y2KM_VIRTUPET_SRC "${CMAKE_CURRENT_SOURCE_DIR}/assets/VirtuPet")

  function(y2km_copy_virtupet_into_bundle tgt bundle_subpath)
    if (NOT TARGET ${tgt})
      return()
    endif()

    # JUCE 会把产物放在 $<TARGET_BUNDLE_DIR:${tgt}>，指向 bundle 根（.vst3 / .app）
    add_custom_command(TARGET ${tgt} POST_BUILD
      COMMAND ${CMAKE_COMMAND} -E rm -rf
              "$<TARGET_BUNDLE_DIR:${tgt}>/Contents/Resources/assets/VirtuPet"
      COMMAND ${CMAKE_COMMAND} -E make_directory
              "$<TARGET_BUNDLE_DIR:${tgt}>/Contents/Resources/assets"
      COMMAND ${CMAKE_COMMAND} -E copy_directory
              "${Y2KM_VIRTUPET_SRC}"
              "$<TARGET_BUNDLE_DIR:${tgt}>/Contents/Resources/assets/VirtuPet"
      COMMENT "Y2Kmeter: sync VirtuPet assets into ${bundle_subpath}/Contents/Resources/assets/VirtuPet"
      VERBATIM
    )
  endfunction()

  if (TARGET Y2Kmeter_Standalone)
    y2km_copy_virtupet_into_bundle(Y2Kmeter_Standalone "Y2Kmeter.app")

    if (Y2K_STEAM_BUILD)
      set(Y2KM_WINAMP_DEMO_SRC "${CMAKE_CURRENT_SOURCE_DIR}/assets/winamp_demo_steam/Millennium CRT Showroom.mp3")
      set(_demo_copy copy_if_different)
      set_property(TARGET Y2Kmeter_Standalone APPEND PROPERTY LINK_DEPENDS "${Y2KM_WINAMP_DEMO_SRC}")
    else()
      set(Y2KM_WINAMP_DEMO_SRC "${CMAKE_CURRENT_SOURCE_DIR}/assets/winamp_demo")
      set(_demo_copy copy_directory)
    endif()
    add_custom_command(TARGET Y2Kmeter_Standalone POST_BUILD
      COMMAND ${CMAKE_COMMAND} -E rm -rf
              "$<TARGET_BUNDLE_DIR:Y2Kmeter_Standalone>/Contents/Resources/assets/winamp_demo"
      COMMAND ${CMAKE_COMMAND} -E make_directory
              "$<TARGET_BUNDLE_DIR:Y2Kmeter_Standalone>/Contents/Resources/assets/winamp_demo"
      COMMAND ${CMAKE_COMMAND} -E ${_demo_copy}
              "${Y2KM_WINAMP_DEMO_SRC}"
              "$<TARGET_BUNDLE_DIR:Y2Kmeter_Standalone>/Contents/Resources/assets/winamp_demo/"
      COMMENT "Y2Kmeter: sync Winamp demo audio into Y2Kmeter.app/Contents/Resources/assets/winamp_demo"
      VERBATIM
    )
  endif()

  if (TARGET Y2Kmeter_VST3)
    y2km_copy_virtupet_into_bundle(Y2Kmeter_VST3 "Y2Kmeter.vst3")
  endif()

  if (TARGET Y2Kmeter_AU)
    y2km_copy_virtupet_into_bundle(Y2Kmeter_AU "Y2Kmeter.component")
  endif()
endif()

# ==========================================================
# libprojectM dylib + Milkdrop 预设/纹理 —— macOS Post-build 部署
#   · Standalone (.app)：把 libprojectM-4.dylib 拷贝到
#     Y2Kmeter.app/Contents/Frameworks/，并用 install_name_tool 修正
#     dylib 内嵌的 @rpath 为 @executable_path/../Frameworks，
#     让 dlopen("@executable_path/../Frameworks/libprojectM-4.dylib") 能找到它。
#   · 预设/纹理：打包进 Contents/Resources/assets/ 供
#     FindMilkdropAssetsDirForModule 的 bundle 路径搜索逻辑读取。
#   · VST3 / AU bundle：同理，dylib 放 Contents/Frameworks/，
#     资源放 Contents/Resources/assets/。
# ==========================================================
if (APPLE)
  set(Y2KM_PROJECTM_DYLIB "${Y2KM_PROJECTM_BIN_MACOS}/libprojectM-4.dylib")

  # 辅助函数：把 projectM dylib + 预设/纹理打包进指定 bundle target
  #
  # 参数：
  #   tgt          —— 目标 bundle target 名
  #   SKIP_PRESETS —— 可选开关：若指定，则不拷贝 milkdrop_presets/ 目录
  #                    （完整版 VST3 / AU 共享用户预设。首次从 DAW 启动时，
  #                     也可直接从安装包必装的 Y2Kmeter.app 初始化预设库。）
  function(y2km_deploy_projectm_into_bundle tgt)
    if (NOT TARGET ${tgt})
      return()
    endif()

    set(options SKIP_PRESETS)
    cmake_parse_arguments(ARG "${options}" "" "" ${ARGN})

    # 1) 创建 Frameworks 目录并拷贝 dylib
    add_custom_command(TARGET ${tgt} POST_BUILD
      COMMAND ${CMAKE_COMMAND} -E make_directory
              "$<TARGET_BUNDLE_DIR:${tgt}>/Contents/Frameworks"
      COMMAND ${CMAKE_COMMAND} -E copy_if_different
              "${Y2KM_PROJECTM_DYLIB}"
              "$<TARGET_BUNDLE_DIR:${tgt}>/Contents/Frameworks/libprojectM-4.dylib"
      COMMENT "Y2Kmeter[${tgt}]: copy libprojectM-4.dylib into bundle Frameworks/"
      VERBATIM
    )

    # 2) 修正 dylib 内的 install name，使其可通过 @rpath 被 dlopen 找到
    #    同时把 bundle 内 dylib 的 id 改为 @rpath/libprojectM-4.dylib
    add_custom_command(TARGET ${tgt} POST_BUILD
      COMMAND install_name_tool
              -id "@rpath/libprojectM-4.dylib"
              "$<TARGET_BUNDLE_DIR:${tgt}>/Contents/Frameworks/libprojectM-4.dylib"
      COMMENT "Y2Kmeter[${tgt}]: fix dylib install name"
      VERBATIM
    )

    # 3) 预设目录（仅 Standalone 内置作为 seed 源；VST3/AU 跳过以瘦身 DMG）
    if (NOT ARG_SKIP_PRESETS)
      add_custom_command(TARGET ${tgt} POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E make_directory
                "$<TARGET_BUNDLE_DIR:${tgt}>/Contents/Resources/assets"
        COMMAND ${CMAKE_COMMAND} -E copy_directory
                "${Y2KM_MILKDROP_PRESETS}"
                "$<TARGET_BUNDLE_DIR:${tgt}>/Contents/Resources/assets/milkdrop_presets"
        COMMENT "Y2Kmeter[${tgt}]: sync milkdrop_presets into bundle Resources/"
        VERBATIM
      )
    else()
      # VST3 / AU: 显式移除任何残留的 milkdrop_presets/ 目录（增量构建卫生）
      add_custom_command(TARGET ${tgt} POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E rm -rf
                "$<TARGET_BUNDLE_DIR:${tgt}>/Contents/Resources/assets/milkdrop_presets"
        COMMENT "Y2Kmeter[${tgt}]: strip milkdrop_presets/ (uses shared AppData)"
        VERBATIM
      )
    endif()

    # 4) 纹理目录（体积小 ~3MB，三端 bundle 各自内置，无需 seed 共享）
    add_custom_command(TARGET ${tgt} POST_BUILD
      COMMAND ${CMAKE_COMMAND} -E copy_directory
              "${Y2KM_MILKDROP_TEXTURES}"
              "$<TARGET_BUNDLE_DIR:${tgt}>/Contents/Resources/assets/milkdrop_textures"
      COMMENT "Y2Kmeter[${tgt}]: sync milkdrop_textures into bundle Resources/"
      VERBATIM
    )

    # All five products embed the theme fonts. Keep their notices in each
    # bundle, including plug-ins distributed independently of Standalone.
    add_custom_command(TARGET ${tgt} POST_BUILD
      COMMAND ${CMAKE_COMMAND} -E copy_directory
              "${Y2KM_SKIN_FONT_DIR}/licenses"
              "$<TARGET_BUNDLE_DIR:${tgt}>/Contents/Resources/licenses"
      VERBATIM
    )

    # 5) Sign after resources are sealed. Developer builds of Standalone use
    # the same local identity as PKG builds when it exists in the keychain.
    if (tgt STREQUAL "Y2Kmeter_Standalone")
      set(_sign_mode build)
      if (Y2K_STEAM_BUILD)
        set(_sign_mode steam)
        set_property(TARGET ${tgt} APPEND PROPERTY LINK_DEPENDS
          "${CMAKE_CURRENT_SOURCE_DIR}/scripts/macos_steam_entitlements.plist")
      endif()
      set_property(TARGET ${tgt} APPEND PROPERTY LINK_DEPENDS
        "${CMAKE_CURRENT_SOURCE_DIR}/scripts/macos_sign.sh"
        "${CMAKE_CURRENT_SOURCE_DIR}/scripts/macos_entitlements.plist")
      add_custom_command(TARGET ${tgt} POST_BUILD
        COMMAND /bin/bash "${CMAKE_CURRENT_SOURCE_DIR}/scripts/macos_sign.sh"
                "${_sign_mode}" "${Y2KM_MAC_SIGN_IDENTITY}" "$<TARGET_BUNDLE_DIR:${tgt}>"
        VERBATIM
      )
    else()
      add_custom_command(TARGET ${tgt} POST_BUILD
        COMMAND /usr/bin/codesign --force --deep --sign - --timestamp=none
                "$<TARGET_BUNDLE_DIR:${tgt}>"
        VERBATIM
      )
    endif()

  endfunction()

  if (TARGET Y2Kmeter_Standalone)
    set(Y2KM_MAC_SIGN_IDENTITY "$ENV{Y2KM_MAC_SIGN_IDENTITY}" CACHE STRING
        "Standalone macOS signing identity (empty auto-detects Y2Kmeter Local Code Signing)")
    y2km_deploy_projectm_into_bundle(Y2Kmeter_Standalone)
  endif()
  if (TARGET Y2Kmeter_VST3)
    y2km_deploy_projectm_into_bundle(Y2Kmeter_VST3 SKIP_PRESETS)
  endif()
  if (TARGET Y2Kmeter_AU)
    y2km_deploy_projectm_into_bundle(Y2Kmeter_AU SKIP_PRESETS)
  endif()
  # Milkdrop-only 变体没有 Standalone 目标（见上方 juce_add_plugin，仅 VST3/AU），
  # 无法像完整版那样依赖 "Standalone 首次启动 seed 到 AppData" 的共享预设机制。
  # 因此这里必须让 VST3 / AU bundle 内置 milkdrop_presets，否则 macOS 宿主中
  # FindMilkdropAssetsDirForModule 在 bundle 内找不到预设、AppData 又为空，
  # 导致插件读不到预设。代价是 DMG 体积增加约 200MB × 2，可接受。
  if (TARGET Y2Kmeter_milkdrop_VST3)
    y2km_deploy_projectm_into_bundle(Y2Kmeter_milkdrop_VST3)
  endif()
  if (TARGET Y2Kmeter_milkdrop_AU)
    y2km_deploy_projectm_into_bundle(Y2Kmeter_milkdrop_AU)
  endif()

  if (Y2K_INSTALL_PLUGINS)
    juce_enable_copy_plugin_step(Y2Kmeter)
    juce_enable_copy_plugin_step(Y2Kmeter_milkdrop)
  endif()
endif()

# ==========================================================
# libprojectM DLL + Milkdrop 预设/纹理 —— Post-build 部署
#   · Standalone (Windows)：把 projectM-4.dll / glew32.dll 拷贝到
#     Y2Kmeter.exe 同目录；MilkdropModule::ProjectMApi 用 LoadLibraryW
#     从 exe 所在目录（默认 DLL 搜索路径）加载。
#   · 预设（milkdrop_presets）：仍随 exe 拷贝以支持开发期从 IDE 直接运行；
#     生产环境通过安装包 ZIP 部署到 %APPDATA%\Y2Kmeter\，FindMilkdropAssetsDir
#     会优先读取 AppData 路径，Standalone 和 VST3 共享。
#   · 纹理（milkdrop_textures）：不再随 Standalone 构建产物拷贝（SKIP_TEXTURES），
#     统一由安装包 ZIP 部署到 %APPDATA%\Y2Kmeter\milkdrop_textures\。
#   · VST3   (Windows)：拷贝 DLL 到 Y2Kmeter.vst3\Contents\x86_64-win\ 旁边
#     （bundle DLL 同级目录）。VST3 宿主加载插件时该目录会被加入 DLL
#     搜索路径。预设/纹理已排除（SKIP_PRESETS），与 Standalone 共享 AppData。
# ==========================================================
if (WIN32)
  set(Y2KM_PROJECTM_DLLS
      "${Y2KM_PROJECTM_BIN}/projectM-4.dll"
      "${Y2KM_PROJECTM_BIN}/glew32.dll"
      "${Y2KM_PROJECTM_BIN}/msvcp140.dll"
      "${Y2KM_PROJECTM_BIN}/vcruntime140.dll"
      "${Y2KM_PROJECTM_BIN}/vcruntime140_1.dll"
  )

  function(y2km_copy_projectm_runtime tgt dest_expr comment_tag)
    # SKIP_PRESETS: 若指定则仅拷贝 DLL，不拷贝 milkdrop_presets/textures
    # SKIP_TEXTURES: 若指定则仅拷贝 DLL + 预设，不拷贝 milkdrop_textures（纹理走安装包 ZIP）
    set(options SKIP_PRESETS SKIP_TEXTURES)
    cmake_parse_arguments(ARG "${options}" "" "" ${ARGN})

    if (NOT TARGET ${tgt})
      return()
    endif()

    # 1) DLLs
    foreach(_dll IN LISTS Y2KM_PROJECTM_DLLS)
      add_custom_command(TARGET ${tgt} POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "${_dll}" "${dest_expr}/"
        COMMENT "Y2Kmeter[${comment_tag}]: copy $<PATH:GET_FILENAME,${_dll}> next to target"
        VERBATIM
      )
    endforeach()

    if (ARG_SKIP_PRESETS)
      return()
    endif()

    # 2) 预设目录
    add_custom_command(TARGET ${tgt} POST_BUILD
      COMMAND ${CMAKE_COMMAND} -E copy_directory
              "${Y2KM_MILKDROP_PRESETS}"
              "${dest_expr}/milkdrop_presets"
      COMMENT "Y2Kmeter[${comment_tag}]: sync milkdrop_presets/"
      VERBATIM
    )

    # 3) 纹理目录（若设置 SKIP_TEXTURES 则跳过，纹理由安装包 ZIP 统一提供）
    if (NOT ARG_SKIP_TEXTURES)
      add_custom_command(TARGET ${tgt} POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_directory
                "${Y2KM_MILKDROP_TEXTURES}"
                "${dest_expr}/milkdrop_textures"
        COMMENT "Y2Kmeter[${comment_tag}]: sync milkdrop_textures/"
        VERBATIM
      )
    endif()
  endfunction()

  # Standalone EXE 旁边（$<TARGET_FILE_DIR:Y2Kmeter_Standalone>）
  #   · SKIP_TEXTURES: 纹理改为由安装包 ZIP 统一部署到 %APPDATA%\Y2Kmeter\，
  #     Standalone 和 VST3 共享同一份，不再随 exe 目录分发冗余副本。
  #   · 预设仍随 exe 部署以支持开发期从 IDE 直接运行（FindMilkdropAssetsDir 回退搜索）。
  if (TARGET Y2Kmeter_Standalone)
    y2km_copy_projectm_runtime(Y2Kmeter_Standalone
      "$<TARGET_FILE_DIR:Y2Kmeter_Standalone>"
      "Standalone"
      SKIP_TEXTURES)

    if (Y2K_PETJAM_INTEGRATED)
      add_custom_command(TARGET Y2Kmeter_Standalone POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_directory
          "${CMAKE_CURRENT_SOURCE_DIR}/assets/VirtuPet"
          "$<TARGET_FILE_DIR:Y2Kmeter_Standalone>/assets/VirtuPet"
        COMMENT "Y2Kmeter: stage original VirtuPet frames" VERBATIM)
    endif()
    # The integrated playtest starts with the listener's own music.
    if (NOT Y2K_PETJAM_INTEGRATED)
    # Use the same project-provided demo in both Windows distributions.
    set(Y2KM_WINAMP_DEMO_FILE "${CMAKE_CURRENT_SOURCE_DIR}/assets/winamp_demo_steam/Millennium CRT Showroom.mp3")
    if (NOT EXISTS "${Y2KM_WINAMP_DEMO_FILE}")
      message(FATAL_ERROR "Missing Winamp demo: ${Y2KM_WINAMP_DEMO_FILE}")
    endif()
    set_property(TARGET Y2Kmeter_Standalone APPEND PROPERTY LINK_DEPENDS "${Y2KM_WINAMP_DEMO_FILE}")
    add_custom_command(TARGET Y2Kmeter_Standalone POST_BUILD
      COMMAND ${CMAKE_COMMAND} -E rm -rf
              "$<TARGET_FILE_DIR:Y2Kmeter_Standalone>/assets/winamp_demo"
      COMMAND ${CMAKE_COMMAND} -E make_directory
              "$<TARGET_FILE_DIR:Y2Kmeter_Standalone>/assets/winamp_demo"
      COMMAND ${CMAKE_COMMAND} -E copy_if_different
              "${Y2KM_WINAMP_DEMO_FILE}"
              "$<TARGET_FILE_DIR:Y2Kmeter_Standalone>/assets/winamp_demo/"
      COMMENT "Y2Kmeter[Standalone]: sync Winamp demo audio into assets/winamp_demo"
      VERBATIM
    )
    endif()

    # Windows console shim (`y2kmeter.com`) placed next to `Y2Kmeter.exe`:
    # lets shells & AI agents invoke `y2kmeter schema|validate|preview|render`
    # synchronously with full UTF-8 stdout/stderr and exact exit codes while
    # keeping `Y2Kmeter.exe` SUBSYSTEM:WINDOWS (zero console flash on GUI launch).
    add_executable(Y2Kmeter_cli_shim source/cli/y2kmeter_cli_shim.cpp)
    set_target_properties(Y2Kmeter_cli_shim PROPERTIES
      OUTPUT_NAME "y2kmeter"
      SUFFIX ".com"
      RUNTIME_OUTPUT_DIRECTORY "$<TARGET_FILE_DIR:Y2Kmeter_Standalone>"
    )
    if (MSVC)
      target_compile_options(Y2Kmeter_cli_shim PRIVATE /utf-8)
    endif()
    add_dependencies(Y2Kmeter_Standalone Y2Kmeter_cli_shim)
  endif()

  # VST3 bundle 内 x86_64-win 目录（$<TARGET_FILE_DIR:Y2Kmeter_VST3>）
  #   · SKIP_PRESETS: 预设/纹理改为集中存放在 AppData\Roaming\Y2Kmeter\，
  #     Standalone 和 VST3 共享同一份，不再随 VST3 bundle 分发重复副本。
  if (TARGET Y2Kmeter_VST3)
    y2km_copy_projectm_runtime(Y2Kmeter_VST3
      "$<TARGET_FILE_DIR:Y2Kmeter_VST3>"
      "VST3"
      SKIP_PRESETS)
  endif()

  # Milkdrop-only VST3：同样只拷贝 projectM DLL，预设/纹理与完整版共享 AppData。
  if (TARGET Y2Kmeter_milkdrop_VST3)
    y2km_copy_projectm_runtime(Y2Kmeter_milkdrop_VST3
      "$<TARGET_FILE_DIR:Y2Kmeter_milkdrop_VST3>"
      "VST3-milkdrop"
      SKIP_PRESETS)
  endif()
endif()

# ==========================================================
# VST3 系统部署：将 projectM 运行时从构建产物目录拷贝到系统 VST3 目录
#   · COPY_PLUGIN_AFTER_BUILD 通过 cmake --install 只拷贝 VST3
#     二进制本身，不包含 post-build 中额外拷贝的 DLL/预设/纹理。
#     这里的 post-build 命令在每次编译后直接把文件同步到
#     C:\Program Files\Common Files\VST3\Y2Kmeter.vst3\Contents\x86_64-win\，
#     无需额外 cmake --install 步骤即可让 DAW 加载到完整插件。
# ==========================================================
if (WIN32 AND Y2K_INSTALL_PLUGINS AND TARGET Y2Kmeter_VST3)
  set(Y2KM_VST3_INSTALL_DEST
      "$ENV{CommonProgramFiles}/VST3/Y2Kmeter.vst3/Contents/x86_64-win")

  # DLL
  foreach(_dll IN LISTS Y2KM_PROJECTM_DLLS)
    add_custom_command(TARGET Y2Kmeter_VST3 POST_BUILD
      COMMAND ${CMAKE_COMMAND} -E copy_if_different
              "${_dll}" "${Y2KM_VST3_INSTALL_DEST}/"
      COMMENT "Y2Kmeter[VST3 deploy]: copy $<PATH:GET_FILENAME,${_dll}> to system VST3 dir"
      VERBATIM
    )
  endforeach()

  # 预设/纹理不再随 VST3 部署到系统目录；改为集中存放在
  # {userappdata}\Y2Kmeter\，由安装包一次性解压，Standalone 和 VST3 共享。
endif()

# Milkdrop-only VST3 系统部署：projectM DLL 同步到系统 VST3 目录。
# 预设/纹理与完整版共享 {userappdata}\Y2Kmeter\（由完整版安装包 seed）。
if (WIN32 AND Y2K_INSTALL_PLUGINS AND TARGET Y2Kmeter_milkdrop_VST3)
  set(Y2KM_MILKDROP_VST3_INSTALL_DEST
      "$ENV{CommonProgramFiles}/VST3/Y2Kmeter_milkdrop.vst3/Contents/x86_64-win")

  foreach(_dll IN LISTS Y2KM_PROJECTM_DLLS)
    add_custom_command(TARGET Y2Kmeter_milkdrop_VST3 POST_BUILD
      COMMAND ${CMAKE_COMMAND} -E copy_if_different
              "${_dll}" "${Y2KM_MILKDROP_VST3_INSTALL_DEST}/"
      COMMENT "Y2Kmeter_milkdrop[VST3 deploy]: copy $<PATH:GET_FILENAME,${_dll}> to system VST3 dir"
      VERBATIM
    )
  endforeach()
endif()

# ==========================================================
# 调色板生成器冒烟测试（AC7）—— 纯 C++，不链接 JUCE
#   · 默认运行：全遍历护栏断言 + 分享码往返（打印 ALL_OK）
#   · --overview <file.html>：输出"色相 x 明暗 x Vibe"总览图（P0 评审）
#   · --golden：输出 12 组代表参数的黄金色板快照（AC8 存档）
# ==========================================================
enable_testing()

add_executable(band_dynamics_test tests/band_dynamics_test.cpp)
target_compile_features(band_dynamics_test PRIVATE cxx_std_17)
target_include_directories(band_dynamics_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
add_test(NAME band_dynamics COMMAND band_dynamics_test)

add_executable(Y2Kmeter_live_visual_test tests/live_visual_test.cpp)
target_include_directories(Y2Kmeter_live_visual_test PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}" $<TARGET_PROPERTY:Y2Kmeter,INCLUDE_DIRECTORIES>)
target_link_libraries(Y2Kmeter_live_visual_test PRIVATE Y2Kmeter ${Y2KM_COMMON_LINK_LIBS})
if (MSVC)
    target_compile_options(band_dynamics_test PRIVATE /utf-8)
    target_compile_options(Y2Kmeter_live_visual_test PRIVATE /utf-8)
endif()
add_test(NAME live_visual COMMAND Y2Kmeter_live_visual_test)
add_executable(Y2Kmeter_palette_test
  tests/palette_test.cpp
  source/ui/palette/ThemeSpec.cpp
  source/ui/palette/PaletteGenerator.cpp
)
target_compile_features(Y2Kmeter_palette_test PRIVATE cxx_std_17)
target_include_directories(Y2Kmeter_palette_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
if (MSVC)
  target_compile_options(Y2Kmeter_palette_test PRIVATE /utf-8)
endif()
add_test(NAME Y2Kmeter_palette_test COMMAND Y2Kmeter_palette_test)

# ==========================================================
# Toybox 物理单测（§11.1 / §13.4）—— 纯 C++，不链接 JUCE
# ==========================================================
add_executable(Y2Kmeter_toy_test
  tests/toy_physics_test.cpp
)
target_compile_features(Y2Kmeter_toy_test PRIVATE cxx_std_17)
target_include_directories(Y2Kmeter_toy_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
if (MSVC)
  target_compile_options(Y2Kmeter_toy_test PRIVATE /utf-8)
endif()
add_test(NAME Y2Kmeter_toy_test COMMAND Y2Kmeter_toy_test)

# ==========================================================
# 节拍 / 调性 DSP 单测 —— 纯 C++，不链接 JUCE
#   · 已知速度点击音轨（多采样率 / 多输入块长）
#   · 静音、启动延迟、中途变速
#   · 已知调性和弦进行、中途转调
#   · 4 分钟长跑：滑动窗口帧数有界
#   · reset / resetAccumulation 语义
# ==========================================================
add_executable(Y2Kmeter_music_test
  tests/music_analysis_test.cpp
  source/analysis/music/RealFft.cpp
  source/analysis/music/TempoEstimator.cpp
  source/analysis/music/KeyEstimator.cpp
)
target_compile_features(Y2Kmeter_music_test PRIVATE cxx_std_17)
target_include_directories(Y2Kmeter_music_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
if (MSVC)
  target_compile_options(Y2Kmeter_music_test PRIVATE /utf-8)
endif()
add_test(NAME Y2Kmeter_music_test COMMAND Y2Kmeter_music_test)

# HarmonicPitchEngine DSP unit test (verifies real piano.wav / 808.wav + polyphonic chords)
add_executable(Y2Kmeter_harmonic_pitch_test
  tests/harmonic_pitch_test.cpp
  source/analysis/music/RealFft.cpp
)
target_compile_features(Y2Kmeter_harmonic_pitch_test PRIVATE cxx_std_17)
target_include_directories(Y2Kmeter_harmonic_pitch_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
if (MSVC)
  target_compile_options(Y2Kmeter_harmonic_pitch_test PRIVATE /utf-8)
endif()
add_test(NAME Y2Kmeter_harmonic_pitch_test COMMAND Y2Kmeter_harmonic_pitch_test)

# 多分辨率单帧解析重分配语谱图 DSP 核心 + 18 主题限定视觉 + 等高线/鱼眼防闪烁回归测试
add_executable(Y2Kmeter_multires_spectrogram_test
  tests/multires_spectrogram_test.cpp
)
target_compile_features(Y2Kmeter_multires_spectrogram_test PRIVATE cxx_std_17)
target_include_directories(Y2Kmeter_multires_spectrogram_test PRIVATE
  "${CMAKE_CURRENT_SOURCE_DIR}"
  $<TARGET_PROPERTY:Y2Kmeter,INCLUDE_DIRECTORIES>
)
target_link_libraries(Y2Kmeter_multires_spectrogram_test PRIVATE Y2Kmeter ${Y2KM_COMMON_LINK_LIBS})
if (MSVC)
  target_compile_options(Y2Kmeter_multires_spectrogram_test PRIVATE /utf-8)
endif()
add_test(NAME Y2Kmeter_multires_spectrogram_test COMMAND Y2Kmeter_multires_spectrogram_test)

# ==========================================================
# 参数系统纯算法测试（v3.1）：频率刻度映射（log / mel / linear）+ 三频段分离
#   不依赖 JUCE / 音频设备。
# ==========================================================
add_executable(Y2Kmeter_param_test tests/param_system_test.cpp)
target_compile_features(Y2Kmeter_param_test PRIVATE cxx_std_17)
target_include_directories(Y2Kmeter_param_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
if (MSVC)
  target_compile_options(Y2Kmeter_param_test PRIVATE /utf-8)
endif()
add_test(NAME Y2Kmeter_param_test COMMAND Y2Kmeter_param_test)

# ==========================================================
# 60Hz 帧率步调 / ToyBox 降级状态机 / 图集布局 / Z 序单测（纯 C++17，不链接 JUCE）
# ==========================================================
add_executable(Y2Kmeter_perf_pacing_test
  tests/perf_pacing_test.cpp
)
target_compile_features(Y2Kmeter_perf_pacing_test PRIVATE cxx_std_17)
target_include_directories(Y2Kmeter_perf_pacing_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
if (MSVC)
  target_compile_options(Y2Kmeter_perf_pacing_test PRIVATE /utf-8)
endif()
add_test(NAME Y2Kmeter_perf_pacing_test COMMAND Y2Kmeter_perf_pacing_test)

# ==========================================================
# Windows 伪全屏防 FSO 护栏 & 满屏 Hide 浮现状态机单测（纯 C++17，不链接 JUCE）
# ==========================================================
add_executable(Y2Kmeter_win_fullscreen_guard_test
  tests/win_fullscreen_guard_test.cpp
)
target_compile_features(Y2Kmeter_win_fullscreen_guard_test PRIVATE cxx_std_17)
target_include_directories(Y2Kmeter_win_fullscreen_guard_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
if (MSVC)
  target_compile_options(Y2Kmeter_win_fullscreen_guard_test PRIVATE /utf-8)
endif()
add_test(NAME Y2Kmeter_win_fullscreen_guard_test COMMAND Y2Kmeter_win_fullscreen_guard_test)

add_executable(Y2Kmeter_stick_desktop_icon_test
  tests/stick_desktop_icon_test.cpp
  source/ui/WinStickDesktopIcons.cpp
)
target_compile_features(Y2Kmeter_stick_desktop_icon_test PRIVATE cxx_std_17)
target_include_directories(Y2Kmeter_stick_desktop_icon_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
if (MSVC)
  target_compile_options(Y2Kmeter_stick_desktop_icon_test PRIVATE /utf-8)
endif()
if (WIN32)
  target_link_libraries(Y2Kmeter_stick_desktop_icon_test PRIVATE shell32 ole32 oleaut32 uuid user32)
endif()
add_test(NAME Y2Kmeter_stick_desktop_icon_test COMMAND Y2Kmeter_stick_desktop_icon_test)

add_executable(Y2Kmeter_background_state_test tests/background_state_test.cpp)
target_compile_features(Y2Kmeter_background_state_test PRIVATE cxx_std_17)
target_include_directories(Y2Kmeter_background_state_test PRIVATE
  "${CMAKE_CURRENT_SOURCE_DIR}"
  $<TARGET_PROPERTY:Y2Kmeter,INCLUDE_DIRECTORIES>
)
target_link_libraries(Y2Kmeter_background_state_test PRIVATE Y2Kmeter ${Y2KM_COMMON_LINK_LIBS})
if (MSVC)
  target_compile_options(Y2Kmeter_background_state_test PRIVATE /utf-8)
endif()
add_test(NAME Y2Kmeter_background_state_test COMMAND Y2Kmeter_background_state_test)

add_executable(Y2Kmeter_woven_scope_test tests/woven_scope_test.cpp)
target_compile_features(Y2Kmeter_woven_scope_test PRIVATE cxx_std_17)
target_include_directories(Y2Kmeter_woven_scope_test PRIVATE
  "${CMAKE_CURRENT_SOURCE_DIR}"
  $<TARGET_PROPERTY:Y2Kmeter,INCLUDE_DIRECTORIES>
)
target_link_libraries(Y2Kmeter_woven_scope_test PRIVATE Y2Kmeter ${Y2KM_COMMON_LINK_LIBS})
if (MSVC)
  target_compile_options(Y2Kmeter_woven_scope_test PRIVATE /utf-8)
endif()
add_test(NAME Y2Kmeter_woven_scope_test COMMAND Y2Kmeter_woven_scope_test)

add_executable(Y2Kmeter_polar_radar_test tests/polar_radar_test.cpp)
target_compile_features(Y2Kmeter_polar_radar_test PRIVATE cxx_std_17)
target_include_directories(Y2Kmeter_polar_radar_test PRIVATE
  "${CMAKE_CURRENT_SOURCE_DIR}"
  $<TARGET_PROPERTY:Y2Kmeter,INCLUDE_DIRECTORIES>
)
target_link_libraries(Y2Kmeter_polar_radar_test PRIVATE Y2Kmeter ${Y2KM_COMMON_LINK_LIBS})
if (MSVC)
  target_compile_options(Y2Kmeter_polar_radar_test PRIVATE /utf-8)
endif()
add_test(NAME Y2Kmeter_polar_radar_test COMMAND Y2Kmeter_polar_radar_test)

if (Y2K_PETJAM_INTEGRATED)
  add_executable(Y2Kmeter_pet_rooms_test tests/pet_rooms_test.cpp)
  target_compile_features(Y2Kmeter_pet_rooms_test PRIVATE cxx_std_17)
  target_include_directories(Y2Kmeter_pet_rooms_test PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}"
    $<TARGET_PROPERTY:Y2Kmeter,INCLUDE_DIRECTORIES>)
  target_link_libraries(Y2Kmeter_pet_rooms_test PRIVATE Y2Kmeter ${Y2KM_COMMON_LINK_LIBS})
  if (MSVC)
    target_compile_options(Y2Kmeter_pet_rooms_test PRIVATE /utf-8)
  endif()
  add_test(NAME Y2Kmeter_pet_rooms_test COMMAND Y2Kmeter_pet_rooms_test)
  set_tests_properties(Y2Kmeter_pet_rooms_test PROPERTIES
    ENVIRONMENT "Y2K_JAM_QA=1"
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
  if (WIN32)
    add_executable(Y2Kmeter_windows_queue_test tests/windows_queue_test.cpp)
    target_compile_features(Y2Kmeter_windows_queue_test PRIVATE cxx_std_17)
    target_link_libraries(Y2Kmeter_windows_queue_test PRIVATE juce::juce_events)
    add_test(NAME Y2Kmeter_windows_queue_test COMMAND Y2Kmeter_windows_queue_test)
    set_tests_properties(Y2Kmeter_windows_queue_test PROPERTIES TIMEOUT 10)
  endif()
endif()

add_executable(Y2Kmeter_module_palette_test tests/module_palette_test.cpp)
target_compile_features(Y2Kmeter_module_palette_test PRIVATE cxx_std_17)
target_include_directories(Y2Kmeter_module_palette_test PRIVATE
  "${CMAKE_CURRENT_SOURCE_DIR}"
  $<TARGET_PROPERTY:Y2Kmeter,INCLUDE_DIRECTORIES>
)
target_link_libraries(Y2Kmeter_module_palette_test PRIVATE Y2Kmeter ${Y2KM_COMMON_LINK_LIBS})
if (MSVC)
  target_compile_options(Y2Kmeter_module_palette_test PRIVATE /utf-8)
endif()
add_test(NAME Y2Kmeter_module_palette_test COMMAND Y2Kmeter_module_palette_test)

add_executable(Y2Kmeter_winamp_test tests/winamp_test.cpp)
target_compile_features(Y2Kmeter_winamp_test PRIVATE cxx_std_17)
target_include_directories(Y2Kmeter_winamp_test PRIVATE
  "${CMAKE_CURRENT_SOURCE_DIR}"
  $<TARGET_PROPERTY:Y2Kmeter,INCLUDE_DIRECTORIES>
)
target_link_libraries(Y2Kmeter_winamp_test PRIVATE Y2Kmeter ${Y2KM_COMMON_LINK_LIBS})
if (MSVC)
  target_compile_options(Y2Kmeter_winamp_test PRIVATE /utf-8)
endif()
add_test(NAME Y2Kmeter_winamp_test COMMAND Y2Kmeter_winamp_test)

# Steam Workshop 便携预设包（脱敏/安全路径/跨分辨率缩放/预览卡/Mock 后端）自动化单测
add_executable(Y2Kmeter_workshop_test tests/workshop_test.cpp)
target_compile_features(Y2Kmeter_workshop_test PRIVATE cxx_std_17)
target_include_directories(Y2Kmeter_workshop_test PRIVATE
  "${CMAKE_CURRENT_SOURCE_DIR}"
  $<TARGET_PROPERTY:Y2Kmeter,INCLUDE_DIRECTORIES>
)
target_link_libraries(Y2Kmeter_workshop_test PRIVATE Y2Kmeter ${Y2KM_COMMON_LINK_LIBS})
if (MSVC)
  target_compile_options(Y2Kmeter_workshop_test PRIVATE /utf-8)
endif()
add_test(NAME Y2Kmeter_workshop_test COMMAND Y2Kmeter_workshop_test)

add_executable(Y2Kmeter_steam_macos_launch_test
  tests/steam_macos_launch_test.cpp source/steam/Y2KSteam.cpp source/steam/Y2KWorkshop.cpp)
target_compile_features(Y2Kmeter_steam_macos_launch_test PRIVATE cxx_std_17)
target_include_directories(Y2Kmeter_steam_macos_launch_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
if (MSVC)
  target_compile_options(Y2Kmeter_steam_macos_launch_test PRIVATE /utf-8)
  target_compile_definitions(Y2Kmeter_steam_macos_launch_test PRIVATE _CRT_SECURE_NO_WARNINGS)
endif()
add_test(NAME Y2Kmeter_steam_macos_launch_test COMMAND Y2Kmeter_steam_macos_launch_test)

# 示波器按住慢放独立页签/完全静止 + 扒谱可弹奏钢琴键正弦波与 Toybox 自动化单测
add_executable(Y2Kmeter_osc_harmonic_test tests/osc_harmonic_test.cpp)
target_compile_features(Y2Kmeter_osc_harmonic_test PRIVATE cxx_std_17)
target_include_directories(Y2Kmeter_osc_harmonic_test PRIVATE
  "${CMAKE_CURRENT_SOURCE_DIR}"
  $<TARGET_PROPERTY:Y2Kmeter,INCLUDE_DIRECTORIES>
)
target_link_libraries(Y2Kmeter_osc_harmonic_test PRIVATE Y2Kmeter ${Y2KM_COMMON_LINK_LIBS})
if (MSVC)
  target_compile_options(Y2Kmeter_osc_harmonic_test PRIVATE /utf-8)
endif()
add_test(NAME Y2Kmeter_osc_harmonic_test COMMAND Y2Kmeter_osc_harmonic_test)

# 5 秒首启场景 4 选 1 向导 + 四赛道新手引导状态机、布局避让与双语离屏渲染单测
add_executable(Y2Kmeter_onboarding_test tests/onboarding_test.cpp)
target_compile_features(Y2Kmeter_onboarding_test PRIVATE cxx_std_17)
target_include_directories(Y2Kmeter_onboarding_test PRIVATE
  "${CMAKE_CURRENT_SOURCE_DIR}"
  $<TARGET_PROPERTY:Y2Kmeter,INCLUDE_DIRECTORIES>
)
target_link_libraries(Y2Kmeter_onboarding_test PRIVATE Y2Kmeter ${Y2KM_COMMON_LINK_LIBS})
if (MSVC)
  target_compile_options(Y2Kmeter_onboarding_test PRIVATE /utf-8)
endif()
add_test(NAME Y2Kmeter_onboarding_test COMMAND Y2Kmeter_onboarding_test)

# P01 遥测堵洞与万级抗压自动化单测（UTC 跨日门禁 / 10k 抖动分布 / 渠道契约 / 50x 插件启停压测）
add_executable(Y2Kmeter_telemetry_p01_test tests/telemetry_p01_test.cpp)
target_compile_features(Y2Kmeter_telemetry_p01_test PRIVATE cxx_std_17)
target_include_directories(Y2Kmeter_telemetry_p01_test PRIVATE
  "${CMAKE_CURRENT_SOURCE_DIR}"
  $<TARGET_PROPERTY:Y2Kmeter,INCLUDE_DIRECTORIES>
)
target_link_libraries(Y2Kmeter_telemetry_p01_test PRIVATE Y2Kmeter ${Y2KM_COMMON_LINK_LIBS})
if (WIN32)
  target_link_libraries(Y2Kmeter_telemetry_p01_test PRIVATE winhttp ws2_32)
endif()
if (MSVC)
  target_compile_options(Y2Kmeter_telemetry_p01_test PRIVATE /utf-8)
endif()
add_test(NAME Y2Kmeter_telemetry_p01_test COMMAND Y2Kmeter_telemetry_p01_test)

# P02 桌面常驻三件套 + Steam 双轨自启自动化单测（智能节能状态机 / Z序互斥 / 双轨自启 / 交棒弹窗与离屏截图）
add_executable(Y2Kmeter_desktop_resident_p02_test tests/desktop_resident_p02_test.cpp)
target_compile_features(Y2Kmeter_desktop_resident_p02_test PRIVATE cxx_std_17)
target_include_directories(Y2Kmeter_desktop_resident_p02_test PRIVATE
  "${CMAKE_CURRENT_SOURCE_DIR}"
  $<TARGET_PROPERTY:Y2Kmeter,INCLUDE_DIRECTORIES>
)
target_link_libraries(Y2Kmeter_desktop_resident_p02_test PRIVATE Y2Kmeter ${Y2KM_COMMON_LINK_LIBS})
if (MSVC)
  target_compile_options(Y2Kmeter_desktop_resident_p02_test PRIVATE /utf-8)
endif()
add_test(NAME Y2Kmeter_desktop_resident_p02_test COMMAND Y2Kmeter_desktop_resident_p02_test)

# P03 Winamp 融合专辑封面仓 + 系统「正在播放」SMTC 联动（4th 磁吸仓 / 旋转黑胶 / ID3 封面 / 隐私脱敏 / 旧 XML 兼容）
add_executable(Y2Kmeter_canvas_add_placement_test tests/canvas_add_placement_test.cpp)
target_compile_features(Y2Kmeter_canvas_add_placement_test PRIVATE cxx_std_17)
target_include_directories(Y2Kmeter_canvas_add_placement_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(Y2Kmeter_canvas_add_placement_test PRIVATE juce::juce_graphics)
add_test(NAME Y2Kmeter_canvas_add_placement_test COMMAND Y2Kmeter_canvas_add_placement_test)

add_executable(Y2Kmeter_title_tools_test tests/title_tools_test.cpp)
target_compile_features(Y2Kmeter_title_tools_test PRIVATE cxx_std_17)
target_include_directories(Y2Kmeter_title_tools_test PRIVATE
  "${CMAKE_CURRENT_SOURCE_DIR}"
  $<TARGET_PROPERTY:Y2Kmeter,INCLUDE_DIRECTORIES>
)
target_link_libraries(Y2Kmeter_title_tools_test PRIVATE Y2Kmeter ${Y2KM_COMMON_LINK_LIBS})
if (MSVC)
  target_compile_options(Y2Kmeter_title_tools_test PRIVATE /utf-8)
endif()
add_test(NAME Y2Kmeter_title_tools_test COMMAND Y2Kmeter_title_tools_test)

add_executable(Y2Kmeter_appearance_layout_test tests/appearance_layout_test.cpp)
target_compile_features(Y2Kmeter_appearance_layout_test PRIVATE cxx_std_17)
target_include_directories(Y2Kmeter_appearance_layout_test PRIVATE
  "${CMAKE_CURRENT_SOURCE_DIR}"
  $<TARGET_PROPERTY:Y2Kmeter,INCLUDE_DIRECTORIES>
)
target_link_libraries(Y2Kmeter_appearance_layout_test PRIVATE Y2Kmeter ${Y2KM_COMMON_LINK_LIBS})
if (MSVC)
  target_compile_options(Y2Kmeter_appearance_layout_test PRIVATE /utf-8)
endif()
add_test(NAME Y2Kmeter_appearance_layout_test COMMAND Y2Kmeter_appearance_layout_test)

add_executable(Y2Kmeter_achievement_paths_test tests/achievement_paths_test.cpp)
target_compile_features(Y2Kmeter_achievement_paths_test PRIVATE cxx_std_17)
target_include_directories(Y2Kmeter_achievement_paths_test PRIVATE
  "${CMAKE_CURRENT_SOURCE_DIR}"
  $<TARGET_PROPERTY:Y2Kmeter,INCLUDE_DIRECTORIES>
)
target_link_libraries(Y2Kmeter_achievement_paths_test PRIVATE Y2Kmeter ${Y2KM_COMMON_LINK_LIBS})
if (MSVC)
  target_compile_options(Y2Kmeter_achievement_paths_test PRIVATE /utf-8)
endif()
add_test(NAME Y2Kmeter_achievement_paths_test COMMAND Y2Kmeter_achievement_paths_test)

add_executable(Y2Kmeter_appearance_history_test tests/appearance_history_test.cpp)
target_compile_features(Y2Kmeter_appearance_history_test PRIVATE cxx_std_17)
target_include_directories(Y2Kmeter_appearance_history_test PRIVATE
  "${CMAKE_CURRENT_SOURCE_DIR}"
  $<TARGET_PROPERTY:Y2Kmeter,INCLUDE_DIRECTORIES>
)
target_link_libraries(Y2Kmeter_appearance_history_test PRIVATE Y2Kmeter ${Y2KM_COMMON_LINK_LIBS})
if (MSVC)
  target_compile_options(Y2Kmeter_appearance_history_test PRIVATE /utf-8)
endif()
add_test(NAME Y2Kmeter_appearance_history_test COMMAND Y2Kmeter_appearance_history_test)

add_executable(Y2Kmeter_winamp_smtc_p03_test tests/winamp_smtc_p03_test.cpp)
target_compile_features(Y2Kmeter_winamp_smtc_p03_test PRIVATE cxx_std_17)
target_include_directories(Y2Kmeter_winamp_smtc_p03_test PRIVATE
  "${CMAKE_CURRENT_SOURCE_DIR}"
  $<TARGET_PROPERTY:Y2Kmeter,INCLUDE_DIRECTORIES>
)
target_link_libraries(Y2Kmeter_winamp_smtc_p03_test PRIVATE Y2Kmeter ${Y2KM_COMMON_LINK_LIBS})
if (MSVC)
  target_compile_options(Y2Kmeter_winamp_smtc_p03_test PRIVATE /utf-8)
endif()
add_test(NAME Y2Kmeter_winamp_smtc_p03_test COMMAND Y2Kmeter_winamp_smtc_p03_test)

# P05 录屏美学「歌曲信息铭牌 / Track Card」与 5 场景首启向导测试与离屏截图
add_executable(Y2Kmeter_track_card_p05_test tests/track_card_p05_test.cpp)
target_compile_features(Y2Kmeter_track_card_p05_test PRIVATE cxx_std_17)
target_include_directories(Y2Kmeter_track_card_p05_test PRIVATE
  "${CMAKE_CURRENT_SOURCE_DIR}"
  $<TARGET_PROPERTY:Y2Kmeter,INCLUDE_DIRECTORIES>
)
target_link_libraries(Y2Kmeter_track_card_p05_test PRIVATE Y2Kmeter ${Y2KM_COMMON_LINK_LIBS})
if (MSVC)
  target_compile_options(Y2Kmeter_track_card_p05_test PRIVATE /utf-8)
endif()
add_test(NAME Y2Kmeter_track_card_p05_test COMMAND Y2Kmeter_track_card_p05_test)

# P06 9:16 竖屏工程录屏套框 + 极简 OBS 采集帮助弹窗 + Round 1 精细化截屏验收套件
add_executable(Y2Kmeter_obs_overlay_p06_test tests/obs_overlay_p06_test.cpp)
target_compile_features(Y2Kmeter_obs_overlay_p06_test PRIVATE cxx_std_17)
target_include_directories(Y2Kmeter_obs_overlay_p06_test PRIVATE
  "${CMAKE_CURRENT_SOURCE_DIR}"
  $<TARGET_PROPERTY:Y2Kmeter,INCLUDE_DIRECTORIES>
)
target_link_libraries(Y2Kmeter_obs_overlay_p06_test PRIVATE Y2Kmeter ${Y2KM_COMMON_LINK_LIBS})
if (MSVC)
  target_compile_options(Y2Kmeter_obs_overlay_p06_test PRIVATE /utf-8)
endif()
add_test(NAME Y2Kmeter_obs_overlay_p06_test COMMAND Y2Kmeter_obs_overlay_p06_test)

# P09 3 秒极速「桌搭分享卡」纯 CPU 合成器 + 原生剪贴板编码 + 弹窗布局与截图验收套件
add_executable(Y2Kmeter_share_card_p09_test tests/share_card_p09_test.cpp)
target_compile_features(Y2Kmeter_share_card_p09_test PRIVATE cxx_std_17)
target_include_directories(Y2Kmeter_share_card_p09_test PRIVATE
  "${CMAKE_CURRENT_SOURCE_DIR}"
  $<TARGET_PROPERTY:Y2Kmeter,INCLUDE_DIRECTORIES>
)
target_link_libraries(Y2Kmeter_share_card_p09_test PRIVATE Y2Kmeter ${Y2KM_COMMON_LINK_LIBS})
if (MSVC)
  target_compile_options(Y2Kmeter_share_card_p09_test PRIVATE /utf-8)
endif()
add_test(NAME Y2Kmeter_share_card_p09_test COMMAND Y2Kmeter_share_card_p09_test)

# P08 所见即所得「一键导出 Beat 视觉 MV」离线渲染 + BT.709 NV12 + 原生 Media Foundation MP4 编码验收套件
add_executable(Y2Kmeter_video_export_p08_test tests/video_export_p08_test.cpp)
target_compile_features(Y2Kmeter_video_export_p08_test PRIVATE cxx_std_17)
target_include_directories(Y2Kmeter_video_export_p08_test PRIVATE
  "${CMAKE_CURRENT_SOURCE_DIR}"
  $<TARGET_PROPERTY:Y2Kmeter,INCLUDE_DIRECTORIES>
)
target_link_libraries(Y2Kmeter_video_export_p08_test PRIVATE Y2Kmeter ${Y2KM_COMMON_LINK_LIBS})
if (WIN32)
  target_link_libraries(Y2Kmeter_video_export_p08_test PRIVATE mfplat mfreadwrite mfuuid mf)
endif()
if (MSVC)
  target_compile_options(Y2Kmeter_video_export_p08_test PRIVATE /utf-8)
endif()
add_test(NAME Y2Kmeter_video_export_p08_test COMMAND Y2Kmeter_video_export_p08_test)

# AI Headless CLI (schema / presets / validate / preview / render / background_video) 回归验收套件
add_executable(Y2Kmeter_ai_cli_test tests/ai_cli_test.cpp)
target_compile_features(Y2Kmeter_ai_cli_test PRIVATE cxx_std_17)
target_include_directories(Y2Kmeter_ai_cli_test PRIVATE
  "${CMAKE_CURRENT_SOURCE_DIR}"
  $<TARGET_PROPERTY:Y2Kmeter,INCLUDE_DIRECTORIES>
)
target_link_libraries(Y2Kmeter_ai_cli_test PRIVATE Y2Kmeter ${Y2KM_COMMON_LINK_LIBS})
if (WIN32)
  target_link_libraries(Y2Kmeter_ai_cli_test PRIVATE mfplat mfreadwrite mfuuid mf)
endif()
if (MSVC)
  target_compile_options(Y2Kmeter_ai_cli_test PRIVATE /utf-8)
endif()
add_test(NAME Y2Kmeter_ai_cli_test COMMAND Y2Kmeter_ai_cli_test)

# R2 20 项体验优化离屏 Before/After 截图验收套件（Y2KM_DUMP_BA_DIR 门控，常规 ctest 0ms 秒过）
add_executable(y2kmeter_tests tests/R2BeforeAfterShotsTest.cpp)
target_compile_features(y2kmeter_tests PRIVATE cxx_std_17)
target_include_directories(y2kmeter_tests PRIVATE
  "${CMAKE_CURRENT_SOURCE_DIR}"
  $<TARGET_PROPERTY:Y2Kmeter,INCLUDE_DIRECTORIES>
)
target_link_libraries(y2kmeter_tests PRIVATE Y2Kmeter ${Y2KM_COMMON_LINK_LIBS})
if (WIN32)
  target_link_libraries(y2kmeter_tests PRIVATE mfplat mfreadwrite mfuuid mf)
endif()
if (MSVC)
  target_compile_options(y2kmeter_tests PRIVATE /utf-8)
endif()
add_test(NAME R2BeforeAfterShotsTest COMMAND y2kmeter_tests)

# v3.7.x + P11 全功能现代回归验收套件（色环实拖防崩、4 处语言下拉框实时换色与多轮防卡死、
# 100 套布局与手风琴滚动条主题一致性、透明6复选框、小工具快捷栏、28 成就防 IPC 风暴）
add_executable(Y2Kmeter_full_v37_p11_test tests/full_v37_p11_regression_test.cpp)
target_compile_features(Y2Kmeter_full_v37_p11_test PRIVATE cxx_std_17)
target_include_directories(Y2Kmeter_full_v37_p11_test PRIVATE
  "${CMAKE_CURRENT_SOURCE_DIR}"
  $<TARGET_PROPERTY:Y2Kmeter,INCLUDE_DIRECTORIES>
)
target_link_libraries(Y2Kmeter_full_v37_p11_test PRIVATE Y2Kmeter ${Y2KM_COMMON_LINK_LIBS})
if (WIN32)
  target_link_libraries(Y2Kmeter_full_v37_p11_test PRIVATE mfplat mfreadwrite mfuuid mf)
endif()
if (MSVC)
  target_compile_options(Y2Kmeter_full_v37_p11_test PRIVATE /utf-8)
endif()
add_test(NAME Y2Kmeter_full_v37_p11_test COMMAND Y2Kmeter_full_v37_p11_test)

# v3.8.0 一键桌搭短口令（Y2K-SET:// + Y2K-WKS://）与跨平台双源创意工坊回归测试
add_executable(Y2Kmeter_shortcode_workshop_test tests/shortcode_workshop_test.cpp)
target_compile_features(Y2Kmeter_shortcode_workshop_test PRIVATE cxx_std_17)
target_include_directories(Y2Kmeter_shortcode_workshop_test PRIVATE
  "${CMAKE_CURRENT_SOURCE_DIR}"
  $<TARGET_PROPERTY:Y2Kmeter,INCLUDE_DIRECTORIES>
)
target_link_libraries(Y2Kmeter_shortcode_workshop_test PRIVATE Y2Kmeter ${Y2KM_COMMON_LINK_LIBS})
if (WIN32)
  target_link_libraries(Y2Kmeter_shortcode_workshop_test PRIVATE mfplat mfreadwrite mfuuid mf)
endif()
if (MSVC)
  target_compile_options(Y2Kmeter_shortcode_workshop_test PRIVATE /utf-8)
endif()
add_test(NAME Y2Kmeter_shortcode_workshop_test COMMAND Y2Kmeter_shortcode_workshop_test)

# 纯仪表隐藏按钮重构回归测试（隐藏所有非仪表部分 + 模块内部仪表放大覆盖抬头 + 全模块尺寸锁定）
add_executable(Y2Kmeter_pure_meter_hide_test tests/pure_meter_hide_test.cpp)
target_compile_features(Y2Kmeter_pure_meter_hide_test PRIVATE cxx_std_17)
target_include_directories(Y2Kmeter_pure_meter_hide_test PRIVATE
  "${CMAKE_CURRENT_SOURCE_DIR}"
  $<TARGET_PROPERTY:Y2Kmeter,INCLUDE_DIRECTORIES>
)
target_link_libraries(Y2Kmeter_pure_meter_hide_test PRIVATE Y2Kmeter ${Y2KM_COMMON_LINK_LIBS})
if (WIN32)
  target_link_libraries(Y2Kmeter_pure_meter_hide_test PRIVATE mfplat mfreadwrite mfuuid mf)
endif()
if (MSVC)
  target_compile_options(Y2Kmeter_pure_meter_hide_test PRIVATE /utf-8)
endif()
add_test(NAME Y2Kmeter_pure_meter_hide_test COMMAND Y2Kmeter_pure_meter_hide_test)

# 全面对抗与全功能压力测试（100 预设遍历 / Workshop 浮窗热切回滚 / 27 模块抽屉拖拽中删除 / 多实例 VST3 / 短口令 / 拼豆 / 导出锁 / 重入退订）
add_executable(Y2Kmeter_comprehensive_qa_test tests/comprehensive_qa_stress_test.cpp)
target_compile_features(Y2Kmeter_comprehensive_qa_test PRIVATE cxx_std_17)
target_include_directories(Y2Kmeter_comprehensive_qa_test PRIVATE
  "${CMAKE_CURRENT_SOURCE_DIR}"
  $<TARGET_PROPERTY:Y2Kmeter,INCLUDE_DIRECTORIES>
)
target_link_libraries(Y2Kmeter_comprehensive_qa_test PRIVATE Y2Kmeter ${Y2KM_COMMON_LINK_LIBS})
if (WIN32)
  target_link_libraries(Y2Kmeter_comprehensive_qa_test PRIVATE mfplat mfreadwrite mfuuid mf)
endif()
if (MSVC)
  target_compile_options(Y2Kmeter_comprehensive_qa_test PRIVATE /utf-8)
endif()
add_test(NAME Y2Kmeter_comprehensive_qa_test COMMAND Y2Kmeter_comprehensive_qa_test)

# 窗口边界缩放 / 导出底纹 / 双向共缝自适应布局回归测试
add_executable(Y2Kmeter_window_resize_export_backdrop_test tests/window_resize_export_backdrop_test.cpp)
target_compile_features(Y2Kmeter_window_resize_export_backdrop_test PRIVATE cxx_std_17)
target_include_directories(Y2Kmeter_window_resize_export_backdrop_test PRIVATE
  "${CMAKE_CURRENT_SOURCE_DIR}"
  $<TARGET_PROPERTY:Y2Kmeter,INCLUDE_DIRECTORIES>
)
target_link_libraries(Y2Kmeter_window_resize_export_backdrop_test PRIVATE Y2Kmeter ${Y2KM_COMMON_LINK_LIBS})
if (WIN32)
  target_link_libraries(Y2Kmeter_window_resize_export_backdrop_test PRIVATE mfplat mfreadwrite mfuuid mf)
endif()
if (MSVC)
  target_compile_options(Y2Kmeter_window_resize_export_backdrop_test PRIVATE /utf-8)
endif()
add_test(NAME Y2Kmeter_window_resize_export_backdrop_test COMMAND Y2Kmeter_window_resize_export_backdrop_test)

# 全模块边界缩放防误触（极坐标声环 / 编织示波 / 扒谱 / 频谱 / 示波器 / 波形 / 语谱 / 录音机 / 小工具 / MilkDrop）回归测试
add_executable(Y2Kmeter_module_edge_resize_test tests/module_edge_resize_test.cpp)
target_compile_features(Y2Kmeter_module_edge_resize_test PRIVATE cxx_std_17)
target_include_directories(Y2Kmeter_module_edge_resize_test PRIVATE
  "${CMAKE_CURRENT_SOURCE_DIR}"
  $<TARGET_PROPERTY:Y2Kmeter,INCLUDE_DIRECTORIES>
)
target_link_libraries(Y2Kmeter_module_edge_resize_test PRIVATE Y2Kmeter ${Y2KM_COMMON_LINK_LIBS})
if (MSVC)
  target_compile_options(Y2Kmeter_module_edge_resize_test PRIVATE /utf-8)
endif()
add_test(NAME Y2Kmeter_module_edge_resize_test COMMAND Y2Kmeter_module_edge_resize_test)

# MilkDrop「跟随主题颜色」开关、OKLCH 主题映射、顶栏/COLOR 面板布局与全链路持久化回归测试
add_executable(Y2Kmeter_milkdrop_follow_theme_test tests/milkdrop_follow_theme_test.cpp)
target_compile_features(Y2Kmeter_milkdrop_follow_theme_test PRIVATE cxx_std_17)
target_include_directories(Y2Kmeter_milkdrop_follow_theme_test PRIVATE
  "${CMAKE_CURRENT_SOURCE_DIR}"
  $<TARGET_PROPERTY:Y2Kmeter,INCLUDE_DIRECTORIES>
)
target_link_libraries(Y2Kmeter_milkdrop_follow_theme_test PRIVATE Y2Kmeter ${Y2KM_COMMON_LINK_LIBS})
if (WIN32)
  target_link_libraries(Y2Kmeter_milkdrop_follow_theme_test PRIVATE mfplat mfreadwrite mfuuid mf)
endif()
if (MSVC)
  target_compile_options(Y2Kmeter_milkdrop_follow_theme_test PRIVATE /utf-8)
endif()
add_test(NAME Y2Kmeter_milkdrop_follow_theme_test COMMAND Y2Kmeter_milkdrop_follow_theme_test)

# MilkDrop 自动轮播扩展模式（定时/宿主拍/高潮Drop/鼓点Kick/切歌Song + 顺序/静音暂停 + 双行面板）回归测试
add_executable(Y2Kmeter_milkdrop_auto_modes_test tests/milkdrop_auto_modes_test.cpp)
target_compile_features(Y2Kmeter_milkdrop_auto_modes_test PRIVATE cxx_std_17)
target_include_directories(Y2Kmeter_milkdrop_auto_modes_test PRIVATE
  "${CMAKE_CURRENT_SOURCE_DIR}"
  $<TARGET_PROPERTY:Y2Kmeter,INCLUDE_DIRECTORIES>
)
target_link_libraries(Y2Kmeter_milkdrop_auto_modes_test PRIVATE Y2Kmeter ${Y2KM_COMMON_LINK_LIBS})
if (WIN32)
  target_link_libraries(Y2Kmeter_milkdrop_auto_modes_test PRIVATE mfplat mfreadwrite mfuuid mf)
endif()
if (MSVC)
  target_compile_options(Y2Kmeter_milkdrop_auto_modes_test PRIVATE /utf-8)
endif()
add_test(NAME Y2Kmeter_milkdrop_auto_modes_test COMMAND Y2Kmeter_milkdrop_auto_modes_test)

# Windows 动态桌面壁纸模式回归测试（Win10/11 经典 WorkerW + Win11 24H2/25H2 分层三明治架构 + 自动 Hide + 非全屏居中 16:9 垫板 + 7 语包 + 实机 Z 序回环）
add_executable(Y2Kmeter_wallpaper_mode_test tests/wallpaper_mode_test.cpp
  source/standalone/TaskbarBackdropIntegration.cpp
)
target_compile_features(Y2Kmeter_wallpaper_mode_test PRIVATE cxx_std_17)
target_include_directories(Y2Kmeter_wallpaper_mode_test PRIVATE
  "${CMAKE_CURRENT_SOURCE_DIR}"
  $<TARGET_PROPERTY:Y2Kmeter,INCLUDE_DIRECTORIES>
)
target_link_libraries(Y2Kmeter_wallpaper_mode_test PRIVATE Y2Kmeter ${Y2KM_COMMON_LINK_LIBS})
if (WIN32)
  target_link_libraries(Y2Kmeter_wallpaper_mode_test PRIVATE mfplat mfreadwrite mfuuid mf)
endif()
if (MSVC)
  target_compile_options(Y2Kmeter_wallpaper_mode_test PRIVATE /utf-8)
endif()
add_test(NAME Y2Kmeter_wallpaper_mode_test COMMAND Y2Kmeter_wallpaper_mode_test)

# 全维度极端异常与对抗压测套件（WGL 离屏 FBO vs CPU 一致性与 32px 越界裁剪守卫 / NaN-Inf-非正规数-8k~384kHz-0~65536块压测 / 1x1~8K 缩放与 GL 脱离停靠风暴 / 畸形 XML-短口令-ZipBomb-损坏位图-QuickJS 沙箱 / GDI-USER-内存浸泡门禁 / 本地回环 HTTP 故障注入 / 8 语种语言包零重复校验）
add_executable(Y2Kmeter_extreme_torture_test tests/extreme_adversarial_torture_test.cpp)
target_compile_features(Y2Kmeter_extreme_torture_test PRIVATE cxx_std_17)
target_include_directories(Y2Kmeter_extreme_torture_test PRIVATE
  "${CMAKE_CURRENT_SOURCE_DIR}"
  "${Y2KM_PROJECTM_INCLUDE}"
  $<TARGET_PROPERTY:Y2Kmeter,INCLUDE_DIRECTORIES>
)
target_link_libraries(Y2Kmeter_extreme_torture_test PRIVATE Y2Kmeter ${Y2KM_COMMON_LINK_LIBS})
if (WIN32)
  target_link_libraries(Y2Kmeter_extreme_torture_test PRIVATE mfplat mfreadwrite mfuuid mf winhttp ws2_32 dwmapi psapi opengl32)
endif()
if (MSVC)
  target_compile_options(Y2Kmeter_extreme_torture_test PRIVATE /utf-8)
endif()
add_test(NAME Y2Kmeter_extreme_torture_test COMMAND Y2Kmeter_extreme_torture_test)

# 实机双 OpenGLContext 活体 Winamp 弹出与全线程 DbgHelp 看门狗防卡死回归测试（Y2KM_TEST_MODE=0）
add_executable(Y2Kmeter_live_gl_winamp_watchdog_test tests/live_gl_winamp_watchdog_test.cpp)
target_compile_features(Y2Kmeter_live_gl_winamp_watchdog_test PRIVATE cxx_std_17)
target_include_directories(Y2Kmeter_live_gl_winamp_watchdog_test PRIVATE
  "${CMAKE_CURRENT_SOURCE_DIR}"
  "${Y2KM_PROJECTM_INCLUDE}"
  $<TARGET_PROPERTY:Y2Kmeter,INCLUDE_DIRECTORIES>
)
target_link_libraries(Y2Kmeter_live_gl_winamp_watchdog_test PRIVATE Y2Kmeter ${Y2KM_COMMON_LINK_LIBS})
if (WIN32)
  target_link_libraries(Y2Kmeter_live_gl_winamp_watchdog_test PRIVATE mfplat mfreadwrite mfuuid mf winhttp ws2_32 dwmapi psapi opengl32 dbghelp)
endif()
if (MSVC)
  target_compile_options(Y2Kmeter_live_gl_winamp_watchdog_test PRIVATE /utf-8)
endif()
add_test(NAME Y2Kmeter_live_gl_winamp_watchdog_test COMMAND Y2Kmeter_live_gl_winamp_watchdog_test)

# Stage 2 全量验收套件：视频导出 PostMessage 饱和下 30Hz 同步刷新防卡死 / MilkDrop 9,921 预设 18 标签内容分类与多标签筛选 / Steam Overlay 无交换链 IDCompositionSurface 脱离与非脱离全模块 GL 一致性与 4K 帧率门禁
add_executable(Y2Kmeter_stage2_regression_test tests/stage2_export_milkdrop_steam_gl_test.cpp)
target_compile_features(Y2Kmeter_stage2_regression_test PRIVATE cxx_std_17)
target_include_directories(Y2Kmeter_stage2_regression_test PRIVATE
  "${CMAKE_CURRENT_SOURCE_DIR}"
  "${Y2KM_PROJECTM_INCLUDE}"
  $<TARGET_PROPERTY:Y2Kmeter,INCLUDE_DIRECTORIES>
)
target_link_libraries(Y2Kmeter_stage2_regression_test PRIVATE Y2Kmeter ${Y2KM_COMMON_LINK_LIBS})
if (WIN32)
  target_link_libraries(Y2Kmeter_stage2_regression_test PRIVATE mfplat mfreadwrite mfuuid mf winhttp ws2_32 dwmapi psapi opengl32)
endif()
if (MSVC)
  target_compile_options(Y2Kmeter_stage2_regression_test PRIVATE /utf-8)
endif()
add_test(NAME Y2Kmeter_stage2_regression_test COMMAND Y2Kmeter_stage2_regression_test)

# 全 22 存活模块 × 6 套视觉皮肤（132 种正交点击动态物理特效）像素差异性、按住读数零耦合、全模块独立开关持久化与浮窗 Z 序回归测试
add_executable(Y2Kmeter_toybox_orthogonal_matrix_test tests/toybox_orthogonal_matrix_test.cpp)
target_compile_features(Y2Kmeter_toybox_orthogonal_matrix_test PRIVATE cxx_std_17)
target_include_directories(Y2Kmeter_toybox_orthogonal_matrix_test PRIVATE
  "${CMAKE_CURRENT_SOURCE_DIR}"
  "${Y2KM_PROJECTM_INCLUDE}"
  $<TARGET_PROPERTY:Y2Kmeter,INCLUDE_DIRECTORIES>
)
target_link_libraries(Y2Kmeter_toybox_orthogonal_matrix_test PRIVATE Y2Kmeter ${Y2KM_COMMON_LINK_LIBS})
if (WIN32)
  target_link_libraries(Y2Kmeter_toybox_orthogonal_matrix_test PRIVATE mfplat mfreadwrite mfuuid mf winhttp ws2_32 dwmapi psapi opengl32)
endif()
if (MSVC)
  target_compile_options(Y2Kmeter_toybox_orthogonal_matrix_test PRIVATE /utf-8)
endif()
add_test(NAME Y2Kmeter_toybox_orthogonal_matrix_test COMMAND Y2Kmeter_toybox_orthogonal_matrix_test)
set_tests_properties(
  R2BeforeAfterShotsTest
  Y2Kmeter_winamp_test
  Y2Kmeter_workshop_test
  Y2Kmeter_onboarding_test
  Y2Kmeter_desktop_resident_p02_test
  Y2Kmeter_winamp_smtc_p03_test
  Y2Kmeter_canvas_add_placement_test
  Y2Kmeter_achievement_paths_test
  Y2Kmeter_title_tools_test
  Y2Kmeter_shortcode_workshop_test
  Y2Kmeter_full_v37_p11_test
  Y2Kmeter_track_card_p05_test
  Y2Kmeter_share_card_p09_test
  Y2Kmeter_pure_meter_hide_test
  Y2Kmeter_window_resize_export_backdrop_test
  Y2Kmeter_milkdrop_follow_theme_test
  Y2Kmeter_milkdrop_auto_modes_test
  PROPERTIES RESOURCE_LOCK y2k_appdata_state
)
set_tests_properties(
  Y2Kmeter_video_export_p08_test
  Y2Kmeter_obs_overlay_p06_test
  Y2Kmeter_comprehensive_qa_test
  Y2Kmeter_wallpaper_mode_test
  Y2Kmeter_extreme_torture_test
  Y2Kmeter_live_gl_winamp_watchdog_test
  Y2Kmeter_stage2_regression_test
  Y2Kmeter_toybox_orthogonal_matrix_test
  PROPERTIES RUN_SERIAL TRUE
)

# ==========================================================
# emoji 渲染诊断 & ToyBox RTX/GL 离屏微基准（Windows only，仅本地排查用）
# ==========================================================
if (WIN32)
  add_executable(Y2Kmeter_emoji_diag tests/emoji_diag.cpp)
  target_compile_features(Y2Kmeter_emoji_diag PRIVATE cxx_std_17)

  add_executable(Y2Kmeter_toybox_bench tests/toybox_bench.cpp)
  target_compile_features(Y2Kmeter_toybox_bench PRIVATE cxx_std_17)
  target_include_directories(Y2Kmeter_toybox_bench PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
  target_link_libraries(Y2Kmeter_toybox_bench PRIVATE opengl32 gdi32 user32 dwrite d2d1 windowscodecs ole32)
  if (MSVC)
    target_compile_options(Y2Kmeter_toybox_bench PRIVATE /utf-8)
  endif()

  # 全皮肤 × 全主题 × 全背景模式 + 拼豆 + 大尺寸电脑状态模块无头性能基准（链接 Y2Kmeter 真实 UI 代码）
  add_executable(Y2Kmeter_perf_audit_bench tests/perf_audit_bench.cpp)
  target_compile_features(Y2Kmeter_perf_audit_bench PRIVATE cxx_std_17)
  target_include_directories(Y2Kmeter_perf_audit_bench PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}"
    "${Y2KM_PROJECTM_INCLUDE}"
    $<TARGET_PROPERTY:Y2Kmeter,INCLUDE_DIRECTORIES>
  )
  target_compile_definitions(Y2Kmeter_perf_audit_bench PRIVATE ${Y2KM_COMMON_COMPILE_DEFS})
  target_link_libraries(Y2Kmeter_perf_audit_bench PRIVATE
    Y2Kmeter
    ${Y2KM_COMMON_LINK_LIBS}
    ole32 uuid avrt mmdevapi version pdh dxgi wbemuuid oleaut32 winhttp mfplat mfreadwrite mfuuid mf
  )
  if (MSVC)
    target_compile_options(Y2Kmeter_perf_audit_bench PRIVATE /utf-8)
  endif()
endif()
