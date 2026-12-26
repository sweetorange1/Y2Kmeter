#pragma once

#include <JuceHeader.h>
#include "source/system/SystemMediaInfo.h"
#include <optional>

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
    // The editor forwards only these caption gestures. Single clicks and
    // ordinary drags on the title still belong to the window.
    std::function<bool (const y2k::media::SystemMediaSnapshot&)> onShowWinamp;
    void showInWinamp();
    void showTrackMenu();
    bool onPlayKey (juce::Point<int> p) const { return keyBounds().contains (p); }

    bool hitTest (int x, int y) override;
    bool keyPressed (const juce::KeyPress&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void paintButton (juce::Graphics&, bool hovered, bool pressed) override;

private:
    friend struct WindowToolsMotionTest;
    using Track = y2k::media::SystemMediaSnapshot;
    std::unique_ptr<y2k::media::SystemMediaService::Subscription> subscription_;
    Track shown_;
    std::vector<Track> previous_, candidates_;
    struct Caption
    {
        juce::String title, source;
        juce::Font font, sourceFont;
        float titleWidth;
        int sourceWidth, height;
        juce::uint32 fonts, language;
        float scale;
    };
    std::optional<Caption> caption_;
    uint32_t appearance_ = 0, language_ = 0;
    double pendingUntil_ = 0.0, errorUntil_ = 0.0;
    using Command = y2k::media::TransportCommand;
    Command pendingCommand_ = Command::playPause;
    bool sendLocal_ = false, cancelClick_ = false;

    juce::Rectangle<int> keyBounds() const;
    void requestChange (Command command = Command::playPause);
    void showError();
    void updateDescription();

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (TitlePlayback)
};
