#include "source/ui/HoverHelp.h"
#include "source/ui/ModuleWorkspace.h"
#include "source/ui/PinkXPStyle.h"
#include "source/ui/UiPrefs.h"
#include "source/ui/WindowTools.h"
#include "source/i18n/Localisation.h"
#include "PluginEditor.h"   // 提示窗口的宿主是 Editor：按屏幕坐标定位模块需要 workspace

// ==========================================================
// HoverHelp.cpp —— 悬停提示：文案库 / 开关持久化 / TooltipWindow 解析逻辑
// ==========================================================

namespace y2k::help
{
    juce::String make (const juce::String& title, const juce::String& body)
    {
        if (title.isEmpty()) return body;
        if (body.isEmpty())  return title + "\n";
        return title + "\n" + body;
    }

    // ------------------------------------------------------
    // 开关持久化（走 UiPrefs，与界面语言共用一份偏好文件）
    //   只缓存一个 bool；读写频率极低（只在切换时写）。
    // ------------------------------------------------------
    namespace
    {
        bool gLoaded  = false;
        bool gEnabled = true;

        constexpr const char* kHoverTipKey = "hoverTips";
    }

    bool isEnabled()
    {
        if (! gLoaded)
        {
            gLoaded  = true;
            gEnabled = y2k::prefs::getBool (kHoverTipKey, true);
        }
        return gEnabled;
    }

    void setEnabled (bool shouldBeEnabled)
    {
        gLoaded  = true;
        gEnabled = shouldBeEnabled;
        y2k::prefs::setBool (kHoverTipKey, shouldBeEnabled);
    }

    // ------------------------------------------------------
    // 模块详细说明
    //   文案以英文为源语言（翻译键）；显示时由 PinkXPLookAndFeel::drawTooltip
    //   经 y2k::i18n 按"整段 → 逐行"查表翻译，因此这里保持纯英文 ASCII。
    // ------------------------------------------------------
    juce::String moduleHelp (ModuleType type)
    {
        const auto name = getModuleDisplayName (type);

        switch (type)
        {
            case ModuleType::loudness:
                return make (name,
                    "ITU-R BS.1770-4 loudness at a glance.\n"
                    "- M: momentary LUFS (400 ms window)\n"
                    "- S: short-term LUFS (3 s window)\n"
                    "- I: integrated LUFS (gated, whole programme)\n"
                    "- TP-L / TP-R: true peak (4x oversampled)\n"
                    "- RMS-L / RMS-R: average level of each channel\n"
                    "LED bars or big-number readouts; rows can be hidden behind the gear button.\n"
                    "Integrated resets automatically after a long silence.");

            case ModuleType::oscilloscope:
                return make (name,
                    "Oscilloscope with three views:\n"
                    "- Waveform: pitch-synced or recent time-domain trace (L / R / both)\n"
                    "- X-Y: left vs right plot (stereo shape)\n"
                    "- Lissajous: mid / side figure\n"
                    "Pitch mode locks onto the fundamental (Multi or Single cycle); Recent scrolls freely.\n"
                    "X-Y and Liss auto-zoom to the signal peak with Theme, Dual Accent, studio palettes or dedicated 3-Band custom colours.\n"
                    "Hold to slow down (50x by default), then release to resume. In Interact, adjust the slowdown or choose Complete freeze.\n"
                    "Display type, sync mode, colour scheme, scatter and hold slow-mo options sit behind the gear button.");

            case ModuleType::spectrum:
                return make (name,
                    "Real-time spectrum analyser (20 Hz - 20 kHz, log / mel / linear axis).\n"
                    "- Hover the graph to read frequency, level and note name.\n"
                    "- Press and hold the mouse on the graph for bullet time: the "
                    "fall-off slows to 1/50 speed (ghost colour) until you release.\n"
                    "Open the View tab to set the direction and frequency order.\n"
                    "Peak hold, sharpening, slope, curve style, channel view and FFT scale all sit behind the gear button.");

            case ModuleType::phase:
                return make (name,
                    "Stereo phase toolkit.\n"
                    "- Goniometer: mid / side vector scope of L and R\n"
                    "- Correlation: +1 mono-safe, 0 very wide, -1 out of phase\n"
                    "- Width and Balance bars\n"
                    "Each view can be shown or hidden behind the gear button.\n"
                    "A needle that sits below 0 means parts will cancel in mono.");

            case ModuleType::dynamics:
                return make (name,
                    "Dynamics overview: peak and RMS bars for L / R, crest factor (peak minus RMS),\n"
                    "dynamic range (DR) and a crest history graph.\n"
                    "Choose Band energy in Display style to adjust each band's meter floor independently.\n"
                    "Hover the history graph to read values.");

            case ModuleType::lufsRealtime:
                return make (name,
                    "Large real-time loudness readout (LUFS).\n"
                    "- M: momentary loudness - 400 ms window, reacts fastest.\n"
                    "- S: short-term loudness - 3 s window, the usual main number.\n"
                    "- I: integrated loudness - gated average over the whole programme.\n"
                    "The loudness part of the Loudness module on its own, for compact layouts.");

            case ModuleType::truePeak:
                return make (name,
                    "True Peak and RMS for left and right.\n"
                    "- TP-L / TP-R: true peak in dBTP, 4x oversampled - catches "
                    "inter-sample peaks that sample meters miss.\n"
                    "- RMS-L / RMS-R: average signal level in dBFS.\n"
                    "Keep true peak under -1 dBTP for streaming platforms.");

            case ModuleType::oscilloscopeWave:
                return make (name,
                    "Pure waveform scope.\n"
                    "- L / R / Both: choose which channel to draw.");

            case ModuleType::phaseCorrelation:
                return make (name,
                    "Phase correlation meter.\n"
                    "+1 = mono compatible, 0 = very wide / unrelated, "
                    "-1 = out of phase (cancels when summed to mono).");

            case ModuleType::phaseBalance:
                return make (name,
                    "Left / right balance meter: shows which side is louder. "
                    "Centre means the mix is balanced.");

            case ModuleType::dynamicsMeters:
                return make (name,
                    "Peak and RMS meters for left and right side by side. "
                    "The gap between Peak and RMS shows how punchy the signal is.");

            case ModuleType::dynamicsDr:
                return make (name,
                    "Dynamic range (DR): short-term and integrated.\n"
                    "Higher = more dynamic, lower = more compressed / limited.");

            case ModuleType::dynamicsCrest:
                return make (name,
                    "Crest factor history (peak-to-RMS in dB) scrolling over time.\n"
                    "- SPAN: visible time window (1 - 35 s).\n"
                    "Hover the graph to read values.");

            case ModuleType::waveform:
                return make (name,
                    "Scrolling waveform history.\n"
                    "- Colour by: pitch / loudness (with Theme / Dual Accent / Chromatic / studio colour maps), or dedicated sibilance highlight.\n"
                    "- Press and hold the picture to freeze it, release to continue from live.\n"
                    "Set scroll direction, speed and channel layout in View. Adjust the sibilance threshold in Analysis.\n"
                    "Hover to read time and level (the note name appears while frozen).");

            case ModuleType::vuMeter:
                return make (name,
                    "Analogue-style VU needle (combined L + R RMS, dBFS).\n"
                    "Fast rise, slow mechanical fall - like a real VU.\n"
                    "Dial style, needle style and the signal LED sit behind the gear button.\n"
                    "LED: off = no signal, green = signal, red = hot.");

            case ModuleType::spectrogram:
                return make (name,
                    "Real-time spectrogram: frequency over time, scrolling continuously.\n"
                    "- Press and hold the picture to freeze it, release to continue from live.\n"
                    "Choose Standard or Theme exclusive and adjust contours in Style. Set time warp in Analysis.\n"
                    "Open the View tab to set the direction and frequency order.\n"
                    "Hover to read frequency, time and note name.");

            case ModuleType::spectrogram3d:
                return make (name,
                    "3D spectrum waterfall seen from above - recent spectra roll "
                    "back into the distance.\n"
                    "Set frequency order, scroll speed and camera view in View. Choose a colour mode in Style.");

            case ModuleType::stereoField:
                return make (name,
                    "Stereo field radar. Direction = L / R balance, distance = level.\n"
                    "Auto-scales to the recent peak; the dB rings show the current scale.\n"
                    "Display style (Square, Glow, Radar Fan, Theme exclusive), Radar Fan layering & balance pointer, fade speed, auto zoom, colour mode and dedicated 3-Band custom colours sit behind the gear button.");

            case ModuleType::stereoMap:
                return make (name,
                    "Stereo image per frequency band.\n"
                    "- PAN: where each band sits between L and R.\n"
                    "- MONO: how much of each band survives a mono fold-down "
                    "(lower = more cancellation).\n"
                    "Press and hold for bullet time.\n"
                    "Open the View tab to set the direction and frequency order.\n"
                    "Hover to read frequency, value and note name. Mode and FFT scale sit behind the gear button.");

            case ModuleType::virtuPet:
                return make (name,
                    "An audio-powered pixel pet.\n"
                    "Play music to hatch the egg and keep it fed - long silence makes "
                    "it hungry. Drag it around to carry it.");

            case ModuleType::milkdrop:
                return make (name,
                    "MilkDrop visualiser (projectM) dancing to bass / mid / treble.\n"
                    "- Click it to show the control bar: presets, auto, color, "
                    "effects, wave, tweak.\n"
                    "- Keys: Left / Right = prev / next preset, Space = random.\n"
                    "- Heart (bottom right) saves the preset to your Likes.\n"
                    "- Switch button (bottom right) flips between all presets and your "
                    "Likes folder (Y2Kmeter/milkdrop_presets_like in your user data folder).");

            case ModuleType::tempoKey:
                return make (name,
                    "Real-time BPM and musical key detection.\n"
                    "- START / STOP, RESET the analysis window.\n"
                    "- Click BPM or KEY for a detail bubble.\n"
                    "The bar shows confidence. Runs only while this module exists.");

            case ModuleType::recorder:
                return make (name,
                    "Always-on recorder of the raw input (before gain), "
                    "32-bit float WAV.\n"
                    "- Red dot: start / stop a recording (up to 1 hour).\n"
                    "- SAVE LAST N s: grab the last N seconds from the 60 s buffer.\n"
                    "The folder opens after saving.");

            case ModuleType::systemMonitor:
                return make (name,
                    "Computer status: CPU, GPU, temperatures, memory, video memory, disk, network and battery.\n"
                    "Style (cards / bars / graphs / compact), items, refresh rate and units sit behind the gear button.\n"
                    "Hover a temperature to see where it comes from.\n"
                    "On Windows the CPU temperature is read from HWiNFO or LibreHardwareMonitor when one of them is running.\n"
                    "Read-only: it only reads public system counters and installs no drivers.");

            case ModuleType::utility:
                return make (name,
                    "Handy desk tools in one module.\n"
                    "Choose the tool behind the gear button: calculator, colour picker, stopwatch, timer,\n"
                    "audio calculator (tempo / note / gain / samples), clock or notes.\n"
                    "Each tool keeps its contents when you switch away and back.");

            case ModuleType::wovenScope:
                return make (name,
                    "Integrated scrolling waveform history + multi-strand woven oscilloscope.\n"
                    "Drag the seam on the canvas to adjust the split ratio (double-click to reset 50%).\n"
                    "Hold the canvas to freeze; pick a style preset, switch unified colour maps (Theme / Dual Accent / MiniMeter / Heat / Magma / Inferno / Plasma / Ice / Viridis / Mono / Pitch), or stack up to 3 weave layers behind the gear button.");

            case ModuleType::harmonicRoll:
                return make (name,
                    "Real-time pitch transcription, chord readout and sub-cent chromatic tuner.\n"
                    "Uses 16384-pt harmonic matching, overtone cancellation and YIN sub-bass lock (works cleanly on piano, 808 bass and polyphonic chords).\n"
                    "Click or drag the vertical piano keys to audition pure sine waves with wave-pulse feedback; hold the roll canvas to freeze.\n"
                    "In View, toggle Piano roll, Chroma wheel and Tuner separately. All three are on by default.");

            case ModuleType::visualStage:
                return make (name,
                    "8-mode polar audio visualizer with orthogonal Skin & Theme craft (spawns with a random curated mode).\n"
                    "Modes: Orbital Ring, Sonic Sonar, Wireframe 3D/4D, Polar Wave, Lissajous Rose, Vortex Tunnel, Gravity Nebula, and Prism Kaleido.\n"
                    "Change the style and colors to update the geometry, lighting and frame. Drag 3D wireframes or rose curves, or hold to attract particles.");

            case ModuleType::winampPlayer:
                return make (name,
                    "Classic Winamp 2.x audio player (Standalone only) with 10-band EQ, playlist editor, magnetic Album Cover / Spinning Vinyl deck (ART), Follow System Playing (SMTC / macOS), and .wsz skin engine.\n"
                    "- Click ART on the titlebar (or right-click) to toggle the magnetic square album cover & spinning pixel vinyl deck.\n"
                    "- Click the bottom-right lightning badge (or right-click) to browse 105,000+ skins online via Winamp Skin Museum or drag-and-drop audio / playlists / .wsz skins directly onto the player.");

            case ModuleType::liquidChrome:
                return make (name, "Click for ripples. Drag the liquid and release to watch it spring back, even in silence. Choose a shape and a finish in settings.");

            case ModuleType::stereoSpeakers:
                return make (name, "Pick one of eight speaker designs in settings. Each cone follows the bass in its channel. Treble lights up the rings.");

            case ModuleType::trackCard:
                return make (name,
                    "Producer & DAW screen-recording Track Card nameplate (Standalone & VST3/AU).\n"
                    "- Double-click title, producer credit, BPM, or Key directly on the card to edit inline; drop any PNG/JPG onto the cover slot.\n"
                    "- Features fixed Y2K METER // FREE silkscreen, manual BPM & Key entry, drag-and-drop cover art, and live DAW BAR sync in VST3/AU.");

            default:
                break;
        }

        return make (name, {});
    }

    juce::String moduleTitleUsage (bool isFloating, bool layoutLocked)
    {
        if (layoutLocked)
            return "Layout locked: moving, resizing and closing are disabled.";

        if (isFloating)
            return juce::String ("Drag title: move window. Double-click title: full screen.\n")
                 + kAltDragModuleTip + "\n"
                 + kCtrlWheelResizeTip;

        return juce::String ("Drag title: move. Drag edges: resize.\n"
                             "Double-click title: maximise / restore.\n")
             + kAltDragModuleTip + "\n"
             + kCtrlWheelResizeTip
             + "\nRight-click: add modules or turn these tips off.";
    }
}

// ==========================================================
// Y2KTooltipWindow
// ==========================================================
namespace y2k::help
{
    TipMotion::TipMotion()
    {
        setInterceptsMouseClicks (false, false);
        setAccessible (false);
        setAlwaysOnTop (true);
        getProperties().set ("toy.optOut", true);
        y2k::ui::setGlSafeImageCache (*this, true);
    }

    bool TipMotion::isCurrent() const noexcept
    {
        return appearance == PinkXP::getAppearanceGeneration() && fonts == PinkXP::getFontGeneration()
            && language == y2k::i18n::getGeneration() && scale == PinkXP::uiScale();
    }

    void TipMotion::paint (juce::Graphics& g)
    {
        if (! leaving || isCurrent())
            getPinkXPLookAndFeel().drawTooltip (g, text, getWidth(), getHeight());
    }

    void TipMotion::resetPose()
    {
        frames.reset();
        if (moving != nullptr)
        {
            moving->setTransform ({});
            moving->setAlpha (1.f);
            moving = nullptr;
        }
        amount = 1.f;
    }

    void TipMotion::cancel()
    {
        resetPose();
        if (auto* parent = getParentComponent())
            parent->removeChildComponent (this);
        leaving = false;
    }

    void TipMotion::show (juce::Component& target)
    {
        cancel();
        appearance = PinkXP::getAppearanceGeneration();
        fonts = PinkXP::getFontGeneration();
        language = y2k::i18n::getGeneration();
        scale = PinkXP::uiScale();
        if (onDismiss) // The native peer stays still. Only its child moves.
        {
            setBounds (target.getLocalBounds());
            target.addAndMakeVisible (*this);
            repaint();
        }
        if (! PinkXP::isClickThroughBackdrop() && ! WindowTools::prefersReducedMotion())
            start (onDismiss ? *this : target, false);
    }

    void TipMotion::dismiss (juce::Component& target, bool animate)
    {
        auto* host = onDismiss ? &target : target.getParentComponent();
        if (! animate || text.isEmpty()
            || ! isCurrent() || ! y2k::help::isEnabled() || ! host || ! host->isVisible()
            || host->isCurrentlyBlockedByAnotherModalComponent() || PinkXP::isClickThroughBackdrop()
            || juce::ModifierKeys::getCurrentModifiers().isAnyMouseButtonDown()
            || WindowTools::prefersReducedMotion())
        {
            leaving = true;
            finish();
            return;
        }
        if (leaving) return;
        const auto reached = amount;
        if (! onDismiss)
        {
            cancel();
            setBounds (target.getBounds());
            host->addAndMakeVisible (*this);
            repaint();
        }
        amount = reached;
        start (*this, true);
    }

    void TipMotion::finish()
    {
        if (leaving)
        {
            cancel();
            text.clear();
            if (onDismiss) onDismiss();
            return;
        }
        resetPose();
    }

    void TipMotion::start (juce::Component& target, bool exit)
    {
        moving = &target;
        leaving = exit;
        started = juce::Time::getMillisecondCounterHiRes();
        origin = exit ? amount : 0.f;
        // The clock copies its subscriber list before dispatch. A callback can
        // outlive the window even when the RAII subscription has been reset.
        frames = y2k::UiFrameClock::instance().subscribe ([weak = SafePointer<TipMotion> (this)]
        {
            if (auto* plate = weak.getComponent())
                plate->advance (juce::Time::getMillisecondCounterHiRes());
        });
        advance (started);
    }

    void TipMotion::advance (double now)
    {
        if (! frames.isActive()) return;
        const float t = (float) ((now - started) / (leaving ? 108.0 : 154.0));
        // On the first tick a native host is still opening. From the next
        // tick on, an invalidated entrance must not snap to fully visible.
        if (moving == nullptr || (t > 0.f && (! isCurrent() || ! y2k::help::isEnabled()
            || ! moving->isVisible() || ! moving->getParentComponent()
            || ! moving->getParentComponent()->isVisible() || PinkXP::isClickThroughBackdrop()
            || juce::ModifierKeys::getCurrentModifiers().isAnyMouseButtonDown())))
        {
            if (auto* window = dynamic_cast<juce::TooltipWindow*> (moving.getComponent()))
            {
                resetPose();
                text.clear();
                window->hideTip();
            }
            else
            {
                leaving = true;
                finish();
            }
            return;
        }
        if (t >= 1.f)
        {
            finish();
            return;
        }

        // Monotonic travel, no spring overshoot or flicker. Restore the exact
        // identity at rest so fractional desktop scales never soften type.
        const float p = juce::jmax (0.f, t);
        amount = leaving ? origin * (1.f - p * p) : 1.f - (1.f - p) * (1.f - p);
        const auto b = moving->getBounds().toFloat();
        const float q = 1.f - amount, dx = q * (float) PinkXP::ui (6);
        juce::AffineTransform pose;
        using Skin = PinkXP::SkinId;
        switch (PinkXP::getCurrentSkin())
        {
            case Skin::pinkXP:
                // Keep bitmapped lettering on integer pixels.
                pose = PinkXP::getSkinVariant (Skin::pinkXP) == 0
                     ? pose.translated (0.f, std::floor (dx * .5f))
                     : pose.translated (-std::floor (dx * .5f), std::floor (dx * .5f));
                break;
            case Skin::pixelClassic:
                pose = pose.translated (std::floor (dx * .5f), 0.f); break;
            case Skin::chrome:
                pose = PinkXP::getSkinVariant (Skin::chrome) == 0
                     ? pose.translated (dx * .7f, 0.f)
                     : pose.scaled (1.f - .06f * q, 1.f, b.getCentreX(), b.getCentreY());
                break;
            case Skin::glass:
                pose = pose.scaled (1.f - .035f * q, 1.f - .035f * q, b.getCentreX(), b.getCentreY())
                           .translated (0.f, dx * .5f); break;
            case Skin::modern: // a quiet dissolve
                break;
            case Skin::neon:
                pose = pose.translated (0.f, -dx * .5f); break;
            case Skin::crt:
                pose = pose.scaled (1.f, 1.f - .18f * q, b.getCentreX(), b.getCentreY()); break;
            case Skin::blueberryMD:   // cartridge slides into the latch
                pose = pose.translated (-dx, 0.f); break;
            case Skin::midnightVCD:   // OSD opens outward from a scan line
                pose = pose.scaled (1.f, 1.f - .24f * q, b.getCentreX(), b.getCentreY()); break;
            case Skin::dolphinDeck:   // motorised fascia rises
                pose = pose.translated (0.f, dx); break;
            case Skin::purikura:      // settle the upper corner of a loose print
                pose = pose.rotated (-.022f * q, b.getX(), b.getY()).translated (dx * .4f, dx * .35f); break;
            case Skin::basementRave:  // diagonal ticket feed
                pose = pose.translated (dx, -dx * .62f); break;
            case Skin::flipPhone:     // LCD folds up around the bottom hinge
                pose = pose.scaled (1.f, 1.f - .35f * q, b.getCentreX(), b.getBottom()); break;
            case Skin::airPop:        // A bubble inflates as it lifts off the valve.
                pose = pose.scaled (1.f - .09f*q, 1.f - .21f*q, b.getCentreX(), b.getBottom())
                           .translated (0.f, dx*.8f); break;
            case Skin::miniDV:        // Lens zoom and focus settle on the centre.
                pose = pose.scaled (1.f - .14f*q, 1.f - .14f*q, b.getCentreX(), b.getCentreY()); break;
            case Skin::redline:       // Fast left-to-right entry on the rising stripe.
                pose = pose.translated (-dx*1.6f, dx*.34f); break;
            default: break;
        }
        // Top-level peers cannot grow across a DPI seam. Keep the *entire*
        // outline inside the native popup, including the tilted print.
        if (onDismiss && ! b.isEmpty())
        {
            const auto footprint = b.transformedBy (pose);
            const auto safe = b.getUnion (footprint);
            pose = pose.translated (-safe.getX(), -safe.getY())
                       .scaled (b.getWidth() / safe.getWidth(), b.getHeight() / safe.getHeight())
                       .translated (b.getX(), b.getY());
        }
        moving->setTransform (pose);
        moving->setAlpha (amount);
    }
}

Y2KTooltipWindow::Y2KTooltipWindow (juce::Component* parentComponent)
    : Y2KTooltipWindow (parentComponent, false)
{
}

Y2KTooltipWindow::Y2KTooltipWindow (juce::Component* parentComponent, bool manual)
    : juce::TooltipWindow (parentComponent, kTipDelayMs), manualPolling (manual)
{
    // 绘制交给 PinkXP LookAndFeel（drawTooltip / getTooltipBounds）
    setLookAndFeel (&getPinkXPLookAndFeel());

    // JUCE defaults to opaque, which clips the underlying card out of
    // all four corners. Skins may change while this window is alive.
    setOpaque (false);

    // 提示框本身永不拦截鼠标：
    //   · 避免出现在光标下时抢走 hover（TooltipWindow::mouseEnter 会立即隐藏自己）；
    //   · getComponentUnderMouse 永远不会命中提示框本身。
    setInterceptsMouseClicks (false, false);

    // 提示框内容静态，但常悬停在 Milkdrop / 示波器等每帧刷新的模块上方：
    //   挂位图缓存，避免每帧重新排版 + 逐字绘制（mac 上曾占 GL 线程约 10%）
    y2k::ui::setGlSafeImageCache (*this, true);

    // 按需在提示真正弹出（visibilityChanged -> visible）时才启动 8Hz 旧提示回收守卫，空闲态 0 唤醒
}

Y2KTooltipWindow::~Y2KTooltipWindow()
{
    staleTipGuard.stopTimer();
    motion.cancel();
    setLookAndFeel (nullptr);
}

void Y2KTooltipWindow::displayTip (juce::Point<int> pos, const juce::String& tip)
{
    motion.text = tip;
    juce::TooltipWindow::displayTip (pos, tip);
}

void Y2KTooltipWindow::visibilityChanged()
{
    if (isVisible())
    {
        motion.show (*this);
        if (! manualPolling)
            staleTipGuard.startTimerHz (8);
    }
    else
    {
        staleTipGuard.stopTimer();
        motion.dismiss (*this);
    }
}

void Y2KTooltipWindow::StaleTipGuard::timerCallback()
{
    if (! owner.isVisible())
    {
        stopTimer();
        return;
    }

    auto* under = juce::Desktop::getInstance().getMainMouseSource().getComponentUnderMouse();

    // 鼠标在别的窗口（或已经不在任何组件上）：本提示窗口无法再被 JUCE
    //   的定时器更新，直接收起，避免留下上一个组件 / 模块的说明。
    if (! y2k::help::isEnabled() || ! owner.hasCurrentStyle() || PinkXP::isClickThroughBackdrop()
        || under == nullptr || under->getPeer() != owner.getPeer())
    {
        owner.motion.text.clear(); // Never leave a release behind another peer.
        owner.hideTip();
    }
}

juce::String Y2KTooltipWindow::getTipFor (juce::Component& c)
{
    auto text = resolveTipFor (c);
    if (text.isNotEmpty())
    {
        if (motion.isLeaving()) motion.cancel();
        motion.text = text;
    }
    return text;
}

juce::String Y2KTooltipWindow::resolveTipFor (juce::Component& c)
{
    if (! y2k::help::isEnabled())
        return {};

    // 透明穿底模式下不弹任何悬停提示，避免遮挡下方程序操作
    if (PinkXP::isClickThroughBackdrop())
        return {};

    // 拖拽 / 按下期间不出提示（与 JUCE 默认行为一致）
    if (juce::ModifierKeys::getCurrentModifiers().isAnyMouseButtonDown())
        return {};

    // Standalone 不在前台时不打扰（插件形态由宿主决定前后台，跳过此判断）
    if (juce::JUCEApplicationBase::isStandaloneApp() && ! juce::Process::isForegroundProcess())
        return {};

    if (c.isCurrentlyBlockedByAnotherModalComponent())
        return {};

    // 静止判定：仪表内容区的说明只在鼠标停住一会儿后出现
    const auto now   = juce::Time::getMillisecondCounter();
    const auto mouse = juce::Desktop::getMousePosition();
    if (mouse.getDistanceFrom (lastPollPos) > kStillTolerancePx)
    {
        lastPollPos  = mouse;
        stillSinceMs = now;
    }

    auto* host = getParentComponent();

    // 鼠标位置实际所在的模块：按屏幕坐标 + z-order 解析，**不依赖** JUCE 的
    //   "鼠标下组件"。macOS 上 Milkdrop 的控制栏是一个独立的子 NSWindow，鼠标
    //   落在它上面时主窗口收不到任何鼠标事件 → JUCE 的命中结果会一直停在
    //   上一个模块 / 控件上，于是"悬停 Milkdrop 的画面/颜色按钮却弹出别的
    //   模块介绍"（抬头的模块说明也一样）。
    //   浮动态各自的提示窗口没有 workspace 上下文，panelAtMouse 保持 nullptr，
    //   直接走组件链（浮动窗口本身就在鼠标下，命中是新鲜的）。
    ModulePanel* panelAtMouse = nullptr;
    if (auto* editor = dynamic_cast<Y2KmeterAudioProcessorEditor*> (host))
        if (auto* ws = editor->getWorkspace())
            panelAtMouse = ws->getModuleAtScreenPoint (mouse);

    auto tipForPanel = [&] (ModulePanel& panel) -> juce::String
    {
        // 模块自带原生提示窗口（macOS Milkdrop）：内容区（含控制栏）由模块
        //   自己的 overlay 轮询出提示 —— 这里再出只会重复，且 Editor 的提示
        //   绘制在原生 GL 视图之下本来就看不见。标题栏不在此范围（照常出提示）。
        if (panel.usesNativeOverlayTips()
            && panel.getContentBounds().contains (panel.getLocalPoint (nullptr, mouse)))
            return {};

        const auto info = panel.getHoverHelp (panel.getLocalPoint (nullptr, mouse));
        if (info.text.isEmpty())
            return {};

        if (info.contentZone && (now - stillSinceMs) < kContentStillMs)
            return {};

        if (info.contentZone && ! info.text.contains (y2k::help::kAltDragModuleTip))
            return info.text + "\n\n" + y2k::help::kAltDragModuleTip;

        return info.text;
    };

    for (auto* p = &c; p != nullptr; p = p->getParentComponent())
    {
        // 模块面板（含其任意子组件，如 Milkdrop 的 GLView）
        //   注意：模块里的 juce 按钮 / 滑块本身是 TooltipClient，会在下面的分支
        //   先于面板命中；只有"没有文案的子组件 / 面板自身"才走到这里。
        if (auto* panel = dynamic_cast<ModulePanel*> (p))
        {
            // workspace 内有可信的坐标命中时以它为准（覆盖过期命中 / 模块重叠）
            if (panelAtMouse != nullptr)
                return tipForPanel (*panelAtMouse);

            // 浮动窗口：面板必须真的在鼠标下才采信
            if (panel->getScreenBounds().contains (mouse))
                return tipForPanel (*panel);

            return {};
        }

        if (auto* client = dynamic_cast<juce::TooltipClient*> (p))
        {
            // 过期命中保护：起点控件已经不在鼠标下时不能采信它的文案
            if (p->getScreenBounds().contains (mouse))
            {
                const auto tip = client->getTooltip();
                if (tip.isNotEmpty())
                    return tip;
            }
        }

        if (p == host)
            break;
    }

    // 组件链没走到模块（例如"鼠标下组件"仍停留在空白画布 / Editor 上）
    //   时，用屏幕坐标命中的模块兜底。
    if (panelAtMouse != nullptr)
        return tipForPanel (*panelAtMouse);

    return {};
}
