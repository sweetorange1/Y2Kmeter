#include "source/ui/modules/ExclusiveFaces.h"
#include "source/ui/LiquidGlass.h"
#include "source/ui/Paper.h"
#include "source/ui/modules/RecorderModule.h"
#include "source/i18n/Localisation.h"
#include "source/ui/PinkXPStyle.h"
#include "source/ui/MillenniumGlyphs.h"
#include "source/ui/SkinCraft.h"
#include "source/ui/HoverHelp.h"
#include "source/ui/toys/ToyKit.h"

#include <cmath>

#include "RecorderDisplay.inl"

namespace
{
constexpr int kTimerHz = 30;
constexpr double kReleaseMs = 185.0;

juce::CriticalSection& getExportMvHandlerLock()
{
    static juce::CriticalSection lock;
    return lock;
}

std::function<void (juce::Component*, const juce::File&)>& getGlobalExportMvHandlerRef()
{
    static std::function<void (juce::Component*, const juce::File&)> handler;
    return handler;
}

const char* formatBadgeText (AudioRecorder::OutputFormat fmt) noexcept
{
    switch (fmt)
    {
        case AudioRecorder::OutputFormat::wav16Bit:   return "16B WAV";
        case AudioRecorder::OutputFormat::flac24Bit:  return "24B FLAC";
        case AudioRecorder::OutputFormat::wav32Float: return "32F WAV";
    }
    return "32F WAV";
}

// HH:MM:SS
juce::String formatElapsed (double seconds)
{
    const auto total = (juce::int64) juce::jmax (0.0, seconds);
    const int h = (int) (total / 3600);
    const int m = (int) ((total / 60) % 60);
    const int s = (int) (total % 60);

    return juce::String::formatted ("%02d:%02d:%02d", h, m, s);
}
} // namespace

void RecorderModule::setGlobalExportMvHandler (
    std::function<void (juce::Component* sourceModule, const juce::File& savedAudioFile)> handler)
{
    const juce::ScopedLock sl (getExportMvHandlerLock());
    getGlobalExportMvHandlerRef() = std::move (handler);
}

juce::File RecorderModule::getLastSavedAudioFileForTest() const noexcept
{
    return lastSavedAudioFile_;
}

void RecorderModule::setLastSavedAudioFileForTest (const juce::File& f)
{
    lastSavedAudioFile_       = f;
    hasTestSavedFileOverride_ = (f != juce::File());
    syncFooterActionButtons();
    layoutContent (getContentBounds());
    repaint();
}

void RecorderModule::setOutputFormat (AudioRecorder::OutputFormat fmt)
{
    if (recorder.getOutputFormat() == fmt)
        return;

    recorder.setOutputFormat (fmt, true);
    refreshControlPanel();
    if (onParamChangedByUser)
        onParamChangedByUser (*this);
    repaint();
}

// ==========================================================
// 构造 / 析构
// ==========================================================
RecorderModule::RecorderModule (AnalyserHub& hub)
    : ModulePanel (ModuleType::recorder),
      recorder (hub.getRecorder())
{
    setMinSize (160, 170);
    setDefaultSize (300, 228);
    setControlPanelEnabled (true);

    // ---- 拖动条：1–60 s ----
    //   秒数随保存按钮一起显示，回溯波形同步高亮实际可保存的部分。
    durationSlider.setSliderStyle (juce::Slider::LinearHorizontal);
    durationSlider.setTextBoxStyle (juce::Slider::NoTextBox, true, 0, 0);
    durationSlider.setRange (1.0, AudioRecorder::maxHistorySeconds, 1.0);
    durationSlider.setValue (selectedSeconds, juce::dontSendNotification);
    durationSlider.setNumDecimalPlacesToDisplay (0);
    durationSlider.setDoubleClickReturnValue (true, 10.0);

    durationSlider.onValueChange = [this]
    {
        selectedSeconds = durationSlider.getValue();
        updateButtonText();
        repaint();          // Update the highlighted audio range too.
    };

    durationSlider.setTooltip (y2k::help::make ("Clip length",
        "How many seconds SAVE LAST grabs from the rolling 60 s buffer (1 - 60 s). "
        "Double-click for 10 s."));

    addAndMakeVisible (durationSlider);

    // ---- 导出按钮 ----
    saveButton.setButtonText ("SAVE LAST 10 s");
    saveButton.setTooltip (y2k::help::make ("Save last N seconds",
        "Missed a great moment? Y2Kmeter always keeps the last 60 s of input in memory. "
        "Click to write the last N seconds to an audio file (before gain)."));
    saveButton.onClick = [this] { saveNow(); };
    addAndMakeVisible (saveButton);

    // ---- 保存后快捷操作按钮：打开文件夹 / 导出 MV (#13) ----
    openFolderButton.setButtonText ("Open Folder");
    openFolderButton.setWantsKeyboardFocus (false);
    openFolderButton.setMouseClickGrabsKeyboardFocus (false);
    openFolderButton.setTooltip (y2k::help::make ("Open Folder",
        "Reveal the most recently saved audio recording in your file manager."));
    openFolderButton.onClick = [this] { openSavedAudioFolder(); };
    addChildComponent (openFolderButton);

    exportMvButton.setButtonText ("Export MV");
    exportMvButton.setWantsKeyboardFocus (false);
    exportMvButton.setMouseClickGrabsKeyboardFocus (false);
    exportMvButton.setTooltip (y2k::help::make ("Export MV",
        "Open Export Video with the most recently saved recording preloaded."));
    exportMvButton.onClick = [this] { triggerExportMv(); };
    addChildComponent (exportMvButton);

    lastObservedRecorderFile_ = recorder.getLastSavedFile();
    if (lastObservedRecorderFile_.existsAsFile())
        lastSavedAudioFile_ = lastObservedRecorderFile_;
    syncFooterActionButtons();

    recorder.tryReadMonitor (monitor);
    meterLive = monitor.frames > 0 && juce::Time::getMillisecondCounter() - monitor.updatedMs < 350u;
    startTimerHz (kTimerHz);
    syncChildChromeVisibility();
    y2k::ui::setGlSafeImageCache (*this, true);

    themeSubToken = PinkXP::subscribeThemeChanged ([this]()
    {
        layoutContent (getContentBounds());
        if (auto* cache = getCachedComponentImage())
            cache->invalidateAll();
        repaint();
    });

    chromaRevealToken = PinkXP::subscribeChromaRevealChanged ([this] (juce::Component* prev, juce::Component* next)
    {
        if (prev == this || next == this || next == nullptr)
        {
            syncChildChromeVisibility();
            if (auto* cache = getCachedComponentImage())
                cache->invalidateAll();
            repaint();
            if (! isOpaque())
                if (auto* parent = getParentComponent())
                    parent->repaint (getBoundsInParent());
        }
    });
}

RecorderModule::~RecorderModule()
{
    if (chromaRevealToken >= 0)
    {
        PinkXP::unsubscribeChromaRevealChanged (chromaRevealToken);
        chromaRevealToken = -1;
    }

    if (themeSubToken >= 0)
    {
        PinkXP::unsubscribeThemeChanged (themeSubToken);
        themeSubToken = -1;
    }

    stopTimer();
}

void RecorderModule::onMeterOnlyModeChanged (bool)
{
    syncFooterActionButtons();
    syncChildChromeVisibility();
}

void RecorderModule::syncChildChromeVisibility()
{
    const bool hideChildren = isMeterOnlyMode() || PinkXP::shouldHideModuleChrome (*this);
    const float alpha = hideChildren ? 0.0f : 1.0f;
    if (std::abs (durationSlider.getAlpha() - alpha) > 0.001f)
        durationSlider.setAlpha (alpha);
    if (std::abs (saveButton.getAlpha() - alpha) > 0.001f)
        saveButton.setAlpha (alpha);
    if (std::abs (openFolderButton.getAlpha() - alpha) > 0.001f)
        openFolderButton.setAlpha (alpha);
    if (std::abs (exportMvButton.getAlpha() - alpha) > 0.001f)
        exportMvButton.setAlpha (alpha);
    durationSlider.setInterceptsMouseClicks (! hideChildren, ! hideChildren);
    saveButton.setInterceptsMouseClicks (! hideChildren, ! hideChildren);
    openFolderButton.setInterceptsMouseClicks (! hideChildren, ! hideChildren);
    exportMvButton.setInterceptsMouseClicks (! hideChildren, ! hideChildren);
}

bool RecorderModule::hasSavedAudioActions() const noexcept
{
    if (hasTestSavedFileOverride_)
        return lastSavedAudioFile_ != juce::File();
    return lastSavedAudioFile_.existsAsFile();
}

bool RecorderModule::syncSavedFileFromRecorder()
{
    if (hasTestSavedFileOverride_)
        return false;

    const auto recSaved = recorder.getLastSavedFile();
    if (recSaved == lastObservedRecorderFile_)
        return false;

    lastObservedRecorderFile_ = recSaved;
    if (recSaved.existsAsFile())
    {
        lastSavedAudioFile_ = recSaved;
        syncFooterActionButtons();
        layoutContent (getContentBounds());
        return true;
    }
    return false;
}

void RecorderModule::setExportMvEnabled (bool enabled)
{
    if (exportMvEnabled_ == enabled)
        return;
    exportMvEnabled_ = enabled;
    syncFooterActionButtons();
    layoutContent (getContentBounds());
    repaint();
}

void RecorderModule::syncFooterActionButtons()
{
    const bool showActions  = ! isMeterOnlyMode() && hasSavedAudioActions();
    const bool showExportMv = showActions && exportMvEnabled_;
    if (openFolderButton.isVisible() != showActions)
        openFolderButton.setVisible (showActions);
    if (exportMvButton.isVisible() != showExportMv)
        exportMvButton.setVisible (showExportMv);

    if (showActions && lastSavedAudioFile_ != juce::File())
    {
        const auto fn = lastSavedAudioFile_.getFileName();
        openFolderButton.setTooltip (y2k::help::make ("Open Folder",
            y2k::trf ("SAVED: {0}", fn)));
        if (showExportMv)
            exportMvButton.setTooltip (y2k::help::make ("Export MV",
                y2k::trf ("SAVED: {0}", fn)));
    }
}

void RecorderModule::openSavedAudioFolder()
{
    if (! hasSavedAudioActions() || AudioRecorder::isTestModeActive())
        return;

    if (lastSavedAudioFile_.existsAsFile())
        lastSavedAudioFile_.revealToUser();
    else if (lastSavedAudioFile_.getParentDirectory().exists())
        AudioRecorder::openDirectory (lastSavedAudioFile_.getParentDirectory());
}

void RecorderModule::triggerExportMv()
{
    if (! exportMvEnabled_ || ! hasSavedAudioActions())
        return;

    std::function<void (juce::Component*, const juce::File&)> handlerCopy;
    {
        const juce::ScopedLock sl (getExportMvHandlerLock());
        handlerCopy = getGlobalExportMvHandlerRef();
    }
    if (handlerCopy)
        handlerCopy (this, lastSavedAudioFile_);
}

void RecorderModule::showFormatPopupMenu (juce::Rectangle<int> anchorLocal)
{
    juce::PopupMenu menu;
    menu.setLookAndFeel (&getPinkXPLookAndFeel());
    const auto cur = recorder.getOutputFormat();
    menu.addSectionHeader (y2k::tr ("Recording Format"));
    menu.addItem (1, y2k::tr ("16-bit WAV"),       true, cur == AudioRecorder::OutputFormat::wav16Bit);
    menu.addItem (2, y2k::tr ("24-bit FLAC"),      true, cur == AudioRecorder::OutputFormat::flac24Bit);
    menu.addItem (3, y2k::tr ("32-bit Float WAV"), true, cur == AudioRecorder::OutputFormat::wav32Float);

    auto opts = juce::PopupMenu::Options().withTargetComponent (this);
    if (! anchorLocal.isEmpty())
        opts = opts.withTargetScreenArea (localAreaToGlobal (anchorLocal));
    opts = PinkXP::withFullScreenMenuArea (opts, *this);

    juce::Component::SafePointer<RecorderModule> safeThis (this);
    menu.showMenuAsync (opts, [safeThis] (int result)
    {
        auto* self = safeThis.getComponent();
        if (self == nullptr || result <= 0)
            return;

        if (result == 1)      self->setOutputFormat (AudioRecorder::OutputFormat::wav16Bit);
        else if (result == 2) self->setOutputFormat (AudioRecorder::OutputFormat::flac24Bit);
        else if (result == 3) self->setOutputFormat (AudioRecorder::OutputFormat::wav32Float);
    });
}

juce::ValueTree RecorderModule::saveModuleSpecificState() const
{
    const auto fmt = recorder.getOutputFormat();
    // In-place undo skips modules with no state node. Keep the default face
    // explicit so undoing the first face change also restores the waveform.
    juce::ValueTree s ("state");
    s.setProperty ("recorderDisplay", (int) display, nullptr);
    if (fmt != AudioRecorder::OutputFormat::wav32Float)
        s.setProperty ("outputFormat", (int) fmt, nullptr);
    return s;
}

void RecorderModule::restoreModuleSpecificState (const juce::ValueTree& state)
{
    // Legacy layouts and Workshop packages predate the face selector.
    draggingLookback = lookbackHovered = false;
    const int face = (int) state.getProperty ("recorderDisplay", 0);
    display = face >= 0 && face <= (int) Display::needles ? (Display) face : Display::history;
    if (state.isValid() && state.hasProperty ("outputFormat"))
    {
        const int raw = (int) state.getProperty ("outputFormat",
                                                 (int) AudioRecorder::OutputFormat::wav32Float);
        recorder.setOutputFormat ((AudioRecorder::OutputFormat) raw, false);
    }
    refreshControlPanel();
    repaint();
}

void RecorderModule::buildParamDefs (std::vector<ParamDef>& out) const
{
    out.push_back (ParamDef::choice ("recorderDisplay", "Recorder Display",
        { "History Waveform", "Digital Levels", "Cassette Deck", "Twin VU Meters" },
        "Choose the display for this recorder. Changing the display keeps the current take and buffer.")
        .in ("Recording"));
    out.push_back (ParamDef::choice ("outputFormat", "Recording Format",
        { "16-bit WAV", "24-bit FLAC", "32-bit Float WAV" },
        "Choose the audio file format for both manual REC takes and SAVE LAST clips.")
        .in ("Recording"));
}

double RecorderModule::getParamValue (const juce::String& id) const
{
    if (id == "recorderDisplay") return (int) display;
    if (id == "outputFormat")
        return (double) (int) recorder.getOutputFormat();
    return 0.0;
}

void RecorderModule::setParamValue (const juce::String& id, double v)
{
    if (id == "recorderDisplay")
    {
        const auto next = (Display) juce::jlimit (0, (int) Display::needles, juce::roundToInt (v));
        if (next == display) return;
        draggingLookback = lookbackHovered = false;
        display = next;
        refreshControlPanel();
        if (onParamChangedByUser) onParamChangedByUser (*this);
        repaint();
        return;
    }
    if (id == "outputFormat")
    {
        const int idx = juce::jlimit (0, 2, juce::roundToInt (v));
        setOutputFormat ((AudioRecorder::OutputFormat)idx);
    }
}

// ==========================================================
// 布局
// ==========================================================
RecorderModule::Rects RecorderModule::computeRects (juce::Rectangle<int> contentBounds) const
{
    using namespace juce;
    Rects r;
    const bool pure = isMeterOnlyMode ();
    const int w = contentBounds.getWidth (), h = contentBounds.getHeight ();
    if (w < 4 || h < 4) return r;
    // Reserve the file action row up front. Saving the first take must never
    // move the key under a held mouse or resize the history display.
    const float density = jmin (PinkXP::uiScale (), w / 205.f, h / (pure ? 80.f : 174.f));
    const auto u = [density] (int n) { return jmax (1, roundToInt (n * density)); };
    auto area = contentBounds.reduced (u (8), u (6));
    if (area.isEmpty ()) return r;
    if (!pure)
    {
        r.footer = area.removeFromBottom (u (20));
        auto buttons = r.footer;
        if (exportMvEnabled_)
        {
            r.openFolderBtn = buttons.removeFromLeft (jmax (0, (buttons.getWidth () - u (5)) / 2));
            buttons.removeFromLeft (u (5));
            r.exportMvBtn = buttons;
        }
        else
            r.openFolderBtn = buttons;
        if (area.getHeight () >= u (200))
        {
            r.savedCaption = area.removeFromBottom (u (15));
        }
        area.removeFromBottom (u (4));
        auto controls = area.removeFromBottom (u (25));
        const int ww = controls.getWidth ();
        const int saveW = jmin (jmax (u (124), ww * 36 / 100), ww * 61 / 100);
        r.button = controls.removeFromRight (saveW);
        controls.removeFromRight (u (5));
        if (controls.getWidth () >= u (113)) r.lengthLabel = controls.removeFromLeft (u (42));
        r.slider = controls;
        area.removeFromBottom (u (4));
    }
    r.transport = area.removeFromBottom (u (48));
    area.removeFromBottom (u (4));
    r.instrument = area;
    auto strip = r.transport;
    if (strip.isEmpty ()) return r;
    const int size = jmin (u (44), strip.getHeight (), jmax (1, strip.getWidth () / 4));
    r.dot = strip.removeFromRight (size).withSizeKeepingCentre (size, size);
    strip.removeFromRight (u (7));
    auto digits = strip.removeFromLeft (jmin (u (110), strip.getWidth () * 56 / 100));
    r.time = digits.withSizeKeepingCentre (digits.getWidth (), jmin (digits.getHeight (), u (24)));
    strip.removeFromLeft (jmin (u (10), strip.getWidth () / 9));
    auto info = strip.withWidth (jmin (strip.getWidth (), u (90)));
    r.status = info.withHeight (u (20)).withCentre ({info.getCentreX (), strip.getCentreY () - u (10)});
    if (!pure)
        r.formatChip = info.withY (strip.getCentreY () + u (1)).withHeight (u (18));
    else
        r.status = r.status.withCentre (info.getCentre ());
    return r;
}

RecorderModule::FaceLayout RecorderModule::faceLayout (juce::Rectangle<int> instrument) const
{
    using namespace juce;
    FaceLayout f;
    const float w = float (instrument.getWidth ()), h = float (instrument.getHeight ());
    if (w < 16 || h < 10) return f;

    // Keep the drawing and the pointer in the same design space, including
    // the margins on wide, tall or scaled instruments.
    if (activeDisplay() == Display::cassette || activeDisplay() == Display::needles)
    {
        f.scale = jmin (w / 266.f, h / 82.f);
        f.design = {roundToInt (jmin (315.f, w / f.scale)), roundToInt (jmin (100.f, h / f.scale))};
    }
    else
    {
        f.scale = jmin (PinkXP::uiScale (), w / 170.f, h / 55.f);
        if (activeDisplay() == Display::digital)
            f.scale = jmax (f.scale, jmin (w / 280.f, h / 84.f));
        f.design = {roundToInt (w / f.scale), roundToInt (h / f.scale)};
    }
    f.origin = instrument.toFloat ().getCentre () - f.design.toFloat ().getCentre () * f.scale;
    const auto d = f.design;
    switch (activeDisplay())
    {
        case Display::history:
            f.control = d.reduced (9, 7).withTrimmedBottom (12);
            break;
        case Display::digital:
            f.control = recface::DigitalLayout (d).track;
            break;
        case Display::cassette:
            f.control = recface::TapeLayout (d).window;
            break;
        case Display::needles:
            f.control = {d.getCentreX () - 32, d.getBottom () - 20, 64, 19};
            break;
    }
    return f;
}

RecorderModule::LookbackHit RecorderModule::lookbackHit (juce::Point<int> point, const FaceLayout& face) const
{
    using namespace juce;
    if (face.control.isEmpty () || getControlDrawerBounds ().contains (point) || isResizeEdgePoint (point))
        return LookbackHit::none;

    const auto p = (point.toFloat () - face.origin) / face.scale;
    if (!face.design.toFloat ().contains (p)) return LookbackHit::none;
    const auto box = face.control.toFloat ();
    const float pad = jmax (6.f, PinkXP::ui (6) / face.scale);
    if (activeDisplay() == Display::history || activeDisplay() == Display::digital)
    {
        const bool wave = activeDisplay() == Display::history;
        const auto region = wave ? box.expanded (pad, 4.f) : box.expanded (pad, 3.f);
        if (region.contains (p) && std::abs (p.x - recface::markerX (face.control, selectedSeconds)) <= pad)
            return LookbackHit::handle;
        // Leave the body of the waveform and the live meters to Toybox.
        if (wave)
        {
            if (p.x >= box.getX () - 4 && p.x <= box.getRight () + 4 &&
                (p.y < box.getY () + 8 || p.y >= box.getBottom () - 4))
                return LookbackHit::ruler;
        }
        else
        {
            if (region.contains (p)) return LookbackHit::ruler;
            if (p.x > box.getRight () && std::abs (p.y - box.getCentreY ()) <= 8)
                return LookbackHit::wind;
        }
    }
    else if (activeDisplay() == Display::cassette)
    {
        const auto counter = recface::TapeLayout (face.design).counter.toFloat ();
        if (box.contains (p) || counter.expanded (3, 5).contains (p))
            return LookbackHit::wind;
    }
    else if (box.expanded (3, 4).contains (p))
        return LookbackHit::wind;
    return LookbackHit::none;
}

void RecorderModule::setLookbackHover (bool over)
{
    if (lookbackHovered == over) return;
    lookbackHovered = over;
    repaint (computeRects (getContentBounds ()).instrument);
}

void RecorderModule::dragLookback (float x)
{
    const double value = dragStartSeconds + (dragStartX - x) * secondsPerPixel;
    // The existing slider owns snapping, the save label and export duration.
    durationSlider.setValue (value, juce::sendNotificationSync);
}

juce::Rectangle<int> RecorderModule::getDotHitBounds () const
{
    return computeRects (getContentBounds ()).dot;
}

void RecorderModule::layoutContent (juce::Rectangle<int> contentBounds)
{
    const auto r = computeRects (contentBounds);
    durationSlider.setVisible (!r.slider.isEmpty ());
    saveButton.setVisible (!r.button.isEmpty ());
    durationSlider.setBounds (r.slider);
    saveButton.setBounds (r.button);
    openFolderButton.setBounds (r.openFolderBtn);
    exportMvButton.setBounds (r.exportMvBtn);
    syncChildChromeVisibility ();
}

juce::Rectangle<int> RecorderModule::getChromaKeyCanvas ()
{
    const auto r = computeRects (getContentBounds ());
    return r.instrument.getUnion (r.transport);
}

void RecorderModule::ActionButton::paintButton (juce::Graphics& g, bool hover, bool down)
{
    const auto text = y2k::tr (getButtonText ());
    const auto area = getLocalBounds ().reduced (juce::jmin (getWidth () / 10, PinkXP::ui (6)), 1);
    if (area.isEmpty ()) return;
    const auto font = PinkXP::SymbolGlyphs::buttonFont (text, 12.0f, juce::Font::bold);
    if (PinkXP::SymbolGlyphs::getTextWidth (text, font) <= area.getWidth () &&
        font.getHeight () <= area.getHeight ())
    {
        juce::TextButton::paintButton (g, hover, down);
        return;
    }
    // Keep both the numeric duration and its unit in compact translated buttons.
    getLookAndFeel ().drawButtonBackground (g, *this, PinkXP::btnFace, hover, down);
    const auto fitted = PinkXP::fitFontToHeight (font, (float)area.getHeight ());
    const auto scale = juce::jmin (
        1.f, area.getWidth () / juce::jmax (1.f, (float)PinkXP::SymbolGlyphs::getTextWidth (text, fitted)));
    g.setFont (fitted.withHorizontalScale (scale));
    g.setColour (PinkXP::readableInkOn (PinkXP::btnFace));
    g.drawText (text, area, juce::Justification::centred, false);
}

void RecorderModule::CtrlWheelPassThroughSlider::paint (juce::Graphics& g)
{
    using namespace recface;
    const auto b = getLocalBounds ();
    if (b.isEmpty ()) return;
    const float size = juce::jlimit (1.f, 6.f * PinkXP::uiScale (), b.getHeight () * .225f);
    const int start = juce::roundToInt (getPositionOfValue (getMinimum ()));
    const int end = juce::roundToInt (getPositionOfValue (getMaximum ()));
    if (end <= start) return;
    const int y = b.getCentreY (),
              x = juce::jlimit (start, end, juce::roundToInt (getPositionOfValue (getValue ())));
    const auto bg = PinkXP::content;
    const auto base = PinkXP::readableInkOn (bg);
    const auto* owner = findParentComponentOfClass<RecorderModule>();
    const auto tint = owner ? owner->moduleAccent (PinkXP::chartAnchor, .76f) : PinkXP::chartAnchor;
    const auto hi = PinkXP::Craft::readableAccentOn (tint, bg, 3.5f);
    const int t = juce::jmax (1, juce::roundToInt (size * .35f));
    roundBox (g, {start, y - t, end - start, t * 2}, float (t), base.withAlpha (.22f));
    if (x > start) roundBox (g, {start, y - t, x - start, t * 2}, float (t), hi);
    for (int i = 0; i <= 4; ++i)
        rect (g, {start + (end - start) * i / 4, y + 2 * t + 1, 1, i % 4 == 0 ? 2 * t : t}, base.withAlpha (.46f));
    if (PinkXP::Millennium::enabled ())
    {
        const auto cap = isMouseOverOrDragging () || hasKeyboardFocus (false)
                             ? mix (PinkXP::btnFace, hi, .3f) : PinkXP::btnFace;
        const auto grip = Box (juce::jmin (b.getWidth (), PinkXP::ui (12)),
                               juce::jmin (b.getHeight (), PinkXP::ui (16))).withCentre ({x, y});
        return PinkXP::Millennium::drawGrip (g, grip.constrainedWithin (b), cap, false, isMouseButtonDown ());
    }
    circle (g, float (x), float (y), size, hi);
    circle (g, float (x), float (y), size * (isMouseButtonDown () ? .28f : .42f), bg);
    if (isMouseOver () || hasKeyboardFocus (false)) rim (g, float (x), float (y), size + 1.f, hi.withAlpha (.65f));
}

void RecorderModule::paintContent (juce::Graphics& g, juce::Rectangle<int> contentBounds)
{
    using namespace recface;
    const bool keying = PinkXP::getSkinTokens ().isChromaKey && !PinkXP::Liquid::keepsBackplate ();
    const bool hidden = isMeterOnlyMode () || PinkXP::shouldHideModuleChrome (*this);
    const auto paper = PinkXP::content;
    if (PinkXP::isGreenScreenBackdrop ())
    {
        g.setColour (PinkXP::chromaKeyGreen ());
        g.fillRect (contentBounds);
    }
    else if (!PinkXP::isTransparentBackdrop () || PinkXP::Liquid::keepsBackplate ())
    {
        PinkXP::Craft::drawPanelWell (g, contentBounds, paper, PinkXP::WellKind::canvas);
    }
    const auto r = computeRects (contentBounds);
    if (r.transport.isEmpty ()) return;
    const bool taking = recorder.isTaking ();
    const double seconds = recorder.getTakeSeconds ();
    const float density = PinkXP::uiScale ();
    const bool light = paper.getPerceivedBrightness () > .54f;
    const bool crt = PinkXP::getCurrentSkin () == PinkXP::SkinId::crt;
    const Ink text = crt ? PinkXP::Craft::readableAccentOn (PinkXP::sel, paper, 4.5f) : PinkXP::readableInkOn (paper);
    const Ink main = accentInk (*this, text, paper, .79f);
    const Ink muted = mix (text, paper, .26f);
    const Ink red = light ? hex (0xbc1230) : hex (0xff6071);
    if (r.instrument.getWidth () >= 16 && r.instrument.getHeight () >= 10 && g.clipRegionIntersects (r.instrument))
    {
        Graphics::ScopedSaveState ss (g);
        g.reduceClipRegion (r.instrument);
        const auto layout = faceLayout (r.instrument);
        const auto design = layout.design;
        const bool hot = lookbackHovered || draggingLookback;
        g.addTransform (AffineTransform::scale (layout.scale).translated (layout.origin.x, layout.origin.y));
        switch (activeDisplay())
        {
            case Display::history:
                history (g, design, layout.control, monitor, selectedSeconds, keying, hot, *this);
                lastPaintedHistoryAllZero_ = monitor.isHistoryAllZero ();
                lastPaintedHistoryFilled_ =
                    layout.control.getRight ()
                    - int (std::ceil (layout.control.getWidth () * monitor.availableSeconds () / recface::windowSeconds));
                break;
            case Display::digital:
            {
                digital (g, design, monitor, meterLive, selectedSeconds, hot, *this);
                const float p0 = meterLive ? monitor.channels[0].peak : 0.f;
                const float p1 = meterLive ? monitor.channels[1].peak : 0.f;
                lastPaintedDigitalSilent_ = (p0 < .001f && p1 < .001f);
                lastPaintedDigitalPk0_    = meterLive ? recface::digitalSegmentCount (monitor.channels[0].held) - 1 : -1;
                lastPaintedDigitalPk1_    = meterLive ? recface::digitalSegmentCount (monitor.channels[1].held) - 1 : -1;
                break;
            }
            case Display::cassette:
                cassette (g, design, seconds, selectedSeconds, hot, *this);
                break;
            case Display::needles:
            {
                auto rightMeter = design;
                auto leftMeter = rightMeter.removeFromLeft ((design.getWidth () - 5) / 2);
                rightMeter.removeFromLeft (5);
                const float pow0 = meterLive ? monitor.channels[0].power : 0.f;
                const float pow1 = meterLive ? monitor.channels[1].power : 0.f;
                if (isThemeExclusive())
                {
                    for (int i=0; i<2; ++i)
                    {
                        auto deck = (i==0 ? leftMeter : rightMeter).reduced(4,2);
                        const auto pen=y2k::exclusive::pigment(accentInk(*this,text,paper,i==0?.66f:.96f));
                        const int d = jmin(deck.getWidth()/2, deck.getHeight());
                        const auto spindle = i==0?deck.removeFromLeft(d):deck.removeFromRight(d);
                        const auto level = meterLive ? monitor.channels[i].peak : 0.f;
                        const float norm = jlimit(0.f,1.f,1.f+Decibels::gainToDecibels(level,-60.f)/60.f);
                        const auto reel=spindle.withSizeKeepingCentre(d,d).toFloat().reduced(1);
                        const auto centre=reel.getCentre();
                        float radius=reel.getWidth()*.5f;
                        const float a=(float)std::fmod(seconds*(i==0 ? 2.6 : 2.0),6.2831853);
                        const auto matte=paper.interpolatedWith(pen,.26f);
                        g.setColour(matte);
                        g.fillEllipse(reel);
                        g.setColour(pen);
                        g.drawEllipse(reel,1.4f);
                        g.drawEllipse(reel.reduced(2.5f),.75f);
                        const int theme = y2k::exclusive::index();
                        const int blades[] = { 4,4,3,6,3,2,3,5,4,4,6,3,5,6,4,5,3,5 };
                        const int holes = blades[theme];
                        const bool disc = theme == 3 || theme == 4 || theme == 9 || theme == 10;
                        if (disc)
                        {
                            // Radial highlights travel at the take speed, not the input peak.
                            for (float k : { .45f, .52f, .71f, .76f })
                            {
                                g.setColour (pen.withAlpha (.52f));
                                g.drawEllipse (reel.reduced (radius * (1.f-k)), .85f);
                            }
                        }
                        for (int hole=0; hole<holes; ++hole)
                        {
                            const float q = a + hole*MathConstants<float>::twoPi/holes;
                            const auto arm = Point<float> (std::cos (q), std::sin (q));
                            const auto p = centre + arm*radius*.61f;
                            g.setColour (paper);
                            if (disc)
                            {
                                const auto normal = Point<float> (-arm.y, arm.x);
                                auto farEdge = centre + arm*radius*.84f;
                                auto one = farEdge - normal*radius*.12f;
                                auto two = farEdge + normal*radius*.12f;
                                auto nearEdge = centre + arm*radius*.35f;
                                y2k::exclusive::wedge (g, one.x,one.y, two.x,two.y, nearEdge.x,nearEdge.y);
                            }
                            else if (theme == 0 || theme == 1 || theme == 7 || theme == 8 || theme == 13 || theme == 14)
                                y2k::exclusive::polygon (g, p, radius*.226f, theme == 7 ? 3 : 4, q+.785f);
                            else if (theme == 12)
                                y2k::exclusive::polygon (g, p, radius*.235f, 10, q, .52f);
                            else
                            {
                                const auto size = radius*(theme == 15 && hole%2 ? .125f : .206f);
                                g.fillEllipse (p.x-size, p.y-size, size*2, size*2);
                                g.setColour (pen.withAlpha (.65f));
                                g.drawEllipse (p.x-size, p.y-size, size*2, size*2, 1.f);
                            }
                        }
                        y2k::exclusive::head (g, centre, radius*.29f, pen, a);
                        if (meterLive)
                        {
                            Path arc; arc.addCentredArc(centre.x,centre.y,radius-3,radius-3,0,-2.55f,-2.55f+5.1f*norm,true);
                            g.setColour(pen);g.strokePath(arc,PathStrokeType(2.6f));
                        }
                        deck.removeFromBottom(20);
                        g.setColour(text);
                        g.setFont(PinkXP::getAxisFont(11,Font::bold));
                        auto line=deck.removeFromTop(15);
                        g.drawFittedText(i==0?"L  /  INPUT":"R  /  INPUT",line,Justification::centred,1,.6f);
                        auto val=deck.removeFromBottom(18);
                        g.setFont(PinkXP::instrumentFont(14));
                        g.drawFittedText((level>0 ? String(Decibels::gainToDecibels(level),1):String("--"))+" dB",val,Justification::centred,1);
                        y2k::exclusive::levelTrack (g, deck.reduced (2).toFloat(), norm, pen);
                    }
                }
                else
                {
                    needle (g, leftMeter, true, pow0, *this);
                    needle (g, rightMeter, false, pow1, *this);
                }
                thumbwheel (g, layout.control, selectedSeconds, hot, *this);
                lastPaintedNeedleL_ = recface::needlePositionForPower (pow0);
                lastPaintedNeedleR_ = recface::needlePositionForPower (pow1);
                break;
            }
        }
        lastPaintedDisplay_         = display;
        lastPaintedInstrument_      = r.instrument;
        lastPaintedInstrumentValid_ = true;
    }
    if (g.clipRegionIntersects (r.transport))
    {
        const float t =
            dotReleasedMs < 0.0
                ? 1.f
                : jlimit (0.f, 1.f, float ((Time::getMillisecondCounterHiRes () - dotReleasedMs) / kReleaseMs));
        const float pressure = dotPressed ? 1.f
                               : t >= 1.f ? 0.f
                                          : (1.f - t) * std::exp (-3.3f * t) * std::cos (6.1f * t);
        if (!r.dot.isEmpty ()) recface::key (g, r.dot, taking, pressure, dotHovered, *this);
        timecode (g, r.time, formatElapsed (taking ? seconds : 0.), main);
        const auto status = recorder.getStatusText ();
        const bool error = status.startsWithIgnoreCase ("ERROR");
        const bool empty = status == "NO AUDIO CAPTURED";
        const bool saving = status.startsWith ("SAVING");
        const bool limited = !taking && recorder.didHitTakeLimit ();
        const char* message = error               ? "ERROR"
                              : empty             ? "EMPTY"
                              : taking            ? "REC"
                              : saving            ? "SAVING"
                              : limited           ? "SAVED 1H"
                              : status == "SAVED" ? "SAVED"
                                                  : "IDLE";
        const auto colour = error || empty || taking ? red
                            : (limited || status == "SAVED")
                                ? PinkXP::Craft::readableAccentOn (PinkXP::ok, paper, 4.5f)
                                : muted;
        auto state = hidden ? r.status.withCentre ({r.status.getCentreX (), r.transport.getCentreY ()}) : r.status;
        const int space = jmin (state.getWidth () / 5, PinkXP::ui (12));
        if (space > 3)
        {
            auto led = state.removeFromLeft (space);
            circle (g, float (led.getCentreX ()), float (led.getCentreY ()), space * .24f,
                    taking || error || empty ? red : colour.withAlpha (.50f));
        }
        inspectorText (g, state, y2k::tr (message), colour, 14.5f * density, left);
        if (!hidden && !r.formatChip.isEmpty ())
        {
            auto chip = r.formatChip;
            const float radius = 2.f * density;
            const bool device = PinkXP::Millennium::enabled ();
            const auto chipFace = formatChipHovered_ ? mix (PinkXP::btnFace, PinkXP::sel, .26f) : PinkXP::btnFace;
            const auto chipInk = device ? PinkXP::readableInkOn (chipFace) : main;
            if (device)
                PinkXP::Millennium::drawKey (g, chip, chipFace, PinkXP::Millennium::Relief::raised);
            else
            {
                roundBox (g, chip, radius, main.withAlpha (formatChipHovered_ ? .17f : .075f));
                g.setColour (formatChipHovered_ ? main : main.withAlpha (.34f));
                g.drawRoundedRectangle (chip.toFloat ().reduced (.5f), radius, .9f);
            }
            const int pad = jmin (chip.getWidth () / 5, PinkXP::ui (13));
            auto arrow = chip.removeFromRight (pad);
            micro (g, chip.reduced (1, 0), formatBadgeText (recorder.getOutputFormat ()),
                   jmin (13.5f * density, float (chip.getHeight ()) * .85f), chipInk);
            if (device)
                PinkXP::Millennium::drawGlyph (g, arrow.withTrimmedRight (2), PinkXP::Millennium::Glyph::down,
                                               chipInk, chipInk);
            else
            {
                const float ax = float (arrow.getCentreX ()), ay = float (arrow.getCentreY ()), radiusX = .28f * pad;
                Path p;
                p.addTriangle (ax - radiusX, ay - radiusX * .5f, ax + radiusX, ay - radiusX * .5f, ax,
                               ay + radiusX * .7f);
                g.setColour (muted);
                g.fillPath (p);
            }
        }
        if (taking)
        {
            const auto y = r.transport.getBottom () - 1;
            auto progress = r.transport.withY (y).withHeight (1);
            rect (g, progress, main.withAlpha (.14f));
            rect (g,
                  progress.withWidth (
                      roundToInt (progress.getWidth () * jlimit (0., 1., seconds / AudioRecorder::maxTakeSeconds))),
                  red);
        }
    }
    if (hidden) return;
    inspectorText (g, r.lengthLabel, y2k::tr ("Lookback"), muted, 14.f * density, left);
    if (openFolderButton.isVisible ())
    {
        if (!r.savedCaption.isEmpty ())
            inspectorText (g, r.savedCaption, y2k::trf ("SAVED: {0}", lastSavedAudioFile_.getFileName ()), muted,
                           12.f * density, left);
    }
    else
    {
        const auto buffered = monitor.availableSeconds ();
        const auto duration = buffered > 0 && buffered < 1 ? String ("<1") : String ((int)std::floor (buffered));
        auto footer = r.footer;
        if (footer.getWidth () >= PinkXP::ui (206))
        {
            const auto rate = monitor.rate / 1000;
            const auto info =
                taking     ? String ("MAX ") + formatElapsed (AudioRecorder::maxTakeSeconds)
                : rate > 0 ? String (rate, std::abs (rate - std::round (rate)) > .005 ? 1 : 0) + " kHz    STEREO"
                           : String ();
            micro (g, footer.removeFromRight (PinkXP::ui (108)), info, 12.5f * density, muted, right);
        }
        inspectorText (g, footer, y2k::trf ("Buffered: {0} s", duration), muted, 13.f * density, left);
    }
}

bool RecorderModule::canOpenControlPanelOnDoubleClick (juce::Point<int> panelPos) const
{
    const auto rects = computeRects (getContentBounds ());
    if (!isMeterOnlyMode () && !PinkXP::shouldHideModuleChrome (*this) && !rects.formatChip.isEmpty () &&
        rects.formatChip.contains (panelPos))
        return false;
    if (lookbackHit (panelPos, faceLayout (rects.instrument)) != LookbackHit::none) return false;
    const auto hit = getDotHitBounds ();
    if (!hit.isEmpty () && hit.contains (panelPos)) return false;
    return true;
}

void RecorderModule::mouseDown (const juce::MouseEvent& e)
{
    ModulePanel::mouseDown (e); // toFront / 关闭按钮 / 标题栏拖拽 等

    if (isPanelChromePointerActive () || isResizeEdgePoint (e.getPosition ())) return;

    if (e.mods.isPopupMenu () || !e.mods.isLeftButtonDown () || e.mods.isAltDown ()) return;

    const auto rects = computeRects (getContentBounds ());
    const auto face = faceLayout (rects.instrument);
    const auto zone = lookbackHit (e.getPosition (), face);
    if (zone != LookbackHit::none)
    {
        draggingLookback = true;
        setLookbackHover (true);
        setMouseCursor (juce::MouseCursor::LeftRightResizeCursor);
        dragStartSeconds = selectedSeconds;
        dragStartX = e.position.x;
        // Grab the hairline without snapping the value to the edge of the
        // enlarged hit region. A click elsewhere on the scale seeks directly.
        if (zone == LookbackHit::wind)
            secondsPerPixel = 1.0 / juce::jmax (2.f, 3.f * PinkXP::uiScale ());
        else
        {
            secondsPerPixel = AudioRecorder::maxHistorySeconds / (face.scale * face.control.getWidth ());
            if (zone == LookbackHit::ruler)
            {
                dragStartX = face.origin.x + face.control.getRight () * face.scale;
                dragStartSeconds = 0.;
                dragLookback (e.position.x);
            }
        }
        return;
    }
    if (!isMeterOnlyMode () && !PinkXP::shouldHideModuleChrome (*this) && !rects.formatChip.isEmpty () &&
        rects.formatChip.contains (e.getPosition ()))
    {
        showFormatPopupMenu (rects.formatChip);
        return;
    }

    const auto hit = getDotHitBounds ();
    if (!hit.isEmpty () && hit.contains (e.getPosition ()))
    {
        dotPressed = true;
        toggleTake (); // 按下即开始 / 结束录制（松手只负责恢复视觉状态）
        repaint (hit.expanded (PinkXP::ui (4)));
    }
}

bool RecorderModule::toyAccepts (juce::Point<int> panelPos) const
{
    if (!ModulePanel::toyAccepts (panelPos) || getControlDrawerBounds ().contains (panelPos)) return false;

    const auto rects = computeRects (getContentBounds ());
    if (!isMeterOnlyMode () && !PinkXP::shouldHideModuleChrome (*this) && !rects.formatChip.isEmpty () &&
        rects.formatChip.expanded (2).contains (panelPos))
        return false;

    if (draggingLookback || lookbackHit (panelPos, faceLayout (rects.instrument)) != LookbackHit::none)
        return false;
    const auto dotHit = getDotHitBounds ();
    if (!dotHit.isEmpty () && dotHit.contains (panelPos)) return false;

    if ((durationSlider.isVisible () && durationSlider.getBounds ().expanded (2).contains (panelPos)) ||
        (saveButton.isVisible () && saveButton.getBounds ().expanded (2).contains (panelPos)) ||
        (openFolderButton.isVisible () && openFolderButton.getBounds ().expanded (2).contains (panelPos)) ||
        (exportMvButton.isVisible () && exportMvButton.getBounds ().expanded (2).contains (panelPos)))
        return false;

    return true;
}

bool RecorderModule::toyHitTest (juce::Point<int> panelPos, ToyHit& out) const
{
    if (!toyAccepts (panelPos)) return false;

    const auto content = getContentBounds ();
    const auto rects   = computeRects (content);
    out.kind = (rects.instrument.contains (panelPos)) ? 0 : 1;
    out.rect = content.toFloat();
    out.pos  = panelPos.toFloat();
    return true;
}

void RecorderModule::toyPoke (const ToyHit& hit, ToyContext& ctx)
{
    const auto deck = hit.rect.toNearestInt();
    if (deck.getWidth() < 12 || deck.getHeight() < 12)
        return;

    ctx.addModuleActorCapped (
        makeRecorderToyActor (hit.pos, deck, hit.kind, recorder.isTaking()),
        6);
}

void RecorderModule::mouseDrag (const juce::MouseEvent& e)
{
    if (!draggingLookback)
    {
        ModulePanel::mouseDrag (e);
        return;
    }
    dragLookback (e.position.x);
}

void RecorderModule::mouseUp (const juce::MouseEvent& e)
{
    if (draggingLookback)
    {
        dragLookback (e.position.x);
        draggingLookback = false;
        ModulePanel::mouseUp (e);
        mouseMove (e);
        return;
    }
    ModulePanel::mouseUp (e);

    if (! dotPressed)
        return;

    // 录制状态已在 mouseDown 切换；松手只回到「录制中 / 未录制」的常态外观
    dotPressed = false;
    dotReleasedMs = juce::Time::getMillisecondCounterHiRes();
    startTimerHz (60);

    const auto hit = getDotHitBounds();
    if (! hit.isEmpty())
        repaint (hit.expanded (PinkXP::ui (4)));
}

void RecorderModule::mouseMove (const juce::MouseEvent& e)
{
    ModulePanel::mouseMove (e);

    if (isPanelChromePointerActive()
        || isResizeEdgePoint (e.getPosition())
        || (e.mods.isAltDown() && ! isLayoutLockedInHost()))
    {
        setLookbackHover (false);
        if (formatChipHovered_ || dotHovered)
        {
            dotHovered = false;
            formatChipHovered_ = false;
            repaint();
        }
        return;
    }

    const auto rects = computeRects (getContentBounds());
    setLookbackHover (lookbackHit (e.getPosition (), faceLayout (rects.instrument)) != LookbackHit::none);
    if (lookbackHovered)
        setMouseCursor (juce::MouseCursor::LeftRightResizeCursor);
    const bool hoverChip = ! PinkXP::shouldHideModuleChrome (*this) && ! rects.formatChip.isEmpty() && rects.formatChip.contains (e.getPosition());
    if (hoverChip != formatChipHovered_)
    {
        formatChipHovered_ = hoverChip;
        repaint (rects.formatChip.expanded (2));
    }

    const auto hit = getDotHitBounds();
    if (const bool over = hit.contains (e.getPosition()); over != dotHovered)
    {
        dotHovered = over;
        repaint (hit.expanded (2));
    }
    if (hoverChip || dotHovered)
        setMouseCursor (juce::MouseCursor::PointingHandCursor);
}

void RecorderModule::mouseExit (const juce::MouseEvent& e)
{
    if (!draggingLookback) setLookbackHover (false);
    if (formatChipHovered_ || dotHovered)
    {
        dotHovered = false;
        formatChipHovered_ = false;
        repaint();
    }
    ModulePanel::mouseExit (e);   // 三种视觉状态完全由「未录制 / 按下 / 录制中」决定
}

ModulePanel::HoverHelp RecorderModule::getHoverHelp (juce::Point<int> localPos) const
{
    const auto rects = computeRects (getContentBounds());
    if (! isMeterOnlyMode() && ! PinkXP::shouldHideModuleChrome (*this) && ! rects.formatChip.isEmpty() && rects.formatChip.contains (localPos))
    {
        HoverHelp h;
        h.text = y2k::help::make ("Recording Format",
                                  "Click to switch between 16-bit WAV, 24-bit FLAC, and 32-bit Float WAV.");
        return h;
    }

    const auto hit = getDotHitBounds();
    if (! hit.isEmpty() && hit.contains (localPos))
    {
        HoverHelp h;
        h.text = recorder.isTaking()
            ? y2k::help::make ("Stop recording",
                               "Click to stop and save this take. "
                               "The folder opens automatically.")
            : y2k::help::make ("Record",
                               "Record the raw input before gain. Click again to stop and save. Up to 1 hour per take.");
        return h;
    }

    if (rects.instrument.contains (localPos))
    {
        HoverHelp help;
        if (lookbackHit (localPos, faceLayout (rects.instrument)) != LookbackHit::none)
        {
            help.text = y2k::help::make ("Lookback", "Drag left for more time, right for less. Only buffered audio will be saved.");
            return help;
        }
        if (activeDisplay() == Display::history)
            help.text = y2k::help::make ("History Waveform", "The highlighted range is the audio SAVE LAST will write. Red ticks mark peaks at or above 0 dBFS.");
        else if (activeDisplay() == Display::needles)
            help.text = y2k::help::make ("Twin VU Meters", "0 VU = -18 dBFS RMS");
        else if (activeDisplay() == Display::digital)
            help.text = y2k::help::make ("Digital Levels", "L / R   dBFS");
        else
            help.text = y2k::help::make ("Cassette Deck", "REC");
        return help;
    }
    return ModulePanel::getHoverHelp (localPos);
}

// ==========================================================
// 导出
// ==========================================================
void RecorderModule::updateButtonText()
{
    saveButton.setButtonText ("SAVE LAST " + juce::String ((int) selectedSeconds) + " s");
}

void RecorderModule::saveNow()
{
    if (recorder.exportLastSeconds (selectedSeconds))
        syncSavedFileFromRecorder();

    lastStatus.clear();
    repaint();
}

void RecorderModule::toggleTake ()
{
    if (recorder.isTaking ())
        recorder.stopTake ();
    else
        recorder.startTake ();

    lastTakeSeconds = -1.0;
    lastStatus.clear ();
    repaint ();
}

// ==========================================================
// 定时刷新
// ==========================================================
void RecorderModule::timerCallback ()
{
    const auto now = juce::Time::getMillisecondCounter ();
    if (dotReleasedMs >= 0.)
    {
        const bool moving = !dotPressed && juce::Time::getMillisecondCounterHiRes () - dotReleasedMs < kReleaseMs;
        repaint (getDotHitBounds ().expanded (2));
        if (!moving)
        {
            dotReleasedMs = -1.;
            startTimerHz (kTimerHz);
        }
    }
    // Don't do filesystem work per animation frame.
    if (now - lastFilePollMs >= 150)
    {
        lastFilePollMs = now;
        if (syncSavedFileFromRecorder ()) repaint ();
    }
    if (!isVisuallyActiveInWorkspace ()) return;

    const bool changed = recorder.tryReadMonitor (monitor);
    const bool live = monitor.frames > 0 && juce::Time::getMillisecondCounter() - monitor.updatedMs < 350u;
    const double seconds = recorder.getTakeSeconds ();
    const auto status = recorder.getStatusText ();
    const bool taking = recorder.isTaking ();
    const bool modeChanged = status != lastStatus || taking != lastTaking;
    const bool frameChanged = changed || live != meterLive;
    const bool timeChanged = seconds != lastTakeSeconds;
    const auto buffered = monitor.availableSeconds ();
    const int shownSeconds = buffered > 0 && buffered < 1 ? -2 : int (buffered);
    const auto r = computeRects (getContentBounds ());
    if (modeChanged)
        repaint ();
    else
    {
        bool needInstrumentRepaint = false;
        if (!r.instrument.isEmpty ())
        {
            if (isThemeExclusive())
                needInstrumentRepaint = timeChanged || frameChanged;
            else if (activeDisplay() == Display::cassette)
            {
                needInstrumentRepaint = timeChanged;
            }
            else if (frameChanged)
            {
                const bool sameTarget = lastPaintedInstrumentValid_
                                     && lastPaintedDisplay_ == display
                                     && lastPaintedInstrument_ == r.instrument;
                if (!sameTarget)
                {
                    needInstrumentRepaint = true;
                }
                else if (activeDisplay() == Display::history)
                {
                    if (!lastPaintedHistoryAllZero_ || !monitor.isHistoryAllZero ())
                    {
                        needInstrumentRepaint = true;
                    }
                    else
                    {
                        const auto layout = faceLayout (r.instrument);
                        const int curFilled =
                            layout.control.getRight ()
                            - int (std::ceil (layout.control.getWidth () * buffered / recface::windowSeconds));
                        needInstrumentRepaint = (curFilled != lastPaintedHistoryFilled_);
                    }
                }
                else if (activeDisplay() == Display::digital)
                {
                    const float p0 = live ? monitor.channels[0].peak : 0.f;
                    const float p1 = live ? monitor.channels[1].peak : 0.f;
                    const int pk0  = live ? recface::digitalSegmentCount (monitor.channels[0].held) - 1 : -1;
                    const int pk1  = live ? recface::digitalSegmentCount (monitor.channels[1].held) - 1 : -1;
                    const bool curSilent = (p0 < .001f && p1 < .001f);
                    needInstrumentRepaint = !(lastPaintedDigitalSilent_ && curSilent
                                              && pk0 == lastPaintedDigitalPk0_
                                              && pk1 == lastPaintedDigitalPk1_);
                }
                else if (activeDisplay() == Display::needles)
                {
                    const float posL = recface::needlePositionForPower (live ? monitor.channels[0].power : 0.f);
                    const float posR = recface::needlePositionForPower (live ? monitor.channels[1].power : 0.f);
                    needInstrumentRepaint = (posL != lastPaintedNeedleL_ || posR != lastPaintedNeedleR_);
                }
            }
        }
        if (needInstrumentRepaint)
            repaint (r.instrument);
        if (timeChanged) repaint (r.transport);
        if (shownSeconds != lastBuffered) repaint (r.footer);
    }
    meterLive = live;
    lastTakeSeconds = seconds;
    lastTaking = taking;
    lastStatus = status;
    lastBuffered = shownSeconds;
}
