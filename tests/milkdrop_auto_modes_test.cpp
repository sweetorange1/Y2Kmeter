// ============================================================================
// tests/milkdrop_auto_modes_test.cpp
//   Regression suite for expanded MilkDrop Auto Mode:
//     1. MilkdropAutoEngine DSP feature extraction (low-end vs high-end, NaN guard)
//     2. kTime + Pause on Silence freeze/resume
//     3. kDrop surge detection, anti-flicker cooldown, sensitivity scaling
//     4. kKick onset counter (60Hz & 120Hz frame-rate independence, 808 debounce, pause)
//     5. kSong silence-gap arming & attack trigger (ignoring initial silence & short rests)
//     6. MilkdropModule compact 2-row Auto panel layout (wide & narrow, zero overlap),
//        interactive clicks/drags across all modes & switches, hover help
//     7. ValueTree persistence (+ legacy compatibility), APVTS params, 7-lang i18n
// ============================================================================

#include <JuceHeader.h>

#include "PluginProcessor.h"
#include "source/ui/MilkdropParamIds.h"
#include "source/ui/PinkXPStyle.h"
#include "source/ui/modules/MilkdropAutoEngine.h"
#include "source/ui/modules/MilkdropModule.h"

#include <array>
#include <cmath>
#include <iostream>
#include <limits>
#include <vector>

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

void clickPoint (juce::Component& comp, juce::Point<int> pt)
{
    const auto left = juce::ModifierKeys (juce::ModifierKeys::leftButtonModifier);
    const auto none = juce::ModifierKeys();
    comp.mouseMove (makeEvent (comp, pt, none, pt, false));
    comp.mouseDown (makeEvent (comp, pt, left, pt, false));
    comp.mouseUp   (makeEvent (comp, pt, none, pt, false));
}

void dragHorizontal (juce::Component& comp, juce::Point<int> from, juce::Point<int> to)
{
    const auto left = juce::ModifierKeys (juce::ModifierKeys::leftButtonModifier);
    const auto none = juce::ModifierKeys();
    comp.mouseMove (makeEvent (comp, from, none, from, false));
    comp.mouseDown (makeEvent (comp, from, left, from, false));
    comp.mouseDrag (makeEvent (comp, to,   left, from, true));
    comp.mouseUp   (makeEvent (comp, to,   none, from, false));
}

void paintModule (MilkdropModule& mod)
{
    juce::Image img (juce::Image::ARGB,
                     juce::jmax (16, mod.getWidth()),
                     juce::jmax (16, mod.getHeight()),
                     true);
    juce::Graphics g (img);
    mod.paintEntireComponent (g, true);
}

// ----------------------------------------------------------------------------
// 1. Stereo buffer feature extraction
// ----------------------------------------------------------------------------
void testFeatureExtraction()
{
    constexpr int N = 2048;
    constexpr double sr = 48000.0;
    std::vector<float> low (N), high (N), nanBuf (N, 0.0f);
    for (int i = 0; i < N; ++i)
    {
        const double t = static_cast<double> (i) / sr;
        low[(size_t) i]  = 0.6f * std::sin (2.0 * 3.14159265358979323846 * 70.0   * t);
        high[(size_t) i] = 0.6f * std::sin (2.0 * 3.14159265358979323846 * 4000.0 * t);
    }
    nanBuf[1600] = std::numeric_limits<float>::quiet_NaN();

    const auto fLow  = MilkdropAutoEngine::extractFeaturesFromStereoBuffer (low.data(),  low.data(),  N, sr);
    const auto fHigh = MilkdropAutoEngine::extractFeaturesFromStereoBuffer (high.data(), high.data(), N, sr);
    const auto fNan  = MilkdropAutoEngine::extractFeaturesFromStereoBuffer (nanBuf.data(), nanBuf.data(), N, sr);

    check (fLow.fullRms > 0.35f && fLow.bassRms > fLow.fullRms * 0.55f,
           "T1.1 70Hz sine yields strong low-band bassRms",
           "full=" + juce::String (fLow.fullRms, 3) + " bass=" + juce::String (fLow.bassRms, 3));
    check (fHigh.fullRms > 0.35f && fHigh.bassRms < fHigh.fullRms * 0.12f,
           "T1.2 4000Hz sine is strongly attenuated in bassRms",
           "full=" + juce::String (fHigh.fullRms, 3) + " bass=" + juce::String (fHigh.bassRms, 3));
    check (std::isfinite (fNan.fullRms) && std::isfinite (fNan.bassRms),
           "T1.3 NaN samples in PCM buffer stay finite");
}

// ----------------------------------------------------------------------------
// 2. kTime + Pause on Silence
// ----------------------------------------------------------------------------
void testTimeAndSilencePause()
{
    MilkdropAutoEngine eng;
    MilkdropAutoConfig cfg;
    cfg.enabled        = true;
    cfg.mode           = MilkdropAutoTriggerMode::kTime;
    cfg.intervalSec    = 2.0f;
    cfg.pauseOnSilence = true;

    const float dt = 1.0f / 60.0f;
    int fires = 0;

    // 1.0s of active audio -> not yet at 2.0s
    for (int i = 0; i < 60; ++i)
    {
        eng.processAudioFeatures (0.12f, 0.08f, dt, cfg);
        if (eng.advanceTimeTick (dt, cfg)) ++fires;
    }
    check (fires == 0 && ! eng.isSilentPaused(),
           "T2.1 kTime does not fire before interval and audio is active");

    // 3.0s of silence -> enters silent pause after 450ms and freezes timer (~1.45s < 2.0s)
    for (int i = 0; i < 180; ++i)
    {
        eng.processAudioFeatures (0.0005f, 0.0002f, dt, cfg);
        if (eng.advanceTimeTick (dt, cfg)) ++fires;
    }
    check (fires == 0 && eng.isSilentPaused(),
           "T2.2 kTime with pauseOnSilence freezes during 3s silence without firing",
           "accum=" + juce::String (eng.getTimeAccumulatorSec(), 2));

    // Resume audio for 0.8s -> finishes remaining ~0.55s and fires once!
    for (int i = 0; i < 48; ++i)
    {
        eng.processAudioFeatures (0.14f, 0.09f, dt, cfg);
        if (eng.advanceTimeTick (dt, cfg)) ++fires;
    }
    check (fires == 1 && ! eng.isSilentPaused(),
           "T2.3 kTime resumes cleanly after silence and fires once",
           "fires=" + juce::String (fires));
}

// ----------------------------------------------------------------------------
// 3. kDrop (chorus / bass surge + cooldown + sensitivity)
// ----------------------------------------------------------------------------
void testDropMode()
{
    const float dt = 1.0f / 60.0f;

    // 3a. Steady verse -> 0 triggers; sudden drop -> 1 trigger; sustained loud -> 0 extra triggers
    {
        MilkdropAutoEngine eng;
        MilkdropAutoConfig cfg;
        cfg.enabled         = true;
        cfg.mode            = MilkdropAutoTriggerMode::kDrop;
        cfg.dropSensitivity = 0.60f;

        int verseFires = 0;
        for (int i = 0; i < 240; ++i) // 4s steady verse
            if (eng.processAudioFeatures (0.08f, 0.06f, dt, cfg))
                ++verseFires;
        check (verseFires == 0, "T3.1 kDrop has zero false triggers during steady verse");

        int dropFires = 0;
        for (int i = 0; i < 30; ++i) // 0.5s explosive chorus drop
            if (eng.processAudioFeatures (0.38f, 0.34f, dt, cfg))
                ++dropFires;
        check (dropFires == 1,
               "T3.2 kDrop fires exactly once on sudden chorus/bass surge",
               "fires=" + juce::String (dropFires));

        int sustainedFires = 0;
        for (int i = 0; i < 360; ++i) // 6s sustained chorus at same loud level
            if (eng.processAudioFeatures (0.38f, 0.34f, dt, cfg))
                ++sustainedFires;
        check (sustainedFires == 0,
               "T3.3 kDrop anti-flicker cooldown + baseline lift prevents re-trigger on steady chorus",
               "fires=" + juce::String (sustainedFires));
    }

    // 3b. Sensitivity scaling: gentle surge fires at high sensitivity (0.95) but not low (0.15)
    {
        auto runGentleSurge = [&] (float sens) -> int
        {
            MilkdropAutoEngine eng;
            MilkdropAutoConfig cfg;
            cfg.enabled         = true;
            cfg.mode            = MilkdropAutoTriggerMode::kDrop;
            cfg.dropSensitivity = sens;
            for (int i = 0; i < 240; ++i)
                eng.processAudioFeatures (0.08f, 0.06f, dt, cfg);
            int hits = 0;
            for (int i = 0; i < 45; ++i)
                if (eng.processAudioFeatures (0.145f, 0.135f, dt, cfg))
                    ++hits;
            return hits;
        };
        check (runGentleSurge (0.95f) >= 1 && runGentleSurge (0.15f) == 0,
               "T3.4 kDrop sensitivity scales surge threshold accurately");
    }
}

// ----------------------------------------------------------------------------
// 4. kKick (onset counter at 60Hz & 120Hz + 808 debounce + silence pause)
// ----------------------------------------------------------------------------
void testKickMode()
{
    auto simulateKicks = [] (int fps, int numBeats, int targetKicks, bool withPauseMidway) -> std::pair<int, int>
    {
        MilkdropAutoEngine eng;
        MilkdropAutoConfig cfg;
        cfg.enabled        = true;
        cfg.mode           = MilkdropAutoTriggerMode::kKick;
        cfg.kickCount      = targetKicks;
        cfg.pauseOnSilence = true;

        const float dt = 1.0f / static_cast<float> (fps);
        const int framesPerBeat = fps / 2; // 120 BPM = 0.5s per beat

        // 0.6s warmup groove floor
        for (int i = 0; i < static_cast<int> (fps * 0.6); ++i)
            eng.processAudioFeatures (0.06f, 0.04f, dt, cfg);

        int fires = 0;
        int countAfterPause = -1;
        for (int b = 0; b < numBeats; ++b)
        {
            if (withPauseMidway && b == numBeats / 2)
            {
                for (int s = 0; s < fps * 2; ++s) // 2s silence pause
                    if (eng.processAudioFeatures (0.0003f, 0.0001f, dt, cfg))
                        ++fires;
                countAfterPause = eng.getKickCounter();
                // brief resume floor
                for (int r = 0; r < fps / 4; ++r)
                    eng.processAudioFeatures (0.06f, 0.04f, dt, cfg);
            }

            for (int f = 0; f < framesPerBeat; ++f)
            {
                const float tSec = static_cast<float> (f) * dt;
                float bass = 0.04f;
                if (tSec < 0.025f)      bass = 0.14f + (tSec / 0.025f) * 0.24f; // sharp rising punch
                else if (tSec < 0.130f) bass = 0.36f * std::exp (-(tSec - 0.025f) * 14.0f); // booming 808 tail
                const float full = bass + 0.03f;
                if (eng.processAudioFeatures (full, bass, dt, cfg))
                    ++fires;
            }
        }
        return { fires, countAfterPause };
    };

    const auto r60  = simulateKicks (60,  8, 8, false);
    const auto r120 = simulateKicks (120, 8, 8, false);
    const auto r16  = simulateKicks (60, 16, 8, false);
    const auto rPau = simulateKicks (60,  8, 8, true);

    check (r60.first == 1,
           "T4.1 kKick at 60Hz counts 8 beats with 808 tail debounce and fires exactly once",
           "fires=" + juce::String (r60.first));
    check (r120.first == 1,
           "T4.2 kKick at 120Hz matches 60Hz (frame-rate independent)",
           "fires=" + juce::String (r120.first));
    check (r16.first == 2,
           "T4.3 kKick fires twice on 16 kicks with kickCount=8",
           "fires=" + juce::String (r16.first));
    check (rPau.second == 4 && rPau.first == 1,
           "T4.4 kKick preserves kick counter across silence pause and fires on 8th kick",
           "midCount=" + juce::String (rPau.second) + " fires=" + juce::String (rPau.first));
}

// ----------------------------------------------------------------------------
// 5. kSong (song change / silence-gap-then-resume)
// ----------------------------------------------------------------------------
void testSongMode()
{
    MilkdropAutoEngine eng;
    MilkdropAutoConfig cfg;
    cfg.enabled    = true;
    cfg.mode       = MilkdropAutoTriggerMode::kSong;
    cfg.songGapSec = 1.2f;
    const float dt = 1.0f / 60.0f;

    int fires = 0;
    // Initial 3s silence before any song has played -> must NOT arm or fire
    for (int i = 0; i < 180; ++i)
        if (eng.processAudioFeatures (0.0002f, 0.0001f, dt, cfg)) ++fires;
    check (fires == 0 && ! eng.isSongGapArmed(),
           "T5.1 kSong does not arm on initial silence before first song");

    // Song 1 plays (2s)
    for (int i = 0; i < 120; ++i)
        if (eng.processAudioFeatures (0.16f, 0.10f, dt, cfg)) ++fires;
    check (fires == 0, "T5.2 kSong does not fire when Song 1 starts from initial silence");

    // Short 0.4s rest (< 1.2s gap) + resume -> must NOT trigger
    for (int i = 0; i < 24; ++i)
        if (eng.processAudioFeatures (0.0004f, 0.0001f, dt, cfg)) ++fires;
    for (int i = 0; i < 60; ++i)
        if (eng.processAudioFeatures (0.16f, 0.10f, dt, cfg)) ++fires;
    check (fires == 0 && ! eng.isSongGapArmed(),
           "T5.3 kSong ignores short musical rests below songGapSec");

    // True song gap (1.5s >= 1.2s) -> arms cleanly
    for (int i = 0; i < 90; ++i)
        if (eng.processAudioFeatures (0.0003f, 0.0001f, dt, cfg)) ++fires;
    check (fires == 0 && eng.isSongGapArmed(),
           "T5.4 kSong arms cleanly once silence reaches songGapSec");

    // Song 2 attack -> fires immediately on first loud frame and disarms
    bool firedOnAttack = eng.processAudioFeatures (0.15f, 0.10f, dt, cfg);
    check (firedOnAttack && ! eng.isSongGapArmed(),
           "T5.5 kSong fires immediately when Song 2 starts and clears armed state");
}

// ----------------------------------------------------------------------------
// 6. MilkdropModule compact 2-row Auto panel UI, geometry & interactions
// ----------------------------------------------------------------------------
void testAutoPanelUiAndLayout()
{
    PinkXP::applyTheme (PinkXP::ThemeId::blackPink);

    juce::Component host;
    host.setBounds (0, 0, 800, 500);

    MilkdropModule mod (nullptr, nullptr);
    host.addAndMakeVisible (mod);

    // Default Standalone mode is kTime
    check (mod.getAutoTriggerMode() == MilkdropAutoTriggerMode::kTime,
           "T6.1 Standalone MilkdropModule defaults Auto mode to kTime");

    mod.setBounds (20, 20, 640, 320);
    mod.setFocusVisual (true);
    mod.toggleAutoMode();
    check (mod.isAutoModeActive() && mod.isAutoRowExpanded(),
           "T6.2 toggleAutoMode opens compact 2-row Auto panel");

    auto verifyLayoutNoOverlap = [&] (const juce::String& label)
    {
        paintModule (mod);
        const auto panel = mod.getAutoPanelBoundsForTest();
        const auto rSec  = mod.getAutoModePillBoundsForTest (MilkdropAutoTriggerMode::kTime);
        const auto rDrop = mod.getAutoModePillBoundsForTest (MilkdropAutoTriggerMode::kDrop);
        const auto rKick = mod.getAutoModePillBoundsForTest (MilkdropAutoTriggerMode::kKick);
        const auto rSong = mod.getAutoModePillBoundsForTest (MilkdropAutoTriggerMode::kSong);
        const auto rOrd  = mod.getAutoOrderBtnBoundsForTest();
        const auto rSil  = mod.getAutoSilenceBtnBoundsForTest();
        const auto rSld  = mod.getAutoSliderBoundsForTest();
        const auto rVal  = mod.getAutoValueLabelBoundsForTest();

        const std::array<juce::Rectangle<int>, 8> rects {{
            rSec, rDrop, rKick, rSong, rOrd, rSil, rSld, rVal
        }};
        bool allValid = ! panel.isEmpty();
        bool noOverlap = true;
        for (size_t i = 0; i < rects.size(); ++i)
        {
            if (rects[i].isEmpty() || ! panel.contains (rects[i]))
                allValid = false;
            for (size_t j = i + 1; j < rects.size(); ++j)
                if (rects[i].intersects (rects[j]))
                    noOverlap = false;
        }
        check (allValid && noOverlap,
               label + " all Auto panel controls are non-empty, inside panel, and non-overlapping");
    };

    verifyLayoutNoOverlap ("T6.3 wide (640x320):");

    mod.setBounds (20, 20, 320, 260);
    verifyLayoutNoOverlap ("T6.4 narrow (320x260):");

    // Restore wide layout for click & drag interaction tests
    mod.setBounds (20, 20, 640, 320);
    paintModule (mod);

    // Click mode pills: drop -> kick -> song -> sec
    clickPoint (mod, mod.getAutoModePillBoundsForTest (MilkdropAutoTriggerMode::kDrop).getCentre());
    check (mod.getAutoTriggerMode() == MilkdropAutoTriggerMode::kDrop,
           "T6.5 clicking drop pill switches to kDrop");
    {
        const auto sld = mod.getAutoSliderBoundsForTest();
        dragHorizontal (mod, sld.getCentre(), { sld.getRight() - 2, sld.getCentreY() });
        check (mod.getAutoDropSensitivity() > 0.90f,
               "T6.6 dragging slider in kDrop adjusts drop sensitivity",
               "sens=" + juce::String (mod.getAutoDropSensitivity(), 2));
    }

    clickPoint (mod, mod.getAutoModePillBoundsForTest (MilkdropAutoTriggerMode::kKick).getCentre());
    check (mod.getAutoTriggerMode() == MilkdropAutoTriggerMode::kKick,
           "T6.7 clicking kick pill switches to kKick");
    {
        const auto sld = mod.getAutoSliderBoundsForTest();
        dragHorizontal (mod, sld.getCentre(), { sld.getX() + sld.getWidth() / 4, sld.getCentreY() });
        check (mod.getAutoKickCount() >= 10 && mod.getAutoKickCount() <= 24,
               "T6.8 dragging slider in kKick adjusts kick count",
               "kicks=" + juce::String (mod.getAutoKickCount()));
    }

    clickPoint (mod, mod.getAutoModePillBoundsForTest (MilkdropAutoTriggerMode::kSong).getCentre());
    check (mod.getAutoTriggerMode() == MilkdropAutoTriggerMode::kSong,
           "T6.9 clicking song pill switches to kSong");
    {
        const auto sld = mod.getAutoSliderBoundsForTest();
        dragHorizontal (mod, sld.getCentre(), { sld.getRight() - 2, sld.getCentreY() });
        check (mod.getAutoSongGapSeconds() > 4.2f,
               "T6.10 dragging slider in kSong adjusts silence gap",
               "gap=" + juce::String (mod.getAutoSongGapSeconds(), 2));
    }

    // Companion toggles: rand <-> seq & sil
    check (! mod.isAutoSequential(), "T6.11 default order is Shuffle (sequential=false)");
    clickPoint (mod, mod.getAutoOrderBtnBoundsForTest().getCentre());
    check (mod.isAutoSequential(), "T6.12 clicking order pill switches to Sequential");
    clickPoint (mod, mod.getAutoOrderBtnBoundsForTest().getCentre());
    check (! mod.isAutoSequential(), "T6.13 clicking order pill again restores Shuffle");

    check (! mod.isAutoPauseOnSilence(), "T6.14 default pause-on-silence is OFF");
    clickPoint (mod, mod.getAutoSilenceBtnBoundsForTest().getCentre());
    check (mod.isAutoPauseOnSilence(), "T6.15 clicking sil pill enables Pause on Silence");

    // Hover help coverage on pills & switches
    const auto tipDrop = mod.getHoverHelp (mod.getAutoModePillBoundsForTest (MilkdropAutoTriggerMode::kDrop).getCentre());
    const auto tipOrd  = mod.getHoverHelp (mod.getAutoOrderBtnBoundsForTest().getCentre());
    const auto tipSil  = mod.getHoverHelp (mod.getAutoSilenceBtnBoundsForTest().getCentre());
    check (tipDrop.text.isNotEmpty() && tipOrd.text.isNotEmpty() && tipSil.text.isNotEmpty(),
           "T6.16 hover help returns non-empty tips for mode pills, order switch, and silence switch");

    // VST3 / DAW host mode: 7 pills (beat / sec / drop / kick / song + rand/seq + sil) across
    // default (960x640), minimum VST3 window (400x300), and tight split panel (280x220)!
    mod.setHostPlayheadOverrideForTest (1);
    auto verifyDaw7PillLayout = [&] (int w, int h, const juce::String& tag)
    {
        mod.setBounds (0, 0, w, h);
        paintModule (mod);
        const auto panel = mod.getAutoPanelBoundsForTest();
        const std::array<juce::Rectangle<int>, 9> rects {{
            mod.getAutoModePillBoundsForTest (MilkdropAutoTriggerMode::kBeat),
            mod.getAutoModePillBoundsForTest (MilkdropAutoTriggerMode::kTime),
            mod.getAutoModePillBoundsForTest (MilkdropAutoTriggerMode::kDrop),
            mod.getAutoModePillBoundsForTest (MilkdropAutoTriggerMode::kKick),
            mod.getAutoModePillBoundsForTest (MilkdropAutoTriggerMode::kSong),
            mod.getAutoOrderBtnBoundsForTest(),
            mod.getAutoSilenceBtnBoundsForTest(),
            mod.getAutoSliderBoundsForTest(),
            mod.getAutoValueLabelBoundsForTest()
        }};
        bool allValid = ! panel.isEmpty();
        bool noOverlap = true;
        for (size_t i = 0; i < rects.size(); ++i)
        {
            if (rects[i].isEmpty() || ! panel.contains (rects[i]))
                allValid = false;
            for (size_t j = i + 1; j < rects.size(); ++j)
                if (rects[i].intersects (rects[j]))
                    noOverlap = false;
        }
        check (allValid && noOverlap,
               tag + " VST3 7-pill Auto panel is non-empty, inside panel, and non-overlapping");
    };

    verifyDaw7PillLayout (960, 640, "T6.17 DAW default (960x640):");
    verifyDaw7PillLayout (400, 300, "T6.18 DAW min window (400x300):");
    verifyDaw7PillLayout (280, 220, "T6.19 DAW tight split (280x220):");

    // Clicking `beat` pill in DAW mode switches to kBeat & slider updates beats
    mod.setBounds (0, 0, 400, 300);
    paintModule (mod);
    clickPoint (mod, mod.getAutoModePillBoundsForTest (MilkdropAutoTriggerMode::kBeat).getCentre());
    check (mod.getAutoTriggerMode() == MilkdropAutoTriggerMode::kBeat && mod.isAutoBeatMode(),
           "T6.20 DAW mode clicking beat pill activates kBeat");
    {
        const auto sld = mod.getAutoSliderBoundsForTest();
        dragHorizontal (mod, sld.getCentre(), { sld.getRight() - 2, sld.getCentreY() });
        check (mod.getAutoBeats() >= 56,
               "T6.21 DAW mode dragging slider in kBeat adjusts autoBeats",
               "beats=" + juce::String (mod.getAutoBeats()));
    }
    mod.setHostPlayheadOverrideForTest (-1);
}

// ----------------------------------------------------------------------------
// 7. Persistence, APVTS & 7-language i18n coverage
// ----------------------------------------------------------------------------
void testPersistenceApvtsAndI18n()
{
    // 7a. ValueTree round-trip of all new Auto fields
    {
        MilkdropModule src (nullptr, nullptr);
        src.setAutoModeEnabled (true);
        src.setAutoTriggerMode (MilkdropAutoTriggerMode::kKick, false);
        src.setAutoDropSensitivity (0.82f);
        src.setAutoKickCount (12);
        src.setAutoSongGapSeconds (2.4f);
        src.setAutoSequential (true, false);
        src.setAutoPauseOnSilence (true, false);

        const auto saved = src.saveModuleSpecificState();

        MilkdropModule dst (nullptr, nullptr);
        dst.restoreModuleSpecificState (saved);
        check (dst.isAutoModeActive()
               && dst.getAutoTriggerMode() == MilkdropAutoTriggerMode::kKick
               && std::fabs (dst.getAutoDropSensitivity() - 0.82f) < 1e-3f
               && dst.getAutoKickCount() == 12
               && std::fabs (dst.getAutoSongGapSeconds() - 2.4f) < 1e-3f
               && dst.isAutoSequential()
               && dst.isAutoPauseOnSilence(),
               "T7.1 MilkdropModule ValueTree round-trips all expanded Auto Mode fields");

        // Legacy ValueTree (missing new fields, autoBeatMode=false)
        juce::ValueTree legacy ("MilkdropState");
        legacy.setProperty ("autoMode", true, nullptr);
        legacy.setProperty ("autoInterval", 15.0f, nullptr);
        legacy.setProperty ("autoBeatMode", false, nullptr);
        MilkdropModule legacyDst (nullptr, nullptr);
        legacyDst.restoreModuleSpecificState (legacy);
        check (legacyDst.isAutoModeActive()
               && legacyDst.getAutoTriggerMode() == MilkdropAutoTriggerMode::kTime
               && std::fabs (legacyDst.getAutoIntervalSeconds() - 15.0f) < 1e-3f
               && ! legacyDst.isAutoSequential()
               && ! legacyDst.isAutoPauseOnSilence(),
               "T7.2 legacy ValueTree restores safely to kTime with default switches");
    }

    // 7b. APVTS exposes all new Auto parameters, human-readable Choice labels, and state round-trip
    {
        Y2KmeterAudioProcessor proc;
        auto& apvts = proc.getApvts();
        auto* pTrig = apvts.getRawParameterValue (MilkdropParams::kAutoTriggerMode);
        auto* pSens = apvts.getRawParameterValue (MilkdropParams::kAutoDropSens);
        auto* pKick = apvts.getRawParameterValue (MilkdropParams::kAutoKickCount);
        auto* pGap  = apvts.getRawParameterValue (MilkdropParams::kAutoSongGap);
        auto* pSeq  = apvts.getRawParameterValue (MilkdropParams::kAutoSequential);
        auto* pSil  = apvts.getRawParameterValue (MilkdropParams::kAutoPauseOnSilence);

        check (pTrig != nullptr && juce::roundToInt (pTrig->load()) == 1
               && pSens != nullptr && std::fabs (pSens->load() - 0.6f) < 1e-3f
               && pKick != nullptr && juce::roundToInt (pKick->load()) == 8
               && pGap  != nullptr && std::fabs (pGap->load()  - 1.2f) < 1e-3f
               && pSeq  != nullptr && pSeq->load() < 0.5f
               && pSil  != nullptr && pSil->load() < 0.5f,
               "T7.3 APVTS exposes all 6 new md_auto_* parameters with expected defaults");

        auto* trigParam = dynamic_cast<juce::AudioParameterChoice*> (apvts.getParameter (MilkdropParams::kAutoTriggerMode));
        bool choiceLabelsOk = (trigParam != nullptr && trigParam->choices.size() == 5
                               && trigParam->choices[0] == "Time"
                               && trigParam->choices[1] == "Beat"
                               && trigParam->choices[2] == "Drop"
                               && trigParam->choices[3] == "Kick"
                               && trigParam->choices[4] == "Song");
        check (choiceLabelsOk,
               "T7.4 md_auto_trigger is AudioParameterChoice with Time/Beat/Drop/Kick/Song DAW labels");

        // Round-trip DAW state save -> load across fresh processor instance
        if (auto* p = apvts.getParameter (MilkdropParams::kAutoTriggerMode)) p->setValueNotifyingHost (p->convertTo0to1 (3.0f)); // Kick
        if (auto* p = apvts.getParameter (MilkdropParams::kAutoDropSens))    p->setValueNotifyingHost (p->convertTo0to1 (0.85f));
        if (auto* p = apvts.getParameter (MilkdropParams::kAutoKickCount))   p->setValueNotifyingHost (p->convertTo0to1 (16.0f));
        if (auto* p = apvts.getParameter (MilkdropParams::kAutoSongGap))     p->setValueNotifyingHost (p->convertTo0to1 (2.5f));
        if (auto* p = apvts.getParameter (MilkdropParams::kAutoSequential))  p->setValueNotifyingHost (1.0f);
        if (auto* p = apvts.getParameter (MilkdropParams::kAutoPauseOnSilence)) p->setValueNotifyingHost (1.0f);

        juce::MemoryBlock stateBytes;
        proc.getStateInformation (stateBytes);

        Y2KmeterAudioProcessor procB;
        procB.setStateInformation (stateBytes.getData(), (int) stateBytes.getSize());
        auto& apvtsB = procB.getApvts();
        check (juce::roundToInt (apvtsB.getRawParameterValue (MilkdropParams::kAutoTriggerMode)->load()) == 3
               && std::fabs (apvtsB.getRawParameterValue (MilkdropParams::kAutoDropSens)->load() - 0.85f) < 1e-2f
               && juce::roundToInt (apvtsB.getRawParameterValue (MilkdropParams::kAutoKickCount)->load()) == 16
               && std::fabs (apvtsB.getRawParameterValue (MilkdropParams::kAutoSongGap)->load() - 2.5f) < 1e-2f
               && apvtsB.getRawParameterValue (MilkdropParams::kAutoSequential)->load() >= 0.5f
               && apvtsB.getRawParameterValue (MilkdropParams::kAutoPauseOnSilence)->load() >= 0.5f,
               "T7.5 DAW APVTS getStateInformation/setStateInformation round-trips all Auto Mode params");
    }

    // 7c. 7-language i18n pack coverage
    {
        const juce::File repoRoot = juce::File (__FILE__).getParentDirectory().getParentDirectory();
        const juce::File i18nDir  = repoRoot.getChildFile ("i18n");
        const std::array<const char*, 7> langs {{
            "zh-CN", "zh-TW", "ja-JP", "ko-KR", "es-ES", "pt-BR", "ru-RU"
        }};
        const std::array<const char*, 12> keys {{
            "drop", "kick", "song", "rand", "seq", "sil",
            "Drop surge", "Kick counter", "Song break",
            "Order: Sequential", "Pause on silence: ON", "Silence gap"
        }};

        for (const char* lang : langs)
        {
            const auto file = i18nDir.getChildFile (juce::String (lang) + ".lang");
            const auto text = file.loadFileAsString();
            bool ok = file.existsAsFile();
            juce::String missing;
            for (const char* key : keys)
            {
                const juce::String needle = juce::String ("\"") + key + "\" = \"";
                if (! text.contains (needle))
                {
                    ok = false;
                    missing += juce::String (key) + "; ";
                }
            }
            check (ok, juce::String ("T7.i18n.") + lang + " contains Auto Mode translations", missing);
        }
    }
}

} // namespace

int main()
{
    juce::ScopedJuceInitialiser_GUI juceInit;

    testFeatureExtraction();
    testTimeAndSilencePause();
    testDropMode();
    testKickMode();
    testSongMode();
    testAutoPanelUiAndLayout();
    testPersistenceApvtsAndI18n();

    std::cout << "\n=== MilkDrop Auto Modes Test Summary ===\n"
              << "PASS: " << gPass << "  FAIL: " << gFail << "\n";
    return gFail == 0 ? 0 : 1;
}
