#pragma once

// ============================================================================
// source/ui/ShortCodeInputDialog.h
//   Borderless, fully themed Y2K Meter Desk Short Code Input & Live Preview
//   dialog. Supports pasting either:
//     - Offline Y2K-SET://1-... codes (even embedded inside noisy comments)
//     - Cloud Workshop Y2K-WKS://S<id> or Y2K-WKS://W<id> pointer codes
//   Disables Direct2D on secondary Windows peer to match WorkshopBrowserWindow.
// ============================================================================

#include <JuceHeader.h>
#include "source/preset/DeskShortCode.h"

#include <functional>
#include <memory>

namespace y2k::ui
{

class ShortCodeInputDialog : public juce::DocumentWindow
{
public:
    struct Callbacks
    {
        std::function<void (const y2k::preset::DecodedShortCode&)> onApplyCode;
        std::function<void()>                                      onClosed;
    };

    ShortCodeInputDialog (juce::Rectangle<int> anchorScreenBounds,
                          Callbacks callbacks,
                          const juce::String& initialText = {},
                          const juce::Component* owner = nullptr);
    ~ShortCodeInputDialog() override;

    void closeButtonPressed() override;
    juce::BorderSize<int> getBorderThickness() const override { return {}; }

private:
    class Content;
    Callbacks callbacks_;
    bool      closing_ = false;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ShortCodeInputDialog)
};

} // namespace y2k::ui
