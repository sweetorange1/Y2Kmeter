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

    PinkXP::setUiScale (1.0f);
    ModulePanel::setAltDragTestOverride (0);

    std::cout << "\n=== Module Edge Resize Test Summary: " << gPass << " passed, " << gFail << " failed ===\n";
    return gFail == 0 ? 0 : 1;
}
