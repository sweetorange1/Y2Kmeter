#include "source/ui/ShareCardDialog.h"

#include "source/i18n/Localisation.h"
#include "source/ui/ClipboardImage.h"
#include "source/ui/PinkXPStyle.h"

namespace y2k::sharecard
{
namespace
{
    juce::String ratioButtonLabel (AspectRatio ratio)
    {
        switch (ratio)
        {
            case AspectRatio::landscape16x9: return y2k::tr ("16:9 Landscape");
            case AspectRatio::portrait3x4:   return y2k::tr ("3:4 Portrait");
            case AspectRatio::current:
            default:                         return y2k::tr ("Current");
        }
    }

    void drawFlatPixelButton (juce::Graphics& g,
                              juce::Rectangle<int> rc,
                              const juce::String& label,
                              const juce::Font& font,
                              bool active,
                              bool primary,
                              bool hovered,
                              bool pressed)
    {
        if (rc.isEmpty())
            return;

        juce::Colour fill = PinkXP::btnFace;
        juce::Colour fg   = PinkXP::ink;
        if (primary || active)
        {
            fill = hovered ? PinkXP::sel.brighter (0.10f) : PinkXP::sel;
            fg   = PinkXP::selInk;
        }
        else if (hovered)
        {
            fill = PinkXP::pink100;
        }

        if (pressed)
            PinkXP::drawPressed (g, rc, fill);
        else
            PinkXP::drawRaised (g, rc, fill);

        if (primary || active)
        {
            g.setColour (PinkXP::dark);
            g.drawRect (rc, 2);
        }

        const int nudge = juce::roundToInt (PinkXP::opticalNudge (font));
        auto textRc = rc.reduced (6, 0).translated (0, nudge + (pressed ? 1 : 0));
        g.setFont (font);
        g.setColour (fg);
        g.drawText (label, textRc, juce::Justification::centred, true);
    }
} // namespace

// ============================================================================
// ShareCardContent
// ============================================================================
ShareCardContent::ShareCardContent (juce::Image capturedWorkspace,
                                    ShareCardMetadata meta,
                                    ShareCardCallbacks callbacks)
    : capturedWorkspace_ (std::move (capturedWorkspace)),
      meta_ (std::move (meta)),
      callbacks_ (std::move (callbacks))
{
    setOpaque (true);
    setWantsKeyboardFocus (true);

    ratioBtns_.push_back ({ AspectRatio::current,       {} });
    ratioBtns_.push_back ({ AspectRatio::landscape16x9, {} });
    ratioBtns_.push_back ({ AspectRatio::portrait3x4,   {} });

    statusKind_ = StatusKind::defaultHint;
    regenerateCard();
}

ShareCardContent::~ShareCardContent()
{
    fileChooser_.reset();
}

juce::String ShareCardContent::resolveStatusNote() const
{
    switch (statusKind_)
    {
        case StatusKind::recapturing:
            return y2k::tr ("Recapturing live workspace frame...");
        case StatusKind::copiedOk:
           #if JUCE_MAC
            return y2k::tr ("Copied to clipboard! Press Cmd+V in WeChat / QQ / Discord / Xiaohongshu.");
           #else
            return y2k::tr ("Copied to clipboard! Press Ctrl+V in WeChat / QQ / Discord / Xiaohongshu.");
           #endif
        case StatusKind::copyError:
            return y2k::tr ("Could not write to clipboard - try Save PNG instead.");
        case StatusKind::savedOk:
            return y2k::tr ("Saved PNG:") + (statusSavedFile_.isNotEmpty() ? (" " + statusSavedFile_) : juce::String {});
        case StatusKind::saveError:
            return y2k::tr ("Failed to save PNG file - check folder permissions.");
        case StatusKind::defaultHint:
        default:
            return y2k::tr ("Workspace only - zero desktop wallpaper captured. 1 click to copy or save PNG.");
    }
}

juce::String ShareCardContent::getStatusNoteForTest() const
{
    return resolveStatusNote();
}

juce::String ShareCardContent::getWindowTitleTextForTest() const
{
    return y2k::tr ("Y2K METER // DESK SHARE CARD");
}

juce::String ShareCardContent::getCopyButtonTextForTest() const
{
    return y2k::tr ("Copy to Clipboard");
}

void ShareCardContent::refreshLanguageAndTheme()
{
    auto fresh = ShareCardMetadata::fromCurrentStyle();
    fresh.activeModuleNames = meta_.activeModuleNames;
    fresh.winamp            = meta_.winamp;
    fresh.includeSteamBadge = meta_.includeSteamBadge;
    meta_ = std::move (fresh);
    regenerateCard();
    rebuildLayout();
    repaint();
}

juce::Point<int> ShareCardContent::computeRequiredSize() const
{
    const int w = juce::jlimit (640, 1080, PinkXP::ui (740));
    const int h = juce::jlimit (500, 860,  PinkXP::ui (580));
    return { w, h };
}

void ShareCardContent::setCapturedWorkspace (juce::Image capturedWorkspace, ShareCardMetadata meta)
{
    capturedWorkspace_ = std::move (capturedWorkspace);
    meta_              = std::move (meta);
    statusIsSuccess_   = false;
    statusIsError_     = false;
    statusKind_        = StatusKind::defaultHint;
    statusSavedFile_.clear();
    regenerateCard();
    rebuildPreviewCache();
    repaint();
}

void ShareCardContent::setAspectRatio (AspectRatio ratio)
{
    if (activeRatio_ == ratio && rendered_.image.isValid())
        return;
    activeRatio_ = ratio;
    regenerateCard();
    rebuildPreviewCache();
    repaint();
}

void ShareCardContent::regenerateCard()
{
    rendered_ = renderShareCard (capturedWorkspace_, activeRatio_, meta_);
}

void ShareCardContent::rebuildPreviewCache()
{
    previewThumb_  = {};
    previewDrawRc_ = {};

    if (! rendered_.image.isValid() || previewWellRc_.getWidth() < 32 || previewWellRc_.getHeight() < 32)
        return;

    const auto inner = previewWellRc_.reduced (PinkXP::ui (10));
    if (inner.getWidth() < 16 || inner.getHeight() < 16)
        return;

    const double imgAspect  = (double) rendered_.image.getWidth() / (double) juce::jmax (1, rendered_.image.getHeight());
    const double wellAspect = (double) inner.getWidth() / (double) juce::jmax (1, inner.getHeight());

    int tw = inner.getWidth();
    int th = inner.getHeight();
    if (imgAspect > wellAspect)
        th = juce::jmax (16, juce::roundToInt ((double) tw / imgAspect));
    else
        tw = juce::jmax (16, juce::roundToInt ((double) th * imgAspect));

    previewDrawRc_ = inner.withSizeKeepingCentre (tw, th);
    previewThumb_  = juce::Image (juce::Image::ARGB, tw, th, true, juce::SoftwareImageType {});
    blitImageSoftwareCrisp (previewThumb_, previewThumb_.getBounds(), rendered_.image, false, false);
}

void ShareCardContent::rebuildLayout()
{
    auto area = getLocalBounds().reduced (2);
    if (area.getWidth() < 200 || area.getHeight() < 200)
        return;

    const int titleH = PinkXP::ui (26);
    titleBarRc_ = area.removeFromTop (titleH);
    const int btnSz = PinkXP::ui (20);
    closeBtnRc_ = juce::Rectangle<int> (titleBarRc_.getRight() - btnSz - PinkXP::ui (4),
                                        titleBarRc_.getCentreY() - btnSz / 2,
                                        btnSz, btnSz);

    const int padX = PinkXP::ui (12);
    const int padY = PinkXP::ui (10);
    auto body = area.reduced (padX, padY);

    // 1) Top ratio segmented bar (3 toggles + compact Recapture button + pixel resolution readout badge)
    const int ratioH = PinkXP::ui (28);
    ratioBarRc_ = body.removeFromTop (ratioH);
    body.removeFromTop (PinkXP::ui (8));

    auto rWork = ratioBarRc_;
    const int dimW = PinkXP::ui (102);
    dimBadgeRc_ = rWork.removeFromRight (dimW);
    rWork.removeFromRight (PinkXP::ui (6));

    const int recapW = PinkXP::ui (98);
    recaptureBtnRc_ = rWork.removeFromRight (recapW);
    rWork.removeFromRight (PinkXP::ui (8));

    const int rGap = PinkXP::ui (6);
    const int rBtnW = juce::jmax (PinkXP::ui (72), (rWork.getWidth() - rGap * 2) / 3);
    for (size_t i = 0; i < ratioBtns_.size(); ++i)
    {
        const int x = rWork.getX() + (int) i * (rBtnW + rGap);
        const int w = (i + 1 == ratioBtns_.size()) ? juce::jmax (rBtnW, rWork.getRight() - x) : rBtnW;
        ratioBtns_[i].bounds = { x, rWork.getY(), w, ratioH };
    }

    // 2) Bottom 2 prominent action buttons ONLY ([Copy to Clipboard] | [Save PNG])
    const int footerH = PinkXP::ui (36);
    footerRc_ = body.removeFromBottom (footerH);
    body.removeFromBottom (PinkXP::ui (6));

    const int fGap = PinkXP::ui (10);
    const int halfW = (footerRc_.getWidth() - fGap) / 2;
    copyBtnRc_ = { footerRc_.getX(), footerRc_.getY(), halfW, footerH };
    saveBtnRc_ = { footerRc_.getX() + halfW + fGap, footerRc_.getY(), footerRc_.getWidth() - halfW - fGap, footerH };

    // 3) Subtle status strip right above buttons
    const int statusH = PinkXP::ui (22);
    statusStripRc_ = body.removeFromBottom (statusH);
    body.removeFromBottom (PinkXP::ui (8));

    // 4) Center live preview well occupies all remaining space
    previewWellRc_ = body;
    rebuildPreviewCache();
}

void ShareCardContent::resized()
{
    rebuildLayout();
}

void ShareCardContent::paint (juce::Graphics& g)
{
    const auto bounds = getLocalBounds();
    g.setColour (PinkXP::face);
    g.fillRect (bounds);

    // Outer hard 2px Y2K frame
    g.setColour (PinkXP::dark);
    g.drawRect (bounds, 2);

    // 1) Custom title bar
    g.setColour (PinkXP::sel);
    g.fillRect (titleBarRc_);
    g.setColour (PinkXP::dark);
    g.fillRect (titleBarRc_.getX(), titleBarRc_.getBottom() - 2, titleBarRc_.getWidth(), 2);

    const auto titleFont = PinkXP::getNoteFont (11.5f, juce::Font::bold);
    g.setFont (titleFont);
    g.setColour (PinkXP::selInk);
    g.drawText (y2k::tr ("Y2K METER // DESK SHARE CARD"),
                titleBarRc_.withTrimmedLeft (PinkXP::ui (10)).withTrimmedRight (closeBtnRc_.getWidth() + PinkXP::ui (12)),
                juce::Justification::centredLeft, true);

    // Close [X] button
    if (pressedId_ == "close")
        PinkXP::drawPressed (g, closeBtnRc_, PinkXP::btnFace);
    else
        PinkXP::drawRaised (g, closeBtnRc_, closeHovered_ ? PinkXP::pink100 : PinkXP::btnFace);
    g.setColour (PinkXP::ink);
    const int cx = closeBtnRc_.getCentreX();
    const int cy = closeBtnRc_.getCentreY();
    for (int d = -3; d <= 3; ++d)
    {
        g.fillRect (cx + d, cy + d, 2, 2);
        g.fillRect (cx + d, cy - d, 2, 2);
    }

    // 2) Top 3 aspect-ratio toggle buttons + dimension readout
    const auto ratioFont = PinkXP::getNoteFont (10.5f, juce::Font::bold);
    for (size_t i = 0; i < ratioBtns_.size(); ++i)
    {
        const auto& rb = ratioBtns_[i];
        const juce::String pid = "ratio_" + juce::String ((int) i);
        drawFlatPixelButton (g, rb.bounds, ratioButtonLabel (rb.ratio), ratioFont,
                             rb.ratio == activeRatio_, false,
                             hoveredRatioIdx_ == (int) i, pressedId_ == pid);
    }

    // Compact 1-click Recapture button (keeps bottom footer strictly 2 buttons ONLY)
    drawFlatPixelButton (g, recaptureBtnRc_, y2k::tr ("Recapture"), ratioFont,
                         false, false, recaptureHovered_, pressedId_ == "recapture");

    // Pixel dimensions pill
    PinkXP::drawSunken (g, dimBadgeRc_, PinkXP::content);
    const juce::String dimText = rendered_.image.isValid()
                                     ? (juce::String (rendered_.image.getWidth()) + " x " + juce::String (rendered_.image.getHeight()))
                                     : juce::String ("--");
    g.setFont (PinkXP::getNoteFont (9.5f, juce::Font::bold));
    g.setColour (PinkXP::ink);
    g.drawText (dimText, dimBadgeRc_.reduced (4, 0), juce::Justification::centred, false);

    // 3) Center sunken preview well
    PinkXP::drawSunken (g, previewWellRc_, juce::Colour (0xff0c0910));
    {
        const auto wellInner = previewWellRc_.reduced (2);
        g.setColour (juce::Colour (0xff1a1424));
        for (int gx = wellInner.getX() + 16; gx < wellInner.getRight(); gx += 16)
            g.fillRect (gx, wellInner.getY(), 1, wellInner.getHeight());
        for (int gy = wellInner.getY() + 16; gy < wellInner.getBottom(); gy += 16)
            g.fillRect (wellInner.getX(), gy, wellInner.getWidth(), 1);
    }

    if (previewThumb_.isValid() && ! previewDrawRc_.isEmpty())
    {
        g.setColour (juce::Colour (0xff040206));
        g.fillRect (previewDrawRc_.translated (4, 4));
        g.setOpacity (1.0f);
        g.drawImageAt (previewThumb_, previewDrawRc_.getX(), previewDrawRc_.getY());
        g.setColour (PinkXP::sel.withAlpha (0.75f));
        g.drawRect (previewDrawRc_.expanded (1), 1);
    }

    // 4) Inline feedback banner
    const juce::Colour stBg = statusIsError_   ? PinkXP::danger.withAlpha (0.18f)
                            : statusIsSuccess_ ? PinkXP::ok.withAlpha (0.18f)
                                               : PinkXP::content;
    const juce::Colour stBd = statusIsError_   ? PinkXP::danger
                            : statusIsSuccess_ ? PinkXP::ok
                                               : PinkXP::shdw;
    g.setColour (stBg);
    g.fillRect (statusStripRc_);
    g.setColour (stBd);
    g.drawRect (statusStripRc_, 1);
    g.setFont (PinkXP::getNoteFont (9.5f, statusIsSuccess_ || statusIsError_ ? juce::Font::bold : juce::Font::plain));
    g.setColour (statusIsError_ ? PinkXP::danger : PinkXP::ink);
    g.drawText (resolveStatusNote(), statusStripRc_.reduced (8, 0), juce::Justification::centredLeft, true);

    // 5) Bottom 2 action buttons: [Copy to Clipboard] | [Save PNG]
    const auto actionFont = PinkXP::getNoteFont (11.5f, juce::Font::bold);
    drawFlatPixelButton (g, copyBtnRc_, y2k::tr ("Copy to Clipboard"), actionFont,
                         false, true, copyHovered_, pressedId_ == "copy");
    drawFlatPixelButton (g, saveBtnRc_, y2k::tr ("Save PNG"), actionFont,
                         false, false, saveHovered_, pressedId_ == "save");
}

void ShareCardContent::mouseMove (const juce::MouseEvent& e)
{
    const auto p = e.getPosition();
    int nextRatio = -1;
    for (size_t i = 0; i < ratioBtns_.size(); ++i)
        if (ratioBtns_[i].bounds.contains (p))
            nextRatio = (int) i;

    const bool nextClose     = closeBtnRc_.contains (p);
    const bool nextRecapture = recaptureBtnRc_.contains (p);
    const bool nextCopy      = copyBtnRc_.contains (p);
    const bool nextSave      = saveBtnRc_.contains (p);

    if (nextRatio != hoveredRatioIdx_ || nextClose != closeHovered_
        || nextRecapture != recaptureHovered_
        || nextCopy != copyHovered_ || nextSave != saveHovered_)
    {
        hoveredRatioIdx_  = nextRatio;
        closeHovered_     = nextClose;
        recaptureHovered_ = nextRecapture;
        copyHovered_      = nextCopy;
        saveHovered_      = nextSave;
        repaint();
    }
}

void ShareCardContent::mouseExit (const juce::MouseEvent&)
{
    if (hoveredRatioIdx_ != -1 || closeHovered_ || recaptureHovered_ || copyHovered_ || saveHovered_)
    {
        hoveredRatioIdx_  = -1;
        closeHovered_     = false;
        recaptureHovered_ = false;
        copyHovered_      = false;
        saveHovered_      = false;
        repaint();
    }
}

void ShareCardContent::mouseDown (const juce::MouseEvent& e)
{
    if (! e.mods.isLeftButtonDown())
        return;

    const auto p = e.getPosition();
    if (closeBtnRc_.contains (p))
    {
        pressedId_ = "close";
        repaint();
        return;
    }

    for (size_t i = 0; i < ratioBtns_.size(); ++i)
    {
        if (ratioBtns_[i].bounds.contains (p))
        {
            pressedId_ = "ratio_" + juce::String ((int) i);
            repaint();
            return;
        }
    }

    if (recaptureBtnRc_.contains (p))
    {
        pressedId_ = "recapture";
        repaint();
        return;
    }

    if (copyBtnRc_.contains (p))
    {
        pressedId_ = "copy";
        repaint();
        return;
    }

    if (saveBtnRc_.contains (p))
    {
        pressedId_ = "save";
        repaint();
        return;
    }

    if (titleBarRc_.contains (p))
    {
        draggingTitleBar_ = true;
        if (onTitleDragStart)
            onTitleDragStart (e);
    }
}

void ShareCardContent::mouseDrag (const juce::MouseEvent& e)
{
    if (draggingTitleBar_ && onTitleDragMove)
        onTitleDragMove (e);
}

void ShareCardContent::mouseUp (const juce::MouseEvent& e)
{
    draggingTitleBar_ = false;
    if (pressedId_.isEmpty())
        return;

    const auto id = pressedId_;
    pressedId_.clear();
    repaint();

    const auto p = e.getPosition();
    if (id == "close" && closeBtnRc_.contains (p))
    {
        if (auto cb = callbacks_.onCloseRequested)
            cb();
        return;
    }

    for (size_t i = 0; i < ratioBtns_.size(); ++i)
    {
        if (id == ("ratio_" + juce::String ((int) i)) && ratioBtns_[i].bounds.contains (p))
        {
            setAspectRatio (ratioBtns_[i].ratio);
            return;
        }
    }

    if (id == "recapture" && recaptureBtnRc_.contains (p))
    {
        triggerRecaptureAction();
        return;
    }

    if (id == "copy" && copyBtnRc_.contains (p))
    {
        triggerCopyAction();
        return;
    }

    if (id == "save" && saveBtnRc_.contains (p))
    {
        triggerSavePngDialog();
        return;
    }
}

bool ShareCardContent::keyPressed (const juce::KeyPress& key)
{
    if (key == juce::KeyPress::escapeKey)
    {
        if (auto cb = callbacks_.onCloseRequested)
            cb();
        return true;
    }

    const auto mods = key.getModifiers();
    const int  code = key.getKeyCode();
   #if JUCE_MAC
    const bool primaryMod = mods.isCommandDown() && ! mods.isCtrlDown() && ! mods.isAltDown();
   #else
    const bool primaryMod = mods.isCtrlDown() && ! mods.isAltDown();
   #endif
    if (primaryMod && ! mods.isShiftDown() && (code == 'C' || code == 'c'))
    {
        triggerCopyAction();
        return true;
    }
    if (primaryMod && ! mods.isShiftDown() && (code == 'S' || code == 's'))
    {
        triggerSavePngDialog();
        return true;
    }
    const bool noMods = ! mods.isCtrlDown() && ! mods.isCommandDown() && ! mods.isAltDown();
    if (noMods && (code == 'R' || code == 'r' || code == juce::KeyPress::F5Key))
    {
        return triggerRecaptureAction();
    }
    return false;
}

juce::String ShareCardContent::getTooltip()
{
    if (recaptureHovered_)
        return y2k::help::make (y2k::tr ("Recapture"), y2k::tr ("Re-snapshot your live workspace layout and meters right now."));
    if (copyHovered_)
        return y2k::help::make (y2k::tr ("Copy to Clipboard"), y2k::tr ("Copy the rendered Share Card directly to your clipboard (Ctrl+C / Cmd+C)."));
    if (saveHovered_)
        return y2k::help::make (y2k::tr ("Save PNG"), y2k::tr ("Save the full-resolution Share Card as a crisp PNG file (Ctrl+S / Cmd+S)."));
    if (hoveredRatioIdx_ >= 0 && hoveredRatioIdx_ < (int) ratioBtns_.size())
    {
        switch (ratioBtns_[(size_t) hoveredRatioIdx_].ratio)
        {
            case AspectRatio::landscape16x9:
                return y2k::help::make (y2k::tr ("16:9 Landscape"), y2k::tr ("Export at 1920x1080 widescreen (ideal for Bilibili, Reddit, and X)."));
            case AspectRatio::portrait3x4:
                return y2k::help::make (y2k::tr ("3:4 Portrait"), y2k::tr ("Export at 1440x1920 editorial poster (ideal for Xiaohongshu and Douyin)."));
            case AspectRatio::current:
            default:
                return y2k::help::make (y2k::tr ("Current"), y2k::tr ("Keep your workspace's exact current aspect ratio with crisp Y2K framing."));
        }
    }
    return {};
}

bool ShareCardContent::triggerRecaptureAction()
{
    if (auto cb = callbacks_.onRecaptureRequested)
    {
        statusIsSuccess_ = false;
        statusIsError_   = false;
        statusKind_      = StatusKind::recapturing;
        repaint();
        cb();
        return true;
    }
    regenerateCard();
    rebuildPreviewCache();
    repaint();
    return false;
}

bool ShareCardContent::triggerCopyAction()
{
    if (! rendered_.image.isValid())
        regenerateCard();

    const bool ok = y2k::clipboard::copyImageToSystemClipboard (
        rendered_.image, callbacks_.allowOsClipboardMutation);

    if (ok)
    {
        statusIsSuccess_ = true;
        statusIsError_   = false;
        statusKind_      = StatusKind::copiedOk;
        if (auto cb = callbacks_.onStatusFeedback)
            cb (y2k::tr ("Share card copied to clipboard!"));
    }
    else
    {
        statusIsSuccess_ = false;
        statusIsError_   = true;
        statusKind_      = StatusKind::copyError;
    }
    repaint();
    return ok;
}

void ShareCardContent::triggerSavePngDialog()
{
    if (! rendered_.image.isValid())
        regenerateCard();

    auto baseDir = juce::File::getSpecialLocation (juce::File::userPicturesDirectory);
    if (! baseDir.isDirectory())
        baseDir = juce::File::getSpecialLocation (juce::File::userDesktopDirectory);

    const auto defaultFile = baseDir.getChildFile (makeDefaultShareCardFilename());
    fileChooser_ = std::make_unique<juce::FileChooser> (
        y2k::tr ("Save Desk Share Card PNG"),
        defaultFile,
        "*.png");

    juce::Component::SafePointer<ShareCardContent> safe (this);
    const juce::Image imageToSave = rendered_.image;
    const int flags = juce::FileBrowserComponent::saveMode
                    | juce::FileBrowserComponent::canSelectFiles
                    | juce::FileBrowserComponent::warnAboutOverwriting;

    fileChooser_->launchAsync (flags, [safe, imageToSave] (const juce::FileChooser& chooser)
    {
        auto* self = safe.getComponent();
        if (self == nullptr)
            return;

        auto dest = chooser.getResult();
        if (dest == juce::File {})
            return;

        if (! dest.hasFileExtension (".png"))
            dest = dest.withFileExtension (".png");

        bool saved = false;
        if (dest.existsAsFile())
            dest.deleteFile();
        {
            juce::FileOutputStream out (dest);
            if (out.openedOk())
            {
                juce::PNGImageFormat png;
                saved = png.writeImageToStream (imageToSave, out);
            }
        }

        if (saved)
        {
            self->statusIsSuccess_ = true;
            self->statusIsError_   = false;
            self->statusKind_      = StatusKind::savedOk;
            self->statusSavedFile_ = dest.getFileName();
            if (auto cb = self->callbacks_.onStatusFeedback)
                cb (y2k::tr ("Saved Desk Share Card PNG!"));
        }
        else
        {
            self->statusIsSuccess_ = false;
            self->statusIsError_   = true;
            self->statusKind_      = StatusKind::saveError;
            self->statusSavedFile_.clear();
        }
        self->repaint();
    });
}

juce::Rectangle<int> ShareCardContent::getRatioButtonBoundsForTest (AspectRatio ratio) const
{
    for (const auto& rb : ratioBtns_)
        if (rb.ratio == ratio)
            return rb.bounds;
    return {};
}

// ============================================================================
// ShareCardDialog
// ============================================================================
ShareCardDialog::ShareCardDialog (juce::Rectangle<int> anchorScreenBounds,
                                  juce::Image capturedWorkspace,
                                  ShareCardMetadata meta,
                                  ShareCardCallbacks callbacks)
    : juce::DocumentWindow (y2k::tr ("Y2K METER // DESK SHARE CARD"),
                            PinkXP::face,
                            0),
      anchorScreenBounds_ (anchorScreenBounds),
      onCloseRequested_ (callbacks.onCloseRequested)
{
    setUsingNativeTitleBar (false);
    setTitleBarHeight (0);
    setResizable (false, false);
    setDropShadowEnabled (false);
    setOpaque (true);

    auto content = std::make_unique<ShareCardContent> (
        std::move (capturedWorkspace), std::move (meta), std::move (callbacks));
    content_ = content.get();

    content_->onTitleDragStart = [this] (const juce::MouseEvent& e)
    {
        dragger_.startDraggingComponent (this, e.getEventRelativeTo (this));
    };
    content_->onTitleDragMove = [this] (const juce::MouseEvent& e)
    {
        dragger_.dragComponent (this, e.getEventRelativeTo (this), nullptr);
    };

    const auto req = content_->computeRequiredSize();
    setContentOwned (content.release(), false);
    setSize (req.x, req.y);
    recenterInAnchorDisplay (anchorScreenBounds_);
    setAlwaysOnTop (true);
    setVisible (true);

   #if JUCE_WINDOWS
    if (auto* peer = getPeer())
        if (peer->getAvailableRenderingEngines().size() > 1)
            peer->setCurrentRenderingEngine (0);
   #endif

    toFront (true);
    if (content_ != nullptr)
    {
        tooltipWindow_ = std::make_unique<Y2KTooltipWindow> (content_);
        content_->grabKeyboardFocus();
    }
}

ShareCardDialog::~ShareCardDialog()
{
    tooltipWindow_.reset();
}

void ShareCardDialog::updateCapturedWorkspace (juce::Image capturedWorkspace, ShareCardMetadata meta)
{
    if (content_ != nullptr)
        content_->setCapturedWorkspace (std::move (capturedWorkspace), std::move (meta));
}

void ShareCardDialog::refreshLanguageAndTheme()
{
    setName (y2k::tr ("Y2K METER // DESK SHARE CARD"));
    setBackgroundColour (PinkXP::face);
    if (content_ != nullptr)
        content_->refreshLanguageAndTheme();
    repaint();
}

void ShareCardDialog::closeButtonPressed()
{
    if (auto cb = onCloseRequested_)
        cb();
}

void ShareCardDialog::recenterInAnchorDisplay (juce::Rectangle<int> anchorScreenBounds)
{
    const auto& displays = juce::Desktop::getInstance().getDisplays();
    const auto* disp = ! anchorScreenBounds.isEmpty()
                           ? displays.getDisplayForRect (anchorScreenBounds)
                           : displays.getPrimaryDisplay();
    if (disp == nullptr)
        disp = displays.getPrimaryDisplay();

    const auto work = (disp != nullptr && ! disp->userArea.isEmpty())
                          ? disp->userArea
                          : juce::Rectangle<int> (0, 0, 1280, 720);

    const int w = juce::jmin (getWidth(),  juce::jmax (480, work.getWidth()  - 24));
    const int h = juce::jmin (getHeight(), juce::jmax (380, work.getHeight() - 24));
    setBounds (work.getCentreX() - w / 2, work.getCentreY() - h / 2, w, h);
}

} // namespace y2k::sharecard
