#include "source/ui/ExportVideoDialog.h"

#include "source/i18n/Localisation.h"
#include "source/ui/PinkXPStyle.h"
#include "source/ui/ShareCardRenderer.h"

#include <cmath>

namespace y2k::video_export
{
namespace
{

bool isSupportedAudioExtension (const juce::String& path)
{
    const auto ext = juce::File (path).getFileExtension().toLowerCase();
    return ext == ".wav" || ext == ".mp3" || ext == ".flac";
}

juce::String formatButtonLabel (VideoExportFormat fmt, VideoExportResolution res)
{
    const auto d = getFormatResolution (fmt, res);
    const juce::String dim = " (" + juce::String (d.x) + "x" + juce::String (d.y) + ")";
    switch (fmt)
    {
        case VideoExportFormat::portrait9x16:  return y2k::tr ("9:16 Portrait")  + dim;
        case VideoExportFormat::square1x1:     return y2k::tr ("1:1 Square")     + dim;
        case VideoExportFormat::landscape16x9:
        default:                               return y2k::tr ("16:9 Landscape") + dim;
    }
}

juce::String resolutionButtonLabel (VideoExportResolution res)
{
    switch (res)
    {
        case VideoExportResolution::p4k:   return "4K";
        case VideoExportResolution::p2k:   return "2K";
        case VideoExportResolution::p1080:
        default:                           return "1080p";
    }
}

juce::String clipPresetLabel (double sec)
{
    if (sec <= 0.0) return y2k::tr ("Full Track");
    return juce::String (juce::roundToInt (sec)) + "s";
}

void drawPixelBtn (juce::Graphics& g,
                   juce::Rectangle<int> rc,
                   const juce::String& text,
                   const juce::Font& font,
                   bool active,
                   bool primary,
                   bool danger,
                   bool disabled,
                   bool hovered,
                   bool pressed)
{
    if (rc.isEmpty())
        return;

    juce::Colour bg = PinkXP::btnFace;
    juce::Colour fg = PinkXP::ink;

    if (disabled)
    {
        bg = PinkXP::face;
        fg = PinkXP::ink.withAlpha (0.42f);
    }
    else if (danger)
    {
        bg = pressed ? PinkXP::danger.darker (0.20f)
                     : (hovered ? PinkXP::danger.brighter (0.12f) : PinkXP::danger);
        fg = juce::Colours::white;
    }
    else if (active || primary)
    {
        bg = pressed ? PinkXP::sel.darker (0.18f)
                     : (hovered ? PinkXP::sel.brighter (0.12f) : PinkXP::sel);
        fg = PinkXP::selInk;
    }
    else
    {
        bg = hovered ? PinkXP::btnFace.interpolatedWith (PinkXP::sel, 0.16f) : PinkXP::btnFace;
        fg = PinkXP::ink;
    }

    if (pressed && ! disabled)
    {
        g.setColour (bg);
        g.fillRect (rc);
        g.setColour (PinkXP::dark);
        g.drawRect (rc, 2);
    }
    else if (active || primary || danger)
    {
        g.setColour (bg);
        g.fillRect (rc);
        g.setColour (PinkXP::dark);
        g.drawRect (rc, 2);
    }
    else
    {
        PinkXP::drawRaised (g, rc, bg);
    }

    g.setFont (font);
    g.setColour (fg);
    g.drawText (text, rc.reduced (PinkXP::ui (6), 0), juce::Justification::centred, true);
}

void drawStepCardHeader (juce::Graphics& g,
                         juce::Rectangle<int> cardRc,
                         const juce::String& badgeNum,
                         const juce::String& titleText)
{
    g.setColour (PinkXP::content);
    g.fillRect (cardRc);
    g.setColour (PinkXP::dark);
    g.drawRect (cardRc, 2);

    const int pad = PinkXP::ui (10);
    const int bh  = PinkXP::ui (18);
    const juce::Rectangle<int> badge (cardRc.getX() + pad, cardRc.getY() + PinkXP::ui (8), bh, bh);
    g.setColour (PinkXP::sel);
    g.fillRect (badge);
    g.setColour (PinkXP::dark);
    g.drawRect (badge, 1);

    g.setFont (PinkXP::getNoteFont (9.5f, juce::Font::bold));
    g.setColour (PinkXP::selInk);
    g.drawText (badgeNum, badge, juce::Justification::centred, false);

    const juce::Rectangle<int> titleRc (badge.getRight() + PinkXP::ui (8), badge.getY(),
                                        cardRc.getRight() - pad - (badge.getRight() + PinkXP::ui (8)), bh);
    g.setFont (PinkXP::getNoteFont (10.5f, juce::Font::bold));
    g.setColour (PinkXP::ink);
    g.drawText (titleText, titleRc, juce::Justification::centredLeft, true);
}

} // namespace

// ============================================================================
// ExportVideoContent
// ============================================================================
ExportVideoContent::ExportVideoContent (ExportVideoCallbacks callbacks)
    : callbacks_ (std::move (callbacks))
{
    setWantsKeyboardFocus (true);
    setOpaque (true);

    clipBtns_.push_back ({ 0.0,  {} });
    clipBtns_.push_back ({ 15.0, {} });
    clipBtns_.push_back ({ 30.0, {} });
    clipBtns_.push_back ({ 60.0, {} });

    formatBtns_.push_back ({ VideoExportFormat::landscape16x9, {} });
    formatBtns_.push_back ({ VideoExportFormat::portrait9x16,  {} });
    formatBtns_.push_back ({ VideoExportFormat::square1x1,     {} });

    resBtns_.push_back ({ VideoExportResolution::p1080, {} });
    resBtns_.push_back ({ VideoExportResolution::p2k,   {} });
    resBtns_.push_back ({ VideoExportResolution::p4k,   {} });

    fpsBtns_.push_back ({ 30, {} });
    fpsBtns_.push_back ({ 60, {} });
    fpsBtns_.push_back ({ 120, {} });

    statusKind_ = StatusKind::wysiwygHint;
    refreshIdlePreview (false);

    // P0 hotfix: request 1-shot fresh live MilkDrop snapshot asynchronously AFTER dialog opens (<5ms instant open, zero recursion!)
    if (callbacks_.requestLiveMilkdropSnapshot)
    {
        juce::Component::SafePointer<ExportVideoContent> safe (this);
        juce::MessageManager::callAsync ([safe]()
        {
            if (auto* self = safe.getComponent())
                if (! self->exporter_.isRunning() && self->callbacks_.requestLiveMilkdropSnapshot)
                    self->callbacks_.requestLiveMilkdropSnapshot();
        });
    }
}

ExportVideoContent::~ExportVideoContent()
{
    stopTimer();
    fileChooser_.reset();
    exporter_.cancel();
}

juce::Point<int> ExportVideoContent::computeRequiredSize() const
{
    const int w = juce::jlimit (840, 1440, PinkXP::ui (960));
    const int h = juce::jlimit (500, 860,  PinkXP::ui (560));
    return { w, h };
}

juce::String ExportVideoContent::computeStyleLanguageKey() const
{
    return y2k::i18n::getCurrentLanguageCode()
         + "|" + juce::String ((int) PinkXP::getCurrentThemeId())
         + "|" + juce::String ((int) PinkXP::getCurrentSkin())
         + "|" + juce::String ((int) PinkXP::getBackdropMode())
         + "|" + juce::String (PinkXP::uiScale(), 2);
}

juce::String ExportVideoContent::resolveStatusNote() const
{
    switch (statusKind_)
    {
        case StatusKind::audioLoadError:
            return statusDetail_.isNotEmpty() ? statusDetail_ : y2k::tr ("Could not load audio file (WAV / MP3 / FLAC).");
        case StatusKind::audioLoaded:
            return y2k::tr ("Audio loaded! Drag trim handles or click Export MP4.");
        case StatusKind::audioLoadedTruncated:
            return y2k::tr ("Audio loaded (capped to 12 min max)! Drag trim handles or click Export MP4.");
        case StatusKind::demoLoaded:
            return y2k::tr ("Built-in 5s Demo Track loaded! Click Export MP4 to test immediately.");
        case StatusKind::exportStarting:
            return y2k::tr ("Rendering lossless frames & encoding BT.709 MP4...");
        case StatusKind::exportStartError:
            return statusDetail_.isNotEmpty() ? statusDetail_ : y2k::tr ("Failed to start MP4 export.");
        case StatusKind::exportRunningHw:
            return y2k::tr ("Rendering & encoding BT.709 MP4 (Hardware MFT)...");
        case StatusKind::exportRunningSw:
            return y2k::tr ("Rendering & encoding BT.709 MP4 (Software MFT)...");
        case StatusKind::exportFinalizing:
            return y2k::tr ("Finalizing MP4 container & audio/video index...");
        case StatusKind::exportComplete:
        {
            const juce::String fn = visualCompletedOverride_ ? overrideCompletedFile_ : lastExportedFile_.getFileName();
            return y2k::tr ("Export complete:") + (fn.isNotEmpty() ? (" " + fn) : juce::String {});
        }
        case StatusKind::exportCancelled:
            return y2k::tr ("Export cancelled and temporary file cleaned up.");
        case StatusKind::exportFailed:
            return statusDetail_.isNotEmpty() ? statusDetail_ : y2k::tr ("Export failed - check disk space and folder permissions.");
        case StatusKind::wysiwygHint:
        default:
            return y2k::tr ("WYSIWYG: renders your current workspace layout as-is with zero extra watermarks.");
    }
}

juce::String ExportVideoContent::getWindowTitleTextForTest() const
{
    return y2k::tr ("Y2K METER // EXPORT BEAT VISUAL MV (MP4)");
}

juce::String ExportVideoContent::getStatusTextForTest() const
{
    return resolveStatusNote();
}

juce::String ExportVideoContent::getExportButtonTextForTest() const
{
    return (exporter_.isRunning() || visualProgressOverride_) ? y2k::tr ("Cancel Export") : y2k::tr ("Export MP4");
}

juce::String ExportVideoContent::getRefreshPreviewButtonTextForTest() const
{
    return y2k::tr ("Refresh Preview");
}

void ExportVideoContent::refreshLanguageAndTheme()
{
    rebuildLayout();
    const auto key = computeStyleLanguageKey();
    if (! exporter_.isRunning() && ! visualProgressOverride_ && ! visualCompletedOverride_
        && key != lastPreviewStyleLangKey_)
    {
        refreshIdlePreview (false);
    }
    repaint();
}

void ExportVideoContent::updateLiveMilkdropSnapshot (juce::Image snapshot)
{
    if (! snapshot.isValid())
        return;
    latestLiveMilkdropSnapshot_ = std::move (snapshot);
    if (! exporter_.isRunning() && ! visualProgressOverride_ && ! visualCompletedOverride_)
        refreshIdlePreview (false); // STRICTLY false: NEVER request another snapshot -> mathematically impossible to recurse!
}

void ExportVideoContent::refreshIdlePreview (bool requestFreshMilkdrop)
{
    if (exporter_.isRunning())
        return;

    OfflineExportSpec spec;
    if (callbacks_.queryWorkspaceSnapshot)
    {
        auto snap = callbacks_.queryWorkspaceSnapshot();
        spec.layoutXml            = std::move (snap.layoutXml);
        spec.sourceCanvasSize     = snap.canvasSize;
        spec.sourceBackdrop       = snap.backdropMode;
        spec.isPluginHost         = snap.isPluginHost;
        spec.floatingModules      = std::move (snap.floatingModules);
        spec.hasWinampSnapshot    = snap.hasWinampSnapshot;
        spec.winampSnapshot       = std::move (snap.winampSnapshot);
        spec.liveMilkdropSnapshot = latestLiveMilkdropSnapshot_.isValid()
                                        ? latestLiveMilkdropSnapshot_
                                        : snap.liveMilkdropSnapshot;
    }
    else
    {
        spec.liveMilkdropSnapshot = latestLiveMilkdropSnapshot_;
    }

    spec.format       = format_;
    spec.resolution   = resolution_;
    spec.fps          = fps_;
    spec.trimStartSec = trimStartSec_;
    spec.trimEndSec   = trimEndSec_;
    if (audio_.isValid())
        spec.audio = audio_;

    auto rendered = OfflineVideoExporter::renderSinglePreviewFrame (spec, 640);
    if (rendered.isValid())
        displayedPreview_ = std::move (rendered);
    previewCompletedState_   = false;
    livePreviewTimeSec_      = 0.0;
    lastPreviewStyleLangKey_ = computeStyleLanguageKey();
    rebuildPreviewScaleCache();
    repaint();

    if (requestFreshMilkdrop && callbacks_.requestLiveMilkdropSnapshot)
        callbacks_.requestLiveMilkdropSnapshot();
}

void ExportVideoContent::rebuildPreviewScaleCache()
{
    previewScaledCache_ = {};
    previewDrawRc_      = {};

    if (! displayedPreview_.isValid() || previewWellRc_.getWidth() < 32 || previewWellRc_.getHeight() < 32)
        return;

    const auto inner = previewWellRc_.reduced (PinkXP::ui (10));
    if (inner.getWidth() < 16 || inner.getHeight() < 16)
        return;

    const double imgAspect  = (double) displayedPreview_.getWidth() / (double) juce::jmax (1, displayedPreview_.getHeight());
    const double wellAspect = (double) inner.getWidth() / (double) juce::jmax (1, inner.getHeight());

    int tw = inner.getWidth();
    int th = inner.getHeight();
    if (imgAspect > wellAspect)
        th = juce::jmax (16, juce::roundToInt ((double) tw / imgAspect));
    else
        tw = juce::jmax (16, juce::roundToInt ((double) th * imgAspect));

    previewDrawRc_      = inner.withSizeKeepingCentre (tw, th);
    previewScaledCache_ = juce::Image (juce::Image::ARGB, tw, th, true, juce::SoftwareImageType {});
    y2k::sharecard::blitImageSoftwareCrisp (previewScaledCache_, previewScaledCache_.getBounds(), displayedPreview_, false, false);
}

juce::String ExportVideoContent::formatTimestamp (double sec)
{
    const double s = juce::jmax (0.0, sec);
    const int totalTenths = juce::roundToInt (s * 10.0);
    const int mins   = totalTenths / 600;
    const int secs   = (totalTenths / 10) % 60;
    const int tenths = totalTenths % 10;
    return juce::String (mins).paddedLeft ('0', 2) + ":"
         + juce::String (secs).paddedLeft ('0', 2) + "."
         + juce::String (tenths);
}

bool ExportVideoContent::loadAudioFile (const juce::File& file)
{
    if (exporter_.isRunning())
        return false;

    juce::String err;
    auto loaded = loadAudioFileForExport (file, err);
    if (! loaded.isValid())
    {
        statusIsSuccess_ = false;
        statusIsError_   = true;
        statusKind_      = StatusKind::audioLoadError;
        statusDetail_    = err;
        repaint();
        return false;
    }

    audio_        = std::move (loaded);
    trimStartSec_ = 0.0;
    trimEndSec_   = juce::jmin (audio_.durationSeconds, 60.0);
    if (audio_.durationSeconds <= 60.0)
        trimEndSec_ = audio_.durationSeconds;
    clampTrimRange (audio_.durationSeconds, trimStartSec_, trimEndSec_);

    visualCompletedOverride_ = false;
    previewCompletedState_   = false;
    statusIsSuccess_ = false;
    statusIsError_   = false;
    statusKind_      = audio_.wasTruncatedToMaxDuration ? StatusKind::audioLoadedTruncated : StatusKind::audioLoaded;
    statusDetail_.clear();
    refreshIdlePreview();
    return true;
}

void ExportVideoContent::loadDemoTrack (double durationSec)
{
    if (exporter_.isRunning())
        return;

    audio_        = generateBuiltInDemoTrack (durationSec);
    trimStartSec_ = 0.0;
    trimEndSec_   = audio_.durationSeconds;
    visualCompletedOverride_ = false;
    previewCompletedState_   = false;
    statusIsSuccess_ = false;
    statusIsError_   = false;
    statusKind_      = StatusKind::demoLoaded;
    statusDetail_.clear();
    refreshIdlePreview();
}

void ExportVideoContent::setFormat (VideoExportFormat fmt)
{
    if (exporter_.isRunning())
        return;
    format_ = fmt;
    visualCompletedOverride_ = false;
    previewCompletedState_   = false;
    refreshIdlePreview (false);
}

void ExportVideoContent::setResolution (VideoExportResolution res)
{
    if (exporter_.isRunning())
        return;
    resolution_ = res;
    fps_        = sanitizeExportFpsForResolution (fps_, resolution_);
    visualCompletedOverride_ = false;
    previewCompletedState_   = false;
    repaint();
}

void ExportVideoContent::setFps (int fps)
{
    if (exporter_.isRunning())
        return;
    fps_ = sanitizeExportFpsForResolution (fps, resolution_);
    repaint();
}

void ExportVideoContent::setTrimRange (double startSec, double endSec)
{
    if (! audio_.isValid())
        return;
    trimStartSec_ = startSec;
    trimEndSec_   = endSec;
    clampTrimRange (audio_.durationSeconds, trimStartSec_, trimEndSec_);
    repaint();
}

void ExportVideoContent::applyQuickClipDuration (double secondsOrZeroForFull)
{
    if (! audio_.isValid() || exporter_.isRunning())
        return;

    if (secondsOrZeroForFull <= 0.0)
    {
        trimStartSec_ = 0.0;
        trimEndSec_   = audio_.durationSeconds;
    }
    else
    {
        if (trimStartSec_ + secondsOrZeroForFull > audio_.durationSeconds)
            trimStartSec_ = juce::jmax (0.0, audio_.durationSeconds - secondsOrZeroForFull);
        trimEndSec_ = juce::jmin (audio_.durationSeconds, trimStartSec_ + secondsOrZeroForFull);
    }
    clampTrimRange (audio_.durationSeconds, trimStartSec_, trimEndSec_);
    repaint();
}

void ExportVideoContent::startExportToFile (const juce::File& destFile)
{
    if (! audio_.isValid() || exporter_.isRunning() || destFile == juce::File {})
        return;

    OfflineExportSpec spec;
    if (callbacks_.queryWorkspaceSnapshot)
    {
        auto snap = callbacks_.queryWorkspaceSnapshot();
        spec.layoutXml                = std::move (snap.layoutXml);
        spec.sourceCanvasSize         = snap.canvasSize;
        spec.sourceBackdrop           = snap.backdropMode;
        spec.isPluginHost             = snap.isPluginHost;
        spec.floatingModules          = std::move (snap.floatingModules);
        spec.hasWinampSnapshot        = snap.hasWinampSnapshot;
        spec.winampSnapshot           = std::move (snap.winampSnapshot);
        spec.milkdropFrameProvider    = std::move (snap.milkdropFrameProvider);
        spec.milkdropAsyncProvider    = std::move (snap.milkdropAsyncProvider);
        spec.onMilkdropExportStarted  = std::move (snap.onMilkdropExportStarted);
        spec.onMilkdropExportFinished = std::move (snap.onMilkdropExportFinished);
    }

    spec.format       = format_;
    spec.resolution   = resolution_;
    spec.fps          = sanitizeExportFpsForResolution (fps_, resolution_);
    spec.trimStartSec = trimStartSec_;
    spec.trimEndSec   = trimEndSec_;
    spec.outputFile   = destFile;
    spec.audio        = audio_;
    spec.previewMaxEdge = 540;

    {
        std::lock_guard<std::mutex> lk (livePreviewMailbox_->mtx);
        livePreviewMailbox_->dirty   = false;
        livePreviewMailbox_->timeSec = 0.0;
    }
    auto mailbox = livePreviewMailbox_;
    spec.onPreviewFrame = [mailbox] (juce::Image frame, int /*curFrame*/, int /*totalFrames*/, double curSec)
    {
        if (mailbox == nullptr || ! frame.isValid())
            return;
        std::lock_guard<std::mutex> lk (mailbox->mtx);
        mailbox->frame   = std::move (frame);
        mailbox->timeSec = curSec;
        mailbox->dirty   = true;
    };

    visualProgressOverride_  = false;
    visualCompletedOverride_ = false;
    previewCompletedState_   = false;
    livePreviewTimeSec_      = 0.0;
    statusIsSuccess_         = false;
    statusIsError_           = false;
    statusKind_              = StatusKind::exportStarting;
    statusDetail_.clear();

    if (! exporter_.start (spec))
    {
        const auto prog = exporter_.getProgress();
        statusIsError_ = true;
        statusKind_    = StatusKind::exportStartError;
        statusDetail_  = prog.errorMessage;
        repaint();
        return;
    }

    const auto startProg = exporter_.getProgress();
    statusKind_ = startProg.usedHardwareEncoder ? StatusKind::exportRunningHw : StatusKind::exportRunningSw;

    // Adaptive non-blocking timer: gives the OS input loop guaranteed breathing room between single-frame steps
    startTimer (14);
    repaint();
}

void ExportVideoContent::cancelExport()
{
    stopTimer();
    if (exporter_.isRunning())
    {
        exporter_.cancel();
        statusIsSuccess_ = false;
        statusIsError_   = false;
        statusKind_      = StatusKind::exportCancelled;
        statusDetail_.clear();
        previewCompletedState_ = false;
        repaint();
    }
}

void ExportVideoContent::timerCallback()
{
    if (! exporter_.isRunning())
    {
        stopTimer();
        repaint();
        return;
    }

    const bool stillRunning = exporter_.pumpInteractiveSlice (14.0);

    // Drain any throttled live preview frame produced on the encoder worker thread
    {
        juce::Image freshPreview;
        double freshTimeSec = livePreviewTimeSec_;
        bool gotFresh = false;
        {
            std::lock_guard<std::mutex> lk (livePreviewMailbox_->mtx);
            if (livePreviewMailbox_->dirty && livePreviewMailbox_->frame.isValid())
            {
                freshPreview = std::move (livePreviewMailbox_->frame);
                freshTimeSec = livePreviewMailbox_->timeSec;
                livePreviewMailbox_->dirty = false;
                gotFresh = true;
            }
        }
        if (gotFresh)
        {
            displayedPreview_   = std::move (freshPreview);
            livePreviewTimeSec_ = freshTimeSec;
            rebuildPreviewScaleCache();
        }
    }

    const auto prog = exporter_.getProgress();
    if (stillRunning)
    {
        statusIsSuccess_ = false;
        statusIsError_   = false;
        statusKind_      = prog.finalizing
                               ? StatusKind::exportFinalizing
                               : (prog.usedHardwareEncoder ? StatusKind::exportRunningHw : StatusKind::exportRunningSw);

        // Issue 7: Adaptive breathing gap — keep message loop 100% responsive for main-window dragging & clicks
        const double nowSec   = juce::Time::getMillisecondCounterHiRes() * 0.001;
        const double paintMs  = exporter_.getLastInteractivePaintMs();
        const bool recentUi   = (nowSec - lastDialogInteractionSec_) < 0.40;
        const int nextDelayMs = juce::jlimit (recentUi ? 22 : 12, 34, juce::roundToInt (paintMs * 0.65) + 10);
        startTimer (nextDelayMs);
    }
    else
    {
        stopTimer();
        if (prog.completed)
        {
            lastExportedFile_      = prog.outputFile;
            statusIsSuccess_       = true;
            statusIsError_         = false;
            statusKind_            = StatusKind::exportComplete;
            statusDetail_.clear();
            previewCompletedState_ = true;
            if (audio_.isValid())
                livePreviewTimeSec_ = juce::jmax (0.0, trimEndSec_ - trimStartSec_);
            if (auto cb = callbacks_.onStatusFeedback)
                cb (y2k::tr ("Exported Beat Visual MV MP4!"));
        }
        else if (prog.cancelled)
        {
            statusIsSuccess_       = false;
            statusIsError_         = false;
            statusKind_            = StatusKind::exportCancelled;
            statusDetail_.clear();
            previewCompletedState_ = false;
        }
        else
        {
            statusIsSuccess_       = false;
            statusIsError_         = true;
            statusKind_            = StatusKind::exportFailed;
            statusDetail_          = prog.errorMessage;
            previewCompletedState_ = false;
        }
    }
    repaint();
}

void ExportVideoContent::setVisualProgressOverrideForTest (bool active, int curFrame, int totalFrames, double etaSec, bool hwEncoder)
{
    visualProgressOverride_  = active;
    visualCompletedOverride_ = false;
    overrideCurFrame_        = curFrame;
    overrideTotalFrames_     = juce::jmax (1, totalFrames);
    overrideEtaSec_          = etaSec;
    overrideHwEncoder_       = hwEncoder;
    if (active)
    {
        statusIsSuccess_       = false;
        statusIsError_         = false;
        statusKind_            = hwEncoder ? StatusKind::exportRunningHw : StatusKind::exportRunningSw;
        previewCompletedState_ = false;
        livePreviewTimeSec_    = static_cast<double> (curFrame) / static_cast<double> (juce::jmax (1, fps_));
    }
    repaint();
}

void ExportVideoContent::setVisualCompletedOverrideForTest (const juce::String& fileName, int totalFrames)
{
    visualProgressOverride_  = false;
    visualCompletedOverride_ = true;
    overrideCompletedFile_   = fileName;
    overrideTotalFrames_     = juce::jmax (1, totalFrames);
    overrideCurFrame_        = overrideTotalFrames_;
    statusIsSuccess_         = true;
    statusIsError_           = false;
    statusKind_              = StatusKind::exportComplete;
    previewCompletedState_   = true;
    livePreviewTimeSec_      = audio_.isValid() ? juce::jmax (0.0, trimEndSec_ - trimStartSec_)
                                                : (static_cast<double> (totalFrames) / static_cast<double> (juce::jmax (1, fps_)));
    repaint();
}

juce::String ExportVideoContent::computeFramingTipText() const
{
    juce::Point<int> srcSz { 1108, 610 };
    if (callbacks_.queryWorkspaceSnapshot)
    {
        const auto snap = callbacks_.queryWorkspaceSnapshot();
        if (snap.canvasSize.x > 0 && snap.canvasSize.y > 0)
            srcSz = snap.canvasSize;
    }

    const auto dstRes = getFormatResolution (format_, resolution_);
    const double srcAspect  = (double) srcSz.x / (double) juce::jmax (1, srcSz.y);
    const double dstAspect  = (double) dstRes.x / (double) juce::jmax (1, dstRes.y);
    const double aspectDiff = std::abs (srcAspect - dstAspect) / juce::jmax (0.01, dstAspect);

    if (aspectDiff <= 0.14)
        return y2k::tr ("Full-bleed fit | Native OS encoder");
    if (format_ == VideoExportFormat::portrait9x16 && srcAspect > 1.05)
        return y2k::tr ("Framed fit - tip: pick a 9:16 preset for full vertical");
    return y2k::tr ("Framed Y2K fit - preserves exact module aspect");
}

void ExportVideoContent::rebuildLayout()
{
    auto area = getLocalBounds().reduced (2);
    if (area.getWidth() < 240 || area.getHeight() < 240)
        return;

    const int titleH = PinkXP::ui (26);
    titleBarRc_ = area.removeFromTop (titleH);
    const int btnSz = PinkXP::ui (20);
    closeBtnRc_ = { titleBarRc_.getRight() - btnSz - PinkXP::ui (4),
                    titleBarRc_.getCentreY() - btnSz / 2,
                    btnSz, btnSz };

    const int padX = PinkXP::ui (12);
    const int padY = PinkXP::ui (10);
    const int gapX = PinkXP::ui (10);
    const int gapY = PinkXP::ui (10);
    auto body = area.reduced (padX, padY);

    // 2-Column Y2K Studio Export Console:
    //   Left (~57%): 3-Step Export Controls
    //   Right (~43%): Live Export Preview Monitor
    const int leftW = juce::jlimit (PinkXP::ui (460), juce::jmax (PinkXP::ui (460), body.getWidth() - PinkXP::ui (300) - gapX),
                                    (body.getWidth() - gapX) * 57 / 100);
    auto leftCol  = body.removeFromLeft (leftW);
    body.removeFromLeft (gapX);
    auto rightCol = body;

    // Step 1: Audio & Trim card (~196px)
    const int step1H = PinkXP::ui (196);
    step1CardRc_ = leftCol.removeFromTop (step1H);
    leftCol.removeFromTop (gapY);
    {
        auto inner = step1CardRc_.withTrimmedTop (PinkXP::ui (32)).reduced (PinkXP::ui (10), PinkXP::ui (6));
        audioRowRc_ = inner.removeFromTop (PinkXP::ui (28));
        auto aRow = audioRowRc_;
        const int demoW   = PinkXP::ui (114);
        const int browseW = PinkXP::ui (100);
        demoBtnRc_ = aRow.removeFromRight (demoW);
        aRow.removeFromRight (PinkXP::ui (6));
        browseBtnRc_ = aRow.removeFromRight (browseW);

        inner.removeFromTop (PinkXP::ui (6));
        trimBarRc_ = inner.removeFromBottom (PinkXP::ui (24));
        inner.removeFromBottom (PinkXP::ui (6));
        waveformRc_ = inner;

        auto tRow = trimBarRc_;
        const int cGap = PinkXP::ui (5);
        for (size_t i = 0; i < clipBtns_.size(); ++i)
        {
            const int w = (i == 0) ? PinkXP::ui (68) : PinkXP::ui (42);
            clipBtns_[i].bounds = tRow.removeFromLeft (w);
            tRow.removeFromLeft (cGap);
        }
        trimReadoutRc_ = tRow;
    }

    // Step 2: Format, Resolution (1080p / 2K / 4K) & FPS card (~134px)
    const int step2H = PinkXP::ui (134);
    step2CardRc_ = leftCol.removeFromTop (step2H);
    leftCol.removeFromTop (gapY);
    {
        auto inner = step2CardRc_.withTrimmedTop (PinkXP::ui (32)).reduced (PinkXP::ui (10), PinkXP::ui (6));
        auto fmtRow = inner.removeFromTop (PinkXP::ui (28));
        const int fGap = PinkXP::ui (6);
        const int fW = (fmtRow.getWidth() - fGap * 2) / 3;
        for (size_t i = 0; i < formatBtns_.size(); ++i)
        {
            const int x = fmtRow.getX() + (int) i * (fW + fGap);
            const int w = (i + 1 == formatBtns_.size()) ? juce::jmax (fW, fmtRow.getRight() - x) : fW;
            formatBtns_[i].bounds = { x, fmtRow.getY(), w, fmtRow.getHeight() };
        }

        inner.removeFromTop (PinkXP::ui (7));
        auto resFpsRow = inner.removeFromTop (PinkXP::ui (26));
        const int bGap = PinkXP::ui (5);
        const int sepGap = PinkXP::ui (14);
        const int avail = resFpsRow.getWidth() - sepGap - bGap * 4;
        const int cellW = juce::jmax (PinkXP::ui (52), avail / 6);
        for (size_t i = 0; i < resBtns_.size(); ++i)
        {
            resBtns_[i].bounds = resFpsRow.removeFromLeft (cellW);
            if (i + 1 < resBtns_.size())
                resFpsRow.removeFromLeft (bGap);
        }
        resFpsRow.removeFromLeft (sepGap);
        for (size_t i = 0; i < fpsBtns_.size(); ++i)
        {
            const int w = (i + 1 == fpsBtns_.size()) ? juce::jmax (cellW, resFpsRow.getWidth()) : cellW;
            fpsBtns_[i].bounds = resFpsRow.removeFromLeft (w);
            if (i + 1 < fpsBtns_.size())
                resFpsRow.removeFromLeft (bGap);
        }

        inner.removeFromTop (PinkXP::ui (5));
        framingTipRc_ = inner;
    }

    // Step 3: Export & Progress card (occupies remaining left space)
    step3CardRc_ = leftCol;
    {
        auto inner = step3CardRc_.withTrimmedTop (PinkXP::ui (32)).reduced (PinkXP::ui (10), PinkXP::ui (8));
        const int footerH = PinkXP::ui (36);
        footerRc_ = inner.removeFromBottom (footerH);
        inner.removeFromBottom (PinkXP::ui (8));

        const int openW = PinkXP::ui (156);
        openFolderBtnRc_ = footerRc_.removeFromRight (openW);
        footerRc_.removeFromRight (PinkXP::ui (8));
        exportBtnRc_ = footerRc_;

        progressBarRc_ = inner.removeFromTop (PinkXP::ui (24));
        inner.removeFromTop (PinkXP::ui (6));
        statusStripRc_ = inner;
    }

    // Right Column: Live Export Preview Monitor Card
    previewCardRc_ = rightCol;
    {
        auto inner = previewCardRc_.reduced (PinkXP::ui (10), PinkXP::ui (8));
        previewHeaderRc_ = inner.removeFromTop (PinkXP::ui (26));
        const int refW = PinkXP::ui (102);
        refreshPreviewBtnRc_ = previewHeaderRc_.removeFromRight (refW);
        inner.removeFromTop (PinkXP::ui (8));

        previewMetaRc_ = inner.removeFromBottom (PinkXP::ui (26));
        inner.removeFromBottom (PinkXP::ui (8));
        previewWellRc_ = inner;
    }
    rebuildPreviewScaleCache();
}

void ExportVideoContent::resized()
{
    rebuildLayout();
}

double ExportVideoContent::xToSeconds (int x) const noexcept
{
    if (! audio_.isValid() || waveformRc_.getWidth() <= 4)
        return 0.0;
    const double t = static_cast<double> (x - waveformRc_.getX()) / static_cast<double> (waveformRc_.getWidth());
    return juce::jlimit (0.0, audio_.durationSeconds, t * audio_.durationSeconds);
}

int ExportVideoContent::secondsToX (double sec) const noexcept
{
    if (! audio_.isValid() || audio_.durationSeconds <= 0.0)
        return waveformRc_.getX();
    const double frac = juce::jlimit (0.0, 1.0, sec / audio_.durationSeconds);
    return waveformRc_.getX() + juce::roundToInt (frac * (double) waveformRc_.getWidth());
}

void ExportVideoContent::paint (juce::Graphics& g)
{
    const auto bounds = getLocalBounds();
    g.setColour (PinkXP::face);
    g.fillRect (bounds);
    g.setColour (PinkXP::dark);
    g.drawRect (bounds, 2);

    // Title bar
    g.setColour (PinkXP::sel);
    g.fillRect (titleBarRc_);
    g.setColour (PinkXP::dark);
    g.fillRect (titleBarRc_.getX(), titleBarRc_.getBottom() - 2, titleBarRc_.getWidth(), 2);

    g.setFont (PinkXP::getNoteFont (11.5f, juce::Font::bold));
    g.setColour (PinkXP::selInk);
    g.drawText (y2k::tr ("Y2K METER // EXPORT BEAT VISUAL MV (MP4)"),
                titleBarRc_.withTrimmedLeft (PinkXP::ui (10)).withTrimmedRight (closeBtnRc_.getWidth() + PinkXP::ui (12)),
                juce::Justification::centredLeft, true);

    // Close [X]
    if (pressedId_ == "close")
        PinkXP::drawPressed (g, closeBtnRc_, PinkXP::btnFace);
    else
        PinkXP::drawRaised (g, closeBtnRc_, hoveredId_ == "close" ? PinkXP::pink100 : PinkXP::btnFace);
    g.setColour (PinkXP::ink);
    const int cx = closeBtnRc_.getCentreX();
    const int cy = closeBtnRc_.getCentreY();
    for (int d = -3; d <= 3; ++d)
    {
        g.fillRect (cx + d, cy + d, 2, 2);
        g.fillRect (cx + d, cy - d, 2, 2);
    }

    const bool busy = exporter_.isRunning() || visualProgressOverride_;
    const auto btnFont   = PinkXP::getNoteFont (10.0f, juce::Font::bold);
    const auto smallFont = PinkXP::getNoteFont (9.5f,  juce::Font::bold);
    const auto bigFont   = PinkXP::getNoteFont (11.5f, juce::Font::bold);

    // ---- Step 1: Audio & Trim ----
    drawStepCardHeader (g, step1CardRc_, "1", y2k::tr ("Audio Track & Clip Trim (WAV / MP3 / FLAC)"));
    {
        const juce::Rectangle<int> dropBox (audioRowRc_.getX(), audioRowRc_.getY(),
                                            juce::jmax (60, browseBtnRc_.getX() - audioRowRc_.getX() - PinkXP::ui (8)),
                                            audioRowRc_.getHeight());
        PinkXP::drawSunken (g, dropBox, fileDragHover_ ? PinkXP::sel.withAlpha (0.22f) : PinkXP::face);
        if (fileDragHover_)
        {
            g.setColour (PinkXP::sel);
            g.drawRect (dropBox, 2);
        }

        const juce::String audioLabel = audio_.isValid()
            ? (audio_.displayName + "  (" + formatTimestamp (audio_.durationSeconds) + ")")
            : y2k::tr ("Drop WAV / MP3 / FLAC here, or click 5s Demo Track ->");
        g.setFont (smallFont);
        g.setColour (PinkXP::ink);
        g.drawText (audioLabel, dropBox.reduced (PinkXP::ui (8), 0), juce::Justification::centredLeft, true);

        drawPixelBtn (g, browseBtnRc_, y2k::tr ("Browse Audio"), btnFont,
                      false, false, false, busy, hoveredId_ == "browse", pressedId_ == "browse");
        drawPixelBtn (g, demoBtnRc_, y2k::tr ("5s Demo Track"), btnFont,
                      audio_.isValid() && audio_.isBuiltInDemo, false, false, busy,
                      hoveredId_ == "demo", pressedId_ == "demo");

        // Waveform preview + interactive Start/End trim handles
        PinkXP::drawSunken (g, waveformRc_, juce::Colour (0xff0f0a14));
        const auto wfInner = waveformRc_.reduced (3);
        if (audio_.isValid() && ! audio_.waveformPeaks.empty())
        {
            const int xStart = secondsToX (trimStartSec_);
            const int xEnd   = secondsToX (trimEndSec_);

            // Highlight selected trim span
            const juce::Rectangle<int> selSpan (juce::jmax (wfInner.getX(), xStart), wfInner.getY(),
                                                juce::jmax (2, juce::jmin (wfInner.getRight(), xEnd) - juce::jmax (wfInner.getX(), xStart)),
                                                wfInner.getHeight());
            g.setColour (PinkXP::sel.withAlpha (0.16f));
            g.fillRect (selSpan);

            // Subtle centerline
            g.setColour (juce::Colour (0xff2b2034));
            g.fillRect (wfInner.getX(), wfInner.getCentreY(), wfInner.getWidth(), 1);

            const int numBins = (int) audio_.waveformPeaks.size();
            const float binW = (float) wfInner.getWidth() / (float) numBins;
            const int midY   = wfInner.getCentreY();
            const int halfH  = juce::jmax (4, wfInner.getHeight() / 2 - 4);

            for (int b = 0; b < numBins; ++b)
            {
                const int bx = wfInner.getX() + juce::roundToInt ((float) b * binW);
                const int bw = juce::jmax (1, juce::roundToInt (binW) - 1);
                const int bh = juce::jmax (2, juce::roundToInt (audio_.waveformPeaks[(size_t) b] * (float) halfH));
                const bool inTrim = (bx >= xStart && bx <= xEnd);
                g.setColour (inTrim ? PinkXP::sel : juce::Colour (0xff564866));
                g.fillRect (bx, midY - bh, bw, bh * 2);
            }

            // Crisp Start & End drag handle bars (hard 0px pixel bars)
            const int hW = PinkXP::ui (6);
            const juce::Rectangle<int> leftHandle  (juce::jlimit (wfInner.getX(), wfInner.getRight() - hW, xStart - hW / 2),
                                                    wfInner.getY(), hW, wfInner.getHeight());
            const juce::Rectangle<int> rightHandle (juce::jlimit (wfInner.getX(), wfInner.getRight() - hW, xEnd - hW / 2),
                                                    wfInner.getY(), hW, wfInner.getHeight());
            g.setColour (juce::Colours::white);
            g.fillRect (leftHandle);
            g.fillRect (rightHandle);
            g.setColour (PinkXP::dark);
            g.drawRect (leftHandle, 1);
            g.drawRect (rightHandle, 1);
        }
        else
        {
            g.setFont (smallFont);
            g.setColour (juce::Colour (0xff9b8ca8));
            g.drawText (y2k::tr ("No audio loaded yet - drag a track here or click 5s Demo Track"),
                        wfInner, juce::Justification::centred, true);
        }

        // Quick clip preset buttons + time readout
        const double clipLen = audio_.isValid() ? juce::jmax (0.0, trimEndSec_ - trimStartSec_) : 0.0;
        for (size_t i = 0; i < clipBtns_.size(); ++i)
        {
            const auto& cb = clipBtns_[i];
            const bool isActive = audio_.isValid()
                               && ((cb.sec <= 0.0 && std::abs (clipLen - audio_.durationSeconds) < 0.2)
                                   || (cb.sec > 0.0 && std::abs (clipLen - cb.sec) < 0.2));
            const juce::String cid = "clip_" + juce::String ((int) i);
            drawPixelBtn (g, cb.bounds, clipPresetLabel (cb.sec), smallFont,
                          isActive, false, false, busy || ! audio_.isValid(),
                          hoveredId_ == cid, pressedId_ == cid);
        }

        const juce::String timeStr = audio_.isValid()
            ? (formatTimestamp (trimStartSec_) + " - " + formatTimestamp (trimEndSec_)
               + "  |  " + juce::String (clipLen, 1) + "s")
            : juce::String ("00:00.0 - 00:00.0  |  0.0s");
        g.setFont (smallFont);
        g.setColour (PinkXP::ink);
        g.drawText (timeStr, trimReadoutRc_, juce::Justification::centredRight, true);
    }

    // ---- Step 2: Format, Resolution (1080p / 2K / 4K) & FPS ----
    drawStepCardHeader (g, step2CardRc_, "2", y2k::tr ("Output Format & Frame Rate (BT.709 H.264 + AAC)"));
    {
        const auto fmtFont = PinkXP::getNoteFont (8.8f, juce::Font::bold);
        for (size_t i = 0; i < formatBtns_.size(); ++i)
        {
            const auto& fb = formatBtns_[i];
            const juce::String fid = "fmt_" + juce::String ((int) i);
            drawPixelBtn (g, fb.bounds, formatButtonLabel (fb.fmt, resolution_), fmtFont,
                          fb.fmt == format_, false, false, busy,
                          hoveredId_ == fid, pressedId_ == fid);
        }

        for (size_t i = 0; i < resBtns_.size(); ++i)
        {
            const auto& rb = resBtns_[i];
            const juce::String rid = "res_" + juce::String ((int) rb.res);
            drawPixelBtn (g, rb.bounds, resolutionButtonLabel (rb.res), btnFont,
                          rb.res == resolution_, false, false, busy,
                          hoveredId_ == rid, pressedId_ == rid);
        }

        // Crisp vertical divider between Resolution (1080p/2K/4K) and FPS (30/60/120)
        if (! resBtns_.empty() && ! fpsBtns_.empty())
        {
            const int divX = (resBtns_.back().bounds.getRight() + fpsBtns_.front().bounds.getX()) / 2;
            g.setColour (PinkXP::shdw);
            g.fillRect (divX, resBtns_.front().bounds.getY() + 3, 2, resBtns_.front().bounds.getHeight() - 6);
        }

        for (size_t i = 0; i < fpsBtns_.size(); ++i)
        {
            const auto& rb = fpsBtns_[i];
            const juce::String rid = "fps_" + juce::String (rb.fps);
            const juce::String lbl = juce::String (rb.fps) + " fps";
            const bool fpsDisabled = busy || (resolution_ == VideoExportResolution::p4k && rb.fps > 60);
            drawPixelBtn (g, rb.bounds, lbl, btnFont,
                          rb.fps == fps_ && ! fpsDisabled, false, false, fpsDisabled,
                          hoveredId_ == rid, pressedId_ == rid);
        }

        g.setFont (PinkXP::getNoteFont (9.0f, juce::Font::plain));
        g.setColour (PinkXP::ink.withAlpha (0.86f));
        g.drawText (computeFramingTipText(),
                    framingTipRc_, juce::Justification::centredLeft, true);
    }

    // ---- Step 3: Export & Progress ----
    drawStepCardHeader (g, step3CardRc_, "3", y2k::tr ("One-Click Offline Export"));
    {
        OfflineExportProgress prog = exporter_.getProgress();
        if (visualProgressOverride_)
        {
            prog.running             = true;
            prog.finalizing          = false;
            prog.completed           = false;
            prog.currentFrame        = overrideCurFrame_;
            prog.totalFrames         = overrideTotalFrames_;
            prog.fraction            = juce::jmin (0.99, (double) overrideCurFrame_ / (double) juce::jmax (1, overrideTotalFrames_));
            prog.etaSeconds          = overrideEtaSec_;
            prog.usedHardwareEncoder = overrideHwEncoder_;
        }
        else if (visualCompletedOverride_)
        {
            prog.running             = false;
            prog.finalizing          = false;
            prog.completed           = true;
            prog.currentFrame        = overrideTotalFrames_;
            prog.totalFrames         = overrideTotalFrames_;
            prog.fraction            = 1.0;
        }

        // Crisp segmented hard-pixel progress bar
        PinkXP::drawSunken (g, progressBarRc_, PinkXP::face);
        const auto pInner = progressBarRc_.reduced (2);
        const int fillW = juce::roundToInt (prog.fraction * (double) pInner.getWidth());
        if (fillW > 0)
        {
            g.setColour (prog.completed ? PinkXP::ok : PinkXP::sel);
            g.fillRect (pInner.withWidth (fillW));
        }

        juce::String progText;
        if (prog.running)
        {
            if (prog.finalizing)
            {
                progText = "99%  |  " + y2k::tr ("Finalizing MP4...");
            }
            else
            {
                const int pct = juce::jlimit (0, 99, juce::roundToInt (prog.fraction * 100.0));
                progText = juce::String (pct) + "%  ("
                         + juce::String (prog.currentFrame) + " / " + juce::String (prog.totalFrames) + ")  |  "
                         + y2k::tr ("ETA") + " " + juce::String (juce::jmax (0.1, prog.etaSeconds), 1) + "s";
            }
        }
        else if (prog.completed)
        {
            progText = "100%  (" + juce::String (prog.totalFrames) + " / " + juce::String (prog.totalFrames) + ")";
        }
        else
        {
            const auto res = getFormatResolution (format_, resolution_);
            progText = juce::String (res.x) + "x" + juce::String (res.y) + " @ " + juce::String (fps_) + " fps  |  MP4 (H.264 + AAC)";
        }

        g.setFont (smallFont);
        g.setColour (PinkXP::ink);
        g.drawText (progText, pInner.reduced (PinkXP::ui (6), 0), juce::Justification::centred, true);

        // Inline status banner (always re-translated dynamically on language switch!)
        const juce::String displayStatus = prog.running
            ? (prog.finalizing
                   ? y2k::tr ("Finalizing MP4 container & audio/video index...")
                   : (prog.usedHardwareEncoder
                          ? y2k::tr ("Rendering & encoding BT.709 MP4 (Hardware MFT)...")
                          : y2k::tr ("Rendering & encoding BT.709 MP4 (Software MFT)...")))
            : resolveStatusNote();
        const juce::Colour stBg = statusIsError_   ? PinkXP::danger.withAlpha (0.16f)
                                : statusIsSuccess_ ? PinkXP::ok.withAlpha (0.16f)
                                                   : PinkXP::face;
        g.setColour (stBg);
        g.fillRect (statusStripRc_);
        g.setColour (statusIsError_ ? PinkXP::danger : (statusIsSuccess_ ? PinkXP::ok : PinkXP::shdw));
        g.drawRect (statusStripRc_, 1);

        g.setFont (PinkXP::getNoteFont (9.5f, (statusIsSuccess_ || statusIsError_) ? juce::Font::bold : juce::Font::plain));
        g.setColour (statusIsError_ ? PinkXP::danger : PinkXP::ink);
        g.drawText (displayStatus, statusStripRc_.reduced (PinkXP::ui (8), 0), juce::Justification::centredLeft, true);

        // Footer buttons: [Export MP4] / [Cancel] + [Open Folder]
        if (busy)
        {
            drawPixelBtn (g, exportBtnRc_, y2k::tr ("Cancel Export"), bigFont,
                          false, false, true, false, hoveredId_ == "export", pressedId_ == "export");
        }
        else
        {
            drawPixelBtn (g, exportBtnRc_, y2k::tr ("Export MP4"), bigFont,
                          false, true, false, ! audio_.isValid(),
                          hoveredId_ == "export", pressedId_ == "export");
        }

        const bool canOpenFolder = ! busy && (lastExportedFile_.existsAsFile() || visualCompletedOverride_);
        drawPixelBtn (g, openFolderBtnRc_, y2k::tr ("Open Output Folder"), bigFont,
                      false, false, false, ! canOpenFolder,
                      hoveredId_ == "open_folder", pressedId_ == "open_folder");
    }

    // ---- Right Column: Real-Time Export Video Preview Pane ----
    if (! previewCardRc_.isEmpty())
    {
        g.setColour (PinkXP::content);
        g.fillRect (previewCardRc_);
        g.setColour (PinkXP::dark);
        g.drawRect (previewCardRc_, 2);

        // Header: Mode badge + Title + [Refresh Preview]
        const bool isComplete = ! busy && (previewCompletedState_ || visualCompletedOverride_);
        const juce::Colour badgeBg = busy       ? PinkXP::danger
                                   : isComplete ? PinkXP::ok
                                                : PinkXP::sel;
        const juce::Colour badgeFg = busy ? juce::Colours::white : PinkXP::selInk;
        const juce::String badgeText = busy
            ? y2k::tr ("LIVE RENDER")
            : (isComplete ? y2k::tr ("COMPLETE") : y2k::tr ("LIVE PREVIEW"));

        auto hdrLeft = previewHeaderRc_.withTrimmedRight (PinkXP::ui (6));
        const int pillW = juce::jlimit (PinkXP::ui (78), PinkXP::ui (114),
                                        juce::jmin (hdrLeft.getWidth() / 2, PinkXP::ui (98)));
        const juce::Rectangle<int> pillRc (hdrLeft.getX(), hdrLeft.getY() + PinkXP::ui (3),
                                           pillW, hdrLeft.getHeight() - PinkXP::ui (6));
        g.setColour (badgeBg);
        g.fillRect (pillRc);
        g.setColour (PinkXP::dark);
        g.drawRect (pillRc, 1);

        // Crisp 4x4 hard pixel indicator dot inside pill
        const int dotSz = PinkXP::ui (5);
        g.setColour (badgeFg);
        g.fillRect (pillRc.getX() + PinkXP::ui (5), pillRc.getCentreY() - dotSz / 2, dotSz, dotSz);

        g.setFont (PinkXP::getNoteFont (8.5f, juce::Font::bold));
        g.drawText (badgeText, pillRc.withTrimmedLeft (PinkXP::ui (14)).withTrimmedRight (PinkXP::ui (4)),
                    juce::Justification::centredLeft, true);

        const juce::Rectangle<int> pTitleRc (pillRc.getRight() + PinkXP::ui (8), hdrLeft.getY(),
                                             juce::jmax (24, hdrLeft.getRight() - (pillRc.getRight() + PinkXP::ui (8))),
                                             hdrLeft.getHeight());
        g.setFont (PinkXP::getNoteFont (10.0f, juce::Font::bold));
        g.setColour (PinkXP::ink);
        g.drawText (y2k::tr ("Live Export Preview"), pTitleRc, juce::Justification::centredLeft, true);

        drawPixelBtn (g, refreshPreviewBtnRc_, y2k::tr ("Refresh Preview"),
                      PinkXP::getNoteFont (9.0f, juce::Font::bold),
                      false, false, false, busy,
                      hoveredId_ == "refresh_preview", pressedId_ == "refresh_preview");

        // Monitor well: hard dark pixel-grid well with exact aspect-preserved preview frame
        PinkXP::drawSunken (g, previewWellRc_, juce::Colour (0xff0c0910));
        {
            const auto wellInner = previewWellRc_.reduced (2);
            g.setColour (juce::Colour (0xff1a1424));
            for (int gx = wellInner.getX() + 16; gx < wellInner.getRight(); gx += 16)
                g.fillRect (gx, wellInner.getY(), 1, wellInner.getHeight());
            for (int gy = wellInner.getY() + 16; gy < wellInner.getBottom(); gy += 16)
                g.fillRect (wellInner.getX(), gy, wellInner.getWidth(), 1);
        }

        if (previewScaledCache_.isValid() && ! previewDrawRc_.isEmpty())
        {
            g.setColour (juce::Colour (0xff040206));
            g.fillRect (previewDrawRc_.translated (4, 4));
            g.setOpacity (1.0f);
            g.drawImageAt (previewScaledCache_, previewDrawRc_.getX(), previewDrawRc_.getY());
            g.setColour (busy ? PinkXP::danger : (isComplete ? PinkXP::ok : PinkXP::sel));
            g.drawRect (previewDrawRc_.expanded (1), 1);
        }
        else
        {
            g.setFont (smallFont);
            g.setColour (juce::Colour (0xff9b8ca8));
            g.drawText (y2k::tr ("Click Refresh Preview to render current workspace"),
                        previewWellRc_.reduced (PinkXP::ui (8)), juce::Justification::centred, true);
        }

        // Bottom monitor metadata strip: exact resolution @ fps + live timecode
        PinkXP::drawSunken (g, previewMetaRc_, PinkXP::face);
        const auto res = getFormatResolution (format_, resolution_);
        const juce::String resStr = juce::String (res.x) + "x" + juce::String (res.y) + " @ " + juce::String (fps_) + " fps";
        const double clipTotalSec = audio_.isValid() ? juce::jmax (0.0, trimEndSec_ - trimStartSec_) : 0.0;
        const double curPreviewSec = busy || isComplete ? livePreviewTimeSec_ : 0.0;
        const juce::String tcStr = formatTimestamp (curPreviewSec) + " / " + formatTimestamp (clipTotalSec);

        const auto metaInner = previewMetaRc_.reduced (PinkXP::ui (8), 0);
        g.setFont (PinkXP::getNoteFont (9.0f, juce::Font::bold));
        g.setColour (PinkXP::ink);
        g.drawText (resStr, metaInner, juce::Justification::centredLeft, true);
        g.setColour (busy ? PinkXP::danger : (isComplete ? PinkXP::ok : PinkXP::sel));
        g.drawText (tcStr, metaInner, juce::Justification::centredRight, true);
    }
}

void ExportVideoContent::mouseMove (const juce::MouseEvent& e)
{
    lastDialogInteractionSec_ = juce::Time::getMillisecondCounterHiRes() * 0.001;
    const auto p = e.getPosition();
    juce::String next;
    if (closeBtnRc_.contains (p))                next = "close";
    else if (browseBtnRc_.contains (p))          next = "browse";
    else if (demoBtnRc_.contains (p))            next = "demo";
    else if (exportBtnRc_.contains (p))          next = "export";
    else if (openFolderBtnRc_.contains (p))      next = "open_folder";
    else if (refreshPreviewBtnRc_.contains (p))  next = "refresh_preview";
    else if (previewWellRc_.contains (p))        next = "preview_well";
    else
    {
        for (size_t i = 0; i < clipBtns_.size(); ++i)
            if (clipBtns_[i].bounds.contains (p)) next = "clip_" + juce::String ((int) i);
        for (size_t i = 0; i < formatBtns_.size(); ++i)
            if (formatBtns_[i].bounds.contains (p)) next = "fmt_" + juce::String ((int) i);
        for (size_t i = 0; i < resBtns_.size(); ++i)
            if (resBtns_[i].bounds.contains (p)) next = "res_" + juce::String ((int) resBtns_[i].res);
        for (size_t i = 0; i < fpsBtns_.size(); ++i)
            if (fpsBtns_[i].bounds.contains (p)) next = "fps_" + juce::String (fpsBtns_[i].fps);
    }

    if (next != hoveredId_)
    {
        hoveredId_ = next;
        repaint();
    }
}

void ExportVideoContent::mouseExit (const juce::MouseEvent&)
{
    if (hoveredId_.isNotEmpty())
    {
        hoveredId_.clear();
        repaint();
    }
}

void ExportVideoContent::mouseDown (const juce::MouseEvent& e)
{
    if (! e.mods.isLeftButtonDown())
        return;

    const auto p = e.getPosition();
    if (closeBtnRc_.contains (p))      { pressedId_ = "close";       repaint(); return; }
    if (browseBtnRc_.contains (p))     { pressedId_ = "browse";      repaint(); return; }
    if (demoBtnRc_.contains (p))       { pressedId_ = "demo";        repaint(); return; }
    if (exportBtnRc_.contains (p))         { pressedId_ = "export";          repaint(); return; }
    if (openFolderBtnRc_.contains (p))     { pressedId_ = "open_folder";     repaint(); return; }
    if (refreshPreviewBtnRc_.contains (p)) { pressedId_ = "refresh_preview"; repaint(); return; }

    for (size_t i = 0; i < clipBtns_.size(); ++i)
        if (clipBtns_[i].bounds.contains (p)) { pressedId_ = "clip_" + juce::String ((int) i); repaint(); return; }
    for (size_t i = 0; i < formatBtns_.size(); ++i)
        if (formatBtns_[i].bounds.contains (p)) { pressedId_ = "fmt_" + juce::String ((int) i); repaint(); return; }
    for (size_t i = 0; i < resBtns_.size(); ++i)
        if (resBtns_[i].bounds.contains (p)) { pressedId_ = "res_" + juce::String ((int) resBtns_[i].res); repaint(); return; }
    for (size_t i = 0; i < fpsBtns_.size(); ++i)
        if (fpsBtns_[i].bounds.contains (p)) { pressedId_ = "fps_" + juce::String (fpsBtns_[i].fps); repaint(); return; }

    if (waveformRc_.contains (p) && audio_.isValid() && ! exporter_.isRunning())
    {
        const int xS = secondsToX (trimStartSec_);
        const int xE = secondsToX (trimEndSec_);
        activeTrimDrag_ = (std::abs (p.x - xS) <= std::abs (p.x - xE)) ? DragHandle::start : DragHandle::end;
        mouseDrag (e);
        return;
    }

    if (titleBarRc_.contains (p))
    {
        draggingTitleBar_ = true;
        if (onTitleDragStart)
            onTitleDragStart (e);
    }
}

void ExportVideoContent::mouseDrag (const juce::MouseEvent& e)
{
    if (activeTrimDrag_ != DragHandle::none && audio_.isValid() && ! exporter_.isRunning())
    {
        const double t = xToSeconds (e.getPosition().x);
        if (activeTrimDrag_ == DragHandle::start)
            trimStartSec_ = juce::jlimit (0.0, juce::jmax (0.0, trimEndSec_ - 0.5), t);
        else
            trimEndSec_   = juce::jlimit (juce::jmin (audio_.durationSeconds, trimStartSec_ + 0.5), audio_.durationSeconds, t);
        repaint();
        return;
    }

    if (draggingTitleBar_ && onTitleDragMove)
        onTitleDragMove (e);
}

void ExportVideoContent::mouseUp (const juce::MouseEvent& e)
{
    draggingTitleBar_ = false;
    activeTrimDrag_   = DragHandle::none;
    if (pressedId_.isEmpty())
        return;

    const auto id = pressedId_;
    pressedId_.clear();
    repaint();

    const auto p = e.getPosition();
    if (id == "close" && closeBtnRc_.contains (p))
    {
        cancelExport();
        if (auto cb = callbacks_.onCloseRequested)
            cb();
        return;
    }

    if (id == "browse" && browseBtnRc_.contains (p) && ! exporter_.isRunning())
    {
        openAudioFileChooser();
        return;
    }

    if (id == "demo" && demoBtnRc_.contains (p) && ! exporter_.isRunning())
    {
        loadDemoTrack (5.0);
        return;
    }

    if (id == "export" && exportBtnRc_.contains (p))
    {
        if (exporter_.isRunning())
            cancelExport();
        else if (audio_.isValid())
            openExportSaveChooser();
        return;
    }

    if (id == "open_folder" && openFolderBtnRc_.contains (p) && ! exporter_.isRunning())
    {
        openOutputFolder();
        return;
    }

    if (id == "refresh_preview" && refreshPreviewBtnRc_.contains (p) && ! exporter_.isRunning())
    {
        visualCompletedOverride_ = false;
        refreshIdlePreview (true);
        return;
    }

    for (size_t i = 0; i < clipBtns_.size(); ++i)
        if (id == ("clip_" + juce::String ((int) i)) && clipBtns_[i].bounds.contains (p))
            { applyQuickClipDuration (clipBtns_[i].sec); return; }

    for (size_t i = 0; i < formatBtns_.size(); ++i)
        if (id == ("fmt_" + juce::String ((int) i)) && formatBtns_[i].bounds.contains (p))
            { setFormat (formatBtns_[i].fmt); return; }

    for (size_t i = 0; i < resBtns_.size(); ++i)
        if (id == ("res_" + juce::String ((int) resBtns_[i].res)) && resBtns_[i].bounds.contains (p))
            { setResolution (resBtns_[i].res); return; }

    for (size_t i = 0; i < fpsBtns_.size(); ++i)
        if (id == ("fps_" + juce::String (fpsBtns_[i].fps)) && fpsBtns_[i].bounds.contains (p))
        {
            if (! (resolution_ == VideoExportResolution::p4k && fpsBtns_[i].fps > 60))
                setFps (fpsBtns_[i].fps);
            return;
        }
}

bool ExportVideoContent::keyPressed (const juce::KeyPress& key)
{
    if (key == juce::KeyPress::escapeKey)
    {
        if (exporter_.isRunning())
        {
            cancelExport();
            return true;
        }
        if (auto cb = callbacks_.onCloseRequested)
            cb();
        return true;
    }
    return false;
}

juce::String ExportVideoContent::getTooltip()
{
    if (hoveredId_ == "browse")
        return y2k::help::make (y2k::tr ("Browse Audio"), y2k::tr ("Pick a local WAV, MP3, or FLAC track to drive the offline Beat Visual MV."));
    if (hoveredId_ == "demo")
        return y2k::help::make (y2k::tr ("5s Demo Track"), y2k::tr ("Load the built-in 128 BPM 5-second breakbeat demo to test exporting in 1 click."));
    if (hoveredId_ == "export")
        return exporter_.isRunning()
                   ? y2k::help::make (y2k::tr ("Cancel Export"), y2k::tr ("Stop exporting immediately and clean up the temporary .y2kpart file."))
                   : y2k::help::make (y2k::tr ("Export MP4"), y2k::tr ("Render your current workspace frame-by-frame to a BT.709 H.264 + AAC MP4."));
    if (hoveredId_ == "open_folder")
        return y2k::help::make (y2k::tr ("Open Output Folder"), y2k::tr ("Reveal the exported MP4 video in your system file explorer."));
    if (hoveredId_ == "refresh_preview")
        return y2k::help::make (y2k::tr ("Refresh Preview"), y2k::tr ("Re-render a single-frame WYSIWYG preview of your current workspace and selected format."));
    if (hoveredId_ == "preview_well")
        return y2k::help::make (y2k::tr ("Live Export Preview"), y2k::tr ("Shows exact 16:9, 9:16, or 1:1 framing before export, and streams live rendered frames during export."));
    if (hoveredId_.startsWith ("fmt_"))
        return y2k::help::make (y2k::tr ("Output Format"), y2k::tr ("Choose 16:9 widescreen, 9:16 vertical Shorts/Douyin, or 1:1 square resolution."));
    if (hoveredId_.startsWith ("res_"))
        return y2k::help::make (y2k::tr ("Export Resolution"), y2k::tr ("Choose 1080p (FHD), 2K (1440p), or native 4K (2160p) vector rendering for maximum sharpness."));
    if (hoveredId_ == "fps_120" && resolution_ == VideoExportResolution::p4k)
        return y2k::help::make (y2k::tr ("Frame Rate"), y2k::tr ("4K supports up to 60 fps (H.264 standard)"));
    if (hoveredId_.startsWith ("fps_"))
        return y2k::help::make (y2k::tr ("Frame Rate"), y2k::tr ("Choose 30 fps (compact), 60 fps (smooth), or 120 fps (ultra-fluid offline stepping)."));
    if (hoveredId_.startsWith ("clip_"))
        return y2k::help::make (y2k::tr ("Clip Length"), y2k::tr ("Quickly set the trim span to Full Track, 15s, 30s, or 60s."));
    return {};
}

bool ExportVideoContent::isInterestedInFileDrag (const juce::StringArray& files)
{
    if (exporter_.isRunning())
        return false;
    for (const auto& f : files)
        if (isSupportedAudioExtension (f))
            return true;
    return false;
}

void ExportVideoContent::fileDragEnter (const juce::StringArray&, int, int)
{
    fileDragHover_ = true;
    repaint();
}

void ExportVideoContent::fileDragExit (const juce::StringArray&)
{
    fileDragHover_ = false;
    repaint();
}

void ExportVideoContent::filesDropped (const juce::StringArray& files, int, int)
{
    fileDragHover_ = false;
    for (const auto& f : files)
    {
        if (isSupportedAudioExtension (f))
        {
            loadAudioFile (juce::File (f));
            break;
        }
    }
    repaint();
}

void ExportVideoContent::openAudioFileChooser()
{
    auto startDir = juce::File::getSpecialLocation (juce::File::userMusicDirectory);
    if (! startDir.isDirectory())
        startDir = juce::File::getSpecialLocation (juce::File::userDesktopDirectory);

    fileChooser_ = std::make_unique<juce::FileChooser> (
        y2k::tr ("Select Audio Track (WAV / MP3 / FLAC)"),
        startDir,
        "*.wav;*.mp3;*.flac");

    juce::Component::SafePointer<ExportVideoContent> safe (this);
    const int flags = juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles;
    fileChooser_->launchAsync (flags, [safe] (const juce::FileChooser& chooser)
    {
        auto* self = safe.getComponent();
        if (self == nullptr)
            return;
        const auto res = chooser.getResult();
        if (res.existsAsFile())
            self->loadAudioFile (res);
    });
}

void ExportVideoContent::openExportSaveChooser()
{
    auto startDir = juce::File::getSpecialLocation (juce::File::userMoviesDirectory);
    if (! startDir.isDirectory())
        startDir = juce::File::getSpecialLocation (juce::File::userDesktopDirectory);

    const auto defaultFile = startDir.getChildFile (makeDefaultExportVideoFilename());
    fileChooser_ = std::make_unique<juce::FileChooser> (
        y2k::tr ("Save Beat Visual MV MP4"),
        defaultFile,
        "*.mp4");

    juce::Component::SafePointer<ExportVideoContent> safe (this);
    const int flags = juce::FileBrowserComponent::saveMode
                    | juce::FileBrowserComponent::canSelectFiles
                    | juce::FileBrowserComponent::warnAboutOverwriting;
    fileChooser_->launchAsync (flags, [safe] (const juce::FileChooser& chooser)
    {
        auto* self = safe.getComponent();
        if (self == nullptr)
            return;
        auto dest = chooser.getResult();
        if (dest == juce::File {})
            return;
        if (! dest.hasFileExtension (".mp4"))
            dest = dest.withFileExtension (".mp4");
        self->startExportToFile (dest);
    });
}

void ExportVideoContent::openOutputFolder()
{
    if (lastExportedFile_.existsAsFile())
        lastExportedFile_.revealToUser();
}

juce::Rectangle<int> ExportVideoContent::getFormatButtonBoundsForTest (VideoExportFormat fmt) const
{
    for (const auto& b : formatBtns_)
        if (b.fmt == fmt)
            return b.bounds;
    return {};
}

juce::Rectangle<int> ExportVideoContent::getResolutionButtonBoundsForTest (VideoExportResolution res) const
{
    for (const auto& b : resBtns_)
        if (b.res == res)
            return b.bounds;
    return {};
}

juce::Rectangle<int> ExportVideoContent::getFpsButtonBoundsForTest (int fps) const
{
    for (const auto& b : fpsBtns_)
        if (b.fps == fps)
            return b.bounds;
    return {};
}

// ============================================================================
// ExportVideoDialog (Top-level borderless Y2K DocumentWindow)
// ============================================================================
ExportVideoDialog::ExportVideoDialog (juce::Rectangle<int> anchorScreenBounds,
                                      ExportVideoCallbacks callbacks)
    : juce::DocumentWindow (y2k::tr ("Export Video"),
                            PinkXP::face,
                            0,
                            false),
      anchorScreenBounds_ (anchorScreenBounds),
      onCloseRequested_ (callbacks.onCloseRequested)
{
    setUsingNativeTitleBar (false);
    setTitleBarHeight (0);
    setResizable (false, false);
    setDropShadowEnabled (false);
    setAlwaysOnTop (false);

    auto content = std::make_unique<ExportVideoContent> (std::move (callbacks));
    content_ = content.get();
    content_->onTitleDragStart = [this] (const juce::MouseEvent& e) { dragger_.startDraggingComponent (this, e); };
    content_->onTitleDragMove  = [this] (const juce::MouseEvent& e) { dragger_.dragComponent (this, e, nullptr); };

    const auto req = content_->computeRequiredSize();
    content_->setSize (req.x, req.y);
    setContentOwned (content.release(), true);

    addToDesktop (juce::ComponentPeer::windowHasDropShadow);
   #if JUCE_WINDOWS
    if (auto* peer = getPeer())
        if (peer->getAvailableRenderingEngines().size() > 1)
            peer->setCurrentRenderingEngine (0);
   #endif

    recenterInAnchorDisplay (anchorScreenBounds_);
    setVisible (true);
    toFront (true);
    if (content_ != nullptr)
    {
        tooltipWindow_ = std::make_unique<Y2KTooltipWindow> (content_);
        content_->grabKeyboardFocus();
    }
}

ExportVideoDialog::~ExportVideoDialog()
{
    tooltipWindow_.reset();
    if (content_ != nullptr)
        content_->cancelExport();
    setVisible (false);
    removeFromDesktop();
}

void ExportVideoDialog::refreshLanguageAndTheme()
{
    setName (y2k::tr ("Export Video"));
    setBackgroundColour (PinkXP::face);
    if (content_ != nullptr)
        content_->refreshLanguageAndTheme();
    repaint();
}

void ExportVideoDialog::updateLiveMilkdropSnapshot (juce::Image snapshot)
{
    if (content_ != nullptr)
        content_->updateLiveMilkdropSnapshot (std::move (snapshot));
}

void ExportVideoDialog::closeButtonPressed()
{
    if (content_ != nullptr)
        content_->cancelExport();
    if (auto cb = onCloseRequested_)
        cb();
}

void ExportVideoDialog::recenterInAnchorDisplay (juce::Rectangle<int> anchor)
{
    const auto& displays = juce::Desktop::getInstance().getDisplays();
    const auto* disp     = displays.getDisplayForRect (anchor);
    if (disp == nullptr)
        disp = displays.getPrimaryDisplay();
    const juce::Rectangle<int> userArea = (disp != nullptr && ! disp->userArea.isEmpty())
                                              ? disp->userArea
                                              : juce::Rectangle<int> { 0, 0, 1280, 720 };

    const int maxW = juce::jmax (640, userArea.getWidth()  - 24);
    const int maxH = juce::jmax (460, userArea.getHeight() - 24);
    const int w = juce::jmin (getWidth(),  maxW);
    const int h = juce::jmin (getHeight(), maxH);
    if (w != getWidth() || h != getHeight())
        setSize (w, h);

    int cx = anchor.isEmpty() ? userArea.getCentreX() : anchor.getCentreX();
    int cy = anchor.isEmpty() ? userArea.getCentreY() : anchor.getCentreY();

    int x = juce::jlimit (userArea.getX() + 12, juce::jmax (userArea.getX() + 12, userArea.getRight() - w - 12), cx - w / 2);
    int y = juce::jlimit (userArea.getY() + 12, juce::jmax (userArea.getY() + 12, userArea.getBottom() - h - 12), cy - h / 2);
    setTopLeftPosition (x, y);
}

} // namespace y2k::video_export
