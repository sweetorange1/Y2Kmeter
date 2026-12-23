// ============================================================================
// WorkshopBrowserWindow.h
//   Borderless, fully themed Y2K Meter Steam Workshop Browser & Publisher.
//   - Follows all 12+ built-in themes, custom Palette Studio themes, all 6
//     visual skins (Pixel XP / Chrome / Modern / Glass / Neon / CRT), and
//     live EN/ZH i18n.
//   - 4 tabs: Explore / Subscribed / My Published / + Publish.
//   - Zero-restart hot-apply + one-click Revert to pre-apply snapshot.
//   - Disables Direct2D on secondary Windows peer to prevent D2D/OpenGL
//     teardown deadlocks (matching WinampSkinBrowserWindow & CloseActionDialog).
// ============================================================================
#pragma once

#include <JuceHeader.h>
#include "source/preset/Y2KPresetPackage.h"
#include "source/steam/Y2KWorkshop.h"

#include <functional>
#include <memory>

namespace y2k::workshop_ui
{

enum class InitialTab : int
{
    explore     = 0,
    subscribed  = 1,
    myPublished = 2,
    publish     = 3
};

class WorkshopBrowserWindow : public juce::DocumentWindow
{
public:
    struct HostCallbacks
    {
        // Build a sanitized PresetPackage from the live workspace/theme/milkdrop state.
        std::function<y2k::preset::PresetPackage (y2k::preset::PresetKind kind,
                                                  const juce::String& title,
                                                  bool includeStickers)> captureCurrentPreset;

        // Number of Perler stickers currently on canvas (used to toggle sticker checkbox).
        std::function<int()> getStickerCount;

        // Request an asynchronous live workspace screenshot (GL readback + software fallback).
        std::function<void (std::function<void (juce::Image)> onCaptured)> captureWorkspacePreview;

        // Begin a user selection and return a predicate for delayed installs.
        std::function<std::function<bool()>()> beginPresetSelection;

        // Hot-apply a loaded & validated PresetPackage onto the live app (zero restart!).
        // Returns true on success; sets outError on failure.
        std::function<bool (const y2k::preset::PresetPackage& pkg,
                            y2k::preset::ApplyOptions opts,
                            juce::String& outError)> applyPresetPackage;

        // Save a palette snippet directly into ThemeLibrary ("My Themes").
        std::function<bool (const y2k::preset::ThemeSnippet& theme,
                            const juce::String& fallbackName,
                            juce::String& outMessage)> savePaletteToLibrary;

        // Revert to the pre-apply snapshot captured before applying a Workshop item.
        std::function<bool()> canRevertPreApply;
        std::function<bool()> revertPreApply;

        // Notify host of the active applied/published Steam Workshop ItemId (for P05 TrackCard WS #ID badge).
        std::function<void (y2k::steam::workshop::ItemId)> onActiveWorkshopItemChanged;

        // Called when user closes the window so the host can asynchronously destroy it.
        std::function<void()> onWindowClosed;
    };

    WorkshopBrowserWindow (juce::Rectangle<int> anchorScreenBounds,
                           HostCallbacks callbacks,
                           InitialTab initialTab = InitialTab::explore,
                           y2k::preset::PresetKind initialPublishKind = y2k::preset::PresetKind::fullSetup);
    ~WorkshopBrowserWindow() override;

    void closeButtonPressed() override;
    void activeWindowStatusChanged() override;
    juce::BorderSize<int> getBorderThickness() const override { return {}; }

    // Temporarily release AlwaysOnTop before summoning an external window
    // (Steam client / default browser / OS file picker) so it is never hidden
    // behind this popup; AlwaysOnTop restores automatically when refocused.
    void yieldTopmostForExternalWindow();

    void selectTab (InitialTab tab,
                    y2k::preset::PresetKind publishKind = y2k::preset::PresetKind::fullSetup);
    void refreshSubscribedState();

private:
    enum class TopmostYieldState
    {
        none,
        waitingDeactivate,
        readyToRestore
    };

    class Content;
    HostCallbacks     callbacks_;
    bool              closing_    = false;
    TopmostYieldState yieldState_ = TopmostYieldState::none;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (WorkshopBrowserWindow)
};

} // namespace y2k::workshop_ui
