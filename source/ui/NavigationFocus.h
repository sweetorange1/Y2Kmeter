#pragma once

#include <JuceHeader.h>

namespace y2k::ui
{
    // A popup returns focus to its launcher on dismissal. Keep that focus
    // for accessibility, but only show a cue for actual keyboard traversal.
    template <typename Base>
    class NavigationControl : public Base
    {
    public:
        using Base::Base;

        bool showingNavigationFocus() const noexcept
        {
            return tabFocus && this->hasKeyboardFocus (false);
        }

        void mouseDown (const juce::MouseEvent& e) override
        {
            clearNavigationFocus();
            Base::mouseDown (e);
        }

    protected:
        void clearNavigationFocus()
        {
            if (tabFocus)
            {
                tabFocus = false;
                this->repaint();
            }
        }

        void focusGained (juce::Component::FocusChangeType cause) override
        {
            tabFocus = cause == juce::Component::focusChangedByTabKey;
            this->repaint();
            Base::focusGained (cause);
        }

        void focusLost (juce::Component::FocusChangeType cause) override
        {
            clearNavigationFocus();
            Base::focusLost (cause);
        }

    private:
        bool tabFocus = false;
    };

    // A short underline stays inside bevels, clipped keys and round end caps.
    template <typename Control>
    void drawNavigationFocus (juce::Graphics& g, const Control& button, juce::Colour ink)
    {
        if (! button.showingNavigationFocus() || ! button.isEnabled()) return;
        const auto r = button.getLocalBounds();
        const int width = juce::jmin (r.getWidth() / 2, r.getHeight());
        const int thickness = juce::jlimit (1, 3, r.getHeight() / 11);
        g.setColour (ink);
        g.fillRect (r.getCentreX() - width / 2, r.getBottom() - thickness - 3, width, thickness);
    }
}
