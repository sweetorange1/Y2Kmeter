#pragma once

#include <JuceHeader.h>
#include "source/system/SystemMediaInfo.h"

class WinampModule;

// One transport action. Only the left key is hit-testable; the caption and
// source remain part of the parent window's draggable title bar.
class TitlePlayback final : public juce::Button
{
public:
    TitlePlayback();
    void setListening (bool);
    void refresh (const std::vector<WinampModule*>& players);
    bool hasTrack() const noexcept { return shown_.active; }

    bool hitTest (int x, int y) override;
    bool keyPressed (const juce::KeyPress&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void paintButton (juce::Graphics&, bool hovered, bool pressed) override;

private:
    using Track = y2k::media::SystemMediaSnapshot;
    std::unique_ptr<y2k::media::SystemMediaService::Subscription> subscription_;
    Track shown_;
    std::vector<Track> previous_;
    uint32_t appearance_ = 0, language_ = 0;
    double pendingUntil_ = 0.0, errorUntil_ = 0.0;
    bool sendLocal_ = false, cancelClick_ = false;

    juce::Rectangle<int> keyBounds() const;
    void requestChange();
    void showError();
    void updateDescription();

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (TitlePlayback)
};
