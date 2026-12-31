// Regression for the all-modules workspace. A posted JUCE callback always
// replaces itself before it returns, as VBlank can do under render load.
// A native timer must still run during that stream, not just after it ends.
// This console test has no visible window, audio device or injected input.
#include <juce_events/juce_events.h>
#include <windows.h>
#include <cstdio>

namespace
{
int ticks = 0;
void CALLBACK onTick (HWND, UINT, UINT_PTR, DWORD) { ++ticks; }

class QueueTest final : public juce::JUCEApplicationBase
{
public:
    const juce::String getApplicationName() override    { return "Y2K queue regression"; }
    const juce::String getApplicationVersion() override { return "1"; }
    bool moreThanOneInstanceAllowed() override         { return true; }
    void anotherInstanceStarted (const juce::String&) override {}
    void suspended() override {}
    void resumed() override {}
    void systemRequestedQuit() override { quit(); }
    void unhandledException (const std::exception*, const juce::String&, int) override
    {
        setApplicationReturnValue (1);
        quit();
    }

    void initialise (const juce::String&) override
    {
        setApplicationReturnValue (1);
        timer = ::SetTimer (nullptr, 0, USER_TIMER_MINIMUM, onTick);
        if (timer == 0 || ! juce::MessageManager::callAsync ([this] { nextFrame(); }))
            quit();
    }

    void shutdown() override
    {
        if (timer != 0) ::KillTimer (nullptr, timer);
    }

private:
    void nextFrame()
    {
        if (++frames == 1)
        {
            ticks = 0;
            start = ::GetTickCount64();
        }

        if ((ticks >= 3 && frames >= 8) || ::GetTickCount64() - start > 750)
        {
            std::printf ("JUCE batches %d, native timer ticks during load %d\n", frames, ticks);
            if (ticks >= 3 && frames >= 8) setApplicationReturnValue (0);
            quit();
            return;
        }
        if (! juce::MessageManager::callAsync ([this] { nextFrame(); }))
            quit();
        ::Sleep (2);
    }

    UINT_PTR timer = 0;
    ULONGLONG start = 0;
    int frames = 0;
};
}

int main()
{
    juce::JUCEApplicationBase::createInstance = []() -> juce::JUCEApplicationBase* { return new QueueTest; };
    return juce::JUCEApplicationBase::main();
}
