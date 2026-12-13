#pragma once

// ==========================================================
// StandaloneClosePolicy.h
//   Pure, unit-testable decision helpers for Standalone main-window
//   close behavior, audio standby in tray, and tray activation.
//
//   Key invariant (Feature 1):
//     When Winamp module is currently loaded, closing the main Y2Kmeter
//     window MUST NOT quit the process or close Winamp — it hides the
//     main window to the system tray while keeping the Y2Kmeter process
//     (and tray icon + Winamp floating window) alive, regardless of the
//     user's saved close-button preference ("Ask", "Hide", or "Quit")
//     and across all desktop platforms. Explicit tray "Quit Y2Kmeter"
//     or OS systemRequestedQuit() still exits everything cleanly.
// ==========================================================

namespace y2k::standalone
{

enum class MainWindowCloseDecision
{
    askUser = 0,
    hideToTray,
    hideToTrayKeepWinamp,
    quitApplication
};

struct MainWindowClosePolicyInput
{
    bool isMacOs          = false;
    bool winampActive     = false;
    bool closePromptMuted = false;
    bool closeToTray      = true;
    bool virtuPetActive   = false;
};

constexpr MainWindowCloseDecision decideMainWindowCloseAction (MainWindowClosePolicyInput in) noexcept
{
    if (in.winampActive || in.virtuPetActive)
        return MainWindowCloseDecision::hideToTrayKeepWinamp;

    if (in.isMacOs)
        return MainWindowCloseDecision::quitApplication;

    if (! in.closePromptMuted)
        return MainWindowCloseDecision::askUser;

    return in.closeToTray
               ? MainWindowCloseDecision::hideToTray
               : MainWindowCloseDecision::quitApplication;
}

constexpr bool shouldKeepRunningInTrayOnMainClose (bool winampActive,
                                                   bool isMacOs = false,
                                                   bool closePromptMuted = true,
                                                   bool closeToTray = false) noexcept
{
    const auto decision = decideMainWindowCloseAction ({
        isMacOs,
        winampActive,
        closePromptMuted,
        closeToTray
    });
    return decision == MainWindowCloseDecision::hideToTrayKeepWinamp
        || decision == MainWindowCloseDecision::hideToTray;
}

constexpr bool shouldSuspendAudioInTray (bool hasFloatingWindows,
                                         bool winampActive,
                                         bool audioRecorderTaking) noexcept
{
    return ! hasFloatingWindows && ! winampActive && ! audioRecorderTaking;
}

constexpr bool shouldRestoreMainWindowOnTrayActivate (bool hiddenInTray,
                                                      bool pendingHideAfterFsExit,
                                                      bool windowMinimised) noexcept
{
    return hiddenInTray || pendingHideAfterFsExit || windowMinimised;
}

enum class TrayWinampMenuAction
{
    launch = 0,
    close
};

constexpr TrayWinampMenuAction decideTrayWinampMenuAction (bool isWinampActive) noexcept
{
    return isWinampActive ? TrayWinampMenuAction::close : TrayWinampMenuAction::launch;
}

struct TrayMenuState
{
    bool                 shouldShowMainWindow = false;
    bool                 canLaunchWinamp      = true;
    bool                 canCloseWinamp       = false;
    bool                 useExitAllQuitLabel  = false;
    TrayWinampMenuAction winampMenuAction     = TrayWinampMenuAction::launch;
};

constexpr TrayMenuState evaluateTrayMenuState (bool isMainVisible,
                                               bool isWinampActive,
                                               bool hasFloatingWindows = false) noexcept
{
    return {
        ! isMainVisible,
        ! isWinampActive,
        isWinampActive,
        isWinampActive || hasFloatingWindows,
        decideTrayWinampMenuAction (isWinampActive)
    };
}

enum class TrayWinampLaunchAction
{
    noOpAlreadyActive = 0,
    launchWithVisibleMain,
    launchFloatingWhileMainHidden
};

constexpr TrayWinampLaunchAction decideTrayWinampLaunchAction (bool isMainVisible,
                                                               bool isWinampActive) noexcept
{
    if (isWinampActive)
        return TrayWinampLaunchAction::noOpAlreadyActive;

    return isMainVisible
               ? TrayWinampLaunchAction::launchWithVisibleMain
               : TrayWinampLaunchAction::launchFloatingWhileMainHidden;
}

enum class TrayWinampPlacement
{
    none = 0,
    activeDisplayCenter
};

constexpr TrayWinampPlacement decideTrayWinampPlacement (TrayWinampLaunchAction action) noexcept
{
    return (action == TrayWinampLaunchAction::noOpAlreadyActive)
               ? TrayWinampPlacement::none
               : TrayWinampPlacement::activeDisplayCenter;
}

constexpr bool shouldCenterWinampOnTrayLaunch (TrayWinampLaunchAction action) noexcept
{
    return decideTrayWinampPlacement (action) == TrayWinampPlacement::activeDisplayCenter;
}

constexpr bool shouldCloseWinampFromTray (bool isWinampActive) noexcept
{
    return isWinampActive;
}

enum class CloseActionPref
{
    ask = 0,
    minimizeToTray,
    exit
};

constexpr CloseActionPref resolveCloseActionPref (bool isMacOs,
                                                  bool closePromptMuted,
                                                  bool closeToTray) noexcept
{
    if (isMacOs)
        return CloseActionPref::exit;

    if (! closePromptMuted)
        return CloseActionPref::ask;

    return closeToTray ? CloseActionPref::minimizeToTray
                       : CloseActionPref::exit;
}

enum class LastFloatingClosedAction
{
    enterTrayStandby = 0,
    promptCloseOrTray,
    quitImmediately
};

constexpr LastFloatingClosedAction decideLastFloatingClosedWhileMainHidden (
    CloseActionPref pref,
    bool hadPendingClosePrompt) noexcept
{
    if (! hadPendingClosePrompt)
        return LastFloatingClosedAction::enterTrayStandby;

    switch (pref)
    {
        case CloseActionPref::exit:
            return LastFloatingClosedAction::quitImmediately;

        case CloseActionPref::minimizeToTray:
            return LastFloatingClosedAction::enterTrayStandby;

        case CloseActionPref::ask:
        default:
            return LastFloatingClosedAction::promptCloseOrTray;
    }
}

} // namespace y2k::standalone
