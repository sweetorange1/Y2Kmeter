// ============================================================================
// tests/module_edge_resize_test.cpp
//   Regression suite verifying that dragging ANY module's border resize hotzone
//   (when the cursor is already a double-headed resize arrow) ALWAYS resizes
//   the module cleanly and NEVER triggers internal hold/press/drag effects
//   (3D orbit, rose warp, gravity attractor, bullet-time slow-mo, freeze,
//    piano key audition, seam drag, recording toggle, utility tab switch,
//    Milkdrop overlay buttons), across both 1.0x and 1.5x UI scale, while
//   preserving all interior canvas interactions as well as locked/floating modes.
// ============================================================================

#include <JuceHeader.h>

#include "source/analysis/AnalyserHub.h"
#include "source/ui/ModuleWorkspace.h"
#include "source/ui/PinkXPStyle.h"
#include "source/ui/modules/HarmonicRollModule.h"
#include "source/ui/modules/MilkdropModule.h"
#include "source/ui/modules/OscilloscopeModule.h"
#include "source/ui/modules/RecorderModule.h"
#include "source/ui/modules/SpectrogramModule.h"
#include "source/ui/modules/SpectrumModule.h"
#include "source/ui/modules/StereoMapModule.h"
#include "source/ui/modules/UtilityModule.h"
#include "source/ui/modules/VisualStageModule.h"
#include "source/ui/modules/WaveformModule.h"
#include "source/ui/modules/WovenScopeModule.h"

#include <cmath>
#include <iostream>
#include <memory>

namespace
{

int gPass = 0;
int gFail = 0;

void check (bool cond, const juce::String& name, const juce::String& detail = {})
{
    if (cond)
    {
        ++gPass;
        std::cout << "[PASS] " << name.toStdString() << "\n";
    }
    else
    {
        ++gFail;
        std::cerr << "[FAIL] " << name.toStdString();
        if (detail.isNotEmpty())
            std::cerr << " | " << detail.toStdString();
        std::cerr << "\n";
    }
}

juce::MouseEvent makeEvent (juce::Component& comp,
                            juce::Point<int> localPos,
                            juce::ModifierKeys mods,
                            juce::Point<int> downPos,
                            bool isDrag = false)
{
    auto src = juce::Desktop::getInstance().getMainMouseSource();
    const auto now = juce::Time::getCurrentTime();
    return juce::MouseEvent (src, localPos.toFloat(), mods,
                             0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
                             &comp, &comp, now, downPos.toFloat(), now, 1, isDrag);
}

bool isResizeCursor (const juce::MouseCursor& cur) noexcept
{
    return cur == juce::MouseCursor::LeftRightResizeCursor
        || cur == juce::MouseCursor::UpDownResizeCursor
        || cur == juce::MouseCursor::TopLeftCornerResizeCursor
        || cur == juce::MouseCursor::TopRightCornerResizeCursor
        || cur == juce::MouseCursor::BottomLeftCornerResizeCursor
        || cur == juce::MouseCursor::BottomRightCornerResizeCursor;
}

struct DragResult
{
    juce::MouseCursor cursorBeforePress;
    juce::Rectangle<int> boundsBefore;
    juce::Rectangle<int> boundsAfterDrag;
    juce::Rectangle<int> boundsAfterUp;
    bool chromeActiveDuringDrag = false;
};

DragResult runBorderDrag (juce::Component& host,
                          ModulePanel& panel,
                          juce::Point<int> startLocal,
                          juce::Point<int> deltaParent,
                          std::function<void()> onMidDrag = {})
{
    DragResult r;
    r.boundsBefore = panel.getBounds();

    const auto leftDown = juce::ModifierKeys (juce::ModifierKeys::leftButtonModifier);
    const auto noMods   = juce::ModifierKeys();

    // Hover first so cursor updates exactly like real user interaction
    panel.mouseMove (makeEvent (panel, startLocal, noMods, startLocal, false));
    r.cursorBeforePress = panel.getMouseCursor();

    const auto startParent = panel.getPosition() + startLocal;
    const auto endParent   = startParent + deltaParent;

    panel.mouseDown (makeEvent (panel, startLocal, leftDown, startLocal, false));

    const auto midParent = startParent + juce::Point<int> (deltaParent.x / 2, deltaParent.y / 2);
    const auto midLocal  = midParent - panel.getPosition();
    panel.mouseDrag (makeEvent (panel, midLocal, leftDown, startLocal, true));
    r.chromeActiveDuringDrag = panel.isPanelChromePointerActive();
    if (onMidDrag)
        onMidDrag();

    const auto endLocal = endParent - panel.getPosition();
    panel.mouseDrag (makeEvent (panel, endLocal, leftDown, startLocal, true));
    r.boundsAfterDrag = panel.getBounds();

    const auto upLocal = endParent - panel.getPosition();
    panel.mouseUp (makeEvent (panel, upLocal, noMods, startLocal, true));
    r.boundsAfterUp = panel.getBounds();
    juce::ignoreUnused (host);
    return r;
}

void testVisualStagePolarRadar (AnalyserHub& hub)
{
    PinkXP::setUiScale (1.0f);
    juce::Component host;
    host.setBounds (0, 0, 1200, 800);

    VisualStageModule mod (hub);
    host.addAndMakeVisible (mod);
    mod.setBounds (100, 100, 320, 260);

    // Test all interactive Polar Radar modes (3D Wireframe, Lissajous Rose, Gravity Nebula) + Orbital Ring
    const int modes[] = {
        (int) VisualStageModule::Mode::wireframe3D,
        (int) VisualStageModule::Mode::lissajousRose,
        (int) VisualStageModule::Mode::gravityNebula,
        (int) VisualStageModule::Mode::orbitalRing
    };

    for (int m : modes)
    {
        mod.setParamValue ("polar_mode", (double) m);
        mod.setBounds (100, 100, 320, 260);

        const juce::String prefix = "PolarRadar[mode=" + juce::String (m) + "]";

        // 1) Left edge inside contentBounds overlap (x=4 is in [2, 8))
        {
            bool triggeredHold = false;
            float midAttractor = 0.0f;
            const auto r = runBorderDrag (host, mod, { 4, 140 }, { -24, 0 }, [&]()
            {
                triggeredHold = mod.isInteractiveDragging();
                midAttractor  = mod.getAttractorStrength();
            });
            check (r.cursorBeforePress == juce::MouseCursor::LeftRightResizeCursor,
                   prefix + " left edge shows LeftRightResizeCursor");
            check (r.boundsAfterDrag.getWidth() == 344 && r.boundsAfterDrag.getX() == 76,
                   prefix + " left edge drag resizes module width",
                   "got " + r.boundsAfterDrag.toString());
            check (! triggeredHold && midAttractor == 0.0f,
                   prefix + " left edge drag does NOT trigger interactive hold/orbit/attractor");
        }

        // 2) Right edge inside contentBounds overlap (x=w-4)
        mod.setBounds (100, 100, 320, 260);
        {
            bool triggeredHold = false;
            float midAttractor = 0.0f;
            const auto r = runBorderDrag (host, mod, { mod.getWidth() - 4, 140 }, { 30, 0 }, [&]()
            {
                triggeredHold = mod.isInteractiveDragging();
                midAttractor  = mod.getAttractorStrength();
            });
            check (r.cursorBeforePress == juce::MouseCursor::LeftRightResizeCursor,
                   prefix + " right edge shows LeftRightResizeCursor");
            check (r.boundsAfterDrag.getWidth() == 350,
                   prefix + " right edge drag resizes module width",
                   "got " + r.boundsAfterDrag.toString());
            check (! triggeredHold && midAttractor == 0.0f,
                   prefix + " right edge drag does NOT trigger interactive hold");
        }

        // 3) Bottom edge inside contentBounds overlap (y=h-4)
        mod.setBounds (100, 100, 320, 260);
        {
            bool triggeredHold = false;
            float midAttractor = 0.0f;
            const auto r = runBorderDrag (host, mod, { 160, mod.getHeight() - 4 }, { 0, 28 }, [&]()
            {
                triggeredHold = mod.isInteractiveDragging();
                midAttractor  = mod.getAttractorStrength();
            });
            check (r.cursorBeforePress == juce::MouseCursor::UpDownResizeCursor,
                   prefix + " bottom edge shows UpDownResizeCursor");
            check (r.boundsAfterDrag.getHeight() == 288,
                   prefix + " bottom edge drag resizes module height",
                   "got " + r.boundsAfterDrag.toString());
            check (! triggeredHold && midAttractor == 0.0f,
                   prefix + " bottom edge drag does NOT trigger interactive hold");
        }

        // 4) Bottom-right corner (x=w-4, y=h-4)
        mod.setBounds (100, 100, 320, 260);
        {
            bool triggeredHold = false;
            const auto r = runBorderDrag (host, mod, { mod.getWidth() - 4, mod.getHeight() - 4 }, { 20, 16 }, [&]()
            {
                triggeredHold = mod.isInteractiveDragging();
            });
            check (r.cursorBeforePress == juce::MouseCursor::BottomRightCornerResizeCursor,
                   prefix + " bottom-right corner shows BottomRightCornerResizeCursor");
            check (r.boundsAfterDrag.getWidth() == 340 && r.boundsAfterDrag.getHeight() == 276,
                   prefix + " bottom-right corner drag resizes width+height",
                   "got " + r.boundsAfterDrag.toString());
            check (! triggeredHold,
                   prefix + " bottom-right corner drag does NOT trigger interactive hold");
        }

        // 5) Interior canvas drag MUST still trigger interactive effect for interactive modes
        if (m != (int) VisualStageModule::Mode::orbitalRing)
        {
            mod.setBounds (100, 100, 320, 260);
            bool triggeredHold = false;
            float midAttractor = 0.0f;
            const auto r = runBorderDrag (host, mod, { 160, 140 }, { 25, 15 }, [&]()
            {
                triggeredHold = mod.isInteractiveDragging();
                midAttractor  = mod.getAttractorStrength();
            });
            check (r.boundsAfterDrag == r.boundsBefore,
                   prefix + " interior drag does NOT resize module");
            check (triggeredHold,
                   prefix + " interior drag STILL triggers interactive drag");
            if (m == (int) VisualStageModule::Mode::gravityNebula)
                check (midAttractor > 0.5f, prefix + " interior drag STILL activates gravity attractor");
        }
    }
}

void testWovenScope (AnalyserHub& hub)
{
    PinkXP::setUiScale (1.0f);
    juce::Component host;
    host.setBounds (0, 0, 1200, 800);

    WovenScopeModule mod (hub);
    host.addAndMakeVisible (mod);
    mod.setBounds (100, 100, 360, 220);

    // 1) Bottom edge right at splitX (50% = x=180, y=h-4): must resize height, NOT drag seam or freeze!
    {
        const float ratioBefore = (float) mod.getParamValue ("splitRatio");
        bool seamActive = false;
        bool holdActive = false;
        const auto r = runBorderDrag (host, mod, { 180, mod.getHeight() - 4 }, { 30, 26 }, [&]()
        {
            seamActive = mod.isDraggingSeam();
            holdActive = mod.isHoldActive();
        });
        check (r.cursorBeforePress == juce::MouseCursor::UpDownResizeCursor,
               "WovenScope bottom edge at seam X preserves UpDownResizeCursor");
        check (r.boundsAfterDrag.getHeight() == 246,
               "WovenScope bottom edge at seam X resizes height",
               "got " + r.boundsAfterDrag.toString());
        check (! seamActive && ! holdActive,
               "WovenScope bottom edge at seam X does NOT drag seam or freeze");
        check (std::abs ((float) mod.getParamValue ("splitRatio") - ratioBefore) < 1e-4f,
               "WovenScope bottom edge drag leaves splitRatio unchanged");
    }

    // 2) 1.3x max UI scale: hotzone = PinkXP::ui(8) = 10px. Test innermost edge pixel x=9 (previously escaped reduced(6) == 8px)!
    PinkXP::setUiScale (1.3f);
    mod.setBounds (100, 100, 360, 220);
    {
        const int edgeX = PinkXP::ui (8) - 1; // 9px at 1.3x scale (2 + 6 = 8px previously leaked!)
        bool holdActive = false;
        const auto r = runBorderDrag (host, mod, { edgeX, 120 }, { -20, 0 }, [&]()
        {
            holdActive = mod.isHoldActive();
        });
        check (r.cursorBeforePress == juce::MouseCursor::LeftRightResizeCursor,
               "WovenScope 1.3x scale innermost edge pixel shows LeftRightResizeCursor");
        check (r.boundsAfterDrag.getWidth() == 380,
               "WovenScope 1.3x scale innermost edge pixel resizes width",
               "got " + r.boundsAfterDrag.toString());
        check (! holdActive,
               "WovenScope 1.3x scale innermost edge pixel does NOT trigger hold freeze");
    }

    // 3) Interior seam drag & interior hold freeze still work
    PinkXP::setUiScale (1.0f);
    mod.setBounds (100, 100, 360, 220);
    {
        const float ratioBefore = (float) mod.getParamValue ("splitRatio");
        bool seamActive = false;
        const auto r = runBorderDrag (host, mod, { 180, 120 }, { 40, 0 }, [&]()
        {
            seamActive = mod.isDraggingSeam();
        });
        check (r.cursorBeforePress == juce::MouseCursor::LeftRightResizeCursor,
               "WovenScope interior seam shows LeftRightResizeCursor");
        check (seamActive && (float) mod.getParamValue ("splitRatio") > ratioBefore + 0.05f,
               "WovenScope interior seam drag STILL adjusts splitRatio");
        check (r.boundsAfterDrag == r.boundsBefore,
               "WovenScope interior seam drag does NOT resize module");
    }
    {
        bool holdActive = false;
        const auto r = runBorderDrag (host, mod, { 60, 120 }, { 5, 5 }, [&]()
        {
            holdActive = mod.isHoldActive();
        });
        check (holdActive && ! mod.isHoldActive(),
               "WovenScope interior hold freezes on press and releases on mouseUp");
        check (r.boundsAfterDrag == r.boundsBefore,
               "WovenScope interior hold does NOT resize module");
    }
}

void testHarmonicRoll (AnalyserHub& hub)
{
    PinkXP::setUiScale (1.0f);
    juce::Component host;
    host.setBounds (0, 0, 1200, 800);

    HarmonicRollModule mod (hub);
    host.addAndMakeVisible (mod);
    mod.setBounds (100, 100, 360, 260);

    // 1) Left edge x=5 overlaps piano key strip (x>=4) AND resize hotzone (x<8)!
    {
        int midMidi = -1;
        bool midFreeze = false;
        const auto r = runBorderDrag (host, mod, { 5, 140 }, { -22, 0 }, [&]()
        {
            midMidi   = mod.getPressedKeyMidi();
            midFreeze = mod.isHoldFreezeActive();
        });
        check (r.cursorBeforePress == juce::MouseCursor::LeftRightResizeCursor,
               "HarmonicRoll left edge (x=5 over key strip) keeps LeftRightResizeCursor");
        check (r.boundsAfterDrag.getWidth() == 382,
               "HarmonicRoll left edge drag resizes width",
               "got " + r.boundsAfterDrag.toString());
        check (midMidi < 0 && ! midFreeze,
               "HarmonicRoll left edge drag does NOT play piano key or freeze");
    }

    // 2) Right edge x=w-4: must resize, NOT hold-freeze!
    mod.setBounds (100, 100, 360, 260);
    {
        bool midFreeze = false;
        const auto r = runBorderDrag (host, mod, { mod.getWidth() - 4, 140 }, { 24, 0 }, [&]()
        {
            midFreeze = mod.isHoldFreezeActive();
        });
        check (r.cursorBeforePress == juce::MouseCursor::LeftRightResizeCursor,
               "HarmonicRoll right edge shows LeftRightResizeCursor");
        check (r.boundsAfterDrag.getWidth() == 384,
               "HarmonicRoll right edge drag resizes width");
        check (! midFreeze,
               "HarmonicRoll right edge drag does NOT trigger hold-freeze");
    }

    // 3) Interior canvas hold-freeze still works
    mod.setBounds (100, 100, 360, 260);
    {
        bool midFreeze = false;
        const auto r = runBorderDrag (host, mod, { 180, 140 }, { 4, 4 }, [&]()
        {
            midFreeze = mod.isHoldFreezeActive();
        });
        check (midFreeze && ! mod.isHoldFreezeActive(),
               "HarmonicRoll interior press STILL triggers hold-freeze");
        check (r.boundsAfterDrag == r.boundsBefore,
               "HarmonicRoll interior press does NOT resize module");
    }
}

void testBulletTimeAndHoldModules (AnalyserHub& hub)
{
    juce::Component host;
    host.setBounds (0, 0, 1200, 800);

    // SpectrumModule
    {
        SpectrumModule mod (hub);
        host.addAndMakeVisible (mod);
        for (float scale : { 1.0f, 1.3f })
        {
            PinkXP::setUiScale (scale);
            mod.setBounds (100, 100, 340, 220);
            const int hotInset = PinkXP::ui (8) - 1; // inside hotzone & inside contentBounds
            bool bt = false;
            const auto r = runBorderDrag (host, mod, { hotInset, 120 }, { -18, 0 }, [&]() { bt = mod.isBulletTimeActive(); });
            check (r.cursorBeforePress == juce::MouseCursor::LeftRightResizeCursor,
                   "Spectrum scale=" + juce::String (scale, 1) + " left edge cursor");
            check (r.boundsAfterDrag.getWidth() == 358 && ! bt,
                   "Spectrum scale=" + juce::String (scale, 1) + " left edge resizes without bullet-time");
        }
        PinkXP::setUiScale (1.0f);
        mod.setBounds (100, 100, 340, 220);
        bool bt = false;
        runBorderDrag (host, mod, { 170, 120 }, { 4, 0 }, [&]() { bt = mod.isBulletTimeActive(); });
        check (bt && ! mod.isBulletTimeActive(), "Spectrum interior press STILL triggers bullet-time");
    }

    // StereoMapModule
    {
        StereoMapModule mod (hub);
        host.addAndMakeVisible (mod);
        for (float scale : { 1.0f, 1.3f })
        {
            PinkXP::setUiScale (scale);
            mod.setBounds (100, 100, 340, 220);
            const int hotInset = PinkXP::ui (8) - 1;
            bool bt = false;
            const auto r = runBorderDrag (host, mod, { mod.getWidth() - hotInset, 120 }, { 20, 0 }, [&]() { bt = mod.isBulletTimeActive(); });
            check (r.cursorBeforePress == juce::MouseCursor::LeftRightResizeCursor,
                   "StereoMap scale=" + juce::String (scale, 1) + " right edge cursor");
            check (r.boundsAfterDrag.getWidth() == 360 && ! bt,
                   "StereoMap scale=" + juce::String (scale, 1) + " right edge resizes without bullet-time");
        }
        PinkXP::setUiScale (1.0f);
        mod.setBounds (100, 100, 340, 220);
        bool bt = false;
        runBorderDrag (host, mod, { 170, 120 }, { 4, 0 }, [&]() { bt = mod.isBulletTimeActive(); });
        check (bt && ! mod.isBulletTimeActive(), "StereoMap interior press STILL triggers bullet-time");
    }

    // OscilloscopeModule (specifically tests 1.5x scale where old reduced(6) leaked!)
    {
        OscilloscopeModule mod (hub);
        host.addAndMakeVisible (mod);
        for (float scale : { 1.0f, 1.3f })
        {
            PinkXP::setUiScale (scale);
            mod.setBounds (100, 100, 340, 220);
            const int hotInset = PinkXP::ui (8) - 1;
            bool held = false;
            const auto r = runBorderDrag (host, mod, { 170, mod.getHeight() - hotInset }, { 0, 22 }, [&]() { held = mod.isHoldActive(); });
            check (r.cursorBeforePress == juce::MouseCursor::UpDownResizeCursor,
                   "Oscilloscope scale=" + juce::String (scale, 1) + " bottom edge cursor");
            check (r.boundsAfterDrag.getHeight() == 242 && ! held,
                   "Oscilloscope scale=" + juce::String (scale, 1) + " bottom edge resizes without hold slow-mo");
        }
        PinkXP::setUiScale (1.0f);
        mod.setBounds (100, 100, 340, 220);
        bool held = false;
        runBorderDrag (host, mod, { 170, 120 }, { 0, 4 }, [&]() { held = mod.isHoldActive(); });
        check (held && ! mod.isHoldActive(), "Oscilloscope interior press STILL triggers hold slow-mo");
    }

    // WaveformModule
    {
        WaveformModule mod (hub);
        host.addAndMakeVisible (mod);
        for (float scale : { 1.0f, 1.3f })
        {
            PinkXP::setUiScale (scale);
            mod.setBounds (100, 100, 340, 220);
            const int hotInset = PinkXP::ui (8) - 1;
            bool held = false;
            const auto r = runBorderDrag (host, mod, { hotInset, 120 }, { -16, 0 }, [&]() { held = mod.isHoldActive(); });
            check (r.cursorBeforePress == juce::MouseCursor::LeftRightResizeCursor,
                   "Waveform scale=" + juce::String (scale, 1) + " left edge cursor");
            check (r.boundsAfterDrag.getWidth() == 356 && ! held,
                   "Waveform scale=" + juce::String (scale, 1) + " left edge resizes without hold freeze");
        }
        PinkXP::setUiScale (1.0f);
        mod.setBounds (100, 100, 340, 220);
        bool held = false;
        runBorderDrag (host, mod, { 170, 120 }, { 0, 4 }, [&]() { held = mod.isHoldActive(); });
        check (held && ! mod.isHoldActive(), "Waveform interior press STILL triggers hold freeze");
    }

    // SpectrogramModule
    {
        SpectrogramModule mod (hub);
        host.addAndMakeVisible (mod);
        for (float scale : { 1.0f, 1.3f })
        {
            PinkXP::setUiScale (scale);
            mod.setBounds (100, 100, 340, 220);
            const int hotInset = PinkXP::ui (8) - 1;
            bool held = false;
            const auto r = runBorderDrag (host, mod, { mod.getWidth() - hotInset, 120 }, { 24, 0 }, [&]() { held = mod.isHoldActive(); });
            check (r.cursorBeforePress == juce::MouseCursor::LeftRightResizeCursor,
                   "Spectrogram scale=" + juce::String (scale, 1) + " right edge cursor");
            check (r.boundsAfterDrag.getWidth() == 364 && ! held,
                   "Spectrogram scale=" + juce::String (scale, 1) + " right edge resizes without hold freeze");
        }
        PinkXP::setUiScale (1.0f);
        mod.setBounds (100, 100, 340, 220);
        bool held = false;
        runBorderDrag (host, mod, { 170, 120 }, { 0, 4 }, [&]() { held = mod.isHoldActive(); });
        check (held && ! mod.isHoldActive(), "Spectrogram interior press STILL triggers hold freeze");
    }
}

void testRecorderFaces (AnalyserHub& hub)
{
    RecorderMonitor meter;
    meter.reset (44100.0);
    std::array<float, 4410> l {}, r {};
    l[0] = 0.875f;
    r[1] = -0.25f;
    meter.push (l.data(), r.data(), 37);
    check (meter.extent (0).low == -0.25f && meter.extent (0).high == 0.875f,
           "Recorder history includes both channels in the latest partial bin");
    meter.push (l.data() + 37, r.data() + 37, (int) l.size() - 37);
    check (meter.extent (3).high == 0.875f && meter.channels[0].held == 0.875f
           && meter.channels[1].held == 0.25f && meter.channels[0].power > meter.channels[1].power,
           "Recorder preserves transients and independent levels across split 44.1 kHz blocks");
    l.fill (0);
    r.fill (0);
    for (int i = 1; i < 600; ++i)
        meter.push (l.data(), r.data(), (int) l.size());
    check (meter.availableSeconds() == 60.0 && meter.extent (RecorderMonitor::capacity - 1).high == 0.875f,
           "Recorder history reaches exactly 60 seconds without bin drift");
    meter.push (l.data(), r.data(), (int) l.size());
    check (meter.extent (RecorderMonitor::capacity - 1).high == 0 && meter.availableSeconds() == 60.0,
           "Recorder drops the oldest peak after the buffer wraps");
    meter.reset (48000.0);
    check (meter.availableSeconds() == 0 && meter.extent (0).high == 0 && meter.channels[0].power == 0,
           "Sample-rate change clears the waveform and needle levels");

    // A completed waveform column must keep the same peak pair while the
    // open column fills. Exercise 44.1 kHz, non-divisible widths and wrap.
    bool steady = true, clippedPeak = false;
    RecorderMonitor rolling;
    rolling.reset (44100);
    std::array<float, 1103> transient {};
    for (int i = 0; i < RecorderMonitor::capacity + 45; ++i)
    {
        transient[0] = i % 19 == 3 ? 1.1f : (i % 53) / 54.f;
        transient[1] = -(i % 43) / 45.f;
        const auto previous = rolling.timeline (257);
        const auto stable = previous.column (rolling, 4);
        const auto next = (juce::uint64) std::llround ((i + 1) * 44100. / RecorderMonitor::binsPerSecond);
        rolling.push (transient.data (), transient.data (), int (next - 1 - rolling.frames));
        auto now = rolling.timeline (257);
        const int shift = (now.newestColumn - previous.newestColumn + 257) % 257;
        const auto moved = now.column (rolling, 4 + shift);
        steady &= shift <= 1 && moved.high == stable.high && moved.low == stable.low;
        auto live = now.column (rolling, 0);
        if (i % 19 == 3) clippedPeak |= live.high > 1.f;
        rolling.push (transient.data () + 3, transient.data () + 3, 1);
        auto closed = rolling.timeline (257);
        steady &= now.newestColumn == closed.newestColumn && closed.column (rolling, 0).high == live.high;
    }
    check (steady, "Completed waveform columns only translate, including partial bins and the 60 s wrap");
    check (clippedPeak && rolling.timeline (4800).columns == RecorderMonitor::capacity,
           "The open column shows transients immediately and wide layouts respect capture resolution");

    using Skin = PinkXP::SkinId;
    const auto oldSkin = PinkXP::getCurrentSkin();
    const auto pixel = PinkXP::getSkinVariant (Skin::pinkXP);
    const auto metal = PinkXP::getSkinVariant (Skin::chrome);
    RecorderModule first (hub), second (hub);
    const auto format = first.getOutputFormat();
    const char* id = "recorderDisplay";
    check (first.getParamValue (id) == 0, "The default recorder face is History Waveform");
    const auto baseline = first.savePersistentState();
    first.setFullParamValue (id, 2);
    first.restorePersistentState (baseline);
    check (baseline.isValid() && first.getFullParamValue (id) == 0,
           "Restoring the first undo snapshot returns a live recorder to History Waveform");
    bool independent = true, stationary = true, roundTrip = true;
    for (auto skin : { Skin::pinkXP, Skin::chrome, Skin::modern, Skin::glass, Skin::neon, Skin::crt })
    {
        const int count = skin == Skin::pinkXP || skin == Skin::chrome ? 2 : 1;
        for (int variant = 0; variant < count; ++variant)
        {
            for (int face = 0; face < 4; ++face)
            {
                first.setParamValue (id, face);
                PinkXP::applySkinVariant (skin, variant);
                independent &= first.getParamValue (id) == face && second.getParamValue (id) == 0
                               && first.getOutputFormat() == format;
                second.restorePersistentState (first.savePersistentState());
                roundTrip &= second.getParamValue (id) == face;
                second.restoreModuleSpecificState ({});
                for (const auto size : { juce::Point<int> (160,170), {300,228}, {420,620}, {640,640} })
                {
                    first.setSize (size.x, size.y);
                    first.setLastSavedAudioFileForTest ({});
                    auto before = first.getDotHitBoundsForTest();
                    first.setLastSavedAudioFileForTest (juce::File::getCurrentWorkingDirectory().getChildFile ("test.wav"));
                    stationary &= ! before.isEmpty() && before == first.getDotHitBoundsForTest()
                                  && first.getContentBounds().contains (before)
                                  && before.getWidth() <= PinkXP::ui (44) && ! first.toyAccepts (before.getCentre());
                }
            }
        }
    }
    check (independent && roundTrip, "Four faces survive all eight theme finishes, independently per recorder and on restore");
    check (stationary, "The bounded record key stays fixed after saving across all faces and themes");
    // Drive the actual panel, not the slider. Leave ordinary screen taps
    // available for Toybox and preserve the current recorder transport.
    juce::Component host;
    host.setSize (920, 720);
    host.addAndMakeVisible (first);
    juce::Slider* lookback = nullptr;
    for (auto* child : first.getChildren())
        if (auto* slider = dynamic_cast<juce::Slider*> (child))
            lookback = slider;
    check (lookback != nullptr, "Existing recorder lookback slider is available");
    if (lookback != nullptr)
    {
        bool handles = true, limits = true, noMisfires = true;
        const auto taking = first.isTakingForTest();
        for (float scale : {1.f, 1.25f, 1.5f})
        {
            PinkXP::setUiScale (scale);
            for (auto size : {juce::Point<int> (160, 170), {300, 228}, {550, 260}})
            {
                first.setSize (size.x, size.y);
                for (int face = 0; face < 4; ++face)
                {
                    first.setParamValue (id, face);
                    lookback->setValue (30, juce::sendNotificationSync);
                    const auto c = first.getContentBounds();
                    const int bottom = first.getDotBandBoundsForTest().getY() - PinkXP::ui (4);
                    juce::Point<int> start (c.getCentreX(), (c.getY() + bottom) / 2);
                    if (face == 1 || face == 3)
                    {
                        // Locate the physical bottom scale / thumbwheel after scaling.
                        start.y = bottom;
                        while (start.y > c.getY() && first.canOpenControlPanelOnDoubleClick (start))
                            --start.y;
                        start.y -= 3;
                    }
                    const auto saved = first.getBounds();
                    // The LCD scale reserves more space for the right
                    // readout. Clicking its centre seeks before dragging.
                    runBorderDrag (host, first, start, {});
                    const auto grabbed = lookback->getValue();
                    const auto feedback = runBorderDrag (host, first, start, {-16, 0});
                    const bool responds = feedback.cursorBeforePress == juce::MouseCursor::LeftRightResizeCursor
                                          && !feedback.chromeActiveDuringDrag
                                          && lookback->getValue() > grabbed;
                    if (!responds)
                        std::cerr << "Lookback face=" << face << " scale=" << scale
                                  << " width=" << size.x << " start=" << grabbed << " result=" << lookback->getValue() << "\n";
                    handles &= responds && (face == 1 || grabbed == 30);
                    lookback->setValue (30, juce::sendNotificationSync);
                    noMisfires &= !first.toyAccepts (start) && !first.canOpenControlPanelOnDoubleClick (start);
                    runBorderDrag (host, first, start, {1000, 2});
                    limits &= lookback->getValue() == 1;
                    lookback->setValue (30, juce::sendNotificationSync);
                    runBorderDrag (host, first, start, {-1000, 0});
                    limits &= lookback->getValue() == 60;
                    noMisfires &= first.getBounds() == saved && first.isTakingForTest() == taking;
                }
            }
        }
        PinkXP::setUiScale (1.f);
        check (handles, "All four upper controls drag left for more time at three sizes and scales");
        check (limits, "Dragging outside the face clamps to 1 or 60 seconds");
        check (noMisfires, "Lookback dragging avoids recording, resize, settings and Toybox actions");
        first.setSize (300, 228);
        first.setParamValue (id, 0);
        const auto c = first.getContentBounds();
        auto mark = juce::Point<int> (c.getCentreX(), first.getDotBandBoundsForTest().getY() - 16);
        runBorderDrag (host, first, mark, {});
        check (lookback->getValue() == 30, "Clicking the centre of the time ruler selects 30 s even without audio");
        auto grip = juce::Point<int> (c.getCentreX() + 4, c.getY() + 32);
        runBorderDrag (host, first, grip, {});
        check (lookback->getValue() == 30, "Grabbing near the waveform handle does not jump");
        runBorderDrag (host, first, grip, {43, 0});
        check (std::abs (lookback->getValue() - 20.) <= 1., "Moving the hairline changes the save length at the waveform scale");
    }

    juce::ValueTree old ("state");
    old.setProperty ("outputFormat", (int) AudioRecorder::OutputFormat::flac24Bit, nullptr);
    first.restoreModuleSpecificState (old);
    check (first.getParamValue (id) == 0 && first.getOutputFormat() == AudioRecorder::OutputFormat::flac24Bit,
           "Legacy recorder layouts keep their format and default to History Waveform");
    old.setProperty (id, 99, nullptr);
    first.restoreModuleSpecificState (old);
    check (first.getParamValue (id) == 0, "Unrecognised recorder faces fall back to History Waveform");
    hub.getRecorder().setOutputFormat (format, false);
    PinkXP::restoreSkin (oldSkin, pixel, metal);
}

void testUtilityRecorderMilkdropAndStates (AnalyserHub& hub)
{
    PinkXP::setUiScale (1.0f);
    juce::Component host;
    host.setBounds (0, 0, 1200, 800);

    // 1) UtilityModule: left/right edge along top tool tab bar must resize, NOT switch tool!
    {
        UtilityModule mod (false);
        host.addAndMakeVisible (mod);
        mod.setBounds (100, 100, 260, 220);
        mod.selectTool (y2k::util::ToolKind::clock);

        const auto bar = mod.getToolTabBarBounds();
        const int tabY = bar.isEmpty() ? 34 : bar.getCentreY();
        const auto toolBefore = mod.getCurrentTool();

        // Left edge at tab bar Y (x=6 overlaps tab bar [6, w-6] AND resize hotzone [0, 8))
        const auto rL = runBorderDrag (host, mod, { 6, tabY }, { -20, 0 });
        check (rL.cursorBeforePress == juce::MouseCursor::LeftRightResizeCursor,
               "UtilityModule left edge at tab bar Y shows LeftRightResizeCursor");
        check (rL.boundsAfterDrag.getWidth() == 280,
               "UtilityModule left edge at tab bar Y resizes width",
               "got " + rL.boundsAfterDrag.toString());
        check (mod.getCurrentTool() == toolBefore,
               "UtilityModule left edge at tab bar Y does NOT switch tool tab");

        // Right edge at tab bar Y
        mod.setBounds (100, 100, 260, 220);
        const auto rR = runBorderDrag (host, mod, { mod.getWidth() - 6, tabY }, { 20, 0 });
        check (rR.cursorBeforePress == juce::MouseCursor::LeftRightResizeCursor,
               "UtilityModule right edge at tab bar Y shows LeftRightResizeCursor");
        check (rR.boundsAfterDrag.getWidth() == 280,
               "UtilityModule right edge at tab bar Y resizes width");
        check (mod.getCurrentTool() == toolBefore,
               "UtilityModule right edge at tab bar Y does NOT switch tool tab");

        // Interior click on calculator tab STILL switches tool
        mod.setBounds (100, 100, 260, 220);
        const auto calcTab = mod.getToolTabBounds (y2k::util::ToolKind::calculator);
        if (! calcTab.isEmpty())
        {
            const auto clickPt = juce::Point<int> (juce::jmax (12, calcTab.getCentreX()), calcTab.getCentreY());
            const auto leftDown = juce::ModifierKeys (juce::ModifierKeys::leftButtonModifier);
            mod.mouseDown (makeEvent (mod, clickPt, leftDown, clickPt, false));
            mod.mouseUp (makeEvent (mod, clickPt, {}, clickPt, false));
            check (mod.getCurrentTool() == y2k::util::ToolKind::calculator,
                   "UtilityModule interior tab click STILL switches tool");
        }
    }

    // 2) RecorderModule: compact min-size border drag must resize without starting recording
    {
        RecorderModule mod (hub);
        host.addAndMakeVisible (mod);
        mod.setBounds (100, 100, 160, 170);

        bool taking = false;
        const auto r = runBorderDrag (host, mod, { mod.getWidth() - 4, 80 }, { 30, 0 }, [&]()
        {
            taking = mod.isTakingForTest();
        });
        check (r.cursorBeforePress == juce::MouseCursor::LeftRightResizeCursor,
               "RecorderModule compact right edge shows LeftRightResizeCursor");
        check (r.boundsAfterDrag.getWidth() == 190 && ! taking && ! mod.isTakingForTest(),
               "RecorderModule compact right edge resizes without starting recording",
               "got " + r.boundsAfterDrag.toString());

        const auto oldSkin = PinkXP::getCurrentSkin();
        PinkXP::applySkin (PinkXP::SkinId::glass);
        bool stable = true;
        for (const int h : { 170, 245, 370 })
        {
            mod.setSize (250, h);
            mod.setLastSavedAudioFileForTest ({});
            const auto idleHit = mod.getDotHitBoundsForTest();
            mod.setLastSavedAudioFileForTest (juce::File::getCurrentWorkingDirectory().getChildFile ("fixture.wav"));
            stable &= ! idleHit.isEmpty() && idleHit == mod.getDotHitBoundsForTest();
        }
        check (stable, "Glass recorder stays centred when the first saved-file actions appear");
        PinkXP::applySkin (oldSkin);
    }

    // 3) MilkdropModule: focused overlay visible, left/right/bottom edge must still show resize cursor and resize
    {
        MilkdropModule mod (&hub, nullptr);
        host.addAndMakeVisible (mod);
        mod.setBounds (100, 100, 360, 260);
        mod.setFocusVisual (true);

        // Right edge inside top overlay bar height
        const auto rTopRight = runBorderDrag (host, mod, { mod.getWidth() - 4, 34 }, { 24, 0 });
        check (rTopRight.cursorBeforePress == juce::MouseCursor::LeftRightResizeCursor,
               "MilkdropModule focused right edge over overlay shows LeftRightResizeCursor");
        check (rTopRight.boundsAfterDrag.getWidth() == 384 && ! mod.isPanelChromePointerActive(),
               "MilkdropModule focused right edge resizes cleanly and ends chrome drag on mouseUp");

        // Bottom-right corner near library buttons
        mod.setBounds (100, 100, 360, 260);
        const auto rBR = runBorderDrag (host, mod, { mod.getWidth() - 4, mod.getHeight() - 4 }, { 20, 20 });
        check (rBR.cursorBeforePress == juce::MouseCursor::BottomRightCornerResizeCursor,
               "MilkdropModule focused bottom-right corner shows BottomRightCornerResizeCursor");
        check (rBR.boundsAfterDrag.getWidth() == 380 && rBR.boundsAfterDrag.getHeight() == 280
               && ! mod.isPanelChromePointerActive(),
               "MilkdropModule focused bottom-right corner resizes cleanly");
    }

    // 4) Floating & Locked modes: isResizeEdgePoint returns false and ModulePanel::mouseDown doesn't hijack edge
    {
        ModuleWorkspace ws;
        ws.setBounds (0, 0, 1000, 700);
        auto owned = std::make_unique<VisualStageModule> (hub);
        auto* mod = owned.get();
        mod->setParamValue ("polar_mode", (double) VisualStageModule::Mode::gravityNebula);
        ws.addModule (std::move (owned), false);
        mod->setBounds (100, 100, 320, 260);

        // Locked: edge point is NOT a resize edge, and dragging doesn't resize but CAN interact
        ws.setLayoutLocked (true);
        check (! mod->isResizeEdgePoint ({ 4, 140 }),
               "Locked module reports isResizeEdgePoint=false");
        {
            bool held = false;
            const auto r = runBorderDrag (ws, *mod, { 4, 140 }, { -20, 0 }, [&]() { held = mod->isInteractiveDragging(); });
            check (r.boundsAfterDrag == r.boundsBefore && held,
                   "Locked module does NOT resize on edge and allows content interaction");
        }
        ws.setLayoutLocked (false);

        // Floating: ModulePanel::mouseDown must NOT enter internal DragMode::resize on border
        mod->setFloating (true);
        check (! mod->isResizeEdgePoint ({ 4, 140 }),
               "Floating module reports isResizeEdgePoint=false");
        {
            const auto leftDown = juce::ModifierKeys (juce::ModifierKeys::leftButtonModifier);
            mod->mouseDown (makeEvent (*mod, { 4, 140 }, leftDown, { 4, 140 }, false));
            check (! mod->isPanelChromePointerActive(),
                   "Floating module mouseDown on inner border does NOT falsely activate panel resize");
            mod->mouseUp (makeEvent (*mod, { 4, 140 }, {}, { 4, 140 }, false));
        }
        mod->setFloating (false);
    }
}

void testRecorderRateBoundary()
{
    AudioRecorder recorder;
    auto monitor = std::make_unique<RecorderMonitor>();
    std::vector<float> silence (520000, 0.0f);
    const auto waitFor = [&] (double rate, juce::uint64 count)
    {
        const auto timeout = juce::Time::getMillisecondCounterHiRes() + 3000.0;
        do
        {
            recorder.tryReadMonitor (*monitor);
            if (monitor->rate == rate && monitor->frames == count)
                return true;
            juce::Thread::sleep (2);
        }
        while (juce::Time::getMillisecondCounterHiRes() < timeout);
        return false;
    };

    // Place the write head just before the ring wraps, then enqueue both
    // rates without waiting for the worker between the two blocks.
    recorder.pushRaw (silence.data(), silence.data(), (int) silence.size(), 48000.0);
    check (waitFor (48000.0, silence.size()), "Recorder drains the initial 48 kHz history");
    recorder.pushRaw (silence.data(), silence.data(), 4800, 48000.0);
    recorder.pushRaw (silence.data(), silence.data(), 19200, 192000.0);
    check (waitFor (192000.0, 19200) && std::abs (recorder.getBufferedSeconds() - 0.1) < 1.0e-6,
           "Recorder history after a wrapped rate switch contains only the new 100 ms");
}

} // namespace

int main()
{
    juce::ScopedJuceInitialiser_GUI juceInit;
    ModulePanel::setAltDragTestOverride (-1);

    AnalyserHub hub;
    hub.prepare (48000.0, 512);

    testVisualStagePolarRadar (hub);
    testWovenScope (hub);
    testHarmonicRoll (hub);
    testBulletTimeAndHoldModules (hub);
    testUtilityRecorderMilkdropAndStates (hub);
    testRecorderFaces (hub);
    testRecorderRateBoundary();

    PinkXP::setUiScale (1.0f);
    ModulePanel::setAltDragTestOverride (0);

    std::cout << "\n=== Module Edge Resize Test Summary: " << gPass << " passed, " << gFail << " failed ===\n";
    return gFail == 0 ? 0 : 1;
}
