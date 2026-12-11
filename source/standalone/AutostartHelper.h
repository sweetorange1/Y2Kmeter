#pragma once

// ==========================================================
// source/standalone/AutostartHelper.h
//   Standalone 专属「开机自动启动」系统级读写封装（零 UAC，零插件污染）。
//
//   平台实现：
//     · Windows：HKEY_CURRENT_USER\Software\Microsoft\Windows\CurrentVersion\Run
//                值名 "Y2Kmeter"，键值 "\"<exeFullPath>\""
//     · macOS  ：~/Library/LaunchAgents/cn.iisaacbeats.y2kmeter.plist
//     · 其他平台：安全降级返回 false（不虚报成功）。
//
//   测试隔离：
//     当环境变量 Y2KM_DISABLE_OS_AUTOSTART 或 Y2KM_TEST_MODE 非空时，
//     跳过真实注册表 / LaunchAgents 写入，仅在内存中记录状态，保证自动测试
//     与离屏截图永不污染本机真实开机启动项。
// ==========================================================

#include <juce_core/juce_core.h>

#include <atomic>
#include <cwchar>
#include <string>

#if JUCE_WINDOWS
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #include <windows.h>
#endif

namespace y2k::standalone
{

inline constexpr const char* kAutostartFlag = "--autostart";

inline juce::String buildWindowsAutostartCommand (const juce::String& exePath)
{
    const auto trimmed = exePath.trim();
    if (trimmed.isEmpty())
        return {};
    return "\"" + trimmed + "\" " + kAutostartFlag;
}

inline bool hasAutostartCommandLineFlag (const juce::String& commandLine)
{
    if (commandLine.isEmpty())
        return false;

    const auto tokens = juce::StringArray::fromTokens (commandLine, true);
    for (const auto& rawTok : tokens)
    {
        const auto tok = rawTok.unquoted().trim();
        if (tok.equalsIgnoreCase (kAutostartFlag))
            return true;
    }
    return false;
}

inline bool isAutostartPlatformSupported() noexcept
{
   #if JUCE_WINDOWS || JUCE_MAC
    return true;
   #else
    return false;
   #endif
}

namespace detail
{
    inline std::atomic<bool>& dryRunState() noexcept
    {
        static std::atomic<bool> state { false };
        return state;
    }

    inline bool isAutostartDryRunMode() noexcept
    {
        return juce::SystemStats::getEnvironmentVariable ("Y2KM_DISABLE_OS_AUTOSTART", {}).isNotEmpty()
            || juce::SystemStats::getEnvironmentVariable ("Y2KM_TEST_MODE", {}).isNotEmpty();
    }

   #if JUCE_MAC
    inline juce::File getMacLaunchAgentPlistFile()
    {
        return juce::File::getSpecialLocation (juce::File::userHomeDirectory)
            .getChildFile ("Library")
            .getChildFile ("LaunchAgents")
            .getChildFile ("cn.iisaacbeats.y2kmeter.plist");
    }

    inline juce::String escapeXmlText (const juce::String& s)
    {
        return s.replace ("&", "&amp;")
                .replace ("<", "&lt;")
                .replace (">", "&gt;")
                .replace ("\"", "&quot;")
                .replace ("'", "&apos;");
    }
   #endif
} // namespace detail

inline bool isLaunchAtLoginEnabled()
{
    if (detail::isAutostartDryRunMode())
        return detail::dryRunState().load (std::memory_order_acquire);

   #if JUCE_WINDOWS
    HKEY hKey = nullptr;
    const LONG openRes = ::RegOpenKeyExW (
        HKEY_CURRENT_USER,
        L"Software\\Microsoft\\Windows\\CurrentVersion\\Run",
        0,
        KEY_QUERY_VALUE,
        &hKey);
    if (openRes != ERROR_SUCCESS || hKey == nullptr)
        return false;

    DWORD type = 0;
    DWORD byteLen = 0;
    const LONG queryRes = ::RegQueryValueExW (hKey, L"Y2Kmeter", nullptr, &type, nullptr, &byteLen);
    ::RegCloseKey (hKey);
    return (queryRes == ERROR_SUCCESS)
        && (type == REG_SZ || type == REG_EXPAND_SZ)
        && (byteLen > sizeof (wchar_t));
   #elif JUCE_MAC
    return detail::getMacLaunchAgentPlistFile().existsAsFile();
   #else
    return false;
   #endif
}

inline bool setLaunchAtLoginEnabled (bool enable)
{
    if (detail::isAutostartDryRunMode())
    {
        detail::dryRunState().store (enable, std::memory_order_release);
        return true;
    }

   #if JUCE_WINDOWS
    HKEY hKey = nullptr;
    const LONG openRes = ::RegCreateKeyExW (
        HKEY_CURRENT_USER,
        L"Software\\Microsoft\\Windows\\CurrentVersion\\Run",
        0,
        nullptr,
        REG_OPTION_NON_VOLATILE,
        KEY_SET_VALUE | KEY_QUERY_VALUE,
        nullptr,
        &hKey,
        nullptr);
    if (openRes != ERROR_SUCCESS || hKey == nullptr)
        return false;

    bool ok = false;
    if (enable)
    {
        const auto exePath = juce::File::getSpecialLocation (juce::File::currentExecutableFile)
                                 .getFullPathName();
        if (exePath.isNotEmpty())
        {
            const juce::String cmd = buildWindowsAutostartCommand (exePath);
            const auto wide = cmd.toWideCharPointer();
            const DWORD bytes = (DWORD) ((std::wcslen (wide) + 1u) * sizeof (wchar_t));
            ok = (::RegSetValueExW (hKey,
                                    L"Y2Kmeter",
                                    0,
                                    REG_SZ,
                                    reinterpret_cast<const BYTE*> (wide),
                                    bytes) == ERROR_SUCCESS);
        }
    }
    else
    {
        const LONG delRes = ::RegDeleteValueW (hKey, L"Y2Kmeter");
        ok = (delRes == ERROR_SUCCESS || delRes == ERROR_FILE_NOT_FOUND);
    }

    ::RegCloseKey (hKey);
    return ok;
   #elif JUCE_MAC
    const auto plistFile = detail::getMacLaunchAgentPlistFile();
    if (! enable)
        return ! plistFile.existsAsFile() || plistFile.deleteFile();

    const auto exePath = juce::File::getSpecialLocation (juce::File::currentExecutableFile)
                             .getFullPathName();
    if (exePath.isEmpty())
        return false;

    plistFile.getParentDirectory().createDirectory();
    const juce::String xml =
        "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
        "<!DOCTYPE plist PUBLIC \"-//Apple//DTD PLIST 1.0//EN\" "
        "\"http://www.apple.com/DTDs/PropertyList-1.0.dtd\">\n"
        "<plist version=\"1.0\">\n"
        "<dict>\n"
        "    <key>Label</key>\n"
        "    <string>cn.iisaacbeats.y2kmeter</string>\n"
        "    <key>ProgramArguments</key>\n"
        "    <array>\n"
        "        <string>" + detail::escapeXmlText (exePath) + "</string>\n"
        "        <string>" + juce::String (kAutostartFlag) + "</string>\n"
        "    </array>\n"
        "    <key>RunAtLoad</key>\n"
        "    <true/>\n"
        "    <key>KeepAlive</key>\n"
        "    <false/>\n"
        "</dict>\n"
        "</plist>\n";
    return plistFile.replaceWithText (xml, false, false, "\n");
   #else
    juce::ignoreUnused (enable);
    return false;
   #endif
}

} // namespace y2k::standalone
