#pragma once

#include <JuceHeader.h>
#include "source/ui/modules/winamp/WinampAudioEngine.h"
#include "source/ui/modules/winamp/WinampMediaSources.h"

#include <array>
#include <functional>

namespace y2k::winamp
{

// ============================================================================
// WinampPlaylistHubWindow
//   Focused 2-tab borderless PinkXP-themed Playlists & Global Radio Hub:
//   - Tab 0: My Playlists & Live Queue (multi-playlist CRUD, filter, sort, dedup,
//            clean missing files, drag-and-drop, M3U/PLS import & export)
//   - Tab 1: Global Radio (Radio Browser API + curated Y2K MP3 fallback,
//            genre tag chips, MP3/OGG filter, favorites, live download speed
//            KB/s telemetry, audio cache runway bar & 2s/4s/8s/15s buffer presets)
//   - Persistent bottom mini transport & now-playing bar
//   - Live sync with all Y2Kmeter color themes, 6 visual skins, and EN/ZH i18n
//   - Windows Software/GDI peer override + < 2ms non-blocking close
// ============================================================================
class WinampPlaylistHubWindow final : public juce::DocumentWindow
{
public:
    enum class Tab
    {
        playlists = 0,
        radio     = 1
    };

    struct Callbacks
    {
        std::function<void()>              onQueueMutated;
        std::function<void (float sec)>    onBufferSecondsChanged;
        std::function<void()>              onTransportPrev;
        std::function<void()>              onTransportPlayPause;
        std::function<void()>              onTransportStop;
        std::function<void()>              onTransportNext;
        std::function<void()>              onWindowClosed;
    };

    WinampPlaylistHubWindow (WinampAudioEngine& engine,
                             WinampPlaylistLibrary& library,
                             WinampMediaSourceClient& client,
                             juce::Rectangle<int> anchorScreenBounds,
                             int initialTabIndex,
                             Callbacks callbacks);
    ~WinampPlaylistHubWindow() override;

    void closeButtonPressed() override;

    void selectTab (int tabIndex);
    void refreshLiveQueueView();

    // Headless visual QA helpers (preview live speed/cache telemetry & offline error banners)
    void setRadioTelemetryOverrideForTest (const RadioStreamMetadata& meta);
    void simulateRadioCatalogOfflineForTest (bool offline, const juce::String& errReason = {});
    bool hasTooltipWindowForTest() const;
    int  getTooltipCountForTest() const;
    std::array<juce::Rectangle<int>, 4> getTransportButtonBoundsForTest() const;
    void showUnsupportedAudioNoticeForTest (const juce::StringArray& unsupportedFiles);
    bool isUnsupportedAudioNoticeVisibleForTest() const;

private:
    class HubContent;

    WinampMediaSourceClient& client_;
    Callbacks                callbacks_;
    bool                     closing_ = false;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (WinampPlaylistHubWindow)
};

} // namespace y2k::winamp
