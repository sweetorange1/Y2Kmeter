#pragma once

#include <JuceHeader.h>
#include "source/ui/modules/winamp/WinampSkinMuseum.h"

#include <functional>
#include <memory>

namespace y2k::winamp
{

// ============================================================================
// WinampSkinBrowserWindow
//   Borderless, fully themed Y2Kmeter floating Skin Store window powered by
//   Winamp Skin Museum (skins.webamp.org).
//   - Follows ALL 12+ Y2Kmeter themes, custom Palette Studio themes, ALL 6 skins
//     (Pixel XP / Chrome / Modern / Glass / Neon / CRT), and live EN/ZH i18n.
//   - Borrows WinampSkinMuseumClient from WinampModule so closing the window is
//     100% non-blocking (cancels in-flight streams in <0.1ms, never freezes UI).
//   - Disables Direct2D on Windows peer (matching CloseActionDialog.h) to prevent
//     D2D/OpenGL teardown deadlocks.
// ============================================================================
class WinampSkinBrowserWindow : public juce::DocumentWindow
{
public:
    struct Callbacks
    {
        std::function<void (const juce::File& wszFile, const juce::String& displayName)> onApplySkinFile;
        std::function<void()> onResetBuiltInSkin;
        std::function<void (bool enabled)> onSetSkinMaskEnabled;
        std::function<void (const juce::File& deletedFile)> onSkinDeleted;
        std::function<void()> onWindowClosed;
        bool initialSkinMaskEnabled = true;
    };

    WinampSkinBrowserWindow (WinampSkinMuseumClient& sharedClient,
                             juce::Rectangle<int> anchorScreenBounds,
                             Callbacks callbacks);
    ~WinampSkinBrowserWindow() override;

    void closeButtonPressed() override;
    juce::BorderSize<int> getBorderThickness() const override { return {}; }
    void refreshLocalTabIfActive();
    void setSkinMaskEnabled (bool enabled);
    void simulateNetworkErrorForTest (const juce::String& errorMessage);
    void switchToLocalTabForTest();

private:
    class BrowserContent;
    WinampSkinMuseumClient& client_;
    Callbacks               callbacks_;
    bool                    closing_ = false;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (WinampSkinBrowserWindow)
};

} // namespace y2k::winamp
