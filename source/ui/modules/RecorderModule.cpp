#include "source/ui/LiquidGlass.h"
#include "source/ui/modules/RecorderModule.h"
#include "source/i18n/Localisation.h"
#include "source/ui/PinkXPStyle.h"
#include "source/ui/SkinCraft.h"
#include "source/ui/HoverHelp.h"
#include "source/ui/toys/ToyKit.h"

#include <cmath>

namespace
{
constexpr int kTimerHz = 10;
    constexpr double kReleaseMs = 185.0;

const juce::Colour kRecRed { 0xffe8403c };

constexpr int kDotCells = 11;        // 红点圆盘网格
constexpr float kDotRadius = 5.2f;   // 外圈描边半径（格）
constexpr float kDotRim = 4.05f;     // 内部填充半径（格）
constexpr int kDotSpan = 14;         // 含光晕的总直径（格）：11 + 左右各 1.5 格光晕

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
    //   不用 Slider 自带的数值框：它的字体/配色由 LNF 固定（不随模块缩放、也不跟主题），
    //   这里改成 NoTextBox + 自己在右侧画「N s」，字号随行高缩放。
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
        repaint();          // 右侧「N s」由 paintContent 画，需要主动重绘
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

    startTimerHz (kTimerHz);
    syncChildChromeVisibility();
    y2k::ui::setGlSafeImageCache (*this, true);

    themeSubToken = PinkXP::subscribeThemeChanged ([this]()
    {
        syncChildChromeVisibility();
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
    if (fmt == AudioRecorder::OutputFormat::wav32Float)
        return {};

    juce::ValueTree s ("state");
    s.setProperty ("outputFormat", (int) fmt, nullptr);
    return s;
}

void RecorderModule::restoreModuleSpecificState (const juce::ValueTree& state)
{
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
    out.push_back (ParamDef::choice ("outputFormat", "Recording Format",
        { "16-bit WAV", "24-bit FLAC", "32-bit Float WAV" },
        "Choose the audio file format for both manual REC takes and SAVE LAST clips.")
        .in ("Recording"));
}

double RecorderModule::getParamValue (const juce::String& id) const
{
    if (id == "outputFormat")
        return (double) (int) recorder.getOutputFormat();
    return 0.0;
}

void RecorderModule::setParamValue (const juce::String& id, double v)
{
    if (id == "outputFormat")
    {
        const int idx = juce::jlimit (0, 2, juce::roundToInt (v));
        setOutputFormat ((AudioRecorder::OutputFormat) idx);
    }
}

// ==========================================================
// 布局
// ==========================================================
RecorderModule::Rects RecorderModule::computeRects (juce::Rectangle<int> contentBounds) const
{
    Rects r;

    auto area = contentBounds.reduced (PinkXP::ui (8));
    if (area.getWidth() <= 0 || area.getHeight() <= 0)
        return r;

    r.header = area.removeFromTop (PinkXP::ui (14));

    const bool pureMeter = isMeterOnlyMode();
    // Keep the glass key centred when the first successful save reveals file actions.
    const bool reserveFooter = ! pureMeter && (hasSavedAudioActions() || PinkXP::Liquid::enabled());
    if (reserveFooter)
    {
        const int actionH = PinkXP::ui (area.getHeight() >= PinkXP::ui (168) ? 20 : 18);
        r.footer = area.removeFromBottom (actionH);
        if (exportMvEnabled_)
        {
            const int btnGap = PinkXP::ui (4);
            const int leftW  = juce::jmax (0, (r.footer.getWidth() - btnGap) / 2);
            r.openFolderBtn  = r.footer.withWidth (leftW);
            r.exportMvBtn    = r.footer.withTrimmedLeft (leftW + btnGap);
        }
        else
        {
            r.openFolderBtn  = r.footer;
            r.exportMvBtn    = {};
        }
        area.removeFromBottom (PinkXP::ui (3));

        if (area.getHeight() >= PinkXP::ui (154))
        {
            r.savedCaption = area.removeFromBottom (PinkXP::ui (11));
            area.removeFromBottom (PinkXP::ui (2));
        }
    }
    else if (! pureMeter)
    {
        r.footer = area.removeFromBottom (PinkXP::ui (12));
    }

    if (! pureMeter && r.header.getWidth() >= PinkXP::ui (132))
    {
        const float headerFont = juce::jlimit (5.5f, 9.0f, (float) r.header.getHeight() * 0.64f);
        const int chipH = juce::jmax (10, r.header.getHeight());
        const auto chipFont = PinkXP::fitFontToHeight (
            PinkXP::getFont (juce::jmax (5.5f, headerFont * 0.88f), juce::Font::bold),
            (float) juce::jmax (5, chipH - 2));
        const int badgeTextW = (int) std::ceil (
            PinkXP::SymbolGlyphs::getTextWidth (formatBadgeText (recorder.getOutputFormat()), chipFont));
        const int chipW = juce::jmax (PinkXP::ui (58), badgeTextW + PinkXP::ui (10));

        const auto recTitleFont = PinkXP::fitFontToHeight (PinkXP::getFont (headerFont, juce::Font::bold),
                                                           (float) juce::jmax (6, r.header.getHeight()));
        const int recTitleW = (int) std::ceil (PinkXP::SymbolGlyphs::getTextWidth (y2k::tr ("RECORDER"), recTitleFont));
        const int chipX = r.header.getX() + juce::jmax (PinkXP::ui (48), recTitleW + PinkXP::ui (6));
        if (chipX + chipW + PinkXP::ui (42) <= r.header.getRight())
            r.formatChip = { chipX, r.header.getY(), chipW, chipH };
    }

    int buttonH = pureMeter ? 0 : PinkXP::ui (26);
    int gapH    = pureMeter ? 0 : PinkXP::ui (6);
    int sliderH = pureMeter ? 0 : PinkXP::ui (20);
    int timeH   = PinkXP::ui (18);

    // 红点必须始终可见且有最小尺寸：空间不够时按比例压缩其它行，优先保红点区
    const int others  = buttonH + gapH + sliderH + timeH;
    const int minDotH = juce::jmin (area.getHeight(), juce::jmax (1, PinkXP::ui (48)));

    if (others > 0 && area.getHeight() < others + minDotH)
    {
        const float k = (float) juce::jmax (0, area.getHeight() - minDotH) / (float) others;
        buttonH = (int) (buttonH * k);
        gapH    = (int) (gapH * k);
        sliderH = (int) (sliderH * k);
        timeH   = (int) (timeH * k);
    }

    r.button = area.removeFromBottom (buttonH);
    area.removeFromBottom (gapH);
    r.slider = area.removeFromBottom (sliderH);
    r.time   = area.removeFromBottom (timeH);

    // 拖动条右侧留出「N s」显示区（自己画，字号随行高缩放）
    const int valueW = juce::jlimit (PinkXP::ui (22), PinkXP::ui (54),
                                     juce::jmax (0, r.slider.getWidth() / 4));
    r.value = r.slider.removeFromRight (valueW);
    r.slider.removeFromRight (PinkXP::ui (2));

    // 剩余空间给红点区，收紧到「红点 + 光晕」的实际高度并在可用区垂直居中：
    //   无论模块拉多高多大，红点按钮始终稳居中央而非沉底贴着计时器。
    r.dot = area;

    const int cell = computeDotCell (r.dot);
    if (cell > 0)
    {
        const int need = cell * kDotSpan + cell;
        if (r.dot.getHeight() > need)
            r.dot = r.dot.withSizeKeepingCentre (r.dot.getWidth(), need);
    }

    return r;
}

int RecorderModule::computeDotCell (juce::Rectangle<int> area) const
{
    if (area.getWidth() <= 0 || area.getHeight() <= 0)
        return 0;

    // 以「红点 + 光晕」的总直径（14 格）去适配可用短边，红点随模块缩放；
    // 单元上限 ui(16)（红点 176 px / 光晕 224 px），避免超大模块里出现巨型圆饼；
    // 单元下限 2 格（红点 22 px），模块被压到很小时红点也不会缩成一个点。
    const int avail = juce::jmin (area.getWidth(), area.getHeight());
    const int cap   = juce::jmax (1, PinkXP::ui (16));
    const int floor = juce::jmin (2, cap);

    return juce::jlimit (floor, cap, avail / kDotSpan);
}

juce::Rectangle<int> RecorderModule::computeDotSquare (juce::Rectangle<int> area) const
{
    const int cell = computeDotCell (area);
    if (cell <= 0)
        return {};

    return juce::Rectangle<int> (cell * kDotCells, cell * kDotCells).withCentre (area.getCentre());
}

juce::Rectangle<int> RecorderModule::getDotHitBounds() const
{
    const auto r  = computeRects (getContentBounds());
    const auto sq = computeDotSquare (r.dot);
    if (sq.isEmpty())
        return {};

    const int cell = computeDotCell (r.dot);
    return sq.expanded (cell * 2);
}

void RecorderModule::layoutContent (juce::Rectangle<int> contentBounds)
{
    const auto r = computeRects (contentBounds);
    const bool pureMeter = isMeterOnlyMode();

    durationSlider.setVisible (! pureMeter && ! r.slider.isEmpty());
    saveButton.setVisible (! pureMeter && ! r.button.isEmpty());
    durationSlider.setBounds (r.slider);
    saveButton.setBounds (r.button);
    openFolderButton.setBounds (r.openFolderBtn);
    exportMvButton.setBounds (r.exportMvBtn);
    syncChildChromeVisibility();
}

juce::Rectangle<int> RecorderModule::getChromaKeyCanvas()
{
    const auto content = getContentBounds();
    const auto r = computeRects (content);
    if (r.header.isEmpty() || (r.time.isEmpty() && r.dot.isEmpty()))
        return {};
    const int bottomY = (r.time.getHeight() >= 12) ? r.time.getBottom() : r.dot.getBottom();
    return content.withTop (r.header.getY()).withBottom (bottomY);
}

// ==========================================================
// 绘制
// ==========================================================
void RecorderModule::paintContent (juce::Graphics& g, juce::Rectangle<int> contentBounds)
{
    const auto& tokens      = PinkXP::getSkinTokens();
    const bool chromaKey    = tokens.isChromaKey && ! PinkXP::Liquid::keepsBackplate();
    const bool hideControls = isMeterOnlyMode() || PinkXP::shouldHideModuleChrome (*this);

    if (PinkXP::isGreenScreenBackdrop())
    {
        g.setColour (PinkXP::chromaKeyGreen());
        g.fillRect (contentBounds);
    }
    else if (! PinkXP::isTransparentBackdrop() || PinkXP::Liquid::keepsBackplate())
    {
        PinkXP::Craft::drawPanelWell (g, contentBounds, PinkXP::content, PinkXP::WellKind::canvas);
    }

    const auto r = computeRects (contentBounds);
    if (r.header.getWidth() <= 0 || r.header.getHeight() <= 0)
        return;

    const bool taking  = recorder.isTaking();
    const auto status  = recorder.getStatusText();

    // 字号全部跟随各自行高：模块被压缩时文字一起变小，而不只是被裁掉
    const float headerFont = juce::jlimit (5.5f, 9.0f,  (float) r.header.getHeight() * 0.64f);
    const float timeFont   = juce::jlimit (6.0f, 11.0f, (float) r.time.getHeight()   * 0.58f);
    const float footerFont = juce::jlimit (5.0f, 8.0f,  (float) r.footer.getHeight() * 0.66f);
    const float valueFont  = juce::jlimit (6.0f, 11.0f, (float) r.value.getHeight()  * 0.62f);

    // ---- 顶部状态行 ----
    auto header = r.header;

    g.setFont (PinkXP::fitFontToHeight (PinkXP::getFont (headerFont, juce::Font::bold),
                                        (float) juce::jmax (6, header.getHeight())));
    g.setColour (PinkXP::ink.withAlpha (0.75f));
    g.drawText (y2k::tr ("RECORDER"), header, juce::Justification::centredLeft, false);

    if (! hideControls && ! r.formatChip.isEmpty())
    {
        const auto chipState = formatChipHovered_ ? PinkXP::ControlState::hover : PinkXP::ControlState::normal;
        const auto chipFill  = formatChipHovered_ ? PinkXP::pink200 : PinkXP::btnFace;
        PinkXP::Craft::drawControlChrome (g, r.formatChip, chipFill, chipState);
        const auto chipFont = PinkXP::fitFontToHeight (
            PinkXP::getFont (juce::jmax (5.5f, headerFont * 0.88f), juce::Font::bold),
            (float) juce::jmax (5, r.formatChip.getHeight() - 2));
        g.setColour (PinkXP::readableInkOn (chipFill));
        PinkXP::SymbolGlyphs::drawText (g, formatBadgeText (recorder.getOutputFormat()),
                                        r.formatChip.reduced (2, 0), juce::Justification::centred, chipFont);
    }

    // 状态灯：录制中 → 亮红 + 500 ms 闪烁；未录制 → 暗灰
    juce::String stateLabel  = "IDLE";
    juce::Colour stateColour = PinkXP::ink.withAlpha (0.4f);
    bool         ledLit      = false;

    if (taking)
    {
        const bool blinkOn = ((juce::Time::getMillisecondCounter() / 500) % 2) == 0;
        stateLabel  = "REC";
        stateColour = blinkOn ? kRecRed : kRecRed.withAlpha (0.3f);
        ledLit      = blinkOn;
    }

    if (status.startsWithIgnoreCase ("ERROR"))
    {
        stateLabel  = "ERROR";
        stateColour = PinkXP::danger;
        ledLit      = true;
    }
    else if (status == "NO AUDIO CAPTURED")
    {
        stateLabel  = "EMPTY";
        stateColour = PinkXP::danger;
        ledLit      = true;
    }
    else if (! taking && recorder.didHitTakeLimit())
    {
        // 到达 1 小时上限：采集线程已自动收尾保存，状态灯给出明确反馈
        stateLabel  = "SAVED 1H";
        stateColour = PinkXP::ok;
        ledLit      = true;
    }

    const int stateWanted = juce::jmax (PinkXP::ui (30),
                                        (int) (headerFont * 1.3f * (float) stateLabel.length()));
    auto stateArea = header.removeFromRight (juce::jmin (header.getWidth() * 2 / 3,
                                                         juce::jmax (PinkXP::ui (24), stateWanted)));
    g.setFont (PinkXP::fitFontToHeight (PinkXP::getFont (headerFont, juce::Font::bold),
                                        (float) juce::jmax (6, stateArea.getHeight())));
    g.setColour (stateColour);
    g.drawText (y2k::tr (stateLabel), stateArea, juce::Justification::centredRight, true);

    // 状态灯：Pixel XP 保留标志性 2×2 像素方块；其余风格走 Craft::drawStatusLed
    if (tokens.frameStyle == PinkXP::FrameStyle::pixelBevel)
    {
        const int px = juce::jmax (2, PinkXP::ui (2));
        const int cx = stateArea.getX() - PinkXP::ui (7);
        const int cy = stateArea.getCentreY() - px / 2;
        g.setColour (stateColour);
        g.fillRect (cx, cy, px, px);
    }
    else
    {
        const int sz = juce::jlimit (5, 7, r.header.getHeight() - 4);
        const int cx = stateArea.getX() - PinkXP::ui (8);
        const int cy = stateArea.getCentreY();
        const juce::Rectangle<int> ledRect (cx - sz / 2, cy - sz / 2, sz, sz);
        PinkXP::Craft::drawStatusLed (g, ledRect, ledLit ? stateColour : PinkXP::ink.withAlpha (0.5f),
                                      ledLit, true);
    }

    // 顶部状态行分割线（Chrome 金属沟槽 / Glass 柔透丝 / Neon 霓虹激光 / CRT 磷光线）
    if (! chromaKey && contentBounds.getHeight() >= 120)
    {
        const bool isDark = PinkXP::content.getPerceivedBrightness() < 0.45f;
        const int ruleY = r.header.getBottom() + 1;
        if (tokens.frameStyle == PinkXP::FrameStyle::machinedChrome)
        {
            g.setColour (PinkXP::dark.withAlpha (isDark ? 0.50f : 0.30f));
            g.fillRect (r.header.getX(), ruleY, r.header.getWidth(), 1);
            g.setColour (PinkXP::hl.interpolatedWith (juce::Colours::white, 0.55f)
                                   .withAlpha (isDark ? 0.22f : 0.62f));
            g.fillRect (r.header.getX(), ruleY + 1, r.header.getWidth(), 1);
        }
        else if (tokens.frameStyle == PinkXP::FrameStyle::frostedGlass)
        {
            g.setColour (isDark ? juce::Colours::white.withAlpha (0.14f)
                                : juce::Colours::black.withAlpha (0.09f));
            g.fillRect (r.header.getX(), ruleY, r.header.getWidth(), 1);
            g.setColour (juce::Colours::white.withAlpha (isDark ? 0.05f : 0.45f));
            g.fillRect (r.header.getX(), ruleY + 1, r.header.getWidth(), 1);
        }
        else if (tokens.frameStyle == PinkXP::FrameStyle::neonTube)
        {
            if (! PinkXP::isGreenScreenBackdrop())
            {
                g.setColour (PinkXP::sel.withAlpha (0.18f));
                g.fillRect (r.header.getX(), ruleY - 1, r.header.getWidth(), 3);
            }
            g.setColour (PinkXP::sel.withAlpha (0.58f));
            g.fillRect (r.header.getX(), ruleY, r.header.getWidth(), 1);
        }
        else if (tokens.frameStyle == PinkXP::FrameStyle::crtPhosphor)
        {
            g.setColour (PinkXP::sel.withAlpha (0.45f));
            g.fillRect (r.header.getX(), ruleY, r.header.getWidth(), 1);
        }
    }

    // ---- 录音圆点（Pixel XP 11×11 像素盘 / Chrome CNC / Glass 宝石 / Neon 霓虹环 / CRT 磷光靶盘 / Modern）----
    paintPixelDot (g, r.dot, dotPressed, taking);

    // ---- 本次录制时长 + 进度凹槽 ----
    if (r.time.getHeight() >= 12)
    {
        PinkXP::Craft::drawPanelWell (g, r.time, PinkXP::content.darker (0.04f), PinkXP::WellKind::trough);

        auto timeInner = r.time.reduced (4, 1);
        if (taking && timeInner.getHeight() >= 10)
        {
            const float prog = juce::jlimit (0.0f, 1.0f,
                (float) (recorder.getTakeSeconds() / AudioRecorder::maxTakeSeconds));
            auto progBar = timeInner.removeFromBottom (2);
            if (prog > 0.001f)
                PinkXP::Craft::drawContinuousBar (g, progBar.toFloat(),
                                                  progBar.toFloat().withWidth ((float) progBar.getWidth() * prog),
                                                  kRecRed, false, false);
        }

        g.setFont (PinkXP::fitFontToHeight (PinkXP::getFont (timeFont, juce::Font::bold),
                                            (float) juce::jmax (6, timeInner.getHeight())));
        g.setColour (taking ? kRecRed : PinkXP::ink.withAlpha (0.4f));
        g.drawText (y2k::tr (formatElapsed (taking ? recorder.getTakeSeconds() : 0.0)),
                    timeInner, juce::Justification::centred, false);

        // 录制中在计时右侧提示单段上限（到点自动保存并停止）
        if (taking)
        {
            g.setFont (PinkXP::fitFontToHeight (PinkXP::getFont (juce::jlimit (5.0f, 8.0f,
                                                                               (float) timeInner.getHeight() * 0.45f)),
                                                (float) juce::jmax (5, timeInner.getHeight())));
            g.setColour (PinkXP::ink.withAlpha (0.35f));
            g.drawText (y2k::tr ("MAX " + formatElapsed (AudioRecorder::maxTakeSeconds)),
                        timeInner, juce::Justification::centredRight, false);
        }
    }

    // ---- 拖动条数值 + 底部状态（透明未悬停态自动隐藏，与绿幕裁切口径一致）----
    if (! hideControls)
    {
        g.setFont (PinkXP::fitFontToHeight (PinkXP::getFont (valueFont, juce::Font::bold),
                                            (float) juce::jmax (6, r.value.getHeight())));
        g.setColour (PinkXP::ink.withAlpha (0.8f));
        g.drawText (y2k::tr (juce::String ((int) selectedSeconds) + " s"),
                    r.value, juce::Justification::centredRight, false);

        if (hasSavedAudioActions())
        {
            if (! r.savedCaption.isEmpty())
            {
                const juce::String caption = y2k::trf ("SAVED: {0}", lastSavedAudioFile_.getFileName());
                const float capFont = juce::jlimit (5.0f, 8.0f, (float) r.savedCaption.getHeight() * 0.68f);
                g.setFont (PinkXP::fitFontToHeight (PinkXP::getFont (capFont),
                                                    (float) juce::jmax (5, r.savedCaption.getHeight())));
                g.setColour (PinkXP::ink.withAlpha (0.55f));
                g.drawText (caption, r.savedCaption, juce::Justification::centred, true);
            }
        }
        else
        {
            juce::String fileLabel;
            if (const auto saved = recorder.getLastSavedFile(); saved != juce::File())
                fileLabel = y2k::trf ("SAVED: {0}", saved.getFileName());
            else
                fileLabel = "AUTO-CAPTURE: INPUT SIGNAL";

            g.setFont (PinkXP::fitFontToHeight (PinkXP::getFont (footerFont),
                                                (float) juce::jmax (5, r.footer.getHeight())));
            g.setColour (PinkXP::ink.withAlpha (0.5f));
            g.drawText (y2k::tr (fileLabel), r.footer, juce::Justification::centred, true);
        }
    }

    // ---- 像素角标（仅 Pixel XP 等开启 pixelCornerAccents 的风格）----
    if (tokens.pixelCornerAccents && ! chromaKey
        && contentBounds.getWidth() > PinkXP::ui (60)
        && contentBounds.getHeight() > PinkXP::ui (60))
    {
        PinkXP::drawPixelCorners (g, contentBounds.reduced (2), PinkXP::pink300, PinkXP::ui (5), 1);
    }

    PinkXP::Craft::drawCanvasFinishOverlay (g, contentBounds.reduced (2));
}

void RecorderModule::paintPixelDot (juce::Graphics& g, juce::Rectangle<int> area,
                                    bool pressed, bool taking) const
{
    const int cell = computeDotCell (area);
    if (cell <= 0)
        return;

    if (PinkXP::Liquid::enabled())
    {
        const auto t = dotReleasedMs < 0.0 ? 1.f : juce::jlimit (0.f, 1.f, (float)
            ((juce::Time::getMillisecondCounterHiRes() - dotReleasedMs) / kReleaseMs));
        const float pressure = pressed ? 1.f : t >= 1.f ? 0.f
            : (1.f - t) * std::exp (-3.3f * t) * std::cos (6.1f * t);
        PinkXP::Liquid::drawRecordKey (g, computeDotSquare (area), taking, pressure);
        return;
    }

    const auto& tokens = PinkXP::getSkinTokens();
    const juce::Rectangle<int> square (cell * kDotCells, cell * kDotCells);
    const auto origin = square.withCentre (area.getCentre()).getPosition();

    // ---- 三种状态（按压优先于录制）----
    //   未录制   ：发光 + 正常亮度 + 不下沉
    //   按钮按下 ：不发光 + 变暗 + 下沉一格
    //   录制中   ：轻微发光 + 轻微变暗 + 下沉半格
    const int   sink = pressed ? cell : (taking ? juce::jmax (1, cell / 2) : 0);
    const float glow = pressed ? 0.0f : (taking ? 0.45f : 1.0f);

    juce::Colour body = kRecRed;
    if (pressed)     body = body.darker (0.45f);
    else if (taking) body = body.darker (0.18f);

    const bool greenScreen = PinkXP::isGreenScreenBackdrop();

    // CRT Terminal：Tektronix 磷光双环靶盘 REC 指示灯（平滑矢量磷光圆 + 十字准星刻度 + 微扫描线圆盘）
    if (tokens.frameStyle == PinkXP::FrameStyle::crtPhosphor)
    {
        const float dia = (float) (cell * kDotCells) * 0.84f;
        const juce::Rectangle<float> baseCirc ((float) area.getCentreX() - dia * 0.5f,
                                               (float) area.getCentreY() - dia * 0.5f,
                                               dia, dia);
        const float ringGap   = juce::jlimit (2.5f, 5.0f, dia * 0.11f);
        const auto outerRing  = baseCirc.expanded (ringGap + 2.2f);
        const auto innerRing  = baseCirc.expanded (ringGap * 0.45f);
        const float cx        = baseCirc.getCentreX();
        const float cy        = baseCirc.getCentreY();

        if (! greenScreen)
        {
            g.setColour (PinkXP::sel.withAlpha (0.20f));
            g.drawEllipse (outerRing, 2.8f);
            if (glow > 0.01f)
            {
                g.setColour (kRecRed.withAlpha ((taking ? 0.24f : 0.14f) * glow));
                g.fillEllipse (baseCirc.expanded (dia * 0.14f));
            }
        }

        // 双线磷光目标环
        g.setColour (PinkXP::sel.withAlpha (0.85f));
        g.drawEllipse (outerRing, 1.15f);
        g.setColour (PinkXP::sel.withAlpha (0.48f));
        g.drawEllipse (innerRing, 0.85f);

        // 四方向十字准星刻度 + 四角瞄准框
        const float tickLen = juce::jlimit (3.0f, 6.0f, dia * 0.12f);
        const float rOut    = outerRing.getWidth() * 0.5f;
        g.setColour (PinkXP::sel.withAlpha (0.78f));
        g.drawLine (cx, cy - rOut - tickLen, cx, cy - rOut + 1.0f, 1.0f);
        g.drawLine (cx, cy + rOut - 1.0f,    cx, cy + rOut + tickLen, 1.0f);
        g.drawLine (cx - rOut - tickLen, cy, cx - rOut + 1.0f, cy, 1.0f);
        g.drawLine (cx + rOut - 1.0f,    cy, cx + rOut + tickLen, cy, 1.0f);

        if (! greenScreen)
        {
            const auto br = outerRing.expanded (2.0f).toNearestInt();
            PinkXP::drawPixelCorners (g, br, PinkXP::sel.withAlpha (0.65f), juce::jlimit (4, 7, (int) (dia * 0.14f)), 1);
        }

        // 磷光发光 REC 核心圆盘 + 细微扫描线纹理
        const auto discCirc = baseCirc.translated (0.0f, (float) sink * 0.55f);
        {
            juce::ColourGradient phGrad (body.interpolatedWith (juce::Colours::white, pressed ? 0.18f : 0.42f),
                                         discCirc.getCentreX(), discCirc.getCentreY(),
                                         body.darker (0.28f),
                                         discCirc.getRight(), discCirc.getBottom(), true);
            g.setGradientFill (phGrad);
            g.fillEllipse (discCirc);
        }
        {
            juce::Graphics::ScopedSaveState ss (g);
            juce::Path clip;
            clip.addEllipse (discCirc);
            g.reduceClipRegion (clip);
            g.setColour (juce::Colours::black.withAlpha (0.16f));
            for (int py = (int) discCirc.getY() + 1; py < (int) discCirc.getBottom(); py += 2)
                g.fillRect ((int) discCirc.getX(), py, (int) discCirc.getWidth() + 1, 1);
        }
        g.setColour (body.interpolatedWith (juce::Colours::white, 0.48f));
        g.drawEllipse (discCirc.reduced (0.5f), 1.0f);
        return;
    }

    // 非像素风格（Chrome / Glass / Neon / Modern）：绿幕与透明模式均完整继承
    if (! tokens.pixelSnapped)
    {
        if (tokens.frameStyle == PinkXP::FrameStyle::frostedGlass)
        {
            // Keep the recording colour independent of the selected theme.
            const float dia    = (float) (cell * kDotCells) * 0.86f;
            const float bezelW = juce::jlimit (2.6f, 5.5f, dia * 0.115f);
            const juce::Rectangle<float> baseCirc ((float) area.getCentreX() - dia * 0.5f,
                                                   (float) area.getCentreY() - dia * 0.5f,
                                                   dia, dia);
            const auto bezelOuter = baseCirc.expanded (bezelW);
            const bool isDark     = PinkXP::content.getPerceivedBrightness() < 0.45f;

            if (! greenScreen)
            {
                g.setColour (juce::Colours::black.withAlpha (isDark ? 0.30f : 0.15f));
                g.fillEllipse (bezelOuter.translated (0.0f, 1.8f));

                if (glow > 0.01f)
                {
                    g.setColour (kRecRed.withAlpha ((taking ? 0.18f : 0.10f) * glow));
                    g.fillEllipse (bezelOuter.expanded (dia * 0.14f));
                }

                // 磨砂玻璃表环（上下渐变折射 + 顶沿纯白镜面高光）
                juce::ColourGradient ringGrad (juce::Colours::white.withAlpha (isDark ? 0.26f : 0.72f),
                                               bezelOuter.getCentreX(), bezelOuter.getY(),
                                               PinkXP::face.interpolatedWith (juce::Colours::white, isDark ? 0.10f : 0.25f)
                                                           .withAlpha (isDark ? 0.35f : 0.55f),
                                               bezelOuter.getCentreX(), bezelOuter.getBottom(), false);
                g.setGradientFill (ringGrad);
                g.fillEllipse (bezelOuter);
                g.setColour (PinkXP::dark.withAlpha (0.30f));
                g.drawEllipse (bezelOuter.reduced (0.5f), 1.0f);
                g.setColour (juce::Colours::white.withAlpha (isDark ? 0.42f : 0.85f));
                g.drawEllipse (bezelOuter.reduced (1.4f), 0.9f);
            }
            else
            {
                g.setColour (PinkXP::hl.interpolatedWith (PinkXP::face, 0.40f));
                g.drawEllipse (bezelOuter.reduced (bezelW * 0.5f), bezelW * 0.85f);
            }

            // 凸面通透宝石红晶珠主体 + 底部折光反弹光（Aero Caustic Bounce）
            const auto discCirc = baseCirc.translated (0.0f, (float) sink * 0.65f);
            {
                juce::ColourGradient jewelGrad (body.darker (0.28f),
                                                discCirc.getCentreX(), discCirc.getY(),
                                                body.interpolatedWith (juce::Colours::white, pressed ? 0.14f : 0.42f),
                                                discCirc.getCentreX(), discCirc.getBottom(), false);
                jewelGrad.addColour (0.48, body);
                jewelGrad.addColour (0.82, body.brighter (0.22f));
                g.setGradientFill (jewelGrad);
                g.fillEllipse (discCirc);
            }

            // 顶部 42% 晶莹穹顶玻璃高光 + 清晰镜面月牙弧
            if (! pressed && dia >= 14.0f)
            {
                const float shineH = juce::jmax (3.5f, dia * 0.40f);
                const auto shine = discCirc.reduced (dia * 0.14f, dia * 0.08f).withHeight (shineH);
                juce::ColourGradient domeSpec (juce::Colours::white.withAlpha (0.64f),
                                               shine.getCentreX(), shine.getY(),
                                               juce::Colours::white.withAlpha (0.04f),
                                               shine.getCentreX(), shine.getBottom(), false);
                g.setGradientFill (domeSpec);
                g.fillEllipse (shine);

                juce::Path specArc;
                const float arcR = dia * 0.37f;
                specArc.addCentredArc (discCirc.getCentreX(), discCirc.getCentreY(),
                                       arcR, arcR, 0.0f, -0.68f, 0.68f, true);
                g.setColour (juce::Colours::white.withAlpha (0.58f));
                g.strokePath (specArc, juce::PathStrokeType (juce::jmax (1.1f, dia * 0.042f),
                                                             juce::PathStrokeType::curved,
                                                             juce::PathStrokeType::rounded));
            }

            g.setColour (juce::Colours::white.withAlpha (0.34f));
            g.drawEllipse (discCirc.reduced (1.1f), 0.85f);
            g.setColour (body.darker (0.45f).withAlpha (0.65f));
            g.drawEllipse (discCirc.reduced (0.4f), 0.95f);
            return;
        }

        if (tokens.frameStyle == PinkXP::FrameStyle::neonTube)
        {
            // Cyber Neon 霓虹双环 REC 按键：四角 HUD 瞄准支架 + 暗烟熏基座 + 双层发光霓虹外环 + 高亮白芯红核
            const float dia    = (float) (cell * kDotCells) * 0.84f;
            const float bezelW = juce::jlimit (2.6f, 5.2f, dia * 0.115f);
            const juce::Rectangle<float> baseCirc ((float) area.getCentreX() - dia * 0.5f,
                                                   (float) area.getCentreY() - dia * 0.5f,
                                                   dia, dia);
            const auto bezelOuter = baseCirc.expanded (bezelW);

            if (! greenScreen)
            {
                // 四角赛博 HUD 支架
                const auto hudBox = bezelOuter.expanded (3.0f).toNearestInt();
                PinkXP::drawPixelCorners (g, hudBox, PinkXP::sel.withAlpha (0.72f),
                                          juce::jlimit (4, 8, (int) (dia * 0.16f)), 1);

                // 外层彩色霓虹辉光
                g.setColour (PinkXP::sel.withAlpha (0.18f));
                g.drawEllipse (bezelOuter, 3.8f);
                g.setColour (kRecRed.withAlpha ((taking ? 0.34f : 0.22f) * juce::jmax (0.35f, glow)));
                g.drawEllipse (bezelOuter.reduced (0.5f), 4.6f);
            }

            // 暗色烟熏圆形基座
            g.setColour (PinkXP::dark.darker (0.55f));
            g.fillEllipse (bezelOuter);

            // 双层发光霓虹外环（主灯管 + 白芯）
            g.setColour (body);
            g.drawEllipse (bezelOuter.reduced (0.8f), 1.65f);
            g.setColour (body.interpolatedWith (juce::Colours::white, 0.58f));
            g.drawEllipse (bezelOuter.reduced (0.8f), 0.8f);

            // 中心高亮霓虹红核
            const auto coreCirc = baseCirc.reduced (dia * 0.13f).translated (0.0f, (float) sink * 0.55f);
            if (! greenScreen && glow > 0.01f)
            {
                g.setColour (kRecRed.withAlpha (0.28f * glow));
                g.fillEllipse (coreCirc.expanded (dia * 0.10f));
            }
            {
                juce::ColourGradient coreGrad (body.interpolatedWith (juce::Colours::white, pressed ? 0.22f : 0.65f),
                                               coreCirc.getCentreX(), coreCirc.getCentreY(),
                                               body.darker (0.32f),
                                               coreCirc.getRight(), coreCirc.getBottom(), true);
                coreGrad.addColour (0.48, body);
                g.setGradientFill (coreGrad);
                g.fillEllipse (coreCirc);
            }
            g.setColour (body.interpolatedWith (juce::Colours::white, 0.55f));
            g.drawEllipse (coreCirc.reduced (0.5f), 0.95f);
            return;
        }

        if (tokens.frameStyle == PinkXP::FrameStyle::machinedChrome)
        {
            // CNC 机械拉丝金属 REC 实体按键：固定拉丝铝外圈 + 凹槽内壁 + 可下沉凸面宝石红按键帽
            const float dia    = (float) (cell * kDotCells) * 0.86f;
            const float bezelW = juce::jlimit (2.5f, 5.5f, dia * 0.115f);
            const juce::Rectangle<float> baseCirc ((float) area.getCentreX() - dia * 0.5f,
                                                   (float) area.getCentreY() - dia * 0.5f,
                                                   dia, dia);
            const auto bezelOuter = baseCirc.expanded (bezelW);
            const bool isDark     = PinkXP::content.getPerceivedBrightness() < 0.45f;

            // 1. 外部投影与录制微光（绿幕跳过半透明外晕避免绿边）
            if (! greenScreen)
            {
                g.setColour (juce::Colours::black.withAlpha (isDark ? 0.36f : 0.22f));
                g.fillEllipse (bezelOuter.translated (0.0f, 1.5f));

                if (glow > 0.01f && taking)
                {
                    g.setColour (kRecRed.withAlpha (0.14f * glow));
                    g.fillEllipse (bezelOuter.expanded (dia * 0.10f));
                }
            }

            // 2. 固定拉丝铝 CNC 环形表圈（对角四段金属拉丝渐变 + 2px 镜面倒角）
            {
                const auto hiChrome  = PinkXP::hl.interpolatedWith (juce::Colours::white, isDark ? 0.55f : 0.82f);
                const auto midChrome = PinkXP::face.interpolatedWith (PinkXP::shdw, isDark ? 0.18f : 0.26f);
                const auto loChrome  = PinkXP::shdw.interpolatedWith (PinkXP::dark, isDark ? 0.52f : 0.38f);
                juce::ColourGradient bezelGrad (hiChrome, bezelOuter.getX(), bezelOuter.getY(),
                                                loChrome, bezelOuter.getRight(), bezelOuter.getBottom(), false);
                bezelGrad.addColour (0.38, midChrome.interpolatedWith (juce::Colours::white, isDark ? 0.16f : 0.34f));
                bezelGrad.addColour (0.62, midChrome.interpolatedWith (juce::Colours::black, isDark ? 0.14f : 0.08f));
                bezelGrad.addColour (0.92, PinkXP::hl.interpolatedWith (juce::Colours::white, 0.28f));
                g.setGradientFill (bezelGrad);
                g.fillEllipse (bezelOuter);

                // 外沿 1px 暗切边 + 内 1px 镜面倒角高光环
                g.setColour (PinkXP::dark.withAlpha (0.80f));
                g.drawEllipse (bezelOuter.reduced (0.5f), 1.05f);

                juce::ColourGradient bevelRim (juce::Colours::white.withAlpha (isDark ? 0.52f : 0.85f),
                                               bezelOuter.getX(), bezelOuter.getY(),
                                               PinkXP::dark.withAlpha (isDark ? 0.58f : 0.36f),
                                               bezelOuter.getRight(), bezelOuter.getBottom(), false);
                g.setGradientFill (bevelRim);
                g.drawEllipse (bezelOuter.reduced (1.5f), 1.0f);
            }

            // 3. 铣削内陷灯座（位于不透明表圈内部，绿幕同样零绿边）
            const auto socket = baseCirc.expanded (1.2f);
            g.setColour (PinkXP::dark.darker (0.40f));
            g.fillEllipse (socket);
            g.setColour (PinkXP::hl.interpolatedWith (juce::Colours::white, 0.45f).withAlpha (0.28f));
            g.drawEllipse (socket.reduced (0.4f), 0.75f);

            // 4. 凸面宝石红 REC 按钮主体（按压/录制时在固定表圈内下沉）
            const float pressShift = (float) sink * 0.60f;
            const auto discCirc = baseCirc.translated (0.0f, pressShift);
            {
                juce::ColourGradient rubyGrad (body.interpolatedWith (juce::Colours::white, pressed ? 0.12f : 0.34f),
                                               discCirc.getX() + dia * 0.36f, discCirc.getY() + dia * 0.28f,
                                               body.darker (0.44f),
                                               discCirc.getRight(), discCirc.getBottom(), true);
                rubyGrad.addColour (0.52, body);
                g.setGradientFill (rubyGrad);
                g.fillEllipse (discCirc);
            }

            // 5. 按钮内部精致车削细沟槽（双环暗槽 + 微亮沿）
            if (dia >= 18.0f)
            {
                const auto grooveR = discCirc.reduced (dia * 0.15f);
                g.setColour (juce::Colours::black.withAlpha (0.26f));
                g.drawEllipse (grooveR, 0.85f);
                g.setColour (juce::Colours::white.withAlpha (0.18f));
                g.drawEllipse (grooveR.reduced (0.8f), 0.7f);
            }

            // 6. 上沿镜面月牙高光弧 + 柔和表镜穹顶反光
            if (! pressed && dia >= 14.0f)
            {
                const float shineH = juce::jmax (3.0f, dia * 0.32f);
                const auto shine = discCirc.reduced (dia * 0.18f, dia * 0.10f).withHeight (shineH);
                juce::ColourGradient domeSpec (juce::Colours::white.withAlpha (0.26f),
                                               shine.getCentreX(), shine.getY(),
                                               juce::Colours::white.withAlpha (0.0f),
                                               shine.getCentreX(), shine.getBottom(), false);
                g.setGradientFill (domeSpec);
                g.fillEllipse (shine);

                juce::Path specArc;
                const float arcR = dia * 0.36f;
                specArc.addCentredArc (discCirc.getCentreX(), discCirc.getCentreY(),
                                       arcR, arcR, 0.0f, -0.72f, 0.72f, true);
                g.setColour (juce::Colours::white.withAlpha (0.52f));
                g.strokePath (specArc, juce::PathStrokeType (juce::jmax (1.1f, dia * 0.042f),
                                                             juce::PathStrokeType::curved,
                                                             juce::PathStrokeType::rounded));
            }

            g.setColour (body.darker (0.58f));
            g.drawEllipse (discCirc.reduced (0.4f), 1.0f);
            return;
        }

        const float dia = (float) (cell * kDotCells) * 0.90f;
        const juce::Rectangle<float> circ ((float) area.getCentreX() - dia * 0.5f,
                                           (float) area.getCentreY() - dia * 0.5f + (float) sink,
                                           dia, dia);

        // 外圈演播室刻度环（绿幕跳过避免绿边；正常与透明模式完整呈现）
        if (! greenScreen)
        {
            const float ringPad = juce::jmax (3.0f, dia * 0.08f);
            const auto outerRing = circ.expanded (ringPad);
            if (tokens.frameStyle == PinkXP::FrameStyle::modernStudio
                || tokens.frameStyle == PinkXP::FrameStyle::frostedGlass)
            {
                g.setColour (taking ? kRecRed.withAlpha (0.42f) : PinkXP::skinHairlineOn (PinkXP::content, 0.24f));
                g.drawEllipse (outerRing, 1.25f);
            }
            else if (tokens.frameStyle == PinkXP::FrameStyle::machinedChrome)
            {
                g.setColour (PinkXP::dark.withAlpha (0.55f));
                g.drawEllipse (outerRing, 1.4f);
                g.setColour (PinkXP::hl.withAlpha (0.55f));
                g.drawEllipse (outerRing.reduced (1.2f), 1.0f);
            }

            if (glow > 0.01f)
            {
                g.setColour (kRecRed.withAlpha ((taking ? 0.14f : 0.08f) * glow));
                g.fillEllipse (circ.expanded (dia * 0.14f));
                if (tokens.frameStyle == PinkXP::FrameStyle::neonTube
                    || tokens.frameStyle == PinkXP::FrameStyle::frostedGlass)
                {
                    g.setColour (kRecRed.withAlpha (0.07f * glow));
                    g.fillEllipse (circ.expanded (dia * 0.26f));
                }
            }

            // 微阴影（未按下时悬浮微抬升）
            if (! pressed && tokens.frameStyle != PinkXP::FrameStyle::neonTube)
            {
                g.setColour (juce::Colours::black.withAlpha (0.18f));
                g.fillEllipse (circ.translated (0.0f, 1.5f));
            }
        }

        // 按钮主体（精致纵渐变 + 顶沿细高光 + 清晰描边）
        {
            juce::ColourGradient discGrad (body.brighter (pressed ? 0.02f : 0.14f),
                                           circ.getCentreX(), circ.getY(),
                                           body.darker (0.12f),
                                           circ.getCentreX(), circ.getBottom(), false);
            g.setGradientFill (discGrad);
            g.fillEllipse (circ);
        }

        if (! pressed && dia >= 14.0f)
        {
            const float shineH = juce::jmax (3.0f, dia * 0.34f);
            const auto shine = circ.reduced (dia * 0.18f, dia * 0.10f).withHeight (shineH);
            juce::ColourGradient spec (juce::Colours::white.withAlpha (tokens.frameStyle == PinkXP::FrameStyle::frostedGlass ? 0.42f : 0.24f),
                                       shine.getCentreX(), shine.getY(),
                                       juce::Colours::white.withAlpha (0.0f),
                                       shine.getCentreX(), shine.getBottom(), false);
            g.setGradientFill (spec);
            g.fillEllipse (shine);
        }

        g.setColour (PinkXP::dark.withAlpha (tokens.frameStyle == PinkXP::FrameStyle::modernStudio ? 0.24f : 0.48f));
        g.drawEllipse (circ.reduced (0.5f), 1.1f);
        return;
    }

    // Pixel XP（及 CRT）：保留标志性 11×11 像素圆盘网格（绿幕/透明模式均完整继承）
    const juce::Colour edge = (tokens.frameStyle == PinkXP::FrameStyle::crtPhosphor) ? PinkXP::sel : PinkXP::dark;
    const int centreCell = kDotCells / 2;

    // 以圆心为原点、按格填充一个圆盘（硬边，无抗锯齿）
    auto drawDisc = [&] (float radiusCells, juce::Colour colour)
    {
        g.setColour (colour);

        const int r = (int) std::ceil (radiusCells);

        for (int gy = -r; gy <= r; ++gy)
        {
            for (int gx = -r; gx <= r; ++gx)
            {
                if ((float) (gx * gx + gy * gy) > radiusCells * radiusCells)
                    continue;

                g.fillRect (origin.x + (centreCell + gx) * cell,
                            origin.y + (centreCell + gy) * cell + sink,
                            cell, cell);
            }
        }
    };

    // 像素阶梯光晕：绿幕下跳过避免半透明红绿混合边，正常与透明模式下正常呈现
    if (glow > 0.01f && ! greenScreen)
    {
        drawDisc (6.3f,  kRecRed.withAlpha (0.02f * glow));
        drawDisc (5.85f, kRecRed.withAlpha (0.035f * glow));
        drawDisc (5.55f, kRecRed.withAlpha (0.06f * glow));
    }

    // 主体：外圈深色描边 + 内部纯色填充
    drawDisc (kDotRadius, edge);
    drawDisc (kDotRim, body);
}

// ==========================================================
// 交互
// ==========================================================
bool RecorderModule::canOpenControlPanelOnDoubleClick (juce::Point<int> panelPos) const
{
    const auto rects = computeRects (getContentBounds());
    if (! rects.formatChip.isEmpty() && rects.formatChip.contains (panelPos))
        return false;
    const auto hit = getDotHitBounds();
    if (! hit.isEmpty() && hit.contains (panelPos))
        return false;
    return true;
}

void RecorderModule::mouseDown (const juce::MouseEvent& e)
{
    ModulePanel::mouseDown (e);   // toFront / 关闭按钮 / 标题栏拖拽 等

    if (isPanelChromePointerActive() || isResizeEdgePoint (e.getPosition()))
        return;

    if (e.mods.isPopupMenu())
        return;

    const auto rects = computeRects (getContentBounds());
    if (! rects.formatChip.isEmpty() && rects.formatChip.contains (e.getPosition()))
    {
        showFormatPopupMenu (rects.formatChip);
        return;
    }

    const auto hit = getDotHitBounds();
    if (! hit.isEmpty() && hit.contains (e.getPosition()))
    {
        dotPressed = true;
        toggleTake();   // 按下即开始 / 结束录制（松手只负责恢复视觉状态）
        repaint (hit.expanded (PinkXP::ui (4)));
    }
}

bool RecorderModule::toyAccepts (juce::Point<int> panelPos) const
{
    if (! ModulePanel::toyAccepts (panelPos) || getControlDrawerBounds().contains (panelPos))
        return false;

    const auto rects = computeRects (getContentBounds());
    if (! rects.formatChip.isEmpty() && rects.formatChip.expanded (2).contains (panelPos))
        return false;

    const auto dotHit = getDotHitBounds();
    if (! dotHit.isEmpty() && dotHit.contains (panelPos))
        return false;

    if ((durationSlider.isVisible() && durationSlider.getBounds().expanded (2).contains (panelPos))
        || (saveButton.isVisible() && saveButton.getBounds().expanded (2).contains (panelPos))
        || (openFolderButton.isVisible() && openFolderButton.getBounds().expanded (2).contains (panelPos))
        || (exportMvButton.isVisible() && exportMvButton.getBounds().expanded (2).contains (panelPos)))
        return false;

    return true;
}

bool RecorderModule::toyHitTest (juce::Point<int> panelPos, ToyHit& out) const
{
    if (! toyAccepts (panelPos))
        return false;

    const auto content = getContentBounds();
    const auto rects   = computeRects (content);
    out.kind = (! rects.header.isEmpty() && panelPos.y <= rects.header.getBottom() + 4) ? 0 : 1;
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

void RecorderModule::mouseUp (const juce::MouseEvent& e)
{
    ModulePanel::mouseUp (e);

    if (! dotPressed)
        return;

    // 录制状态已在 mouseDown 切换；松手只回到「录制中 / 未录制」的常态外观
    dotPressed = false;
    if (PinkXP::Liquid::enabled())
    {
        dotReleasedMs = juce::Time::getMillisecondCounterHiRes();
        startTimerHz (60);
    }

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
        if (formatChipHovered_)
        {
            formatChipHovered_ = false;
            repaint();
        }
        return;
    }

    const auto rects = computeRects (getContentBounds());
    const bool hoverChip = ! rects.formatChip.isEmpty() && rects.formatChip.contains (e.getPosition());
    if (hoverChip != formatChipHovered_)
    {
        formatChipHovered_ = hoverChip;
        repaint (rects.formatChip.expanded (2));
    }

    const auto hit = getDotHitBounds();
    if (hoverChip || (! hit.isEmpty() && hit.contains (e.getPosition())))
        setMouseCursor (juce::MouseCursor::PointingHandCursor);
}

void RecorderModule::mouseExit (const juce::MouseEvent& e)
{
    if (formatChipHovered_)
    {
        formatChipHovered_ = false;
        repaint();
    }
    ModulePanel::mouseExit (e);   // 三种视觉状态完全由「未录制 / 按下 / 录制中」决定
}

ModulePanel::HoverHelp RecorderModule::getHoverHelp (juce::Point<int> localPos) const
{
    const auto rects = computeRects (getContentBounds());
    if (! rects.formatChip.isEmpty() && rects.formatChip.contains (localPos))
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
                               "Click to stop and save this take as a WAV file. "
                               "The folder opens automatically.")
            : y2k::help::make ("Record",
                               "Click to start recording the raw input (before gain) to a "
                               "32-bit float WAV. Click again to stop and save. Up to 1 hour per take.");
        return h;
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

void RecorderModule::toggleTake()
{
    if (recorder.isTaking())
        recorder.stopTake();
    else
        recorder.startTake();

    lastTakeSeconds = -1.0;
    lastStatus.clear();
    repaint();
}

// ==========================================================
// 定时刷新
// ==========================================================
void RecorderModule::timerCallback()
{
    if (dotReleasedMs >= 0.0)
    {
        const bool moving = ! dotPressed && PinkXP::Liquid::enabled()
            && juce::Time::getMillisecondCounterHiRes() - dotReleasedMs < kReleaseMs;
        const auto hit = getDotHitBounds();
        if (! hit.isEmpty())
            repaint (hit);
        if (moving)
            return; // Keep the faster refresh local to the release, without polling the disk.
        dotReleasedMs = -1.0;
        startTimerHz (kTimerHz);
    }

    const bool fileChanged = syncSavedFileFromRecorder();

    if (! isVisuallyActiveInWorkspace())
        return;

    const double takeSecs = recorder.getTakeSeconds();
    const auto   status   = recorder.getStatusText();
    const bool   taking   = recorder.isTaking();

    const bool timeChanged = std::abs (takeSecs - lastTakeSeconds) > 0.05;
    const bool fullChanged = fileChanged || (status != lastStatus) || (taking != lastTaking);

    if (fullChanged || timeChanged)
    {
        lastTakeSeconds = takeSecs;
        lastStatus      = status;
        lastTaking      = taking;
        if (fullChanged)
        {
            repaint();
        }
        else
        {
            const auto r = computeRects (getContentBounds());
            if (! r.time.isEmpty())
                repaint (r.time.expanded (2));
            else
                repaint();
        }
    }
}
