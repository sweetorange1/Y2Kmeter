#pragma once
#include "source/ui/AcidMetal.h"

namespace PinkXP::Metal
{
    // One short reflection per entry or click. No idle frames, audio coupling or global timer.
    class Glint final : private juce::Timer
    {
    public:
        float pointerX() const noexcept { return x; }
        float phase() const noexcept { return progress; }
        void leave() noexcept { inside = false; }

        static void track (std::unique_ptr<Glint>& slot, juce::Component& owner, Rect bar,
                           juce::Point<int> pos, bool click = false)
        {
            if (! bar.contains (pos) || ! enabled())
            {
                if (slot) slot->leave();
                return;
            }
            if (! slot) slot = std::make_unique<Glint>();
            auto& s = *slot;
            s.component = &owner;
            s.region = bar;
            s.x = (float) pos.x;
            if (! s.inside || click)
            {
                s.inside = true;
                s.started = juce::Time::getMillisecondCounter();
                s.duration = click ? 310.f : 550.f;
                s.progress = 0.f;
                s.startTimerHz (30);
                owner.repaint (bar);
            }
        }

    private:
        void timerCallback() override
        {
            auto* c = component.getComponent();
            const auto elapsed = juce::Time::getMillisecondCounter() - started;
            progress = (float) elapsed / duration;
            if (progress >= 1.f || ! enabled() || c == nullptr)
            {
                stopTimer();
                progress = 0.f;
                if (! enabled()) leave();
            }
            if (c != nullptr) c->repaint (region);
        }

        juce::Component::SafePointer<juce::Component> component;
        Rect region;
        juce::uint32 started = 0;
        float x = -1.f, duration = 550.f, progress = 0.f;
        bool inside = false;
    };
}
