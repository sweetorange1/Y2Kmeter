// ============================================================================
// source/cli/y2kmeter_cli_shim.cpp
//   Tiny Windows CONSOLE subsystem proxy (`y2kmeter.com`) placed alongside
//   `Y2Kmeter.exe` (which uses SUBSYSTEM:WINDOWS so double-clicking has zero
//   console flash).
//
//   Because Windows PATHEXT resolves `.com` before `.exe`, running `y2kmeter`
//   from PowerShell / cmd / bash / AI agents invokes this console shim:
//     - With CLI subcommands (schema / presets / validate / preview / render /
//       help / --help / -h / --version / -v): inherits stdout/stderr handles,
//       waits synchronously for `Y2Kmeter.exe`, and forwards the exact exit code.
//     - With no arguments (or GUI flags): launches `Y2Kmeter.exe` detached and
//       returns immediately so the terminal is not blocked.
// ============================================================================

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <cwctype>
#include <string>
#include <vector>

namespace
{

bool equalsIgnoreCase (const std::wstring& a, const wchar_t* b)
{
    size_t i = 0;
    for (; b[i] != L'\0'; ++i)
    {
        if (i >= a.size())
            return false;
        if (std::towlower (a[i]) != std::towlower (b[i]))
            return false;
    }
    return i == a.size();
}

bool isSyncCliInvocation (int argc, wchar_t** argv)
{
    if (argc < 2)
        return false;
    const std::wstring cmd (argv[1]);
    return equalsIgnoreCase (cmd, L"schema")
        || equalsIgnoreCase (cmd, L"presets")
        || equalsIgnoreCase (cmd, L"looks")
        || equalsIgnoreCase (cmd, L"validate")
        || equalsIgnoreCase (cmd, L"preview")
        || equalsIgnoreCase (cmd, L"render")
        || equalsIgnoreCase (cmd, L"help")
        || equalsIgnoreCase (cmd, L"--help")
        || equalsIgnoreCase (cmd, L"-h")
        || equalsIgnoreCase (cmd, L"--version")
        || equalsIgnoreCase (cmd, L"-v");
}

std::wstring quoteWinArg (const std::wstring& arg)
{
    if (! arg.empty() && arg.find_first_of (L" \t\n\v\"") == std::wstring::npos)
        return arg;

    std::wstring out;
    out.push_back (L'"');
    for (auto it = arg.begin(); ; ++it)
    {
        size_t backslashes = 0;
        while (it != arg.end() && *it == L'\\')
        {
            ++it;
            ++backslashes;
        }
        if (it == arg.end())
        {
            out.append (backslashes * 2, L'\\');
            break;
        }
        if (*it == L'"')
        {
            out.append (backslashes * 2 + 1, L'\\');
            out.push_back (L'"');
        }
        else
        {
            out.append (backslashes, L'\\');
            out.push_back (*it);
        }
    }
    out.push_back (L'"');
    return out;
}

std::wstring getSiblingExePath()
{
    std::vector<wchar_t> buf (32768, L'\0');
    const DWORD len = ::GetModuleFileNameW (nullptr, buf.data(), (DWORD) buf.size());
    std::wstring self (buf.data(), len);
    const size_t slash = self.find_last_of (L"\\/");
    if (slash == std::wstring::npos)
        return L"Y2Kmeter.exe";
    return self.substr (0, slash + 1) + L"Y2Kmeter.exe";
}

} // namespace

int wmain (int argc, wchar_t** argv)
{
    const std::wstring exePath = getSiblingExePath();
    if (::GetFileAttributesW (exePath.c_str()) == INVALID_FILE_ATTRIBUTES)
    {
        const char* msg = "y2kmeter: sibling Y2Kmeter.exe not found next to y2kmeter.com\n";
        DWORD written = 0;
        ::WriteFile (::GetStdHandle (STD_ERROR_HANDLE), msg, (DWORD) strlen (msg), &written, nullptr);
        return 127;
    }

    std::wstring cmdLine = quoteWinArg (exePath);
    for (int i = 1; i < argc; ++i)
    {
        cmdLine.push_back (L' ');
        cmdLine += quoteWinArg (argv[i]);
    }

    const bool syncCli = isSyncCliInvocation (argc, argv);

    STARTUPINFOW si {};
    si.cb = sizeof (si);
    PROCESS_INFORMATION pi {};

    const UINT prevOutCp = ::GetConsoleOutputCP();
    if (syncCli)
    {
        ::SetConsoleOutputCP (CP_UTF8);
        ::SetEnvironmentVariableW (L"Y2K_CLI_SHIM", L"1");

        HANDLE hIn  = ::GetStdHandle (STD_INPUT_HANDLE);
        HANDLE hOut = ::GetStdHandle (STD_OUTPUT_HANDLE);
        HANDLE hErr = ::GetStdHandle (STD_ERROR_HANDLE);
        if (hIn  != nullptr && hIn  != INVALID_HANDLE_VALUE) ::SetHandleInformation (hIn,  HANDLE_FLAG_INHERIT, HANDLE_FLAG_INHERIT);
        if (hOut != nullptr && hOut != INVALID_HANDLE_VALUE) ::SetHandleInformation (hOut, HANDLE_FLAG_INHERIT, HANDLE_FLAG_INHERIT);
        if (hErr != nullptr && hErr != INVALID_HANDLE_VALUE) ::SetHandleInformation (hErr, HANDLE_FLAG_INHERIT, HANDLE_FLAG_INHERIT);

        si.dwFlags    = STARTF_USESTDHANDLES;
        si.hStdInput  = hIn;
        si.hStdOutput = hOut;
        si.hStdError  = hErr;
    }

    std::vector<wchar_t> mutableCmd (cmdLine.begin(), cmdLine.end());
    mutableCmd.push_back (L'\0');

    const BOOL ok = ::CreateProcessW (exePath.c_str(),
                                      mutableCmd.data(),
                                      nullptr,
                                      nullptr,
                                      syncCli ? TRUE : FALSE,
                                      0,
                                      nullptr,
                                      nullptr,
                                      &si,
                                      &pi);
    if (! ok)
    {
        const char* msg = "y2kmeter: failed to launch Y2Kmeter.exe\n";
        DWORD written = 0;
        ::WriteFile (::GetStdHandle (STD_ERROR_HANDLE), msg, (DWORD) strlen (msg), &written, nullptr);
        return 126;
    }

    DWORD exitCode = 0;
    if (syncCli)
    {
        // Attach child to a kill-on-close job object so Ctrl+C / parent termination cleans up cleanly
        HANDLE job = ::CreateJobObjectW (nullptr, nullptr);
        if (job != nullptr)
        {
            JOBOBJECT_EXTENDED_LIMIT_INFORMATION info {};
            info.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
            ::SetInformationJobObject (job, JobObjectExtendedLimitInformation, &info, sizeof (info));
            ::AssignProcessToJobObject (job, pi.hProcess);
        }

        ::WaitForSingleObject (pi.hProcess, INFINITE);
        ::GetExitCodeProcess (pi.hProcess, &exitCode);

        if (job != nullptr)
            ::CloseHandle (job);

        if (prevOutCp != 0 && prevOutCp != CP_UTF8)
            ::SetConsoleOutputCP (prevOutCp);
    }

    ::CloseHandle (pi.hThread);
    ::CloseHandle (pi.hProcess);
    return static_cast<int> (exitCode);
}
