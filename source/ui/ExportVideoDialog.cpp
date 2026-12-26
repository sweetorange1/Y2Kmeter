#include "source/ui/LiquidGlass.h"
#include "source/ui/DevicePanel.h"
#include "source/ui/ExportVideoDialog.h"
#include "source/ui/SingleMonitorPopupGuard.h"

#include "source/audio/SupportedAudioFormats.h"
#include "source/i18n/Localisation.h"
#include "source/steam/Y2KAchievements.h"
#include "source/ui/PinkXPStyle.h"
#include "source/ui/RememberedFolder.h"
#include "source/ui/ShareCardRenderer.h"
#include "source/ui/SkinCraft.h"
#include "source/ui/UiPrefs.h"

#include <cmath>

namespace y2k::video_export
{
namespace
{

struct RememberedExportParams
{
    bool                  hasSaved   = false;
    VideoExportFormat     format     = VideoExportFormat::landscape16x9;
    VideoExportResolution resolution = VideoExportResolution::p2k;
    int                   fps        = 60;
};

std::mutex& testExportPrefsMutex() noexcept
{
    static std::mutex mtx;
    return mtx;
}

RememberedExportParams& testExportPrefsState() noexcept
{
    static RememberedExportParams st;
    return st;
}

VideoExportFormat clampFormatInt (int v) noexcept
{
    if (v == (int) VideoExportFormat::portrait9x16) return VideoExportFormat::portrait9x16;
    if (v == (int) VideoExportFormat::square1x1)    return VideoExportFormat::square1x1;
    return VideoExportFormat::landscape16x9;
}

VideoExportResolution clampResolutionInt (int v) noexcept
{
    if (v == (int) VideoExportResolution::p1080) return VideoExportResolution::p1080;
    if (v == (int) VideoExportResolution::p4k)   return VideoExportResolution::p4k;
    return VideoExportResolution::p2k;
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

// #03: Unified skin-consistent button rendering via PinkXP::Craft::drawControlChrome
void drawCraftBtn (juce::Graphics& g,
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

    const bool isPixelBevel = ! PinkXP::Millennium::enabled()
                           && PinkXP::getSkinTokens().frameStyle == PinkXP::FrameStyle::pixelBevel;
    juce::Colour fill = PinkXP::btnFace;
    juce::Colour fg   = PinkXP::readableInkOn (fill);
    auto state        = PinkXP::ControlState::normal;

    if (disabled && active)
    {
        // Preserve unmistakable highlight on selected Format / Resolution / FPS / Demo buttons while exporting
        // (guarantees >= 70 RGB distance in R2-Fix3 across both Black Pink and Paper Grey!)
        fill  = PinkXP::face.interpolatedWith (PinkXP::sel, 0.85f);
        fg    = PinkXP::readableInkOn (fill);
        state = isPixelBevel ? PinkXP::ControlState::pressed : PinkXP::ControlState::active;
    }
    else if (disabled)
    {
        fill  = PinkXP::btnFace;
        fg    = PinkXP::readableInkOn (PinkXP::content).withAlpha (0.38f);
        state = PinkXP::ControlState::disabled;
    }
    else if (danger)
    {
        fill  = pressed ? PinkXP::danger.darker (0.18f)
                        : (hovered ? PinkXP::danger.brighter (0.10f) : PinkXP::danger);
        // The mirrored highlight makes white text disappear on light reds.
        fg    = PinkXP::readableInkOn (fill);
        state = pressed ? PinkXP::ControlState::pressed
              : hovered ? PinkXP::ControlState::hover
                        : PinkXP::ControlState::normal;
    }
    else if (active || primary)
    {
        fill  = pressed ? PinkXP::sel.darker (0.16f)
                        : (hovered ? PinkXP::sel.brighter (0.10f) : PinkXP::sel);
        fg    = PinkXP::readableInkOn (fill);
        state = pressed      ? PinkXP::ControlState::pressed
              : isPixelBevel ? (active ? PinkXP::ControlState::pressed : PinkXP::ControlState::normal)
                             : PinkXP::ControlState::active;
    }
    else
    {
        fill  = hovered ? PinkXP::btnFace.interpolatedWith (PinkXP::sel, 0.16f) : PinkXP::btnFace;
        fg    = PinkXP::readableInkOn (fill);
        state = pressed ? PinkXP::ControlState::pressed
              : hovered ? PinkXP::ControlState::hover
                        : PinkXP::ControlState::normal;
    }

    PinkXP::Craft::drawControlChrome (g, rc, fill, state);

    const int nudge = juce::roundToInt (PinkXP::opticalNudge (font));
    const auto textRc = rc.reduced (PinkXP::ui (5), 0)
                          .translated ((pressed && ! disabled) ? 1 : 0,
                                       nudge + ((pressed && ! disabled) ? 1 : 0));
    g.setFont (font);
    g.setColour (fg);
    g.drawText (text, textRc, juce::Justification::centred, true);
}

void drawStepCardHeader (juce::Graphics& g,
                         juce::Rectangle<int> cardRc,
                         const juce::String& badgeNum,
                         const juce::String& titleText)
{
    y2k::ui::devicePanel::panel (g, cardRc, PinkXP::content, PinkXP::dark, 2);

    const int pad = PinkXP::ui (10);
    const int bh  = PinkXP::ui (18);
    const juce::Rectangle<int> badge (cardRc.getX() + pad, cardRc.getY() + PinkXP::ui (8), bh, bh);
    y2k::ui::devicePanel::panel (g, badge, PinkXP::sel, PinkXP::dark);

    g.setFont (PinkXP::getNoteFont (9.5f, juce::Font::bold));
    g.setColour (PinkXP::readableInkOn (PinkXP::sel));
    g.drawText (badgeNum, badge, juce::Justification::centred, false);

    const juce::Rectangle<int> titleRc (badge.getRight() + PinkXP::ui (8), badge.getY(),
                                        cardRc.getRight() - pad - (badge.getRight() + PinkXP::ui (8)), bh);
    g.setFont (PinkXP::getNoteFont (10.5f, juce::Font::bold));
    g.setColour (PinkXP::ink);
    g.drawText (titleText, titleRc, juce::Justification::centredLeft, true);
}

juce::String formatDynamicDemoDuration (double sec)
{
    const double s = juce::jmax (0.1, sec);
    if (std::abs (s - std::round (s)) < 0.05)
        return juce::String (juce::roundToInt (s));
    return juce::String (s, 1);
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

    formatBtns_.push_back ({ VideoExportFormat::landscape16x9, {} });
    formatBtns_.push_back ({ VideoExportFormat::portrait9x16,  {} });
    formatBtns_.push_back ({ VideoExportFormat::square1x1,     {} });

    resBtns_.push_back ({ VideoExportResolution::p1080, {} });
    resBtns_.push_back ({ VideoExportResolution::p2k,   {} });
    resBtns_.push_back ({ VideoExportResolution::p4k,   {} });

    fpsBtns_.push_back ({ 30, {} });
    fpsBtns_.push_back ({ 60, {} });
    fpsBtns_.push_back ({ 120, {} });

    loadPersistedExportSettings();

    statusKind_ = StatusKind::wysiwygHint;
    refreshIdlePreview (false);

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
    cancelAsyncWaveformScan();
    fileChooser_.reset();
    exporter_.cancel();
}

void ExportVideoContent::loadPersistedExportSettings()
{
    if (PinkXP::RememberedFolder::detail::isTestModeActive())
    {
        std::lock_guard<std::mutex> lk (testExportPrefsMutex());
        const auto& st = testExportPrefsState();
        if (st.hasSaved)
        {
            format_     = st.format;
            resolution_ = st.resolution;
            fps_        = sanitizeExportFpsForResolution (st.fps, resolution_);
        }
        return;
    }

    const auto fmtStr = y2k::prefs::getString ("exportVideo_format", {}).trim();
    const auto resStr = y2k::prefs::getString ("exportVideo_resolution", {}).trim();
    const auto fpsStr = y2k::prefs::getString ("exportVideo_fps", {}).trim();
    if (fmtStr.isNotEmpty())
        format_ = clampFormatInt (fmtStr.getIntValue());
    if (resStr.isNotEmpty())
        resolution_ = clampResolutionInt (resStr.getIntValue());
    if (fpsStr.isNotEmpty())
        fps_ = sanitizeExportFpsForResolution (fpsStr.getIntValue(), resolution_);
    else
        fps_ = sanitizeExportFpsForResolution (fps_, resolution_);
}

void ExportVideoContent::persistLastUsedExportSettings() const
{
    if (PinkXP::RememberedFolder::detail::isTestModeActive())
    {
        std::lock_guard<std::mutex> lk (testExportPrefsMutex());
        auto& st      = testExportPrefsState();
        st.hasSaved   = true;
        st.format     = format_;
        st.resolution = resolution_;
        st.fps        = sanitizeExportFpsForResolution (fps_, resolution_);
        return;
    }

    y2k::prefs::setString ("exportVideo_format",     juce::String ((int) format_));
    y2k::prefs::setString ("exportVideo_resolution", juce::String ((int) resolution_));
    y2k::prefs::setString ("exportVideo_fps",        juce::String (sanitizeExportFpsForResolution (fps_, resolution_)));
}

void ExportVideoContent::clearPersistedExportSettingsForTest()
{
    std::lock_guard<std::mutex> lk (testExportPrefsMutex());
    testExportPrefsState() = {};
}

juce::String ExportVideoContent::buildSuggestedExportFilename() const
{
    if (audio_.isValid())
    {
        const juce::String baseName = (audio_.sourceFile != juce::File {})
                                          ? audio_.sourceFile.getFileNameWithoutExtension()
                                          : audio_.displayName;
        if (baseName.trim().isNotEmpty())
            return makeDefaultExportVideoFilenameForTrack (baseName, format_, resolution_, fps_);
    }
    return makeDefaultExportVideoFilename();
}

juce::Point<int> ExportVideoContent::computeRequiredSize() const
{
    const int w = juce::jlimit (840, 1440, PinkXP::ui (960));
    const int h = juce::jlimit (500, 860,  PinkXP::ui (560));
    return { w, h };
}

bool ExportVideoContent::isSourceBackdropTransparent() const noexcept
{
    const auto mode = hasCachedSourceBackdrop_ ? cachedSourceBackdrop_ : PinkXP::getBackdropMode();
    return mode == PinkXP::BackdropMode::transparent
        || mode == PinkXP::BackdropMode::transparentClickThrough;
}

juce::String ExportVideoContent::computeStyleLanguageKey() const
{
    const auto bdMode = hasCachedSourceBackdrop_ ? cachedSourceBackdrop_ : PinkXP::getBackdropMode();
    return y2k::i18n::getCurrentLanguageCode()
         + "|" + juce::String ((int) PinkXP::getCurrentThemeId())
         + "|" + juce::String ((int) PinkXP::getCurrentSkin())
         + "|" + juce::String (PinkXP::getSkinVariant (PinkXP::getCurrentSkin()))
         + "|" + juce::String ((int) bdMode)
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
            return y2k::tr ("Audio loaded (capped to 2 hours max)! Drag trim handles or click Export MP4.");
        case StatusKind::demoLoaded:
        {
            const double dur = audio_.isValid() ? audio_.durationSeconds : 5.0;
            return y2k::tr ("Built-in {0}s Demo Track loaded! Click Export MP4 to test immediately.")
                .replace ("{0}", formatDynamicDemoDuration (dur));
        }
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
    if (! exporter_.isRunning() && callbacks_.queryWorkspaceSnapshot)
    {
        cachedSourceBackdrop_    = callbacks_.queryWorkspaceSnapshot().backdropMode;
        hasCachedSourceBackdrop_ = true;
    }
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
        refreshIdlePreview (false);
}

void ExportVideoContent::refreshIdlePreview (bool requestFreshMilkdrop)
{
    if (exporter_.isRunning())
        return;

    OfflineExportSpec spec;
    if (callbacks_.queryWorkspaceSnapshot)
    {
        auto snap = callbacks_.queryWorkspaceSnapshot();
        cachedSourceBackdrop_     = snap.backdropMode;
        hasCachedSourceBackdrop_  = true;
        spec.layoutXml            = std::move (snap.layoutXml);
        spec.sourceCanvasSize     = snap.canvasSize;
        spec.sourceBackdrop       = snap.backdropMode;
        spec.isPluginHost         = snap.isPluginHost;
        spec.pureMeterMode        = snap.pureMeterMode;
        spec.inputGainDb          = snap.inputGainDb;
        spec.fftSize              = snap.fftSize;
        spec.floatingModules      = std::move (snap.floatingModules);
        spec.hasWinampSnapshot    = snap.hasWinampSnapshot;
        spec.winampSnapshot       = std::move (snap.winampSnapshot);
        spec.liveMilkdropSnapshot = latestLiveMilkdropSnapshot_.isValid()
                                        ? latestLiveMilkdropSnapshot_
                                        : snap.liveMilkdropSnapshot;
    }
    else
    {
        cachedSourceBackdrop_     = PinkXP::getBackdropMode();
        hasCachedSourceBackdrop_  = true;
        spec.sourceBackdrop       = cachedSourceBackdrop_;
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

    const auto inner = previewWellRc_.reduced (PinkXP::ui (8));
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

void ExportVideoContent::cancelAsyncWaveformScan()
{
    waveformScanCancel_.store (true, std::memory_order_release);
    if (waveformScanThread_.joinable())
        waveformScanThread_.join();
    waveformScanRunning_ = false;
    waveformScanPercent_ = 0;
    waveformScanThreadDone_.store (true, std::memory_order_release);
    {
        std::lock_guard<std::mutex> lk (waveformResultMutex_);
        waveformPendingPeaks_.clear();
    }
}

void ExportVideoContent::startAsyncWaveformScan (const juce::File& file, double maxDurationSec)
{
    cancelAsyncWaveformScan();

    ++waveformScanGen_;
    const uint64_t myGen = waveformScanGen_;
    waveformScanCancel_.store (false, std::memory_order_release);
    waveformScanThreadDone_.store (false, std::memory_order_release);
    waveformScanRunning_ = true;
    waveformScanPercent_ = 0;

    juce::Component::SafePointer<ExportVideoContent> safe (this);
    waveformScanThread_ = std::thread ([this, safe, file, maxDurationSec, myGen]()
    {
        std::vector<float> peaks;
        int lastPostedPct = -1;
        const bool ok = scanAudioWaveformPeaks (file, maxDurationSec, peaks, waveformScanCancel_,
            [safe, myGen, &lastPostedPct] (float p01)
            {
                const int pct = juce::jlimit (0, 99, juce::roundToInt (p01 * 100.0f));
                if (pct <= lastPostedPct)
                    return;
                lastPostedPct = pct;
                juce::MessageManager::callAsync ([safe, myGen, pct]()
                {
                    if (auto* self = safe.getComponent())
                    {
                        if (self->waveformScanGen_ == myGen && self->waveformScanRunning_)
                        {
                            const int nextPct = juce::jmax (self->waveformScanPercent_, pct);
                            const bool pctAdvanced = (nextPct != self->waveformScanPercent_);
                            self->waveformScanPercent_ = nextPct;
                            self->repaint (self->waveformRc_);
                            self->flushPendingPeerRepaintIfDue (pctAdvanced);
                        }
                    }
                });
            });

        if (ok && ! waveformScanCancel_.load (std::memory_order_acquire) && ! peaks.empty())
        {
            {
                std::lock_guard<std::mutex> lk (waveformResultMutex_);
                waveformPendingPeaks_ = peaks;
            }
            waveformScanThreadDone_.store (true, std::memory_order_release);

            juce::MessageManager::callAsync ([safe, myGen, movedPeaks = std::move (peaks)]() mutable
            {
                if (auto* self = safe.getComponent())
                {
                    if (self->waveformScanGen_ == myGen)
                    {
                        self->audio_.waveformPeaks = std::move (movedPeaks);
                        self->waveformScanRunning_ = false;
                        self->waveformScanPercent_ = 100;
                        self->repaint (self->waveformRc_);
                        self->flushPendingPeerRepaintIfDue (true);
                    }
                }
            });
        }
        else
        {
            waveformScanThreadDone_.store (true, std::memory_order_release);
            juce::MessageManager::callAsync ([safe, myGen]()
            {
                if (auto* self = safe.getComponent())
                {
                    if (self->waveformScanGen_ == myGen)
                    {
                        self->waveformScanRunning_ = false;
                        self->repaint (self->waveformRc_);
                        self->flushPendingPeerRepaintIfDue (true);
                    }
                }
            });
        }
    });
}

bool ExportVideoContent::waitForWaveformScanForTest (int timeoutMs)
{
    const double t0 = juce::Time::getMillisecondCounterHiRes();
    while (! waveformScanThreadDone_.load (std::memory_order_acquire))
    {
        if (juce::Time::getMillisecondCounterHiRes() - t0 >= (double) juce::jmax (10, timeoutMs))
            return false;
        juce::Thread::sleep (2);
    }

    if (waveformScanThread_.joinable())
        waveformScanThread_.join();

    {
        std::lock_guard<std::mutex> lk (waveformResultMutex_);
        if (! waveformPendingPeaks_.empty() && audio_.waveformPeaks.empty())
            audio_.waveformPeaks = waveformPendingPeaks_;
    }
    waveformScanRunning_ = false;
    waveformScanPercent_ = 100;
    repaint (waveformRc_);
    return ! audio_.waveformPeaks.empty();
}

bool ExportVideoContent::loadAudioFile (const juce::File& file)
{
    if (exporter_.isRunning())
        return false;

    cancelAsyncWaveformScan();

    juce::String err;
    LoadedExportAudio probed;
    if (! probeAudioFileMetadataForExport (file, probed, err) || ! probed.isValid())
    {
        statusIsSuccess_ = false;
        statusIsError_   = true;
        statusKind_      = StatusKind::audioLoadError;
        statusDetail_    = err;
        repaint();
        return false;
    }

    PinkXP::RememberedFolder::set ("audio", file);

    audio_        = std::move (probed);
    trimStartSec_ = 0.0;
    trimEndSec_   = audio_.durationSeconds;
    clampTrimRange (audio_.durationSeconds, trimStartSec_, trimEndSec_);

    visualCompletedOverride_ = false;
    previewCompletedState_   = false;
    statusIsSuccess_         = false;
    statusIsError_           = false;
    statusKind_              = audio_.wasTruncatedToMaxDuration ? StatusKind::audioLoadedTruncated : StatusKind::audioLoaded;
    statusDetail_.clear();

    // Launch cancellable background waveform peak scan (zero UI thread freeze on large MP3/FLAC!)
    startAsyncWaveformScan (file, audio_.durationSeconds);

    refreshIdlePreview (false);
    return true;
}

void ExportVideoContent::loadDemoTrack (double durationSec)
{
    if (exporter_.isRunning())
        return;

    cancelAsyncWaveformScan();

    audio_        = generateBuiltInDemoTrack (durationSec);
    trimStartSec_ = 0.0;
    trimEndSec_   = audio_.durationSeconds;
    visualCompletedOverride_ = false;
    previewCompletedState_   = false;
    statusIsSuccess_         = false;
    statusIsError_           = false;
    statusKind_              = StatusKind::demoLoaded;
    statusDetail_.clear();
    refreshIdlePreview (false);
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

    PinkXP::RememberedFolder::set ("video", destFile);
    persistLastUsedExportSettings();

    OfflineExportSpec spec;
    if (callbacks_.queryWorkspaceSnapshot)
    {
        auto snap = callbacks_.queryWorkspaceSnapshot();
        cachedSourceBackdrop_         = snap.backdropMode;
        hasCachedSourceBackdrop_      = true;
        spec.layoutXml                = std::move (snap.layoutXml);
        spec.sourceCanvasSize         = snap.canvasSize;
        spec.sourceBackdrop           = snap.backdropMode;
        spec.isPluginHost             = snap.isPluginHost;
        spec.pureMeterMode            = snap.pureMeterMode;
        spec.inputGainDb              = snap.inputGainDb;
        spec.fftSize                  = snap.fftSize;
        spec.floatingModules          = std::move (snap.floatingModules);
        spec.hasWinampSnapshot        = snap.hasWinampSnapshot;
        spec.winampSnapshot           = std::move (snap.winampSnapshot);
        spec.milkdropFrameProvider    = std::move (snap.milkdropFrameProvider);
        spec.milkdropAsyncProvider    = std::move (snap.milkdropAsyncProvider);
        spec.onMilkdropExportStarted  = std::move (snap.onMilkdropExportStarted);
        spec.onMilkdropExportFinished = std::move (snap.onMilkdropExportFinished);
    }
    else
    {
        spec.sourceBackdrop = PinkXP::getBackdropMode();
    }

    spec.format         = format_;
    spec.resolution     = resolution_;
    spec.fps            = sanitizeExportFpsForResolution (fps_, resolution_);
    spec.trimStartSec   = trimStartSec_;
    spec.trimEndSec     = trimEndSec_;
    spec.outputFile     = destFile;
    spec.audio          = audio_;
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

    abortConfirmVisible_     = false;
    closeDialogAfterAbort_   = false;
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

    lastPaintedProgressFraction_ = 0.0;
    lastPaintedPercent_          = -1;
    lastPaintedCurrentFrame_     = -1;
    lastPaintedFinalizing_       = false;
    lastPaintedCompleted_        = false;

    repaint();
    flushPendingPeerRepaintIfDue (true);
    startTimer (8);
}

void ExportVideoContent::cancelExport()
{
    abortConfirmVisible_   = false;
    closeDialogAfterAbort_ = false;
    stopTimer();
    if (exporter_.isRunning())
    {
        exporter_.cancel();
        statusIsSuccess_       = false;
        statusIsError_         = false;
        statusKind_            = StatusKind::exportCancelled;
        statusDetail_.clear();
        previewCompletedState_ = false;
        repaint();
        flushPendingPeerRepaintIfDue (true);
    }
    else if (visualProgressOverride_)
    {
        visualProgressOverride_ = false;
        statusIsSuccess_        = false;
        statusIsError_          = false;
        statusKind_             = StatusKind::exportCancelled;
        repaint();
        flushPendingPeerRepaintIfDue (true);
    }
}

void ExportVideoContent::requestAbortExportConfirmation (bool closeDialogAfterAbort)
{
    if (! exporter_.isRunning() && ! visualProgressOverride_)
        return;

    abortConfirmVisible_   = true;
    closeDialogAfterAbort_ = closeDialogAfterAbort_ || closeDialogAfterAbort;
    rebuildAbortOverlayLayout();
    repaint();
    flushPendingPeerRepaintIfDue (true);
}

void ExportVideoContent::confirmAbortExportForTest()
{
    const bool closeAfter = closeDialogAfterAbort_;
    abortConfirmVisible_   = false;
    closeDialogAfterAbort_ = false;
    cancelExport();
    repaint();
    flushPendingPeerRepaintIfDue (true);
    if (closeAfter)
    {
        if (auto cb = callbacks_.onCloseRequested)
            cb();
    }
}

void ExportVideoContent::dismissAbortConfirmForTest()
{
    if (! abortConfirmVisible_)
        return;
    abortConfirmVisible_   = false;
    closeDialogAfterAbort_ = false;
    repaint();
    flushPendingPeerRepaintIfDue (true);
}

void ExportVideoContent::flushPendingPeerRepaintIfDue (bool forceNow)
{
    if (inSynchronousPeerFlush_ || ! isShowing())
        return;

    auto* peer = getPeer();
    if (peer == nullptr)
        return;

    const double nowMs = juce::Time::getMillisecondCounterHiRes();
    if (! forceNow && lastPaintWallMs_ > 0.0 && (nowMs - lastPaintWallMs_) < 33.0)
        return;

   #if JUCE_WINDOWS
    // Ensure SoftwareRenderer (engine 0) is active on Win32 so performAnyPendingRepaintsNow()
    // synchronously dispatches InvalidateRect + WM_PAINT even under heavy QS_POSTMESSAGE traffic
    // (Direct2DRenderer::performAnyPendingRepaintsNow is an empty stub in JUCE 8).
    if (peer->getCurrentRenderingEngine() != 0 && peer->getAvailableRenderingEngines().size() > 1)
        peer->setCurrentRenderingEngine (0);
   #endif

    const juce::ScopedValueSetter<bool> guard (inSynchronousPeerFlush_, true);
    ++synchronousPeerFlushCount_;
    peer->performAnyPendingRepaintsNow();
}

void ExportVideoContent::timerCallback()
{
    // Disarm timer BEFORE running the slice so JUCE's background TimerThread can NEVER
    // queue overlapping QS_POSTMESSAGE timer callbacks while pumpInteractiveSlice() executes.
    stopTimer();

    if (! exporter_.isRunning())
    {
        abortConfirmVisible_   = false;
        closeDialogAfterAbort_ = false;
        repaint();
        flushPendingPeerRepaintIfDue (true);
        return;
    }

    const bool stillRunning = exporter_.pumpInteractiveSlice (11.0);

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
    int breathingGapMs = 0;
    if (stillRunning)
    {
        statusIsSuccess_ = false;
        statusIsError_   = false;
        statusKind_      = prog.finalizing
                               ? StatusKind::exportFinalizing
                               : (prog.usedHardwareEncoder ? StatusKind::exportRunningHw : StatusKind::exportRunningSw);

        const double nowSec  = juce::Time::getMillisecondCounterHiRes() * 0.001;
        const double paintMs = exporter_.getLastInteractivePaintMs();
        const bool recentUi  = (nowSec - lastDialogInteractionSec_) < 0.40;
        breathingGapMs       = juce::jlimit (recentUi ? 18 : 8, 28, juce::roundToInt (paintMs * 0.45) + 8);
    }
    else
    {
        abortConfirmVisible_   = false;
        closeDialogAfterAbort_ = false;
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
            y2k::ach::reportVideoExported();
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

    const int curPct = prog.completed
                           ? 100
                           : (prog.finalizing ? 99 : juce::jlimit (0, 99, juce::roundToInt (prog.fraction * 100.0)));
    const bool forceImmediateFlush = (! stillRunning)
                                  || (static_cast<int> (statusKind_) != lastPaintedStatusKind_)
                                  || (prog.finalizing != lastPaintedFinalizing_)
                                  || (prog.completed != lastPaintedCompleted_)
                                  || (curPct != lastPaintedPercent_);

    repaint();
    flushPendingPeerRepaintIfDue (forceImmediateFlush);

    if (stillRunning && exporter_.isRunning())
        startTimer (juce::jmax (6, breathingGapMs));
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
    else
    {
        abortConfirmVisible_   = false;
        closeDialogAfterAbort_ = false;
    }
    repaint();
}

void ExportVideoContent::setVisualCompletedOverrideForTest (const juce::String& fileName, int totalFrames)
{
    abortConfirmVisible_     = false;
    closeDialogAfterAbort_   = false;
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
    // #10-dialog: Explicit notice when workspace is in Transparent backdrop mode
    if (isSourceBackdropTransparent())
        return y2k::tr ("Transparent backdrop: MP4 has no alpha; composited on dark matte.");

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

void ExportVideoContent::rebuildAbortOverlayLayout()
{
    const auto bounds = getLocalBounds().reduced (PinkXP::ui (16));
    const int cardW = juce::jmin (bounds.getWidth(),  PinkXP::ui (420));
    const int cardH = juce::jmin (bounds.getHeight(), PinkXP::ui (164));
    abortCardRc_ = getLocalBounds().withSizeKeepingCentre (juce::jmax (220, cardW), juce::jmax (120, cardH));

    auto inner = abortCardRc_.reduced (PinkXP::ui (14), PinkXP::ui (12));
    auto btnRow = inner.removeFromBottom (PinkXP::ui (32));
    const int gap = PinkXP::ui (10);
    const int halfW = (btnRow.getWidth() - gap) / 2;
    abortContinueBtnRc_ = { btnRow.getX(), btnRow.getY(), halfW, btnRow.getHeight() };
    abortConfirmBtnRc_  = { btnRow.getX() + halfW + gap, btnRow.getY(), btnRow.getWidth() - halfW - gap, btnRow.getHeight() };
}

void ExportVideoContent::rebuildLayout()
{
    auto area = getLocalBounds().reduced (2);
    if (area.getWidth() < 240 || area.getHeight() < 240)
        return;

    const int titleH = PinkXP::ui (26);
    titleBarRc_ = area.removeFromTop (titleH);
    closeBtnRc_ = PinkXP::computeTitleBarCloseButtonBounds (titleBarRc_);

    const int padX = PinkXP::ui (12);
    const int padY = PinkXP::ui (10);
    const int gapX = PinkXP::ui (10);
    auto body = area.reduced (padX, padY);

    const bool stackedCompact = (body.getWidth() < PinkXP::ui (720));

    auto layoutStep1Inner = [this] (juce::Rectangle<int> cardRc, bool compact)
    {
        auto inner = cardRc.withTrimmedTop (PinkXP::ui (compact ? 30 : 32)).reduced (PinkXP::ui (10), PinkXP::ui (6));
        audioRowRc_ = inner.removeFromTop (PinkXP::ui (compact ? 26 : 28));
        auto aRow = audioRowRc_;
        const int demoW   = PinkXP::ui (compact ? 106 : 114);
        const int browseW = PinkXP::ui (compact ? 94  : 100);
        demoBtnRc_ = aRow.removeFromRight (demoW);
        aRow.removeFromRight (PinkXP::ui (6));
        browseBtnRc_ = aRow.removeFromRight (browseW);

        inner.removeFromTop (PinkXP::ui (6));
        trimBarRc_ = inner.removeFromBottom (PinkXP::ui (compact ? 22 : 24));
        inner.removeFromBottom (PinkXP::ui (5));
        waveformRc_ = inner;

        auto tRow = trimBarRc_;
        const int readoutW = PinkXP::ui (186);
        trimReadoutRc_ = tRow.removeFromRight (juce::jmin (readoutW, tRow.getWidth() / 2));
        tRow.removeFromRight (PinkXP::ui (6));
        trimHintRc_ = tRow;
    };

    auto layoutStep2Inner = [this] (juce::Rectangle<int> cardRc, bool compact)
    {
        auto inner = cardRc.withTrimmedTop (PinkXP::ui (compact ? 30 : 32)).reduced (PinkXP::ui (10), PinkXP::ui (6));
        auto fmtRow = inner.removeFromTop (PinkXP::ui (compact ? 26 : 28));
        const int fGap = PinkXP::ui (6);
        const int fW = (fmtRow.getWidth() - fGap * 2) / 3;
        for (size_t i = 0; i < formatBtns_.size(); ++i)
        {
            const int x = fmtRow.getX() + (int) i * (fW + fGap);
            const int w = (i + 1 == formatBtns_.size()) ? juce::jmax (fW, fmtRow.getRight() - x) : fW;
            formatBtns_[i].bounds = { x, fmtRow.getY(), w, fmtRow.getHeight() };
        }

        inner.removeFromTop (PinkXP::ui (compact ? 6 : 7));
        auto resFpsRow = inner.removeFromTop (PinkXP::ui (26));
        const int bGap = PinkXP::ui (5);
        const int sepGap = PinkXP::ui (14);
        const int avail = resFpsRow.getWidth() - sepGap - bGap * 4;
        const int cellW = juce::jmax (PinkXP::ui (46), avail / 6);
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

        inner.removeFromTop (PinkXP::ui (4));
        framingTipRc_ = inner;
    };

    auto layoutStep3Inner = [this] (juce::Rectangle<int> cardRc, bool compact)
    {
        auto inner = cardRc.withTrimmedTop (PinkXP::ui (compact ? 30 : 32)).reduced (PinkXP::ui (10), PinkXP::ui (compact ? 6 : 8));
        const int footerH = PinkXP::ui (compact ? 32 : 36);
        footerRc_ = inner.removeFromBottom (footerH);
        inner.removeFromBottom (PinkXP::ui (compact ? 6 : 8));

        const int openW = PinkXP::ui (156);
        openFolderBtnRc_ = footerRc_.removeFromRight (juce::jmin (openW, footerRc_.getWidth() * 42 / 100));
        footerRc_.removeFromRight (PinkXP::ui (8));
        exportBtnRc_ = footerRc_;

        progressBarRc_ = inner.removeFromTop (PinkXP::ui (compact ? 22 : 24));
        inner.removeFromTop (PinkXP::ui (compact ? 5 : 6));
        statusStripRc_ = inner;
    };

    auto layoutPreviewInner = [this] (juce::Rectangle<int> cardRc, bool compact)
    {
        auto inner = cardRc.reduced (PinkXP::ui (10), PinkXP::ui (compact ? 6 : 8));
        previewHeaderRc_ = inner.removeFromTop (PinkXP::ui (compact ? 24 : 26));
        const int refW = PinkXP::ui (102);
        refreshPreviewBtnRc_ = previewHeaderRc_.removeFromRight (refW);
        inner.removeFromTop (PinkXP::ui (compact ? 6 : 8));

        previewMetaRc_ = inner.removeFromBottom (PinkXP::ui (compact ? 22 : 26));
        inner.removeFromBottom (PinkXP::ui (compact ? 6 : 8));
        previewWellRc_ = inner;
    };

    if (stackedCompact)
    {
        // Responsive single-column stacked layout for narrower portrait renders (e.g. 560x660)
        const int gapY = PinkXP::ui (8);
        const int s1H  = PinkXP::ui (172);
        const int s2H  = PinkXP::ui (126);
        const int s3H  = PinkXP::ui (130);

        step1CardRc_ = body.removeFromTop (s1H);
        body.removeFromTop (gapY);
        step2CardRc_ = body.removeFromTop (s2H);
        body.removeFromTop (gapY);
        step3CardRc_ = body.removeFromBottom (s3H);
        body.removeFromBottom (gapY);
        previewCardRc_ = body;

        layoutStep1Inner   (step1CardRc_,   true);
        layoutStep2Inner   (step2CardRc_,   true);
        layoutPreviewInner (previewCardRc_, true);
        layoutStep3Inner   (step3CardRc_,   true);
    }
    else
    {
        // Standard 2-Column Y2K Studio Export Console (960x560 @ 100% DPI / 1440x840 @ 150% DPI)
        const int gapY  = PinkXP::ui (10);
        const int leftW = juce::jlimit (PinkXP::ui (460),
                                        juce::jmax (PinkXP::ui (460), body.getWidth() - PinkXP::ui (300) - gapX),
                                        (body.getWidth() - gapX) * 57 / 100);
        auto leftCol  = body.removeFromLeft (leftW);
        body.removeFromLeft (gapX);
        auto rightCol = body;

        step1CardRc_ = leftCol.removeFromTop (PinkXP::ui (196));
        leftCol.removeFromTop (gapY);
        step2CardRc_ = leftCol.removeFromTop (PinkXP::ui (134));
        leftCol.removeFromTop (gapY);
        step3CardRc_ = leftCol;
        previewCardRc_ = rightCol;

        layoutStep1Inner   (step1CardRc_,   false);
        layoutStep2Inner   (step2CardRc_,   false);
        layoutStep3Inner   (step3CardRc_,   false);
        layoutPreviewInner (previewCardRc_, false);
    }

    rebuildAbortOverlayLayout();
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
    lastPaintWallMs_ = juce::Time::getMillisecondCounterHiRes();
    ++paintCount_;

    // Adopt any finished background waveform peaks if message loop hasn't pumped callAsync yet
    if (waveformScanRunning_ && waveformScanThreadDone_.load (std::memory_order_acquire))
    {
        std::lock_guard<std::mutex> lk (waveformResultMutex_);
        if (! waveformPendingPeaks_.empty() && audio_.waveformPeaks.empty())
            audio_.waveformPeaks = waveformPendingPeaks_;
        waveformScanRunning_ = false;
        waveformScanPercent_ = 100;
    }

    const auto bounds = getLocalBounds();
    y2k::ui::devicePanel::panel (g, bounds, PinkXP::face, PinkXP::dark, 2, PinkXP::Millennium::Relief::raised);

    // Title bar
    PinkXP::drawPinkTitleBar (g, titleBarRc_, y2k::tr ("Y2K METER // EXPORT BEAT VISUAL MV (MP4)"), 10.5f);
    g.setColour (PinkXP::titleBarDividerColour());
    g.fillRect (bounds.getX() + 2, titleBarRc_.getBottom(), bounds.getWidth() - 4, 1);

    // Unified theme/skin titlebar close button [x]
    PinkXP::drawTitleBarCloseButton (g, closeBtnRc_, hoveredId_ == "close", pressedId_ == "close");

    const bool busy        = exporter_.isRunning() || visualProgressOverride_;
    const bool isLight     = (PinkXP::content.getPerceivedBrightness() >= 0.50f);
    const auto btnFont     = PinkXP::getNoteFont (10.0f, juce::Font::bold);
    const auto smallFont   = PinkXP::getNoteFont (9.5f,  juce::Font::bold);
    const auto bigFont     = PinkXP::getNoteFont (11.5f, juce::Font::bold);

    // ---- Step 1: Audio & Trim ----
    drawStepCardHeader (g, step1CardRc_, "1", y2k::tr ("Audio Track & Clip Trim (MP3 / WAV / FLAC / M4A / OGG)"));
    {
        const juce::Rectangle<int> dropBox (audioRowRc_.getX(), audioRowRc_.getY(),
                                            juce::jmax (60, browseBtnRc_.getX() - audioRowRc_.getX() - PinkXP::ui (8)),
                                            audioRowRc_.getHeight());
        if (PinkXP::Liquid::enabled())
            PinkXP::Liquid::drawPopupPanel (g, dropBox, fileDragHover_ ? PinkXP::face.interpolatedWith (PinkXP::sel, .22f)
                                                                      : PinkXP::face,
                                             PinkXP::sel, fileDragHover_ ? 2 : 0);
        else
            PinkXP::drawSunken (g, dropBox, fileDragHover_ ? PinkXP::sel.withAlpha (0.22f) : PinkXP::face);
        if (fileDragHover_ && ! PinkXP::Liquid::enabled())
        {
            g.setColour (PinkXP::sel);
            g.drawRect (dropBox, 2);
        }

        const juce::String audioLabel = audio_.isValid()
            ? (audio_.displayName + "  (" + formatTimestamp (audio_.durationSeconds) + ")")
            : y2k::tr ("Drop MP3 / WAV / FLAC / M4A / OGG here, or click 5s Demo ->");
        g.setFont (smallFont);
        g.setColour (PinkXP::readableInkOn (PinkXP::face));
        g.drawText (audioLabel, dropBox.reduced (PinkXP::ui (8), 0), juce::Justification::centredLeft, true);

        drawCraftBtn (g, browseBtnRc_, y2k::tr ("Browse Audio"), btnFont,
                      false, false, false, busy, hoveredId_ == "browse", pressedId_ == "browse");
        drawCraftBtn (g, demoBtnRc_, y2k::tr ("5s Demo Track"), btnFont,
                      audio_.isValid() && audio_.isBuiltInDemo, false, false, busy,
                      hoveredId_ == "demo", pressedId_ == "demo");

        // #02: Theme-adaptive high-contrast (>= 4.5:1) waveform well, unselected ghost bars, and vivid selected trim bars!
        const juce::Colour wfBg = isLight
                                      ? PinkXP::content.interpolatedWith (juce::Colours::white, 0.38f)
                                      : PinkXP::face.interpolatedWith (juce::Colour (0xff0c0912), 0.78f);
        const juce::Colour selBarCol = PinkXP::Craft::readableAccentOn (PinkXP::sel, wfBg, 5.2f);
        const juce::Colour dimBarCol = isLight
                                           ? wfBg.interpolatedWith (PinkXP::ink, 0.22f)
                                           : wfBg.interpolatedWith (juce::Colours::white, 0.20f);
        const juce::Colour centerLineCol = isLight
                                               ? PinkXP::ink.withAlpha (0.14f)
                                               : juce::Colours::white.withAlpha (0.12f);

        PinkXP::drawSunken (g, waveformRc_, wfBg);
        const auto wfInner = waveformRc_.reduced (3);

        if (audio_.isValid() && ! audio_.waveformPeaks.empty())
        {
            const int xStart = secondsToX (trimStartSec_);
            const int xEnd   = secondsToX (trimEndSec_);

            const int spanL = juce::jmax (wfInner.getX(), xStart);
            const int spanR = juce::jmin (wfInner.getRight(), xEnd);
            const juce::Rectangle<int> selSpan (spanL, wfInner.getY(), juce::jmax (2, spanR - spanL), wfInner.getHeight());
            g.setColour (selBarCol.withAlpha (isLight ? 0.10f : 0.16f));
            g.fillRect (selSpan);
            g.setColour (selBarCol.withAlpha (0.45f));
            g.fillRect (selSpan.getX(), selSpan.getY(), selSpan.getWidth(), 1);
            g.fillRect (selSpan.getX(), selSpan.getBottom() - 1, selSpan.getWidth(), 1);

            g.setColour (centerLineCol);
            g.fillRect (wfInner.getX(), wfInner.getCentreY(), wfInner.getWidth(), 1);

            const int numBins = (int) audio_.waveformPeaks.size();
            const float binW  = (float) wfInner.getWidth() / (float) numBins;
            const int midY    = wfInner.getCentreY();
            const int halfH   = juce::jmax (4, wfInner.getHeight() / 2 - 4);

            for (int b = 0; b < numBins; ++b)
            {
                const int bx = wfInner.getX() + juce::roundToInt ((float) b * binW);
                const int bw = juce::jmax (1, juce::roundToInt (binW) - 1);
                const int bh = juce::jmax (2, juce::roundToInt (audio_.waveformPeaks[(size_t) b] * (float) halfH));
                const bool inTrim = (bx >= xStart && bx <= xEnd);
                g.setColour (inTrim ? selBarCol : dimBarCol);
                g.fillRect (bx, midY - bh, bw, bh * 2);
            }

            // Crisp Start & End drag handle bars (high contrast on both light & dark wells)
            const int hW = PinkXP::ui (6);
            const juce::Rectangle<int> leftHandle  (juce::jlimit (wfInner.getX(), wfInner.getRight() - hW, xStart - hW / 2),
                                                    wfInner.getY(), hW, wfInner.getHeight());
            const juce::Rectangle<int> rightHandle (juce::jlimit (wfInner.getX(), wfInner.getRight() - hW, xEnd - hW / 2),
                                                    wfInner.getY(), hW, wfInner.getHeight());
            const juce::Colour handleFill   = isLight ? selBarCol : juce::Colours::white;
            const juce::Colour handleBorder = isLight ? juce::Colours::white : PinkXP::dark;
            const juce::Colour handleGrip   = isLight ? juce::Colours::white : selBarCol;

            g.setColour (handleFill);
            g.fillRect (leftHandle);
            g.fillRect (rightHandle);
            g.setColour (handleBorder);
            g.drawRect (leftHandle, 1);
            g.drawRect (rightHandle, 1);
            if (leftHandle.getHeight() >= 14)
            {
                g.setColour (handleGrip);
                g.fillRect (leftHandle.getCentreX(),  leftHandle.getY() + 4,  1, leftHandle.getHeight() - 8);
                g.fillRect (rightHandle.getCentreX(), rightHandle.getY() + 4, 1, rightHandle.getHeight() - 8);
            }
        }
        else if (audio_.isValid() && waveformScanRunning_)
        {
            // #08: Inline background waveform decoding progress indicator inside waveformRc_
            g.setColour (centerLineCol);
            g.fillRect (wfInner.getX(), wfInner.getCentreY(), wfInner.getWidth(), 1);

            const int barW = juce::jmin (wfInner.getWidth() - PinkXP::ui (24), PinkXP::ui (240));
            const int barH = PinkXP::ui (8);
            const auto barRc = juce::Rectangle<int> (wfInner.getCentreX() - barW / 2,
                                                     wfInner.getCentreY() + PinkXP::ui (6),
                                                     juce::jmax (40, barW), barH);
            g.setColour (dimBarCol.withAlpha (0.45f));
            g.fillRect (barRc);
            const int fillW = juce::roundToInt ((float) barRc.getWidth() * ((float) juce::jlimit (4, 100, waveformScanPercent_) * 0.01f));
            g.setColour (selBarCol);
            g.fillRect (barRc.withWidth (fillW));
            g.setColour (PinkXP::dark);
            g.drawRect (barRc, 1);

            const juce::String scanMsg = y2k::tr ("Decoding waveform... {0}%")
                                             .replace ("{0}", juce::String (juce::jlimit (0, 99, waveformScanPercent_)));
            g.setFont (smallFont);
            g.setColour (PinkXP::readableInkOn (wfBg));
            g.drawText (scanMsg,
                        wfInner.withBottom (barRc.getY() - PinkXP::ui (2)),
                        juce::Justification::centredBottom, true);
        }
        else
        {
            g.setFont (smallFont);
            g.setColour (PinkXP::readableInkOn (wfBg).withAlpha (0.70f));
            g.drawText (y2k::tr ("No audio loaded yet - drag a track here or click 5s Demo Track"),
                        wfInner, juce::Justification::centred, true);
        }

        const double clipLen = audio_.isValid() ? juce::jmax (0.0, trimEndSec_ - trimStartSec_) : 0.0;
        g.setFont (PinkXP::getNoteFont (9.0f, juce::Font::plain));
        g.setColour (PinkXP::ink.withAlpha (0.82f));
        g.drawText (y2k::tr ("Drag waveform handles to trim range (double-click for Full Track)"),
                    trimHintRc_, juce::Justification::centredLeft, true);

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
            drawCraftBtn (g, fb.bounds, formatButtonLabel (fb.fmt, resolution_), fmtFont,
                          fb.fmt == format_, false, false, busy,
                          hoveredId_ == fid, pressedId_ == fid);
        }

        for (size_t i = 0; i < resBtns_.size(); ++i)
        {
            const auto& rb = resBtns_[i];
            const juce::String rid = "res_" + juce::String ((int) rb.res);
            drawCraftBtn (g, rb.bounds, resolutionButtonLabel (rb.res), btnFont,
                          rb.res == resolution_, false, false, busy,
                          hoveredId_ == rid, pressedId_ == rid);
        }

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
            const bool incompatible4k = (resolution_ == VideoExportResolution::p4k && rb.fps > 60);
            const bool fpsDisabled = busy || incompatible4k;
            drawCraftBtn (g, rb.bounds, lbl, btnFont,
                          rb.fps == fps_ && ! incompatible4k, false, false, fpsDisabled,
                          hoveredId_ == rid, pressedId_ == rid);
        }

        // #10-dialog: Highlighted notice badge when workspace backdrop is Transparent
        const bool transparentNotice = isSourceBackdropTransparent();
        if (transparentNotice && ! framingTipRc_.isEmpty())
        {
            const juce::Colour badgeBg = PinkXP::warn.withAlpha (isLight ? 0.22f : 0.18f);
            g.setColour (badgeBg);
            g.fillRect (framingTipRc_);
            g.setColour (PinkXP::warn);
            g.drawRect (framingTipRc_, 1);
            g.setFont (PinkXP::getNoteFont (8.8f, juce::Font::bold));
            g.setColour (PinkXP::ink);
            g.drawText (computeFramingTipText(),
                        framingTipRc_.reduced (PinkXP::ui (6), 0), juce::Justification::centredLeft, true);
        }
        else
        {
            g.setFont (PinkXP::getNoteFont (9.0f, juce::Font::plain));
            g.setColour (PinkXP::ink.withAlpha (0.86f));
            g.drawText (computeFramingTipText(),
                        framingTipRc_, juce::Justification::centredLeft, true);
        }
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

        lastPaintedProgressFraction_ = prog.fraction;
        lastPaintedCurrentFrame_     = prog.currentFrame;
        lastPaintedPercent_          = prog.completed
                                           ? 100
                                           : (prog.finalizing ? 99 : juce::jlimit (0, 99, juce::roundToInt (prog.fraction * 100.0)));
        lastPaintedStatusKind_       = static_cast<int> (statusKind_);
        lastPaintedFinalizing_       = prog.finalizing;
        lastPaintedCompleted_        = prog.completed;

        PinkXP::drawSunken (g, progressBarRc_, PinkXP::face);
        const auto pInner = progressBarRc_.reduced (2);
        const int fillW = juce::roundToInt (prog.fraction * (double) pInner.getWidth());
        if (fillW > 0)
        {
            const auto bar = prog.completed ? PinkXP::ok : PinkXP::sel;
            if (PinkXP::Millennium::enabled())
                PinkXP::Millennium::drawCell (g, pInner.withWidth (fillW), bar, true);
            else
            {
                g.setColour (bar);
                g.fillRect (pInner.withWidth (fillW));
            }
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
        g.setColour (PinkXP::readableInkOn (fillW > pInner.getWidth() / 2 ? (prog.completed ? PinkXP::ok : PinkXP::sel) : PinkXP::face));
        g.drawText (progText, pInner.reduced (PinkXP::ui (6), 0), juce::Justification::centred, true);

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
        y2k::ui::devicePanel::status (g, statusStripRc_, stBg,
                                     statusIsError_ ? PinkXP::danger : statusIsSuccess_ ? PinkXP::ok : PinkXP::shdw);

        g.setFont (PinkXP::getNoteFont (9.5f, (statusIsSuccess_ || statusIsError_) ? juce::Font::bold : juce::Font::plain));
        const auto noticeInk = statusIsError_ ? PinkXP::danger : PinkXP::readableInkOn (PinkXP::face);
        g.setColour (PinkXP::Millennium::enabled()
                         ? PinkXP::Craft::readableAccentOn (noticeInk, PinkXP::face.overlaidWith (stBg), 4.5f)
                         : noticeInk);
        g.drawText (displayStatus, statusStripRc_.reduced (PinkXP::ui (8), 0), juce::Justification::centredLeft, true);

        if (busy)
        {
            drawCraftBtn (g, exportBtnRc_, y2k::tr ("Cancel Export"), bigFont,
                          false, false, true, false, hoveredId_ == "export", pressedId_ == "export");
        }
        else
        {
            drawCraftBtn (g, exportBtnRc_, y2k::tr ("Export MP4"), bigFont,
                          false, true, false, ! audio_.isValid(),
                          hoveredId_ == "export", pressedId_ == "export");
        }

        const bool canOpenFolder = ! busy && (lastExportedFile_.existsAsFile() || visualCompletedOverride_);
        drawCraftBtn (g, openFolderBtnRc_, y2k::tr ("Open Output Folder"), bigFont,
                      false, false, false, ! canOpenFolder,
                      hoveredId_ == "open_folder", pressedId_ == "open_folder");
    }

    // ---- Right Column (or middle stacked card): Real-Time Export Video Preview Pane ----
    if (! previewCardRc_.isEmpty())
    {
        y2k::ui::devicePanel::panel (g, previewCardRc_, PinkXP::content, PinkXP::dark, 2);

        const bool isComplete = ! busy && (previewCompletedState_ || visualCompletedOverride_);
        const juce::Colour badgeBg = busy       ? PinkXP::danger
                                   : isComplete ? PinkXP::ok
                                                : PinkXP::sel;
        const juce::Colour badgeFg = busy && ! PinkXP::Millennium::enabled()
                                       ? juce::Colours::white : PinkXP::readableInkOn (badgeBg);
        const juce::String badgeText = busy
            ? y2k::tr ("LIVE RENDER")
            : (isComplete ? y2k::tr ("COMPLETE") : y2k::tr ("LIVE PREVIEW"));

        auto hdrLeft = previewHeaderRc_.withTrimmedRight (PinkXP::ui (6));
        const int pillW = juce::jlimit (PinkXP::ui (78), PinkXP::ui (114),
                                        juce::jmin (hdrLeft.getWidth() / 2, PinkXP::ui (98)));
        const juce::Rectangle<int> pillRc (hdrLeft.getX(), hdrLeft.getY() + PinkXP::ui (3),
                                           pillW, hdrLeft.getHeight() - PinkXP::ui (6));
        y2k::ui::devicePanel::panel (g, pillRc, badgeBg, PinkXP::dark);

        const int dotSz = PinkXP::ui (5);
        const juce::Rectangle<int> dot (pillRc.getX() + PinkXP::ui (5), pillRc.getCentreY() - dotSz / 2, dotSz, dotSz);
        if (PinkXP::Millennium::enabled())
            PinkXP::Millennium::drawCell (g, dot, badgeFg, true);
        else
        {
            g.setColour (badgeFg);
            g.fillRect (dot);
        }

        g.setColour (badgeFg);
        g.setFont (PinkXP::getNoteFont (8.5f, juce::Font::bold));
        g.drawText (badgeText, pillRc.withTrimmedLeft (PinkXP::ui (14)).withTrimmedRight (PinkXP::ui (4)),
                    juce::Justification::centredLeft, true);

        const juce::Rectangle<int> pTitleRc (pillRc.getRight() + PinkXP::ui (8), hdrLeft.getY(),
                                             juce::jmax (24, hdrLeft.getRight() - (pillRc.getRight() + PinkXP::ui (8))),
                                             hdrLeft.getHeight());
        g.setFont (PinkXP::getNoteFont (10.0f, juce::Font::bold));
        g.setColour (PinkXP::ink);
        g.drawText (y2k::tr ("Live Export Preview"), pTitleRc, juce::Justification::centredLeft, true);

        drawCraftBtn (g, refreshPreviewBtnRc_, y2k::tr ("Refresh Preview"),
                      PinkXP::getNoteFont (9.0f, juce::Font::bold),
                      false, false, false, busy,
                      hoveredId_ == "refresh_preview", pressedId_ == "refresh_preview");

        const juce::Colour monBg   = isLight ? PinkXP::content.interpolatedWith (juce::Colour (0xffe4e4ec), 0.45f)
                                             : juce::Colour (0xff0c0910);
        const juce::Colour monGrid = isLight ? PinkXP::dark.withAlpha (0.09f)
                                             : juce::Colour (0xff1a1424);
        PinkXP::drawSunken (g, previewWellRc_, monBg);
        {
            const auto wellInner = previewWellRc_.reduced (2);
            g.setColour (monGrid);
            for (int gx = wellInner.getX() + 16; gx < wellInner.getRight(); gx += 16)
                g.fillRect (gx, wellInner.getY(), 1, wellInner.getHeight());
            for (int gy = wellInner.getY() + 16; gy < wellInner.getBottom(); gy += 16)
                g.fillRect (wellInner.getX(), gy, wellInner.getWidth(), 1);
        }

        if (previewScaledCache_.isValid() && ! previewDrawRc_.isEmpty())
        {
            g.setColour (isLight ? PinkXP::dark.withAlpha (0.32f) : juce::Colour (0xff040206));
            g.fillRect (previewDrawRc_.translated (4, 4));
            g.setOpacity (1.0f);
            g.drawImageAt (previewScaledCache_, previewDrawRc_.getX(), previewDrawRc_.getY());
            g.setColour (busy ? PinkXP::danger : (isComplete ? PinkXP::ok : PinkXP::sel));
            g.drawRect (previewDrawRc_.expanded (1), 1);
        }
        else
        {
            g.setFont (smallFont);
            g.setColour (PinkXP::readableInkOn (monBg).withAlpha (0.72f));
            g.drawText (y2k::tr ("Click Refresh Preview to render current workspace"),
                        previewWellRc_.reduced (PinkXP::ui (8)), juce::Justification::centred, true);
        }

        PinkXP::drawSunken (g, previewMetaRc_, PinkXP::face);
        const auto res = getFormatResolution (format_, resolution_);
        const juce::String resStr = juce::String (res.x) + "x" + juce::String (res.y) + " @ " + juce::String (fps_) + " fps";
        const double clipTotalSec = audio_.isValid() ? juce::jmax (0.0, trimEndSec_ - trimStartSec_) : 0.0;
        const double curPreviewSec = busy || isComplete ? livePreviewTimeSec_ : 0.0;
        const juce::String tcStr = formatTimestamp (curPreviewSec) + " / " + formatTimestamp (clipTotalSec);

        const auto metaInner = previewMetaRc_.reduced (PinkXP::ui (8), 0);
        g.setFont (PinkXP::getNoteFont (9.0f, juce::Font::bold));
        g.setColour (PinkXP::readableInkOn (PinkXP::face));
        g.drawText (resStr, metaInner, juce::Justification::centredLeft, true);
        g.setColour (busy ? PinkXP::danger
                          : (isComplete ? PinkXP::ok : PinkXP::Craft::readableAccentOn (PinkXP::sel, PinkXP::face, 4.5f)));
        g.drawText (tcStr, metaInner, juce::Justification::centredRight, true);
    }

    // ---- #07: Inline Themed Abort Export Confirmation Overlay (exporter keeps running in background!) ----
    if (abortConfirmVisible_)
    {
        g.setColour (juce::Colour (0xb408060c));
        g.fillRect (bounds.reduced (2));

        g.setColour (juce::Colour (0xd0000000));
        g.fillRect (abortCardRc_.translated (4, 4));

        y2k::ui::devicePanel::panel (g, abortCardRc_, PinkXP::face, PinkXP::dark, 2, PinkXP::Millennium::Relief::raised);

        auto cardInner = abortCardRc_.reduced (2);
        auto hdrRc = cardInner.removeFromTop (PinkXP::ui (24));
        g.setColour (PinkXP::danger);
        g.fillRect (hdrRc);
        g.setColour (PinkXP::dark);
        g.fillRect (hdrRc.getX(), hdrRc.getBottom() - 1, hdrRc.getWidth(), 1);

        g.setFont (PinkXP::getNoteFont (10.0f, juce::Font::bold));
        g.setColour (PinkXP::Millennium::enabled() ? PinkXP::readableInkOn (PinkXP::danger) : juce::Colours::white);
        g.drawText (y2k::tr ("ABORT VIDEO EXPORT?"),
                    hdrRc.reduced (PinkXP::ui (10), 0), juce::Justification::centredLeft, true);

        const auto msgArea = cardInner.withBottom (abortContinueBtnRc_.getY() - PinkXP::ui (8))
                                      .reduced (PinkXP::ui (12), PinkXP::ui (6));
        g.setFont (PinkXP::getNoteFont (9.8f, juce::Font::bold));
        g.setColour (PinkXP::readableInkOn (PinkXP::face));
        g.drawFittedText (y2k::tr ("Export is still running in the background. Abort now and discard the partial MP4?"),
                          msgArea, juce::Justification::centred, 3, 0.92f);

        drawCraftBtn (g, abortContinueBtnRc_, y2k::tr ("Continue Export"), btnFont,
                      false, true, false, false,
                      hoveredId_ == "abort_continue", pressedId_ == "abort_continue");
        drawCraftBtn (g, abortConfirmBtnRc_, y2k::tr ("Abort Export"), btnFont,
                      false, false, true, false,
                      hoveredId_ == "abort_confirm", pressedId_ == "abort_confirm");
    }
}

void ExportVideoContent::mouseMove (const juce::MouseEvent& e)
{
    lastDialogInteractionSec_ = juce::Time::getMillisecondCounterHiRes() * 0.001;
    const auto p = e.getPosition();
    juce::String next;

    if (abortConfirmVisible_)
    {
        if (abortContinueBtnRc_.contains (p))     next = "abort_continue";
        else if (abortConfirmBtnRc_.contains (p)) next = "abort_confirm";
    }
    else if (closeBtnRc_.contains (p))           next = "close";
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
    if (abortConfirmVisible_)
    {
        if (abortContinueBtnRc_.contains (p)) { pressedId_ = "abort_continue"; repaint(); return; }
        if (abortConfirmBtnRc_.contains (p))  { pressedId_ = "abort_confirm";  repaint(); return; }
        if (titleBarRc_.contains (p) && ! closeBtnRc_.contains (p))
        {
            draggingTitleBar_ = true;
            if (onTitleDragStart)
                onTitleDragStart (e);
        }
        return;
    }

    const bool busy = exporter_.isRunning() || visualProgressOverride_;
    if (closeBtnRc_.contains (p))  { pressedId_ = "close";  repaint(); return; }
    if (exportBtnRc_.contains (p)) { pressedId_ = "export"; repaint(); return; }

    if (! busy)
    {
        if (browseBtnRc_.contains (p))         { pressedId_ = "browse";          repaint(); return; }
        if (demoBtnRc_.contains (p))           { pressedId_ = "demo";            repaint(); return; }
        if (openFolderBtnRc_.contains (p)
            && (lastExportedFile_.existsAsFile() || visualCompletedOverride_))
        {
            pressedId_ = "open_folder";
            repaint();
            return;
        }
        if (refreshPreviewBtnRc_.contains (p)) { pressedId_ = "refresh_preview"; repaint(); return; }

        for (size_t i = 0; i < clipBtns_.size(); ++i)
            if (clipBtns_[i].bounds.contains (p)) { pressedId_ = "clip_" + juce::String ((int) i); repaint(); return; }
        for (size_t i = 0; i < formatBtns_.size(); ++i)
            if (formatBtns_[i].bounds.contains (p)) { pressedId_ = "fmt_" + juce::String ((int) i); repaint(); return; }
        for (size_t i = 0; i < resBtns_.size(); ++i)
            if (resBtns_[i].bounds.contains (p)) { pressedId_ = "res_" + juce::String ((int) resBtns_[i].res); repaint(); return; }
        for (size_t i = 0; i < fpsBtns_.size(); ++i)
            if (! (resolution_ == VideoExportResolution::p4k && fpsBtns_[i].fps > 60)
                && fpsBtns_[i].bounds.contains (p))
            {
                pressedId_ = "fps_" + juce::String (fpsBtns_[i].fps);
                repaint();
                return;
            }
    }

    if (waveformRc_.contains (p) && audio_.isValid() && ! exporter_.isRunning())
    {
        const int xS = secondsToX (trimStartSec_);
        const int xE = secondsToX (trimEndSec_);
        const int grabTol = PinkXP::ui (10);
        const double curSpan = trimEndSec_ - trimStartSec_;
        if (curSpan < audio_.durationSeconds - 0.05
            && p.x > xS + grabTol && p.x < xE - grabTol)
        {
            activeTrimDrag_    = DragHandle::span;
            spanDragAnchorSec_ = xToSeconds (p.x);
            spanDragInitStart_ = trimStartSec_;
            spanDragInitLen_   = curSpan;
        }
        else
        {
            activeTrimDrag_ = (std::abs (p.x - xS) <= std::abs (p.x - xE)) ? DragHandle::start : DragHandle::end;
            mouseDrag (e);
        }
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
        {
            trimStartSec_ = juce::jlimit (0.0, juce::jmax (0.0, trimEndSec_ - 0.5), t);
        }
        else if (activeTrimDrag_ == DragHandle::end)
        {
            trimEndSec_   = juce::jlimit (juce::jmin (audio_.durationSeconds, trimStartSec_ + 0.5), audio_.durationSeconds, t);
        }
        else if (activeTrimDrag_ == DragHandle::span)
        {
            const double delta = t - spanDragAnchorSec_;
            const double maxStart = juce::jmax (0.0, audio_.durationSeconds - spanDragInitLen_);
            trimStartSec_ = juce::jlimit (0.0, maxStart, spanDragInitStart_ + delta);
            trimEndSec_   = juce::jmin (audio_.durationSeconds, trimStartSec_ + spanDragInitLen_);
        }
        repaint();
        return;
    }

    if (draggingTitleBar_ && onTitleDragMove)
        onTitleDragMove (e);
}

void ExportVideoContent::mouseDoubleClick (const juce::MouseEvent& e)
{
    if (! abortConfirmVisible_ && waveformRc_.contains (e.getPosition()) && audio_.isValid() && ! exporter_.isRunning())
    {
        applyQuickClipDuration (0.0);
    }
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
    if (abortConfirmVisible_)
    {
        if (id == "abort_continue" && abortContinueBtnRc_.contains (p))
            dismissAbortConfirmForTest();
        else if (id == "abort_confirm" && abortConfirmBtnRc_.contains (p))
            confirmAbortExportForTest();
        return;
    }

    if (id == "close" && closeBtnRc_.contains (p))
    {
        if (exporter_.isRunning() || visualProgressOverride_)
        {
            requestAbortExportConfirmation (true);
            return;
        }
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
        if (exporter_.isRunning() || visualProgressOverride_)
            requestAbortExportConfirmation (false);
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
    {
        if (id == ("fmt_" + juce::String ((int) i)) && formatBtns_[i].bounds.contains (p))
        {
            setFormat (formatBtns_[i].fmt);
            persistLastUsedExportSettings();
            return;
        }
    }

    for (size_t i = 0; i < resBtns_.size(); ++i)
    {
        if (id == ("res_" + juce::String ((int) resBtns_[i].res)) && resBtns_[i].bounds.contains (p))
        {
            setResolution (resBtns_[i].res);
            persistLastUsedExportSettings();
            return;
        }
    }

    for (size_t i = 0; i < fpsBtns_.size(); ++i)
    {
        if (id == ("fps_" + juce::String (fpsBtns_[i].fps)) && fpsBtns_[i].bounds.contains (p))
        {
            if (! (resolution_ == VideoExportResolution::p4k && fpsBtns_[i].fps > 60))
            {
                setFps (fpsBtns_[i].fps);
                persistLastUsedExportSettings();
            }
            return;
        }
    }
}

bool ExportVideoContent::keyPressed (const juce::KeyPress& key)
{
    if (key == juce::KeyPress::escapeKey)
    {
        if (abortConfirmVisible_)
        {
            dismissAbortConfirmForTest();
            return true;
        }
        if (exporter_.isRunning() || visualProgressOverride_)
        {
            requestAbortExportConfirmation (false);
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
    if (hoveredId_ == "abort_continue")
        return y2k::help::make (y2k::tr ("Continue Export"), y2k::tr ("Dismiss this prompt and keep rendering your MP4 video in the background."));
    if (hoveredId_ == "abort_confirm")
        return y2k::help::make (y2k::tr ("Abort Export"), y2k::tr ("Stop exporting immediately and clean up the temporary .y2kpart file."));
    if (hoveredId_ == "browse")
       #if JUCE_MAC
        return y2k::help::make (y2k::tr ("Browse Audio"), y2k::tr ("Pick a local MP3, WAV, FLAC, M4A, OGG, AAC, AIFF, or CAF audio file to drive the video export."));
       #else
        return y2k::help::make (y2k::tr ("Browse Audio"), y2k::tr ("Pick a local MP3, WAV, FLAC, M4A, OGG, AAC, WMA, AIFF, or OPUS audio file to drive the video export."));
       #endif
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
        if (y2k::audio_formats::isSupportedAudioPath (f))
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
        if (y2k::audio_formats::isSupportedAudioPath (f))
        {
            loadAudioFile (juce::File (f));
            break;
        }
    }
    repaint();
}

void ExportVideoContent::openAudioFileChooser()
{
    auto fallbackDir = juce::File::getSpecialLocation (juce::File::userMusicDirectory);
    if (! fallbackDir.isDirectory())
        fallbackDir = juce::File::getSpecialLocation (juce::File::userDesktopDirectory);

    const auto startDir = PinkXP::RememberedFolder::get ("audio", fallbackDir);

    fileChooser_ = std::make_unique<juce::FileChooser> (
       #if JUCE_MAC
        y2k::tr ("Select Audio Track (MP3 / WAV / FLAC / M4A / OGG / AAC / AIFF)"),
       #else
        y2k::tr ("Select Audio Track (MP3 / WAV / FLAC / M4A / OGG / AAC / WMA / OPUS)"),
       #endif
        startDir,
        y2k::audio_formats::getAudioFileWildcard());

    juce::Component::SafePointer<ExportVideoContent> safe (this);
    const int flags = juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles;
    fileChooser_->launchAsync (flags, [safe] (const juce::FileChooser& chooser)
    {
        auto* self = safe.getComponent();
        if (self == nullptr)
            return;
        const auto res = chooser.getResult();
        if (res.existsAsFile())
        {
            PinkXP::RememberedFolder::set ("audio", res);
            // Defer out of macOS NSOpenPanel completion handler so panel teardown never collides with offscreen preview setup.
            juce::MessageManager::callAsync ([safe, res]()
            {
                if (auto* s = safe.getComponent())
                    s->loadAudioFile (res);
            });
        }
    });
}

void ExportVideoContent::openExportSaveChooser()
{
    auto fallbackDir = juce::File::getSpecialLocation (juce::File::userMoviesDirectory);
    if (! fallbackDir.isDirectory())
        fallbackDir = juce::File::getSpecialLocation (juce::File::userDesktopDirectory);

    const auto startDir    = PinkXP::RememberedFolder::get ("video", fallbackDir);
    const auto defaultFile = startDir.getChildFile (buildSuggestedExportFilename());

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
        PinkXP::RememberedFolder::set ("video", dest);
        // Defer out of macOS NSSavePanel completion handler so panel teardown finishes cleanly
        // before OfflineVideoExporter creates its offscreen workspace and opens AVAssetWriter.
        juce::MessageManager::callAsync ([safe, dest]()
        {
            if (auto* s = safe.getComponent())
                s->startExportToFile (dest);
        });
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
    setAlwaysOnTop (true);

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
    // #07: Intercept OS / window close while export is actively running — show inline confirmation overlay!
    if (content_ != nullptr && content_->isExportRunning())
    {
        content_->requestAbortExportConfirmation (true);
        return;
    }

    if (content_ != nullptr)
        content_->cancelExport();
    if (auto cb = onCloseRequested_)
        cb();
}

void ExportVideoDialog::recenterInAnchorDisplay (juce::Rectangle<int> anchor)
{
    const int reqW = (content_ != nullptr) ? content_->computeRequiredSize().x : getWidth();
    const int reqH = (content_ != nullptr) ? content_->computeRequiredSize().y : getHeight();
    const auto targetMon = y2k::ui::popup_guard::placeTopLevelWindowOnSingleMonitor (
        *this,
        juce::jmax (320, reqW),
        juce::jmax (240, reqH),
        anchor,
        nullptr,
        true /*centerAroundAnchor*/,
        12);
    y2k::ui::popup_guard::finalizeTopLevelPopupPlacement (*this, targetMon, false, 10);
}

// ============================================================================
// VideoExportBusyShield (Full-window gray-out & input-lock overlay during export)
// ============================================================================
VideoExportBusyShield::VideoExportBusyShield (std::function<void()> onClickedBringDialogToFront)
    : onClicked_ (std::move (onClickedBringDialogToFront))
{
    setOpaque (false);
    setInterceptsMouseClicks (true, true);
    setWantsKeyboardFocus (false);
    getProperties().set ("toy.optOut", true);
}

void VideoExportBusyShield::paint (juce::Graphics& g)
{
    const auto bounds = getLocalBounds();
    if (bounds.isEmpty())
        return;

    g.setColour (juce::Colour (0xb808060c));
    g.fillRect (bounds);

    const int availW = bounds.getWidth()  - PinkXP::ui (24);
    const int availH = bounds.getHeight() - PinkXP::ui (16);
    if (availW < 110 || availH < 40)
        return;

    const bool compact = (availH < PinkXP::ui (96) || availW < PinkXP::ui (280));
    const int cardW    = juce::jmin (availW, compact ? PinkXP::ui (260) : PinkXP::ui (388));
    const int cardH    = juce::jmin (availH, compact ? PinkXP::ui (58)  : PinkXP::ui (108));
    const auto card    = bounds.withSizeKeepingCentre (cardW, cardH);

    g.setColour (juce::Colour (0xd0000000));
    g.fillRect (card.translated (3, 3));

    y2k::ui::devicePanel::panel (g, card, PinkXP::face, PinkXP::dark, 2, PinkXP::Millennium::Relief::raised);

    auto inner = card.reduced (2);

    const int hdrH = compact ? PinkXP::ui (18) : PinkXP::ui (22);
    auto hdrRc = inner.removeFromTop (hdrH);
    const bool device = PinkXP::Millennium::enabled();
    if (device)
        PinkXP::Millennium::drawBand (g, hdrRc, false, hdrRc.getWidth());
    else
    {
        g.setColour (PinkXP::sel);
        g.fillRect (hdrRc);
        g.setColour (PinkXP::dark);
        g.fillRect (hdrRc.getX(), hdrRc.getBottom() - 1, hdrRc.getWidth(), 1);
    }

    const int icX = hdrRc.getX() + PinkXP::ui (6);
    const int icY = hdrRc.getCentreY() - 5;
    const auto hdrInk = device ? PinkXP::Millennium::titleInk() : PinkXP::readableInkOn (PinkXP::sel);
    g.setColour (hdrInk);
    g.fillRect (icX + 2, icY,     6, 2);
    g.fillRect (icX + 2, icY + 2, 2, 2);
    g.fillRect (icX + 6, icY + 2, 2, 2);
    g.fillRect (icX,     icY + 4, 10, 6);
    g.setColour (device ? PinkXP::Millennium::titleBase() : PinkXP::sel);
    g.fillRect (icX + 4, icY + 6, 2, 2);

    g.setColour (hdrInk);
    g.setFont (PinkXP::getNoteFont (compact ? 9.5f : 10.5f, juce::Font::bold));
    g.drawText (y2k::tr ("EXPORT LOCK"),
                hdrRc.withTrimmedLeft (PinkXP::ui (22)).withTrimmedRight (PinkXP::ui (6)),
                juce::Justification::centredLeft, true);

    auto body = inner.reduced (PinkXP::ui (10), compact ? PinkXP::ui (3) : PinkXP::ui (6));
    const int titleH = compact ? body.getHeight() : juce::jmax (PinkXP::ui (22), body.getHeight() * 46 / 100);
    const auto titleRc = body.removeFromTop (titleH);

    g.setColour (PinkXP::readableInkOn (PinkXP::face));
    g.setFont (PinkXP::getNoteFont (compact ? 11.0f : 13.0f, juce::Font::bold));
    g.drawText (y2k::tr ("Exporting video... Workspace locked"),
                titleRc, juce::Justification::centred, true);

    if (! compact && body.getHeight() >= PinkXP::ui (16))
    {
        g.setColour (PinkXP::readableInkOn (PinkXP::face).withAlpha (0.84f));
        g.setFont (PinkXP::getNoteFont (10.2f, juce::Font::plain));
        g.drawFittedText (y2k::tr ("View progress or cancel in the Export Video window (click to focus)"),
                          body, juce::Justification::centred, 2, 0.90f);
    }
}

void VideoExportBusyShield::mouseDown (const juce::MouseEvent&)
{
    if (onClicked_)
        onClicked_();
}

void VideoExportBusyShield::mouseUp (const juce::MouseEvent&) {}
void VideoExportBusyShield::mouseDrag (const juce::MouseEvent&) {}
void VideoExportBusyShield::mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) {}

} // namespace y2k::video_export
