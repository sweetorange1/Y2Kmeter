/*
  ==============================================================================

  ProjectMApi.cpp
  见 ProjectMApi.h 头部注释。

  ==============================================================================
*/
#include "ProjectMApi.h"

#include "source/Y2KLogging.h"

#include <juce_core/juce_core.h>
#include <iostream>

#if defined (_WIN32)
 #define WIN32_LEAN_AND_MEAN
 #define NOMINMAX
 #include <windows.h>
#elif defined (__APPLE__)
 #include <dlfcn.h>
#endif

namespace projectm_api
{

std::string toProjectMFilesystemPath (const char* utf8Path)
{
    if (utf8Path == nullptr || utf8Path[0] == '\0')
        return {};

   #if defined (_WIN32)
    const int wideLen = ::MultiByteToWideChar (CP_UTF8, 0, utf8Path, -1, nullptr, 0);
    if (wideLen <= 1)
        return std::string (utf8Path);

    std::wstring wide ((std::size_t) (wideLen - 1), L'\0');
    ::MultiByteToWideChar (CP_UTF8, 0, utf8Path, -1, wide.data(), wideLen - 1);

    // 1) 优先尝试 Win32 8.3 短路径（纯 ASCII，即使用户名含非 CP_ACP 字符也能无损寻址）
    const DWORD shortLen = ::GetShortPathNameW (wide.c_str(), nullptr, 0);
    if (shortLen > 0)
    {
        std::vector<wchar_t> shortBuf ((std::size_t) shortLen + 1u, L'\0');
        const DWORD written = ::GetShortPathNameW (wide.c_str(), shortBuf.data(), shortLen);
        if (written > 0 && written < shortLen)
        {
            BOOL usedDefault = FALSE;
            const int acpLen = ::WideCharToMultiByte (CP_ACP, WC_NO_BEST_FIT_CHARS,
                                                      shortBuf.data(), (int) written,
                                                      nullptr, 0, nullptr, &usedDefault);
            if (acpLen > 0 && ! usedDefault)
            {
                std::string out ((std::size_t) acpLen, '\0');
                ::WideCharToMultiByte (CP_ACP, WC_NO_BEST_FIT_CHARS,
                                       shortBuf.data(), (int) written,
                                       out.data(), acpLen, nullptr, nullptr);
                return out;
            }
        }
    }

    // 2) 卷禁用了 8.3 短路径：按当前系统 CP_ACP 编码（匹配 projectM-4.dll 内 MSVC std::filesystem::path(std::string)）
    {
        BOOL usedDefault = FALSE;
        const int acpLen = ::WideCharToMultiByte (CP_ACP, WC_NO_BEST_FIT_CHARS,
                                                  wide.c_str(), (int) wide.size(),
                                                  nullptr, 0, nullptr, &usedDefault);
        if (acpLen > 0 && ! usedDefault)
        {
            std::string out ((std::size_t) acpLen, '\0');
            ::WideCharToMultiByte (CP_ACP, WC_NO_BEST_FIT_CHARS,
                                   wide.c_str(), (int) wide.size(),
                                   out.data(), acpLen, nullptr, nullptr);
            return out;
        }
    }

    // 3) UTF-8 兜底
    return std::string (utf8Path);
   #else
    return std::string (utf8Path);
   #endif
}

/**
 * @brief 在候选路径列表里挑一个存在的返回。用于同时兼容：
 *          1) 开发期 CMake 源目录下的 third_party/projectm/bin/*.dll；
 *          2) 生产期 exe / vst3 bundle 旁边的 *.dll（Post-build 拷贝的目标）。
 */
static juce::File findExistingFile (const juce::StringArray& candidates)
{
    for (auto& p : candidates)
    {
        juce::File f (p);
        if (f.existsAsFile())
            return f;
    }
    return {};
}

/**
 * @brief 猜测 projectM-4.dll 的位置（Windows）。
 *
 * 顺序：
 *   1) 与当前模块（exe 或 vst3）同目录 —— 生产期由 CMake Post-build 拷贝。
 *   2) exe 同目录 —— 兼容 Standalone 加载 vst3 场景。
 *   3) 源码树 third_party/projectm/bin —— 开发期从 IDE 直接跑 Standalone。
 */
static juce::File locateProjectMDll()
{
    juce::StringArray candidates;

   #if defined (_WIN32)
    auto sameDirAs = [&] (juce::File dir)
    {
        candidates.add (dir.getChildFile ("projectM-4.dll").getFullPathName());
    };

    // 1) 当前动态库所在目录（VST3 / DLL 场景）
    sameDirAs (juce::File::getSpecialLocation (juce::File::currentApplicationFile).getParentDirectory());

    // 1b) VST3 bundle 结构回退：从 Contents/x86_64-win/ 再上溯两层到 .vst3 根，
    //     然后重新进入 Contents/<arch>/ 查找（覆盖手工放置或符号链接场景）。
    {
      auto appDir = juce::File::getSpecialLocation (juce::File::currentApplicationFile).getParentDirectory();
      auto bundleRoot = appDir.getParentDirectory().getParentDirectory();  // Contents/x86_64-win → .vst3
      if (bundleRoot.getFileName().endsWith (".vst3"))
      {
        auto platDir = bundleRoot.getChildFile ("Contents")
                                 .getChildFile (sizeof(void*) == 8 ? "x86_64-win" : "x86-win");
        candidates.add (platDir.getChildFile ("projectM-4.dll").getFullPathName());
      }
    }

    // 2) 主可执行文件目录（Standalone / DAW 主进程）
    sameDirAs (juce::File::getSpecialLocation (juce::File::hostApplicationPath).getParentDirectory());
    // 3) 开发树兜底：从 exe 向上找 third_party/projectm/bin
    {
        auto up = juce::File::getSpecialLocation (juce::File::currentExecutableFile);
        for (int i = 0; i < 8 && up.exists(); ++i)
        {
            auto guess = up.getChildFile ("third_party/projectm/bin/projectM-4.dll");
            if (guess.existsAsFile())
            {
                candidates.add (guess.getFullPathName());
                break;
            }
            up = up.getParentDirectory();
        }
    }

    // 4) 系统 VST3 安装目录（DAW 加载 VST3 时最可能的部署位置）
    {
      auto commonFiles = juce::SystemStats::getEnvironmentVariable ("CommonProgramFiles", "");
      if (commonFiles.isNotEmpty())
      {
        auto vst3Dir = juce::File (commonFiles)
                           .getChildFile ("VST3")
                           .getChildFile ("Y2Kmeter.vst3")
                           .getChildFile ("Contents")
                           .getChildFile ("x86_64-win");
        candidates.add (vst3Dir.getChildFile ("projectM-4.dll").getFullPathName());
      }
    }

    // 5) 进程启动目录（用户从命令行直接运行 Standalone 的场景）
    {
      auto cwd = juce::File::getCurrentWorkingDirectory();
      candidates.add (cwd.getChildFile ("projectM-4.dll").getFullPathName());
    }
   #endif

    return findExistingFile (candidates);
}

#if defined (__APPLE__)
/**
 * @brief 猜测 libprojectM-4.dylib 的位置（macOS）。
 *
 * 顺序：
 *   1) .app bundle 的 Contents/Frameworks/ —— 生产期由 CMake Post-build 拷贝。
 *   2) .vst3 / .component bundle 的 Contents/Frameworks/ —— 插件场景。
 *   3) 与当前可执行文件同目录 —— 开发期从 IDE 直接跑 Standalone。
 *   4) 源码树 third_party/projectm/bin —— 开发期兜底。
 */
static juce::File locateProjectMDylib()
{
    juce::StringArray candidates;

    // 1) .app bundle Contents/Frameworks/（Standalone 生产部署）
    {
        auto appFile = juce::File::getSpecialLocation (juce::File::currentApplicationFile);
        // currentApplicationFile 在 .app bundle 里指向 .app 本身
        auto frameworks = appFile.getChildFile ("Contents/Frameworks");
        candidates.add (frameworks.getChildFile ("libprojectM-4.dylib").getFullPathName());
    }

    // 2) 从当前可执行文件向上找 Contents/，再进 Frameworks/
    {
        auto exeFile = juce::File::getSpecialLocation (juce::File::currentExecutableFile);
        // 可执行文件位于 <bundle>/Contents/MacOS/<bin>：
        //   getParentDirectory() -> Contents/MacOS/
        //   getParentDirectory() -> Contents/
        auto contentsDir = exeFile.getParentDirectory().getParentDirectory();
        candidates.add (contentsDir.getChildFile ("Frameworks/libprojectM-4.dylib").getFullPathName());
    }

    // 3) 与可执行文件同目录（开发期 IDE 直接运行）
    {
        auto exeDir = juce::File::getSpecialLocation (juce::File::currentExecutableFile).getParentDirectory();
        candidates.add (exeDir.getChildFile ("libprojectM-4.dylib").getFullPathName());
    }

    // 4) 源码树 third_party/projectm/bin/macos（开发期兜底）
    {
        auto up = juce::File::getSpecialLocation (juce::File::currentExecutableFile);
        for (int i = 0; i < 10 && up.exists(); ++i)
        {
            auto guess = up.getChildFile ("third_party/projectm/bin/macos/libprojectM-4.dylib");
            if (guess.existsAsFile())
            {
                candidates.add (guess.getFullPathName());
                break;
            }
            up = up.getParentDirectory();
        }
    }

    return findExistingFile (candidates);
}
#endif

Api& Api::instance()
{
    static Api singleton;
    return singleton;
}

Api::Api()
{
    loadLibrary();
    if (moduleHandle != nullptr)
        resolveSymbols();
    Y2K_LOG (juce::String ("[ProjectMApi] Api::Api() done: moduleHandle=")
                              + juce::String (moduleHandle != nullptr ? "ok" : "null")
                              + " available=" + juce::String (available ? 1 : 0)
                              + " errorMessage='" + juce::String (errorMessage) + "'");
}

Api::~Api()
{
    // 静态单例析构可能运行于 DLL_PROCESS_DETACH (LdrpLoaderLock) 下：
    // 仅重置函数指针，避免在 Loader Lock 或存活实例未退尽时调 FreeLibrary 死锁/崩溃。
    std::lock_guard<std::recursive_mutex> lock (apiMutex_);
    glewInitialized = false;
    resetSymbols();
}

void Api::unloadLibrary()
{
    std::lock_guard<std::recursive_mutex> lock (apiMutex_);
    if (activeHandles_.load (std::memory_order_acquire) > 0
        || instanceSlots_.load (std::memory_order_acquire) > 0)
    {
        glewInitialized = false;
        return;
    }
   #if defined (_WIN32)
    if (moduleHandle != nullptr)
    {
        ::FreeLibrary ((HMODULE) moduleHandle);
        moduleHandle = nullptr;
    }
    if (glewModule != nullptr)
    {
        ::FreeLibrary ((HMODULE) glewModule);
        glewModule = nullptr;
    }
   #elif defined (__APPLE__)
    if (moduleHandle != nullptr)
    {
        ::dlclose (moduleHandle);
        moduleHandle = nullptr;
    }
   #endif
    glewInitialized = false;
    resetSymbols();
}

void Api::resetSymbols()
{
    fn_create                = nullptr;
    fn_destroy               = nullptr;
    fn_setWindowSize         = nullptr;
    fn_setMeshSize           = nullptr;
    fn_setFps                = nullptr;
    fn_openglRenderFrame     = nullptr;
    fn_openglRenderFrameFbo  = nullptr;
    fn_setTextureSearchPaths = nullptr;
    fn_setPresetDuration     = nullptr;
    fn_setSoftCutDuration    = nullptr;
    fn_setHardCutEnabled     = nullptr;
    fn_setPresetLocked       = nullptr;
    fn_loadPresetFile        = nullptr;
    fn_loadPresetData        = nullptr;
    fn_pcmAddFloat           = nullptr;
    available    = false;
    errorMessage.clear();
}

void Api::reload()
{
    std::lock_guard<std::recursive_mutex> lock (apiMutex_);
    // 若仍有其他插件实例或浮动 GLView 持有存活 handle/槽位，绝不卸载 projectM-4.dll / glew32.dll！
    if (activeHandles_.load (std::memory_order_acquire) > 0
        || instanceSlots_.load (std::memory_order_acquire) > 0)
    {
        glewInitialized = false;
        return;
    }
    unloadLibrary();
    loadLibrary();
    if (moduleHandle != nullptr)
        resolveSymbols();
}

void Api::resetGlewInitialization() noexcept
{
    std::lock_guard<std::recursive_mutex> lock (apiMutex_);
    glewInitialized = false;
}

bool Api::tryAcquireSingleInstanceSlot() noexcept
{
    const int prev = instanceSlots_.fetch_add (1, std::memory_order_acq_rel);
    if (prev == 0)
        return true;
    instanceSlots_.fetch_sub (1, std::memory_order_acq_rel);
    return false;
}

void Api::releaseSingleInstanceSlot() noexcept
{
    instanceSlots_.fetch_sub (1, std::memory_order_acq_rel);
}

// ============================================================
// GLEW 初始化
// ============================================================
bool Api::initGlew()
{
    std::lock_guard<std::recursive_mutex> lock (apiMutex_);
   #if defined (_WIN32)
    if (glewInitialized)
        return true;

    // glew32.dll 与 projectM-4.dll 同目录，LoadLibraryExW(LOAD_WITH_ALTERED_SEARCH_PATH) 时已隐式拉起。
    // 这里直接 GetModuleHandleW 拿不增引句柄；若尚未在进程中，则按同目录绝对路径显式加载（绝不污染宿主 SetDllDirectoryW）。
    HMODULE glew = ::GetModuleHandleW (L"glew32.dll");
    if (glew == nullptr)
    {
        if (! loadedDllDirUtf8_.empty())
        {
            const auto glewFile = juce::File (juce::String::fromUTF8 (loadedDllDirUtf8_.c_str()))
                                      .getChildFile ("glew32.dll");
            if (glewFile.existsAsFile())
            {
                glew = ::LoadLibraryExW (glewFile.getFullPathName().toWideCharPointer(),
                                         nullptr,
                                         LOAD_WITH_ALTERED_SEARCH_PATH);
            }
        }
        if (glew == nullptr)
            glew = ::LoadLibraryW (L"glew32.dll");
        glewModule = (void*) glew;
    }
    if (glew == nullptr)
    {
        errorMessage = "Cannot load glew32.dll (expected in same directory as projectM-4.dll).";
        return false;
    }

    // GLEW 导出的是 "__declspec(dllimport) GLboolean glewExperimental"，在 DLL 侧真实名也叫
    // glewExperimental，GetProcAddress 拿到的是变量地址。
    auto* glewExperimentalPtr = (unsigned char*) ::GetProcAddress (glew, "glewExperimental");
    using GlewInitFn = int (__stdcall*) ();  // GLEW_API GLenum GLEWAPIENTRY glewInit(void)
    auto glewInitFn = reinterpret_cast<GlewInitFn> (::GetProcAddress (glew, "glewInit"));

    if (glewInitFn == nullptr)
    {
        errorMessage = "glew32.dll is missing the glewInit export.";
        return false;
    }

    if (glewExperimentalPtr != nullptr)
        *glewExperimentalPtr = 1u; // GL_TRUE

    const int glewErr = glewInitFn();

    // GLEW_OK == 0；GLEW_ERROR_NO_GL_VERSION==1、GLEW_ERROR_GL_VERSION_10_ONLY==2 等。
    // 使用 glewExperimental 后，即使非 0 也往往可以继续工作——但我们只在 OK 时才
    // 置位 avoid 重复；若不 OK 也尝试继续。
    if (glewErr == 0)
        glewInitialized = true;
    return true;
   #else
    return true;
   #endif
}

void Api::loadLibrary()
{
    std::lock_guard<std::recursive_mutex> lock (apiMutex_);
   #if defined (_WIN32)
    auto dll = locateProjectMDll();

    if (! dll.existsAsFile())
    {
        errorMessage = "Cannot find projectM-4.dll. "
                       "Expected next to the plugin/executable, "
                       "or in the VST3 bundle (Y2Kmeter.vst3/Contents/x86_64-win/), "
                       "or in third_party/projectm/bin/. "
                       "Please rebuild with latest CMake install rules.";
        return;
    }

    loadedDllDirUtf8_ = std::string (dll.getParentDirectory().getFullPathName().toRawUTF8());

    // LOAD_WITH_ALTERED_SEARCH_PATH 让 LoadLibraryExW 以绝对路径 dll 所在目录为搜索根，
    // 自动解析同目录里的 glew32.dll，无需调用会污染整个宿主 DAW 进程的 SetDllDirectoryW。
    moduleHandle = (void*) ::LoadLibraryExW (dll.getFullPathName().toWideCharPointer(),
                                             nullptr,
                                             LOAD_WITH_ALTERED_SEARCH_PATH);
    if (moduleHandle == nullptr)
    {
        const auto err = ::GetLastError();
        errorMessage = "LoadLibraryExW(projectM-4.dll) failed, Win32 error code = "
                     + juce::String ((int) err).toStdString();
    }
   #elif defined (__APPLE__)
    auto dylib = locateProjectMDylib();
    Y2K_LOG (juce::String ("[ProjectMApi] loadLibrary: locate dylib -> '")
                              + dylib.getFullPathName()
                              + "' exists=" + juce::String (dylib.existsAsFile() ? 1 : 0));

    if (! dylib.existsAsFile())
    {
        errorMessage = "Cannot find libprojectM-4.dylib. "
                       "Expected in the app bundle's Contents/Frameworks/, "
                       "or next to the executable, "
                       "or in third_party/projectm/bin/. "
                       "Please rebuild with latest CMake install rules.";
        Y2K_LOG (juce::String ("[ProjectMApi] loadLibrary FAIL: ")
                                  + juce::String (errorMessage));
        return;
    }

    // RTLD_NOW: 立即解析所有符号，便于在加载时发现缺失依赖。
    // RTLD_LOCAL: 不把符号导出到全局命名空间，避免与其他插件冲突。
    moduleHandle = ::dlopen (dylib.getFullPathName().toRawUTF8(), RTLD_NOW | RTLD_LOCAL);
    if (moduleHandle == nullptr)
    {
        const char* err = ::dlerror();
        errorMessage = std::string ("dlopen(libprojectM-4.dylib) failed: ")
                     + (err != nullptr ? err : "unknown error");
        Y2K_LOG (juce::String ("[ProjectMApi] loadLibrary FAIL: ")
                                  + juce::String (errorMessage));
    }
    else
    {
        Y2K_LOG (juce::String ("[ProjectMApi] loadLibrary OK: dlopen handle=")
                                  + juce::String (moduleHandle != nullptr ? "ok" : "null"));
    }
   #else
    errorMessage = "libprojectM dynamic loading is not implemented on this platform.";
   #endif
}

void* Api::resolveOptional (const char* name)
{
   #if defined (_WIN32)
    if (moduleHandle == nullptr) return nullptr;
    return (void*) ::GetProcAddress ((HMODULE) moduleHandle, name);
   #elif defined (__APPLE__)
    if (moduleHandle == nullptr) return nullptr;
    return ::dlsym (moduleHandle, name);
   #else
    (void) name;
    return nullptr;
   #endif
}

void* Api::resolveRequired (const char* name)
{
    auto* p = resolveOptional (name);
    if (p == nullptr)
    {
        if (errorMessage.empty())
            errorMessage = std::string ("projectM-4.dll missing symbol: ") + name;
        available = false;
    }
    return p;
}

void Api::resolveSymbols()
{
    available = true; // 若下方 resolveRequired 失败会置回 false

    fn_create              = (Fn_projectm_create)              resolveRequired ("projectm_create");
    fn_destroy             = (Fn_projectm_destroy)             resolveRequired ("projectm_destroy");
    fn_setWindowSize       = (Fn_projectm_set_window_size)     resolveRequired ("projectm_set_window_size");
    fn_setMeshSize         = (Fn_projectm_set_mesh_size)       resolveRequired ("projectm_set_mesh_size");
    fn_setFps              = (Fn_projectm_set_fps)             resolveRequired ("projectm_set_fps");
    fn_openglRenderFrame   = (Fn_projectm_opengl_render_frame) resolveRequired ("projectm_opengl_render_frame");
    // fbo 版本仅在 projectM ≥ 4.2.0 提供；旧版本无此符号，故用可选解析。
    fn_openglRenderFrameFbo = (Fn_projectm_opengl_render_frame_fbo) resolveOptional ("projectm_opengl_render_frame_fbo");
    fn_setTextureSearchPaths
        = (Fn_projectm_set_texture_search_paths) resolveRequired ("projectm_set_texture_search_paths");
    fn_setPresetDuration   = (Fn_projectm_set_preset_duration)  resolveRequired ("projectm_set_preset_duration");
    fn_setSoftCutDuration  = (Fn_projectm_set_soft_cut_duration)resolveRequired ("projectm_set_soft_cut_duration");
    fn_setHardCutEnabled   = (Fn_projectm_set_hard_cut_enabled) resolveRequired ("projectm_set_hard_cut_enabled");
    fn_setPresetLocked     = (Fn_projectm_set_preset_locked)    resolveOptional ("projectm_set_preset_locked");
    fn_loadPresetFile      = (Fn_projectm_load_preset_file)     resolveRequired ("projectm_load_preset_file");
    fn_loadPresetData      = (Fn_projectm_load_preset_data)     resolveOptional ("projectm_load_preset_data");
    fn_pcmAddFloat         = (Fn_projectm_pcm_add_float)        resolveRequired ("projectm_pcm_add_float");
}

// ============================================================================
//  Thin dispatch wrappers
// ============================================================================

#if defined (_WIN32)
namespace {
    // 与 Api::Fn_projectm_create 保持一致的函数指针别名（此处的匿名 namespace
    // 里无法直接引用 private typedef，故重新声明一份）。
    using LocalFnCreate = projectm_handle (*)();

    // SEH 包裹调用，捕获访问违例等，返回是否成功。
    // 注意：只能在 __try/__except 与 C++ 对象共存 —— 这里刻意做成裸函数以避免 C4509。
    static bool callFnCreateWithSeh (LocalFnCreate fn, projectm_handle& outHandle, DWORD& outCode)
    {
        __try
        {
            outHandle = fn();
            outCode   = 0;
            return true;
        }
        __except (EXCEPTION_EXECUTE_HANDLER)
        {
            outHandle = nullptr;
            outCode   = GetExceptionCode();
            return false;
        }
    }
}
#endif

projectm_handle Api::create() const
{
    std::lock_guard<std::recursive_mutex> lock (apiMutex_);
    if (! available || fn_create == nullptr)
    {
        // ⬆ 关键防御：不能在 available==true 但 fn_create==nullptr 时盲目调用。
        return nullptr;
    }

    projectm_handle h = nullptr;
   #if defined (_WIN32)
    DWORD sehCode = 0;
    const bool ok = callFnCreateWithSeh (reinterpret_cast<LocalFnCreate> (fn_create), h, sehCode);
    if (! ok)
        return nullptr;
   #else
    h = fn_create();
   #endif

    if (h != nullptr)
        activeHandles_.fetch_add (1, std::memory_order_acq_rel);
    return h;
}

void Api::destroy (projectm_handle h) const
{
    std::lock_guard<std::recursive_mutex> lock (apiMutex_);
    if (available && h != nullptr && fn_destroy != nullptr)
    {
        fn_destroy (h);
        activeHandles_.fetch_sub (1, std::memory_order_acq_rel);
    }
}

void Api::setWindowSize (projectm_handle h, std::size_t w, std::size_t hgt) const
{
    if (available && h != nullptr) fn_setWindowSize (h, w, hgt);
}

void Api::setMeshSize (projectm_handle h, std::size_t w, std::size_t hgt) const
{
    if (available && h != nullptr) fn_setMeshSize (h, w, hgt);
}

void Api::setFps (projectm_handle h, int32_t fps) const
{
    if (available && h != nullptr) fn_setFps (h, fps);
}

void Api::openglRenderFrame (projectm_handle h) const
{
    if (available && h != nullptr) fn_openglRenderFrame (h);
}

void Api::openglRenderFrameFbo (projectm_handle h, uint32_t framebufferObjectId) const
{
    if (available && h != nullptr && fn_openglRenderFrameFbo != nullptr)
        fn_openglRenderFrameFbo (h, framebufferObjectId);
}

void Api::setTextureSearchPaths (projectm_handle h,
                                 const std::vector<std::string>& paths) const
{
    if (! available || h == nullptr || paths.empty()) return;

    std::vector<const char*> cptrs;
    cptrs.reserve (paths.size());
    for (auto& s : paths) cptrs.push_back (s.c_str());

    fn_setTextureSearchPaths (h, cptrs.data(), cptrs.size());
}

void Api::setPresetDuration (projectm_handle h, double seconds) const
{
    if (available && h != nullptr) fn_setPresetDuration (h, seconds);
}

void Api::setSoftCutDuration (projectm_handle h, double seconds) const
{
    if (available && h != nullptr) fn_setSoftCutDuration (h, seconds);
}

void Api::setHardCutEnabled (projectm_handle h, bool enabled) const
{
    if (available && h != nullptr) fn_setHardCutEnabled (h, enabled);
}

void Api::setPresetLocked (projectm_handle h, bool locked) const
{
    if (available && h != nullptr && fn_setPresetLocked != nullptr)
        fn_setPresetLocked (h, locked);
}

void Api::loadPresetFile (projectm_handle h,
                          const std::string& filename,
                          bool smoothTransition) const
{
    if (available && h != nullptr)
        fn_loadPresetFile (h, filename.c_str(), smoothTransition);
}

void Api::loadPresetData (projectm_handle h,
                          const std::string& data,
                          bool smoothTransition) const
{
    if (available && h != nullptr && fn_loadPresetData != nullptr)
        fn_loadPresetData (h, data.c_str(), smoothTransition);
}

void Api::addPcmFloat (projectm_handle h,
                       const float* samples, unsigned int count,
                       bool stereo) const
{
    if (available && h != nullptr && samples != nullptr && count > 0)
        fn_pcmAddFloat (h, samples, count, stereo ? PROJECTM_STEREO : PROJECTM_MONO);
}

} // namespace projectm_api
