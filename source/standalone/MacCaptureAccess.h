#pragma once

namespace y2k
{
// Message thread only. A request can return before System Settings has
// applied the user's decision. Only a fresh system check may start a stream.
class MacCaptureAccess
{
public:
    enum class Status { unsupported, missing, granted };
    enum class Action { unavailable, wait, request, start };

    Action check (Status status, bool allowPrompt) noexcept
    {
        waiting = status == Status::missing;
        if (! waiting)
        {
            // A later revocation is a user decision. Automatic recovery
            // may recheck access but must not start another prompt.
            if (status == Status::granted)
                mayRequest = false;
            return status == Status::granted ? Action::start : Action::unavailable;
        }
        if (! allowPrompt || ! mayRequest)
            return Action::wait;
        mayRequest = false; // set before presenting UI, including nested message loops
        return Action::request;
    }

    void watch() noexcept
    {
        waiting = true;
        checksLeft = 60;
    }

    // Called once a second. Stop polling after a minute, but check again
    // when the user returns from Settings, however long that took.
    bool shouldCheck (bool foreground) noexcept
    {
        const bool returned = foreground && ! wasForeground;
        wasForeground = foreground;
        if (! waiting || ! foreground || (! returned && checksLeft == 0))
            return false;
        if (checksLeft > 0)
            --checksLeft;
        return true;
    }

    void cancel() noexcept { waiting = false; }
    bool isWaiting() const noexcept { return waiting; }

private:
    bool mayRequest = true, waiting = false, wasForeground = false;
    int checksLeft = 0;
};
}
