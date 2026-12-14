#pragma once

// ============================================================================
// source/ui/ShareCardDialog.h
//   P09 "3-Second Desk Share Card" Preview & Export Dialog
//   (ShareCardContent + ShareCardDialog).
//
//   UX & Aesthetic guarantees:
//     · Crisp Y2K window (buttons unified via PinkXP::Craft::drawControlChrome:
//       Pixel XP strictly 0px corners, Modern/Glass consistent rounded corners);
//     · 3 aspect-ratio toggles: Current / 16:9 Landscape / 3:4 Portrait;
//     · 3 image export format chips: [PNG] [JPG] [WEBP] (valid PNG, 0.94f JPEG,
//       and WIC / lossless RIFF/WEBPVP8L WebP);
//     · Live pure-CPU preview of the exact exported Share Card;
//     · Bottom footer actions: [Copy to Clipboard] | [Save PNG/JPG/WEBP] | [Open Folder];
//     · Esc closes, Ctrl/Cmd+C copies, Ctrl/Cmd+S saves;
//     · 100% & 150% DPI zero-clipping in ZH & EN;
//     · Zero mutation of user theme, skin, backdrop, chrome, or layout.
// ============================================================================

#include <JuceHeader.h>

#include "source/ui/HoverHelp.h"
#include "source/ui/ShareCardRenderer.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <vector>

namespace y2k::sharecard
{

enum class ShareCardImageFormat : int
{
    png  = 0,
    jpg  = 1,
    webp = 2
};

// Write a SoftwareImageType juce::Image to .png (PNGImageFormat), .jpg (JPEGImageFormat 0.94f),
// or .webp (Windows WIC CLSID_WICWebpEncoder with self-contained lossless RIFF/WEBPVP8L fallback).
bool writeShareCardImageToFile (const juce::Image& image,
                                const juce::File& destFile,
                                ShareCardImageFormat format);

// Self-contained RFC 9649 lossless RIFF/WEBPVP8L encoder (always produces a valid WebP byte stream).
bool encodeLosslessWebpVp8lBytes (const juce::Image& image,
                                  std::vector<uint8_t>& outBytes);

struct ShareCardCallbacks
{
    std::function<void()>                     onCloseRequested;
    std::function<void()>                     onRecaptureRequested;
    std::function<void (const juce::String&)> onStatusFeedback;
    // Optional: generate & copy a Y2K-SET:// or Y2K-WKS:// desk short code (returns non-empty status note on success)
    std::function<juce::String()>             onCopyShortCodeRequested;
    bool                                      allowOsClipboardMutation = true;
};

class ShareCardContent final : public juce::Component,
                               public juce::TooltipClient
{
public:
    ShareCardContent (juce::Image capturedWorkspace,
                      ShareCardMetadata meta,
                      ShareCardCallbacks callbacks = {});
    ~ShareCardContent() override;

    juce::Point<int> computeRequiredSize() const;

    void setCapturedWorkspace (juce::Image capturedWorkspace, ShareCardMetadata meta);
    void setAspectRatio (AspectRatio ratio);
    void setImageFormat (ShareCardImageFormat format);
    void refreshLanguageAndTheme();
    AspectRatio                  getActiveAspectRatio() const noexcept { return activeRatio_; }
    ShareCardImageFormat         getActiveImageFormat() const noexcept { return activeFormat_; }
    const ShareCardRenderResult& getRenderedResult() const noexcept    { return rendered_; }

    // Top-level window drag hooks
    std::function<void (const juce::MouseEvent&)> onTitleDragStart;
    std::function<void (const juce::MouseEvent&)> onTitleDragMove;

    void paint (juce::Graphics& g) override;
    void resized() override;
    void mouseMove (const juce::MouseEvent& e) override;
    void mouseExit (const juce::MouseEvent&) override;
    void mouseDown (const juce::MouseEvent& e) override;
    void mouseDrag (const juce::MouseEvent& e) override;
    void mouseUp   (const juce::MouseEvent& e) override;
    bool keyPressed (const juce::KeyPress& key) override;
    juce::String getTooltip() override;

    // Automated verification helpers
    juce::Rectangle<int> getRatioButtonBoundsForTest (AspectRatio ratio) const;
    juce::Rectangle<int> getFormatChipBoundsForTest (ShareCardImageFormat fmt) const;
    juce::Rectangle<int> getRecaptureButtonBoundsForTest() const noexcept  { return recaptureBtnRc_; }
    juce::Rectangle<int> getCopyButtonBoundsForTest() const noexcept       { return copyBtnRc_; }
    juce::Rectangle<int> getSaveButtonBoundsForTest() const noexcept       { return saveBtnRc_; }
    juce::Rectangle<int> getCopyCodeButtonBoundsForTest() const noexcept   { return copyCodeBtnRc_; }
    juce::Rectangle<int> getOpenFolderButtonBoundsForTest() const noexcept { return openFolderBtnRc_; }
    juce::Rectangle<int> getPreviewWellBoundsForTest() const noexcept      { return previewWellRc_; }
    juce::String         getStatusNoteForTest() const;
    juce::String         getWindowTitleTextForTest() const;
    juce::String         getCopyButtonTextForTest() const;
    juce::String         getSaveButtonTextForTest() const;
    bool                 isOpenFolderEnabledForTest() const noexcept       { return lastSavedFile_.existsAsFile(); }
    const juce::File&    getLastSavedFileForTest() const noexcept          { return lastSavedFile_; }
    void                 setCopyHoveredForTest (bool hovered) noexcept     { copyHovered_ = hovered; }
    bool                 triggerCopyAction();
    bool                 triggerCopyShortCodeAction();
    void                 triggerSavePngDialog();
    void                 triggerSaveImageDialog();
    bool                 saveCardToFile (const juce::File& destFile);
    void                 openSavedFolder();
    bool                 triggerRecaptureAction();

private:
    struct RatioBtn
    {
        AspectRatio          ratio = AspectRatio::current;
        juce::Rectangle<int> bounds;
    };

    struct FormatChip
    {
        ShareCardImageFormat format = ShareCardImageFormat::png;
        juce::Rectangle<int> bounds;
    };

    enum class StatusKind
    {
        defaultHint,
        recapturing,
        copiedOk,
        copyError,
        codeCopiedOk,
        codeCopyError,
        savedOk,
        saveError
    };

    void rebuildLayout();
    void regenerateCard();
    void rebuildPreviewCache();
    juce::String resolveStatusNote() const;

    juce::Image           capturedWorkspace_;
    ShareCardMetadata     meta_;
    ShareCardCallbacks    callbacks_;
    AspectRatio           activeRatio_  = AspectRatio::current;
    ShareCardImageFormat  activeFormat_ = ShareCardImageFormat::png;
    ShareCardRenderResult rendered_;

    juce::Image           previewThumb_;
    juce::Rectangle<int>  previewDrawRc_;

    juce::Rectangle<int>    titleBarRc_;
    juce::Rectangle<int>    closeBtnRc_;
    juce::Rectangle<int>    ratioBarRc_;
    juce::Rectangle<int>    recaptureBtnRc_;
    juce::Rectangle<int>    dimBadgeRc_;
    juce::Rectangle<int>    previewWellRc_;
    juce::Rectangle<int>    statusStripRc_;
    juce::Rectangle<int>    footerRc_;
    juce::Rectangle<int>    copyBtnRc_;
    juce::Rectangle<int>    saveBtnRc_;
    juce::Rectangle<int>    copyCodeBtnRc_;
    juce::Rectangle<int>    openFolderBtnRc_;
    std::vector<RatioBtn>   ratioBtns_;
    std::vector<FormatChip> formatChips_;

    StatusKind            statusKind_        = StatusKind::defaultHint;
    ShareCardImageFormat  lastSavedFormat_   = ShareCardImageFormat::png;
    juce::File            lastSavedFile_;
    juce::String          statusSavedFile_;
    bool                  statusIsSuccess_   = false;
    bool                  statusIsError_     = false;

    int                   hoveredRatioIdx_   = -1;
    int                   hoveredFormatIdx_  = -1;
    bool                  closeHovered_      = false;
    bool                  recaptureHovered_  = false;
    bool                  copyHovered_       = false;
    bool                  saveHovered_       = false;
    bool                  copyCodeHovered_   = false;
    bool                  openFolderHovered_ = false;
    juce::String          statusCustomText_;
    juce::String          pressedId_;
    bool                  draggingTitleBar_  = false;

    std::unique_ptr<juce::FileChooser> fileChooser_;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ShareCardContent)
};

class ShareCardDialog final : public juce::DocumentWindow
{
public:
    ShareCardDialog (juce::Rectangle<int> anchorScreenBounds,
                     juce::Image capturedWorkspace,
                     ShareCardMetadata meta,
                     ShareCardCallbacks callbacks);
    ~ShareCardDialog() override;

    void updateCapturedWorkspace (juce::Image capturedWorkspace, ShareCardMetadata meta);
    void refreshLanguageAndTheme();
    ShareCardContent* getShareCardContent() const noexcept { return content_; }

    void closeButtonPressed() override;
    juce::BorderSize<int> getBorderThickness() const override { return {}; }

private:
    void recenterInAnchorDisplay (juce::Rectangle<int> anchorScreenBounds);

    ShareCardContent*      content_ = nullptr;
    std::unique_ptr<Y2KTooltipWindow> tooltipWindow_;
    juce::Rectangle<int>   anchorScreenBounds_;
    juce::ComponentDragger dragger_;
    std::function<void()>  onCloseRequested_;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ShareCardDialog)
};

} // namespace y2k::sharecard
