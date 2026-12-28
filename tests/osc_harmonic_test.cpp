#include "source/analysis/AnalyserHub.h"
#include "source/analysis/PianoSineSynth.h"
#include "source/i18n/Localisation.h"
#include "source/ui/HoldSlowMo.h"
#include "source/ui/ModuleControlDrawer.h"
#include "source/ui/PinkXPStyle.h"
#include "source/ui/SkinVariantMenu.h"
#include "source/ui/modules/ExclusiveTraces.h"
#include "source/ui/modules/HarmonicRollModule.h"
#include "source/ui/modules/OscilloscopeModule.h"
#include "source/ui/modules/RecorderModule.h"
#include "source/ui/modules/SpectrumModule.h"
#include "source/ui/modules/UtilityModule.h"
#include "source/ui/palette/PalettePanel.h"
#include "source/ui/palette/ThemeLibrary.h"
#include "source/ui/toys/ToyKit.h"

#include <cmath>
#include <cstdio>
#include <vector>

namespace
{
int gFailures = 0;

void check (bool cond, const char* msg)
{
    if (! cond)
    {
        std::printf ("FAIL: %s\n", msg);
        ++gFailures;
    }
}

class TestOscilloscope : public OscilloscopeModule
{
public:
    using OscilloscopeModule::OscilloscopeModule;

    void feedFrame (const AnalyserHub::FrameSnapshot& frame) { processFrameSnapshot (frame); }
    void setHold (bool active)                               { setHoldActiveForTest (active); }
    double holdPos() const noexcept                          { return getHoldPlayPosForTest(); }
    const juce::Array<float>& snapL() const noexcept         { return getSnapshotLForTest(); }
    void forceBuildGl()                                      { buildGlSnapshot(); }
};

AnalyserHub::FrameSnapshot makeSineFrame (double freqHz, double sr, juce::uint64 totalSamples, float amp = 0.6f)
{
    AnalyserHub::FrameSnapshot frame;
    frame.activeMask      = (1u << (int) AnalyserHub::Kind::Oscilloscope);
    frame.dtSec           = 1.0f / 60.0f;
    frame.oscTotalSamples = totalSamples;
    const int n           = AnalyserHub::oscilloscopeBufferSize;
    const juce::uint64 base = (totalSamples >= (juce::uint64) n) ? (totalSamples - (juce::uint64) n) : 0;
    constexpr double kTwoPi = 6.283185307179586476925286766559;
    for (int i = 0; i < n; ++i)
    {
        const double t = (double) (base + (juce::uint64) i) / sr;
        frame.oscL[(size_t) i] = amp * (float) std::sin (kTwoPi * freqHz * t);
        frame.oscR[(size_t) i] = amp * (float) std::cos (kTwoPi * freqHz * t);
    }
    return frame;
}

double estimateDominantFreqHz (const std::vector<float>& buf, double sr, double targetMinHz, double targetMaxHz)
{
    // 使用精细网格 Goertzel / DFT 找峰值频率（跳过前 5ms 起振段）
    const int start = (int) (sr * 0.01);
    const int count = (int) buf.size() - start;
    if (count < 256)
        return 0.0;

    double bestFreq = 0.0;
    double bestMag2 = -1.0;
    constexpr double kTwoPi = 6.283185307179586476925286766559;

    for (double f = targetMinHz; f <= targetMaxHz; f += 0.25)
    {
        const double w = kTwoPi * f / sr;
        double re = 0.0, im = 0.0;
        for (int i = 0; i < count; ++i)
        {
            const double s = (double) buf[(size_t) (start + i)];
            re += s * std::cos (w * (double) i);
            im += s * std::sin (w * (double) i);
        }
        const double mag2 = re * re + im * im;
        if (mag2 > bestMag2)
        {
            bestMag2 = mag2;
            bestFreq = f;
        }
    }
    return bestFreq;
}

void testHoldSlowMoMath()
{
    std::printf ("[HoldSlowMo]\n");
    HoldSlowMo h;
    check (std::abs (h.dilate (0.02f) - 0.02f) < 1e-6f, "inactive default dilate returns dt");
    check (std::abs (h.dilate (0.02f, 0.0f) - 0.02f) < 1e-6f, "inactive freeze dilate returns dt");

    h.press();
    check (std::abs (h.dilate (0.05f) - 0.001f) < 1e-6f, "active default dilate is 50x slower");
    check (std::abs (h.dilate (0.05f, 10.0f) - 0.005f) < 1e-6f, "active 10x dilate is 10x slower");
    check (std::abs (h.dilate (0.05f, 1.0f) - 0.05f) < 1e-6f, "active 1x dilate is live speed");
    check (h.dilate (0.05f, 0.0f) == 0.0f, "active 0x dilate freezes time completely");
    check (h.dilate (0.05f, -5.0f) == 0.0f, "negative slowdown factor freezes time completely");

    h.release();
    check (std::abs (h.dilate (0.05f, 0.0f) - 0.05f) < 1e-6f, "released dilate restores live speed");
}

void testOscilloscopeHoldTabAndFreeze()
{
    std::printf ("[Oscilloscope Hold Tab & Complete Freeze]\n");
    AnalyserHub hub;
    hub.prepare (48000.0, 512);

    TestOscilloscope osc (hub);
    osc.setBounds (0, 0, 380, 260);
    osc.setGlHostAvailable (true);
    osc.glDirectActive.store (true, std::memory_order_release);

    // 1) 参数表必须包含独立 "Interact"（互动）分组，包含示波器慢放 + 通用 Toybox/Emoji 开关
    std::vector<ParamDef> defs;
    osc.buildFullParamDefs (defs);
    const ParamDef* slowdownDef    = nullptr;
    const ParamDef* freezeDef      = nullptr;
    const ParamDef* toyInteractDef = nullptr;
    const ParamDef* toyEmojiDef    = nullptr;
    for (const auto& d : defs)
    {
        if (d.id == "holdSlowdown")                    slowdownDef    = &d;
        if (d.id == "holdFreeze")                      freezeDef      = &d;
        if (d.id == ModulePanel::kParamToyInteract)    toyInteractDef = &d;
        if (d.id == ModulePanel::kParamToyEmojiBurst)  toyEmojiDef    = &d;
    }
    check (slowdownDef    != nullptr && slowdownDef->group    == "Interact", "holdSlowdown param belongs to Interact tab");
    check (freezeDef      != nullptr && freezeDef->group      == "Interact", "holdFreeze param belongs to Interact tab");
    check (toyInteractDef != nullptr && toyInteractDef->group == "Interact", "toyInteract param belongs to Interact tab");
    check (toyEmojiDef    != nullptr && toyEmojiDef->group    == "Interact", "toyEmojiBurst param belongs to Interact tab");
    check (slowdownDef != nullptr && slowdownDef->valueToText != nullptr && slowdownDef->textToValue != nullptr,
           "holdSlowdown has custom Freeze value formatter/parser");

    if (slowdownDef != nullptr && slowdownDef->valueToText && slowdownDef->textToValue)
    {
        check (slowdownDef->valueToText (50.0) == "50x", "formatter prints 50x");
        check (slowdownDef->valueToText (OscilloscopeModule::kHoldFreezeSliderValue) == y2k::tr ("Freeze"),
               "formatter prints Freeze at slowest end");
        check (std::abs (slowdownDef->textToValue ("Freeze") - OscilloscopeModule::kHoldFreezeSliderValue) < 0.01,
               "parser accepts Freeze");
        check (std::abs (slowdownDef->textToValue (juce::String::fromUTF8 ("\xe5\xae\x8c\xe5\x85\xa8\xe9\x9d\x99\xe6\xad\xa2"))
                         - OscilloscopeModule::kHoldFreezeSliderValue) < 0.01,
               "parser accepts Chinese freeze string");
        check (std::abs (slowdownDef->textToValue ("25x") - 25.0) < 0.01, "parser accepts 25x");
    }

    auto hasInteractTab = [&] (OscilloscopeModule::DisplayMode mode) -> bool
    {
        osc.setDisplayMode (mode);
        ModuleControlDrawer drawer (osc);
        drawer.setSize (300, 240);
        if (! drawer.hasTabs())
            return false;
        for (int i = 0; i < drawer.getTabCount(); ++i)
            if (drawer.getTabName (i) == "Interact")
                return true;
        return false;
    };
    check (hasInteractTab (OscilloscopeModule::DisplayMode::waveform),  "Interact tab exists in Waveform mode");
    check (hasInteractTab (OscilloscopeModule::DisplayMode::xy),        "Interact tab exists in X-Y mode");
    check (hasInteractTab (OscilloscopeModule::DisplayMode::lissajous), "Interact tab exists in Lissajous mode");

    // 2) 滑块最右端与完全静止开关双向联动 + 记忆原倍率
    osc.setDisplayMode (OscilloscopeModule::DisplayMode::waveform);
    check (std::abs (osc.getHoldSlowdown() - 50.0f) < 0.01f && ! osc.isHoldFreezeEnabled(),
           "default hold slowdown is 50x and freeze is off");
    osc.setParamValue ("holdSlowdown", 12.0);
    check (std::abs (osc.getHoldSlowdown() - 12.0f) < 0.01f && ! osc.isHoldFreezeEnabled(),
           "setting holdSlowdown to 12 updates numeric rate");
    osc.setParamValue ("holdSlowdown", (double) OscilloscopeModule::kHoldFreezeSliderValue);
    check (osc.isHoldFreezeEnabled(), "dragging slowdown slider to rightmost end enables complete freeze");
    check (std::abs (osc.getHoldSlowdown() - 12.0f) < 0.01f,
           "enabling freeze via slider preserves previous numeric slowdown");
    check (std::abs (osc.getParamValue ("holdSlowdown") - (double) OscilloscopeModule::kHoldFreezeSliderValue) < 0.01,
           "getParamValue(holdSlowdown) reports freeze detent while frozen");
    osc.setParamValue ("holdFreeze", 0.0);
    check (! osc.isHoldFreezeEnabled() && std::abs (osc.getParamValue ("holdSlowdown") - 12.0) < 0.01,
           "turning off holdFreeze restores preserved numeric slowdown (12x)");

    // 3) 持久化存取校验
    osc.setParamValue ("holdSlowdown", 80.0);
    osc.setParamValue ("holdFreeze", 1.0);
    const auto saved = osc.saveModuleSpecificState();

    TestOscilloscope osc2 (hub);
    osc2.restoreModuleSpecificState (saved);
    check (std::abs (osc2.getHoldSlowdown() - 80.0f) < 0.01f, "restoreModuleSpecificState restores holdSlowdown");
    check (osc2.isHoldFreezeEnabled(), "restoreModuleSpecificState restores holdFreeze");

    // 4) 波形模式：完全静止按住期间跨大量新帧绝不漂移，松手立即回到实时
    osc.setDisplayMode (OscilloscopeModule::DisplayMode::waveform);
    osc.setParamValue ("holdSlowdown", 50.0);
    osc.setParamValue ("holdFreeze", 1.0);

    juce::uint64 total = 2048;
    for (int f = 0; f < 5; ++f)
    {
        total += 800;
        osc.feedFrame (makeSineFrame (220.0, 48000.0, total, 0.7f));
    }

    osc.setHold (true);
    total += 800;
    osc.feedFrame (makeSineFrame (220.0, 48000.0, total, 0.7f));
    const double frozenPos = osc.holdPos();
    const juce::Array<float> frozenSnap = osc.snapL();
    check (! frozenSnap.isEmpty(), "captured frozen waveform snapshot");

    // 喂 120 帧完全不同的信号（2 秒），在完全静止下 holdPos 和 snapshot 必须一比特不变
    for (int f = 0; f < 120; ++f)
    {
        total += 800;
        osc.feedFrame (makeSineFrame (1760.0, 48000.0, total, 0.25f));
    }
    check (std::abs (osc.holdPos() - frozenPos) < 1e-6, "complete freeze keeps holdPlayPos completely stationary");
    bool snapIdentical = (osc.snapL().size() == frozenSnap.size());
    for (int i = 0; snapIdentical && i < frozenSnap.size(); ++i)
        if (osc.snapL()[i] != frozenSnap[i])
            snapIdentical = false;
    check (snapIdentical, "complete freeze keeps waveform snapshot bit-identical across 120 live frames");

    // 松手后立即切回实时数据
    osc.setHold (false);
    total += 800;
    osc.feedFrame (makeSineFrame (1760.0, 48000.0, total, 0.25f));
    bool snapChangedAfterRelease = false;
    for (int i = 0; i < juce::jmin (osc.snapL().size(), frozenSnap.size()); ++i)
        if (std::abs (osc.snapL()[i] - frozenSnap[i]) > 0.05f)
            { snapChangedAfterRelease = true; break; }
    check (snapChangedAfterRelease, "releasing hold immediately resumes live waveform");

    // 5) 可调慢放倍率对比：5x 比 100x 前进更快
    osc.setParamValue ("holdFreeze", 0.0);
    osc.setParamValue ("holdSlowdown", 5.0);
    osc.setHold (true);
    total += 800;
    osc.feedFrame (makeSineFrame (220.0, 48000.0, total, 0.7f));
    const double posStart5x = osc.holdPos();
    for (int f = 0; f < 10; ++f)
    {
        total += 800;
        osc.feedFrame (makeSineFrame (220.0, 48000.0, total, 0.7f));
    }
    const double delta5x = osc.holdPos() - posStart5x;
    osc.setHold (false);

    osc.setParamValue ("holdSlowdown", 100.0);
    osc.setHold (true);
    total += 800;
    osc.feedFrame (makeSineFrame (220.0, 48000.0, total, 0.7f));
    const double posStart100x = osc.holdPos();
    for (int f = 0; f < 10; ++f)
    {
        total += 800;
        osc.feedFrame (makeSineFrame (220.0, 48000.0, total, 0.7f));
    }
    const double delta100x = osc.holdPos() - posStart100x;
    osc.setHold (false);
    check (delta5x > delta100x * 10.0 && delta100x > 0.0,
           "5x slowdown advances much faster than 100x slowdown while both advance > 0");

    // 6) 散点（X-Y）模式完全静止时，GL 快照必须置 trailFreeze=true 且 trailDecay=1.0
    osc.setDisplayMode (OscilloscopeModule::DisplayMode::xy);
    osc.setParamValue ("holdFreeze", 1.0);
    total += 800;
    osc.feedFrame (makeSineFrame (330.0, 48000.0, total, 0.6f)); // 消费掉切模式后的 trailNeedsClear
    osc.setHold (true);
    total += 800;
    osc.feedFrame (makeSineFrame (330.0, 48000.0, total, 0.6f));
    auto scatterSnap = osc.getGlSnapshot();
    check (scatterSnap != nullptr && scatterSnap->trailFbo && scatterSnap->trailFreeze
           && std::abs (scatterSnap->trailDecay - 1.0f) < 1e-5f,
           "frozen X-Y scatter sets trailFreeze=true and trailDecay=1.0");
    osc.setHold (false);
}

void testPianoSineSynthDsp()
{
    std::printf ("[PianoSineSynth DSP]\n");
    constexpr double sr = 48000.0;
    y2k::audio::PianoSineSynth synth;

    check (! synth.isAudible(), "synth starts silent");

    // 1) A4 (MIDI 69) = 440.0 Hz 纯正弦精度 + 无爆音起振
    synth.noteOn (69, 1.0f);
    check (synth.isAudible(), "synth becomes audible after noteOn");
    std::vector<float> bufL ((size_t) (sr * 0.25), 0.0f);
    std::vector<float> bufR ((size_t) (sr * 0.25), 0.0f);
    synth.renderAdd (bufL.data(), bufR.data(), (int) bufL.size(), sr);

    check (std::abs (bufL[0]) < 0.01f, "attack starts smoothly near zero (clickless)");
    float maxJump = 0.0f;
    float peak    = 0.0f;
    for (size_t i = 1; i < bufL.size(); ++i)
    {
        maxJump = std::max (maxJump, std::abs (bufL[i] - bufL[i - 1]));
        peak    = std::max (peak, std::abs (bufL[i]));
        check (bufL[i] == bufR[i], "stereo L/R sine preview matches");
        if (bufL[i] != bufR[i]) break;
    }
    check (peak > 0.15f && peak < 0.25f, "single note sine amplitude is clean and comfortable (~0.20)");
    check (maxJump < 0.025f, "sine waveform has zero click discontinuities");

    const double freqA4 = estimateDominantFreqHz (bufL, sr, 430.0, 450.0);
    std::printf ("  A4 detected = %.2f Hz\n", freqA4);
    check (std::abs (freqA4 - 440.0) < 0.6, "MIDI 69 plays accurate 440 Hz sine wave");

    // 2) 松开后平滑衰减至彻底静音
    synth.noteOff (69);
    std::vector<float> tailL ((size_t) (sr * 1.2), 0.0f);
    synth.renderAdd (tailL.data(), nullptr, (int) tailL.size(), sr);
    check (! synth.isAudible(), "synth returns to silent after noteOff release");
    check (std::abs (tailL.back()) < 1e-5f, "release tail decays to zero");

    // 3) C4 (MIDI 60) = 261.63 Hz
    synth.reset();
    synth.noteOn (60, 1.0f);
    std::fill (bufL.begin(), bufL.end(), 0.0f);
    synth.renderAdd (bufL.data(), nullptr, (int) bufL.size(), sr);
    const double freqC4 = estimateDominantFreqHz (bufL, sr, 250.0, 272.0);
    std::printf ("  C4 detected = %.2f Hz\n", freqC4);
    check (std::abs (freqC4 - 261.63) < 0.6, "MIDI 60 plays accurate 261.63 Hz sine wave");

    // 4) 多音滑音软限幅保护
    synth.reset();
    for (int m = 60; m < 68; ++m)
        synth.noteOn (m, 1.0f);
    std::vector<float> poly ((size_t) (sr * 0.1), 0.0f);
    synth.renderAdd (poly.data(), nullptr, (int) poly.size(), sr);
    float polyPeak = 0.0f;
    for (float x : poly) polyPeak = std::max (polyPeak, std::abs (x));
    check (polyPeak > 0.2f && polyPeak <= 0.66f, "8-voice polyphony soft-limits cleanly without clipping");
    synth.allNotesOff();
    std::vector<float> relPoly ((size_t) (sr * 1.2), 0.0f);
    synth.renderAdd (relPoly.data(), nullptr, (int) relPoly.size(), sr);
    check (! synth.isAudible(), "allNotesOff silences all polyphonic voices");

    // 5) 18 套主题限定钢琴音色：每套均为有限幅值、准确基频(440 Hz)、与纯正弦有明显音色差异、松开静音
    std::vector<float> refSine ((size_t) (sr * 0.25), 0.0f);
    synth.reset();
    synth.noteOn (69, 1.0f, -1);
    synth.renderAdd (refSine.data(), nullptr, (int) refSine.size(), sr);

    int distinctFromSine = 0;
    bool allTimbresValid = true;
    for (int timbre = 0; timbre < y2k::audio::PianoSineSynth::kNumExclusiveTimbres; ++timbre)
    {
        synth.reset();
        synth.noteOn (69, 1.0f, timbre);
        std::vector<float> tL ((size_t) (sr * 0.25), 0.0f);
        std::vector<float> tR ((size_t) (sr * 0.25), 0.0f);
        synth.renderAdd (tL.data(), tR.data(), (int) tL.size(), sr);

        float tPeak = 0.0f;
        double diffEnergy = 0.0;
        bool finiteOk = true;
        for (size_t i = 0; i < tL.size(); ++i)
        {
            if (! std::isfinite (tL[i]) || ! std::isfinite (tR[i])) { finiteOk = false; break; }
            tPeak = std::max (tPeak, std::max (std::abs (tL[i]), std::abs (tR[i])));
            const double d = (double) tL[i] - (double) refSine[i];
            diffEnergy += d * d;
        }
        const double fEst = estimateDominantFreqHz (tL, sr, 425.0, 455.0);
        synth.noteOff (69);
        std::vector<float> rel ((size_t) (sr * 1.6), 0.0f);
        synth.renderAdd (rel.data(), nullptr, (int) rel.size(), sr);
        const bool silentAfter = ! synth.isAudible() && std::abs (rel.back()) < 1e-4f;
        const bool ok = finiteOk && tPeak > 0.08f && tPeak <= 0.66f
                     && std::abs (fEst - 440.0) < 3.0 && silentAfter;
        if (diffEnergy > 0.5)
            ++distinctFromSine;
        if (! ok)
        {
            std::printf ("  [FAIL timbre=%d] finite=%d peak=%.3f freq=%.2f silent=%d\n",
                         timbre, (int) finiteOk, tPeak, fEst, (int) silentAfter);
            allTimbresValid = false;
        }
    }
    check (allTimbresValid && distinctFromSine == y2k::audio::PianoSineSynth::kNumExclusiveTimbres,
           "all 18 theme-exclusive piano timbres are finite, pitch-accurate, distinct from pure sine, and clickless");
}

void testHarmonicRollPianoAndToybox()
{
    std::printf ("[HarmonicRoll Interactive Piano & Toybox]\n");
    AnalyserHub hub;
    hub.prepare (48000.0, 512);
    hub.setStandalonePreviewMode (false); // 无头测试不打开系统声卡

    HarmonicRollModule mod (hub);
    mod.setBounds (0, 0, 620, 320);

    const auto content = mod.getContentBounds().reduced (4);
    check (content.getWidth() > 200 && content.getHeight() > 150, "HarmonicRoll has valid canvas bounds");

    // 1) 左侧钢琴键条命中检测（底端低音 < 顶端高音，画布中间卷帘区返回 -1）
    const juce::Point<int> lowKeyPt  (content.getX() + 10, content.getBottom() - 6);
    const juce::Point<int> highKeyPt (content.getX() + 10, content.getY() + 6);
    const juce::Point<int> rollPt    (content.getX() + 140, content.getCentreY());

    juce::Rectangle<float> keyRect, laneRect;
    const int loHit = mod.hitTestPianoKey (lowKeyPt, &keyRect, &laneRect);
    const int hiHit = mod.hitTestPianoKey (highKeyPt);
    const int rollMiss = mod.hitTestPianoKey (rollPt);

    check (loHit >= HarmonicRollModule::kMinMidi, "bottom of piano strip hits valid low MIDI note");
    check (hiHit > loHit, "top of piano strip hits higher MIDI note than bottom");
    check (rollMiss == -1, "piano roll body outside key strip returns -1");
    check (keyRect.getWidth() > 10.0f && laneRect.getWidth() > 30.0f, "hitTestPianoKey returns key & lane geometry");

    // 2) 按键触发视觉反馈 + 正弦波发声 + 松开清理
    mod.pressPianoKey (69);
    check (mod.getPressedKeyMidi() == 69, "pressPianoKey sets pressedKeyMidi");
    check (mod.getKeyPressFlashForTest (69) > 0.99f, "pressPianoKey lights up keyPressFlash");
    check (hub.hasActivePianoPreview(), "pressPianoKey activates hub sine preview");

    juce::AudioBuffer<float> mixBuf (2, 12000);
    mixBuf.clear();
    hub.renderPianoPreviewAdd (mixBuf, 48000.0);
    std::vector<float> rendered ((size_t) mixBuf.getNumSamples());
    for (int i = 0; i < mixBuf.getNumSamples(); ++i)
        rendered[(size_t) i] = mixBuf.getSample (0, i);
    const double renderedFreq = estimateDominantFreqHz (rendered, 48000.0, 430.0, 450.0);
    check (std::abs (renderedFreq - 440.0) < 0.6, "pressing piano key A4 renders 440 Hz sine wave through hub");

    mod.releasePianoKey();
    check (mod.getPressedKeyMidi() == -1, "releasePianoKey clears pressedKeyMidi");

    // 3) toyHitTest 正确区分琴键 / 卷帘 / 五度圈 / 调音表四类区域，并用真实 ToyDirector 执行 toyPoke + step + paint
    ToyHit keyHit;
    check (mod.toyHitTest (lowKeyPt, keyHit), "toyHitTest hits piano key");
    check (keyHit.kind == (int) HarmonicRollModule::ToyZone::pianoKey && keyHit.id == loHit,
           "toyHitTest classifies piano key zone and exact MIDI id");

    ToyHit rollHit;
    check (mod.toyHitTest (rollPt, rollHit), "toyHitTest hits piano roll body");
    check (rollHit.kind == (int) HarmonicRollModule::ToyZone::roll, "toyHitTest classifies roll zone");

    const juce::Point<int> wheelPt (content.getX() + content.getWidth() * 68 / 100,
                                    content.getY() + content.getHeight() * 25 / 100);
    const juce::Point<int> tunerPt (content.getX() + content.getWidth() * 68 / 100,
                                    content.getY() + content.getHeight() * 80 / 100);
    ToyHit wheelHit, tunerHit;
    check (mod.toyHitTest (wheelPt, wheelHit) && wheelHit.kind == (int) HarmonicRollModule::ToyZone::wheel,
           "toyHitTest classifies Chroma Wheel zone");
    check (mod.toyHitTest (tunerPt, tunerHit) && tunerHit.kind == (int) HarmonicRollModule::ToyZone::tuner,
           "toyHitTest classifies Tuner zone");

    juce::Component dummyEditor;
    ModuleWorkspace ws;
    dummyEditor.addAndMakeVisible (ws);
    dummyEditor.setBounds (0, 0, 800, 500);
    ws.setBounds (0, 0, 800, 500);
    ToyDirector director (dummyEditor, ws, hub);
    ModuleToyState toyState (mod, director);

    ToyContext ctx;
    ctx.director = &director;
    ctx.panel    = &mod;
    ctx.state    = &toyState;

    ctx.hit = keyHit;
    mod.toyPoke (keyHit, ctx);
    check (toyState.actors.size() == 1, "toyPoke on piano key spawns HarmonicKeyWaveActor");

    ctx.hit = rollHit;
    mod.toyPoke (rollHit, ctx);
    ctx.hit = wheelHit;
    mod.toyPoke (wheelHit, ctx);
    ctx.hit = tunerHit;
    mod.toyPoke (tunerHit, ctx);

    // 单独直接构造 3 类 Actor 验证所有生命周期（避免防抖吞掉非琴键的瞬时连续调用）
    toyState.actors.push_back (makeHarmonicWheelPulseActor ({ 360, 0, 120, 120 }, { 420.0f, 35.0f },
                                                            0, juce::Colours::cyan, {}));
    toyState.actors.push_back (makeHarmonicTunerForkActor ({ 490, 0, 120, 120 }, { 550.0f, 60.0f },
                                                           juce::Colours::lime, {}));
    check (toyState.actors.size() >= 3, "all HarmonicRoll Toybox actor types instantiate cleanly");

    juce::Image img (juce::Image::ARGB, 620, 320, true, juce::SoftwareImageType());
    juce::Graphics g (img);
    for (int f = 0; f < 10; ++f)
    {
        const auto dirty = toyState.step (1.0f / 60.0f);
        check (! dirty.isEmpty(), "Toybox actors report non-empty dirty rects while active");
        toyState.paint (g);
    }
    // 推进至自然消亡，确认不会泄漏常驻
    for (int f = 0; f < 120; ++f)
        toyState.step (0.02f);
    check (toyState.actors.empty(), "all HarmonicRoll Toybox actors expire cleanly after ttl");
}

void testHarmonicRollAntiFlickerScroll()
{
    std::printf ("[HarmonicRoll Anti-Flicker Sub-Pixel Scroll]\n");
    AnalyserHub hub;
    hub.prepare (48000.0, 512);

    HarmonicRollModule mod (hub);
    mod.setBounds (0, 0, 620, 320);

    // 1) 喂持续 A4 (440Hz) 正弦，验证亚像素累积器平滑增长 + 音符条连续无重叠归并
    juce::uint64 total = 4096;
    for (int f = 0; f < 24; ++f)
    {
        total += 800;
        mod.feedAnalysisFrameForTest (makeSineFrame (440.0, 48000.0, total, 0.7f));
    }
    const float a4Energy = mod.getNoteSmoothForTest (69);
    check (a4Energy > 0.35f, "A4 sustained tone lights up noteSmooth");

    // 2) 模拟偶发 1 帧静音（33ms 内）：65ms 防抖保持应防止持续音符条立刻掉暗形成闪动暗缝
    AnalyserHub::FrameSnapshot silent;
    silent.activeMask = (1u << (int) AnalyserHub::Kind::Oscilloscope);
    silent.dtSec      = 1.0f / 60.0f;
    total += 800;
    silent.oscTotalSamples = total;
    mod.feedAnalysisFrameForTest (silent);
    mod.feedAnalysisFrameForTest (silent);
    check (mod.getNoteSmoothForTest (69) > a4Energy * 0.75f,
           "2-frame micro-dropout does not punch dark flicker notch into sustained note");

    // 3) 验证像素风与 CRT 皮肤下，连续多帧滚动顶点流稳定且不会暴涨成逐列重叠碎片
    const juce::Rectangle<int> pane (0, 0, 360, 260);
    std::vector<float> vertsA, vertsB;
    mod.buildPianoRollVertsForTest (vertsA, pane);
    total += 800;
    mod.feedAnalysisFrameForTest (makeSineFrame (440.0, 48000.0, total, 0.7f));
    mod.buildPianoRollVertsForTest (vertsB, pane);
    check (! vertsA.empty() && ! vertsB.empty(), "piano roll produces valid ribbon vertices");
    check (vertsA.size() < 45000 && vertsB.size() < 45000,
           "run coalescing keeps vertex count compact without per-column overlap explosion");
}

void testUniversalInteractTabAndPersistence()
{
    std::printf ("[Universal Interact Tab & Persistence]\n");
    AnalyserHub hub;
    hub.prepare (48000.0, 512);

    auto checkHasInteractTab = [] (ModulePanel& panel, const char* name, bool expectTabBar)
    {
        std::vector<ParamDef> defs;
        panel.buildFullParamDefs (defs);
        bool hasToy = false, hasEmoji = false;
        for (const auto& d : defs)
        {
            if (d.id == ModulePanel::kParamToyInteract && d.group == "Interact")   hasToy = true;
            if (d.id == ModulePanel::kParamToyEmojiBurst && d.group == "Interact") hasEmoji = true;
        }
        check (hasToy && hasEmoji, name);

        ModuleControlDrawer drawer (panel);
        drawer.setSize (320, 240);
        if (expectTabBar)
        {
            bool foundTab = false;
            for (int i = 0; i < drawer.getTabCount(); ++i)
                if (drawer.getTabName (i) == "Interact")
                    foundTab = true;
            check (drawer.hasTabs() && foundTab, name);
        }
    };

    SpectrumModule spec (hub);
    HarmonicRollModule harm (hub);
    UtilityModule util;
    RecorderModule rec (hub);
    TestOscilloscope osc (hub);

    checkHasInteractTab (spec, "Spectrum has Interact tab", true);
    checkHasInteractTab (harm, "HarmonicRoll has Interact tab", true);
    checkHasInteractTab (util, "Utility (compact params) still shows Interact tab", true);
    checkHasInteractTab (osc,  "Oscilloscope has Interact tab", true);
    check (rec.hasControlPanel(), "Recorder enables settings drawer for Interact options");
    checkHasInteractTab (rec,  "Recorder has Interact options", false);

    // 默认值：Toybox 互动默认开启、点击弹 Emoji 默认关闭
    check (spec.isToyInteractionEnabled() && ! spec.isToyEmojiBurstEnabled(),
           "default interaction flags: toyInteract=ON, toyEmojiBurst=OFF");
    spec.setBounds (0, 0, 320, 220);
    check (spec.toyAccepts ({ 160, 110 }), "toyAccepts returns true when interaction enabled");

    // 关闭互动后：toyAccepts 立刻返回 false，且关闭 Oscilloscope 正在按住的慢放 / HarmonicRoll 正在按住的琴键
    spec.setFullParamValue (ModulePanel::kParamToyInteract, 0.0);
    spec.setFullParamValue (ModulePanel::kParamToyEmojiBurst, 1.0);
    check (! spec.isToyInteractionEnabled() && spec.isToyEmojiBurstEnabled(),
           "setFullParamValue updates both interaction toggles");
    check (! spec.toyAccepts ({ 160, 110 }), "toyAccepts blocks clicks when toyInteract is OFF");

    osc.setBounds (0, 0, 380, 260);
    osc.setHold (true);
    check (osc.isHoldActive(), "osc hold active before disabling interaction");
    osc.setToyInteractionEnabled (false);
    check (osc.isHoldActive() && ! osc.toyAccepts ({ 190, 130 }),
           "disabling Toybox interaction preserves active oscilloscope hold slow-mo while blocking toyAccepts");
    osc.setHold (false);

    harm.setBounds (0, 0, 620, 320);
    harm.pressPianoKey (69);
    check (harm.getPressedKeyMidi() == 69, "piano key pressed before disabling interaction");
    harm.setToyInteractionEnabled (false);
    check (harm.getPressedKeyMidi() == 69 && ! harm.toyAccepts ({ 310, 120 }),
           "disabling Toybox interaction preserves pressed piano key audition while blocking toyAccepts");
    harm.releasePianoKey();

    // 持久化完整往返（含从旧存档无字段时正确还原回默认值）
    const auto savedSpec = spec.savePersistentState();
    check (savedSpec.isValid()
               && (bool) savedSpec.getProperty (ModulePanel::kParamToyInteract, true) == false
               && (bool) savedSpec.getProperty (ModulePanel::kParamToyEmojiBurst, false) == true,
           "savePersistentState writes non-default interaction settings");

    SpectrumModule specRestored (hub);
    specRestored.restorePersistentState (savedSpec);
    check (! specRestored.isToyInteractionEnabled() && specRestored.isToyEmojiBurstEnabled(),
           "restorePersistentState restores both interaction toggles");

    // 恢复空旧存档应复位回默认值（toyInteract=true, toyEmojiBurst=false）
    specRestored.restorePersistentState (juce::ValueTree ("state"));
    check (specRestored.isToyInteractionEnabled() && ! specRestored.isToyEmojiBurstEnabled(),
           "restoring legacy state without interaction props resets to defaults");

    // Recorder（原本无模块专属 state）在修改互动开关后也能产出有效 state 并正确还原
    rec.setToyInteractionEnabled (false);
    rec.setToyEmojiBurstEnabled (true);
    const auto savedRec = rec.savePersistentState();
    check (savedRec.isValid(), "Recorder creates state tree when interaction toggles are customized");
    RecorderModule recRestored (hub);
    recRestored.restorePersistentState (savedRec);
    check (! recRestored.isToyInteractionEnabled() && recRestored.isToyEmojiBurstEnabled(),
           "Recorder restores persisted interaction toggles");
}

void saveTestPng (const juce::Image& img, const juce::File& file)
{
    file.getParentDirectory().createDirectory();
    file.deleteFile();
    if (auto os = file.createOutputStream())
    {
        juce::PNGImageFormat fmt;
        fmt.writeImageToStream (img, *os);
    }
}

void testV390Stage2Adjustments (const juce::File& renderDir)
{
    std::printf ("[v3.9.0 Stage 2 Adjustments: Piano Timbres / Osc Straight / SwatchBar / My Colors Fonts]\n");

    // Isolate ThemeLibrary storage to temp file so we never touch user data
    const auto tempLibFile = juce::File::getSpecialLocation (juce::File::tempDirectory)
                                 .getChildFile ("y2kmeter_osc_harmonic_test_library.xml");
    tempLibFile.deleteFile();
    auto& lib = PinkXP::ThemeLibrary::instance();
    lib.setLibraryFile (tempLibFile);
    lib.ensureLoadedFromLibraryFile();

    // ---- 1) HarmonicRoll Theme Exclusive switches piano timbre per theme ----
    {
        AnalyserHub hub;
        hub.prepare (48000.0, 512);
        hub.setStandalonePreviewMode (false);
        HarmonicRollModule mod (hub);
        mod.setBounds (0, 0, 620, 320);

        auto renderKey = [&] ()
        {
            hub.getPianoSineSynthForTest().reset();
            mod.releasePianoKey();
            mod.pressPianoKey (69);
            juce::AudioBuffer<float> b (2, 8000);
            b.clear();
            hub.renderPianoPreviewAdd (b, 48000.0);
            mod.releasePianoKey();
            std::vector<float> out (8000);
            for (int i = 0; i < 8000; ++i) out[(size_t) i] = b.getSample (0, i);
            return out;
        };

        auto l2diff = [] (const std::vector<float>& a, const std::vector<float>& b)
        {
            double s = 0.0;
            for (size_t i = 0; i < a.size(); ++i)
            {
                const double d = (double) a[i] - (double) b[i];
                s += d * d;
            }
            return s;
        };

        mod.setThemeExclusive (false);
        const auto plainSine = renderKey();

        mod.setThemeExclusive (true);
        PinkXP::applySkinVariant (PinkXP::SkinId::pixelClassic, 0);
        const auto pixelTone = renderKey();
        PinkXP::applySkinVariant (PinkXP::SkinId::chrome, 1);
        const auto mercuryTone = renderKey();
        PinkXP::applySkinVariant (PinkXP::SkinId::blueberryMD, 0);
        const auto blueberryTone = renderKey();
        PinkXP::applySkinVariant (PinkXP::SkinId::purikura, 0);
        const auto purikuraTone = renderKey();

        check (l2diff (plainSine, pixelTone) > 0.5, "HarmonicRoll Theme Exclusive Pixel Classic differs from pure sine");
        check (l2diff (plainSine, mercuryTone) > 0.5, "HarmonicRoll Theme Exclusive Liquid Mercury differs from pure sine");
        check (l2diff (plainSine, blueberryTone) > 0.5, "HarmonicRoll Theme Exclusive Blueberry MD differs from pure sine");
        check (l2diff (pixelTone, purikuraTone) > 0.5, "HarmonicRoll Theme Exclusive switches timbre across visual themes");

        mod.setThemeExclusive (false);
        const auto backToPlain = renderKey();
        check (l2diff (plainSine, backToPlain) < 1e-6, "HarmonicRoll restores exact pure sine when leaving Theme Exclusive");
    }

    // ---- 2) Oscilloscope Theme Exclusive: Liquid Mercury / Blueberry MD / Mirror Silver draw 2 straight horizontal rails ----
    {
        struct OscCase { PinkXP::SkinId skin; int variant; const char* name; };
        const OscCase cases[] {
            { PinkXP::SkinId::chrome, 1, "Liquid Mercury" },
            { PinkXP::SkinId::blueberryMD, 0, "Blueberry MD" },
            { PinkXP::SkinId::chrome, 0, "Mirror Silver" }
        };

        std::vector<float> zeroL (512, 0.0f), zeroR (512, 0.0f);
        const juce::Rectangle<float> box (0.0f, 0.0f, 380.0f, 160.0f);
        for (const auto& c : cases)
        {
            PinkXP::applySkinVariant (c.skin, c.variant);
            PinkXP::applyMatchingSkinPalette();
            std::vector<float> vertsL, vertsR;
            y2k::exclusive::osc (vertsL, box, zeroL, zeroR, 0.0, 511.0, PinkXP::sel, PinkXP::accent2, 0, 1.0f, 1.8f);
            y2k::exclusive::osc (vertsR, box, zeroL, zeroR, 0.0, 511.0, PinkXP::sel, PinkXP::accent2, 1, 1.0f, 1.8f);
            check (! vertsL.empty() && ! vertsR.empty(), "exclusive::osc generates vertices for horizontal rail");

            auto ySpan = [] (const std::vector<float>& v)
            {
                float minX = 1e9f, maxX = -1e9f, minY = 1e9f, maxY = -1e9f;
                for (size_t i = 0; i + 5 < v.size(); i += 6)
                {
                    minX = std::min (minX, v[i]);
                    maxX = std::max (maxX, v[i]);
                    minY = std::min (minY, v[i + 1]);
                    maxY = std::max (maxY, v[i + 1]);
                }
                return std::pair<float, float> (maxX - minX, maxY - minY);
            };
            const auto spanL = ySpan (vertsL);
            const auto spanR = ySpan (vertsR);
            // Straight horizontal trace on zero signal: spans >85% of box width, Y-span < 25px (circular arc would span ~110px in Y!)
            check (spanL.first > box.getWidth() * 0.85f && spanL.second < 25.0f
                   && spanR.first > box.getWidth() * 0.85f && spanR.second < 25.0f,
                   "Liquid Mercury / Blueberry MD / Mirror Silver exclusive osc traces are straight horizontal lines, not circles");
        }

        if (renderDir != juce::File {})
        {
            std::vector<float> waveL (512), waveR (512);
            for (int i = 0; i < 512; ++i)
            {
                const float t = (float) i / 512.0f;
                waveL[(size_t) i] = 0.65f * std::sin (t * 6.283185f * 3.0f) + 0.22f * std::sin (t * 6.283185f * 7.0f);
                waveR[(size_t) i] = 0.60f * std::cos (t * 6.283185f * 4.0f) + 0.25f * std::sin (t * 6.283185f * 9.0f);
            }
            juce::Image sheet (juce::Image::ARGB, 3 * 400 + 40, 220, true, juce::SoftwareImageType {});
            juce::Graphics g (sheet);
            g.fillAll (juce::Colour (0xff121318));
            for (int idx = 0; idx < 3; ++idx)
            {
                PinkXP::applySkinVariant (cases[idx].skin, cases[idx].variant);
                PinkXP::applyMatchingSkinPalette();
                const juce::Rectangle<int> cell (10 + idx * 410, 32, 390, 174);
                g.setColour (PinkXP::content);
                g.fillRect (cell);
                y2k::exclusive::cpu (g, cell, [&] (std::vector<float>& v)
                {
                    y2k::exclusive::osc (v, cell.reduced (4).toFloat(), waveL, waveR, 0.0, 511.0,
                                         PinkXP::chartAnchor, PinkXP::accent2, 2, 1.0f, 1.8f);
                });
                g.setColour (juce::Colours::white);
                g.setFont (14.0f);
                g.drawText (cases[idx].name, cell.getX(), 6, cell.getWidth(), 22, juce::Justification::centredLeft);
            }
            saveTestPng (sheet, renderDir.getChildFile ("osc_exclusive_straight.png"));
        }
    }

    // ---- 3) ThemeSwatchBar: tight spacing + up to 6 user saved colors + "..." overflow ----
    {
        y2k::i18n::setLanguage ("zh-CN");
        PinkXP::applySkinVariant (PinkXP::SkinId::pixelClassic, 0);
        PinkXP::applyMatchingSkinPalette();
        y2k::ui::skinMenu::setMatchColours (true);

        ModuleWorkspace ws;
        ws.setLookAndFeel (&getPinkXPLookAndFeel());
        ws.setLayoutPresetUiVisible (true);
        ws.setAudioSourceUiVisible (true);
        ws.setWorkshopUiVisible (true);
        ws.setSize (1200, 520);
        ws.resized();
        auto* bar = dynamic_cast<ThemeSwatchBar*> (ws.findChildWithID ("footer-palette"));
        check (bar != nullptr, "footer-palette ThemeSwatchBar exists");

        if (bar != nullptr)
        {
            // 0 user themes
            const auto name0 = bar->getNameBoundsForTest();
            const auto sw0 = bar->getSwatchBoundsForTest (0);
            check (bar->getVisibleSwatchCountForTest() == 12
                   && bar->getVisibleUserSwatchCountForTest() == 0
                   && ! bar->isOverflowButtonVisibleForTest(),
                   "ThemeSwatchBar with 0 saved colors shows 12 built-in, 0 user, no ellipsis");
            check (! name0.isEmpty() && ! sw0.isEmpty() && (sw0.getX() - name0.getRight()) <= PinkXP::ui (8),
                   "ThemeSwatchBar removes dead gap between leftmost Theme palette label and color swatches");

            auto addSaved = [&] (int count)
            {
                while (lib.size() > 0) lib.removeTheme (0);
                for (int i = 0; i < count; ++i)
                {
                    y2kpal::ThemeSpec s;
                    s.hue = std::fmod (20.0f + (float) i * 38.0f, 360.0f);
                    s.vibe = 1.35f;
                    s.neon = 0.7f;
                    s.brightness = (i % 2 == 0) ? y2kpal::Brightness::Dark : y2kpal::Brightness::Light;
                    lib.saveTheme (juce::String::fromUTF8 ("自定配色 ") + juce::String (i + 1), s);
                }
                ws.resized();
            };

            addSaved (3);
            check (bar->getVisibleUserSwatchCountForTest() == 3 && ! bar->isOverflowButtonVisibleForTest(),
                   "ThemeSwatchBar shows all 3 saved user colors without ellipsis");

            addSaved (6);
            check (bar->getVisibleUserSwatchCountForTest() == 6 && ! bar->isOverflowButtonVisibleForTest(),
                   "ThemeSwatchBar shows all 6 saved user colors without ellipsis");

            addSaved (9);
            check (bar->getVisibleUserSwatchCountForTest() == 6 && bar->isOverflowButtonVisibleForTest(),
                   "ThemeSwatchBar caps visible user colors at first 6 and displays '...' overflow button for 9 saved colors");

            // Clicking 2nd user swatch applies that exact custom color!
            const auto u1 = bar->getUserSwatchBoundsForTest (1);
            check (! u1.isEmpty(), "2nd user swatch has valid clickable bounds");
            const auto clickPt = u1.getCentre().toFloat();
            const auto ev = juce::MouseEvent (juce::Desktop::getInstance().getMainMouseSource(),
                                              clickPt, juce::ModifierKeys::leftButtonModifier,
                                              1.0f, 0.0f, 0.0f, 0.0f, 0.0f, bar, bar,
                                              juce::Time::getCurrentTime(), clickPt,
                                              juce::Time::getCurrentTime(), 1, false);
            bar->mouseDown (ev);
            check (PinkXP::isCustomThemeActive()
                   && PinkXP::getCustomThemeName() == juce::String::fromUTF8 ("自定配色 2"),
                   "Clicking a user color swatch on ThemeSwatchBar applies that saved color immediately");

            if (renderDir != juce::File {})
            {
                juce::Image stripSheet (juce::Image::ARGB, 1200, 4 * 56 + 16, true, juce::SoftwareImageType {});
                juce::Graphics g (stripSheet);
                g.fillAll (juce::Colour (0xff14161e));
                const int counts[4] = { 0, 3, 6, 9 };
                for (int r = 0; r < 4; ++r)
                {
                    addSaved (counts[r]);
                    if (r == 0 || r == 1)
                    {
                        y2k::ui::skinMenu::setMatchColours (true);
                        PinkXP::applyMatchingSkinPalette();
                    }
                    else
                    {
                        y2k::ui::skinMenu::setMatchColours (false);
                        lib.applyThemeAt (1);
                    }
                    ws.resized();
                    const auto tb = ws.getToolbarArea();
                    const auto snap = ws.createComponentSnapshot (tb);
                    g.setColour (juce::Colours::white);
                    g.setFont (12.0f);
                    g.drawText ("Saved User Colors = " + juce::String (counts[r]),
                                10, 6 + r * 56, 300, 16, juce::Justification::centredLeft);
                    g.drawImageAt (snap, 0, 22 + r * 56);
                }
                saveTestPng (stripSheet, renderDir.getChildFile ("theme_swatch_bar_states.png"));
            }
        }
        ws.setLookAndFeel (nullptr);
    }

    // ---- 4) PalettePanel: "我的颜色" renamed + special theme font check ----
    {
        y2k::i18n::setLanguage ("zh-CN");
        while (lib.size() > 0) lib.removeTheme (0);
        {
            y2kpal::ThemeSpec s1; s1.hue = 328.0f; s1.vibe = 1.4f; s1.neon = 0.8f; s1.brightness = y2kpal::Brightness::Dark;
            lib.saveTheme (juce::String::fromUTF8 ("赛博霓虹粉"), s1);
            y2kpal::ThemeSpec s2; s2.hue = 210.0f; s2.vibe = 1.2f; s2.neon = 0.5f; s2.brightness = y2kpal::Brightness::Light;
            lib.saveTheme ("My Palette 1", s2);
            y2kpal::ThemeSpec s3; s3.hue = 152.0f; s3.vibe = 1.3f; s3.neon = 0.7f; s3.brightness = y2kpal::Brightness::Dark;
            lib.saveTheme (juce::String::fromUTF8 ("海豚蓝莓 ✦"), s3);
        }

        const auto myColorsLabel = y2k::tr (juce::String::fromUTF8 ("My Colors \xE2\x96\xB8"));
        check (myColorsLabel == juce::String::fromUTF8 ("我的颜色 ▸"),
               "zh-CN translates 'My Colors ▸' to '我的颜色 ▸'");

        struct FontSkinCase { PinkXP::SkinId skin; int variant; const char* expectedFace; const char* title; };
        const FontSkinCase fontCases[] {
            { PinkXP::SkinId::purikura,    0, "Y2KMeterRound",     "Purikura (Round)" },
            { PinkXP::SkinId::neon,        0, "Y2KMeterTech",      "Neon Cyber (Tech)" },
            { PinkXP::SkinId::blueberryMD, 0, "Y2KMeterCondensed", "Blueberry MD (Condensed)" },
            { PinkXP::SkinId::flipPhone,   0, "",                  "Flip Phone (Pixel)" }
        };

        juce::Image palSheet;
        if (renderDir != juce::File {})
            palSheet = juce::Image (juce::Image::ARGB, 2 * 680 + 20, 2 * 490 + 20, true, juce::SoftwareImageType {});

        for (int idx = 0; idx < 4; ++idx)
        {
            PinkXP::applySkinVariant (fontCases[idx].skin, fontCases[idx].variant);
            PinkXP::applyMatchingSkinPalette();
            if (fontCases[idx].expectedFace[0] != '\0')
            {
                const auto f = PinkXP::SymbolGlyphs::buttonFont (myColorsLabel, 12.0f, juce::Font::bold);
                check (f.getTypefacePtr() != nullptr
                       && f.getTypefacePtr()->getName().contains (fontCases[idx].expectedFace),
                       "My Colors toggle applies active theme's special Chinese display typeface");
            }
            if (palSheet.isValid())
            {
                PalettePanel pal;
                pal.setLookAndFeel (&getPinkXPLookAndFeel());
                pal.show();
                // Trigger My Colors toggle open
                for (auto* child : pal.getChildren())
                {
                    if (auto* btn = dynamic_cast<juce::TextButton*> (child))
                    {
                        if (btn->getButtonText().startsWith ("My Colors"))
                        {
                            if (btn->onClick) btn->onClick();
                            break;
                        }
                    }
                }
                pal.resized();
                const auto snap = pal.createComponentSnapshot (pal.getLocalBounds());
                juce::Graphics g (palSheet);
                const int col = idx % 2;
                const int row = idx / 2;
                g.setColour (juce::Colour (0xff121318));
                g.fillRect (10 + col * 680, 10 + row * 490, 670, 480);
                g.setColour (juce::Colours::white);
                g.setFont (13.0f);
                g.drawText (fontCases[idx].title, 16 + col * 680, 14 + row * 490, 660, 20, juce::Justification::centredLeft);
                g.drawImageAt (snap, 10 + col * 680, 36 + row * 490);
                pal.dismiss();
                pal.setLookAndFeel (nullptr);
            }
        }
        if (palSheet.isValid())
            saveTestPng (palSheet, renderDir.getChildFile ("palette_my_colors_fonts.png"));
    }

    while (lib.size() > 0) lib.removeTheme (0);
    tempLibFile.deleteFile();
}

void testThemeSwatchBarNarrowSweep (const juce::File& renderNarrowPng)
{
    std::printf ("[ThemeSwatchBar Narrow-Width Zero-Overlap Sweep]\n");

    const float origScale = PinkXP::uiScale();
    const auto origLang = y2k::i18n::getCurrentLanguageCode();
    const auto tempLibFile = juce::File::getSpecialLocation (juce::File::tempDirectory)
                                 .getChildFile ("y2kmeter_swatchbar_narrow_sweep_library.xml");
    tempLibFile.deleteFile();
    auto& lib = PinkXP::ThemeLibrary::instance();
    lib.setLibraryFile (tempLibFile);
    lib.ensureLoadedFromLibraryFile();

    auto seedSavedColors = [&] (int count)
    {
        while (lib.size() > 0) lib.removeTheme (0);
        for (int i = 0; i < count; ++i)
        {
            y2kpal::ThemeSpec s;
            s.hue = std::fmod (18.0f + (float) i * 39.0f, 360.0f);
            s.vibe = 1.35f;
            s.neon = 0.72f;
            s.brightness = (i % 2 == 0) ? y2kpal::Brightness::Dark : y2kpal::Brightness::Light;
            lib.saveTheme (juce::String::fromUTF8 ("自定配色 ") + juce::String (i + 1), s);
        }
    };

    auto auditBarDisjoint = [] (ThemeSwatchBar& bar, int savedCount, juce::String& errOut) -> bool
    {
        const auto bounds = bar.getLocalBounds();
        auto* styleBtn = bar.findChildWithID ("footer-style");
        const auto styleRect = bar.getStyleBoundsForTest();
        const bool styleVis = (styleBtn != nullptr && styleBtn->isVisible());
        if (styleVis != ! styleRect.isEmpty())
        {
            errOut = "style visibility/bounds mismatch";
            return false;
        }

        const auto chip = bar.getChipBoundsForTest();
        const auto name = bar.getNameBoundsForTest();
        const auto div  = bar.getUserDividerBoundsForTest();
        const auto ell  = bar.getOverflowBoundsForTest();
        const int swN   = bar.getVisibleSwatchCountForTest();
        const int uN    = bar.getVisibleUserSwatchCountForTest();

        std::vector<juce::Rectangle<int>> contentRects;
        auto pushChecked = [&] (juce::Rectangle<int> r, const char* tag) -> bool
        {
            if (r.isEmpty()) return true;
            if (! bounds.contains (r))
            {
                errOut = juce::String (tag) + " out of bounds " + r.toString() + " vs " + bounds.toString();
                return false;
            }
            contentRects.push_back (r);
            return true;
        };

        if (! pushChecked (chip, "chip")) return false;
        if (! pushChecked (name, "name")) return false;
        for (int i = 0; i < swN; ++i)
            if (! pushChecked (bar.getSwatchBoundsForTest (i), "swatch")) return false;
        if (! pushChecked (div, "divider")) return false;
        for (int i = 0; i < uN; ++i)
            if (! pushChecked (bar.getUserSwatchBoundsForTest (i), "userSwatch")) return false;
        if (! pushChecked (ell, "overflow")) return false;

        if (styleVis && ! bounds.contains (styleRect))
        {
            errOut = "style out of bounds " + styleRect.toString() + " vs " + bounds.toString();
            return false;
        }

        // Strict pairwise zero-intersection across all content elements
        for (size_t i = 0; i < contentRects.size(); ++i)
            for (size_t j = i + 1; j < contentRects.size(); ++j)
                if (contentRects[i].intersects (contentRects[j]))
                {
                    errOut = "content overlap " + contentRects[i].toString() + " vs " + contentRects[j].toString();
                    return false;
                }

        const int expectedGap = PinkXP::ui (bar.getWidth() >= PinkXP::ui (210) ? 8 : 4);

        // Strict zero-overlap + gap between ALL content elements and style_
        if (styleVis)
        {
            for (const auto& r : contentRects)
            {
                if (r.intersects (styleRect) || r.getRight() + expectedGap > styleRect.getX())
                {
                    errOut = "style overlap/gap violation: content=" + r.toString()
                           + " style=" + styleRect.toString() + " gap=" + juce::String (expectedGap);
                    return false;
                }
            }
            if (bar.isVisible() && bar.getComponentAt (styleRect.getCentre()) != styleBtn)
            {
                errOut = "style button hit-test occluded";
                return false;
            }
        }

        // "..." button must be directly hit-testable (never covered by style_)
        if (! ell.isEmpty() && bar.isVisible() && bar.getComponentAt (ell.getCentre()) != &bar)
        {
            errOut = "overflow '...' button hit-test occluded by child component";
            return false;
        }

        // Whenever user colors are hidden and enough space exists after chip, "..." must stay visible
        if (savedCount > 0 && uN < savedCount)
        {
            const int maxContentRight = styleVis ? (bar.getWidth() - styleRect.getWidth() - expectedGap) : bar.getWidth();
            if (! chip.isEmpty() && (maxContentRight - chip.getRight()) >= PinkXP::ui (22) && ell.isEmpty())
            {
                errOut = "overflow '...' unexpectedly hidden despite available space ("
                       + juce::String (maxContentRight - chip.getRight()) + " >= " + juce::String (PinkXP::ui (22)) + ")";
                return false;
            }
        }

        return true;
    };

    // ---- A) Direct ThemeSwatchBar sweep: widths 160..1920 x heights 22/30 x scales 0.75/1.0/1.3/1.5 x zh/en/ja x 0/1/3/6/9 ----
    {
        PinkXP::applySkinVariant (PinkXP::SkinId::pixelClassic, 0);
        PinkXP::applyMatchingSkinPalette();
        y2k::ui::skinMenu::setMatchColours (true);

        bool directOk = true;
        int directSamples = 0;
        juce::String firstErr;

        const std::vector<int> barWidths {
            160, 166, 170, 175, 180, 190, 200, 207, 209, 210, 211, 214, 220, 230, 240, 247,
            260, 274, 290, 310, 340, 380, 420, 500, 640, 900, 1440, 1920
        };

        for (const char* lang : { "zh-CN", "en", "ja-JP" })
        {
            y2k::i18n::setLanguage (lang);
            check (y2k::i18n::getCurrentLanguageCode() == lang, "ThemeSwatchBar direct sweep switched language");
            for (float scale : { 0.75f, 1.0f, 1.3f, 1.5f })
            {
                PinkXP::setUiScale (scale);
                for (int savedCount : { 0, 1, 3, 6, 9 })
                {
                    seedSavedColors (savedCount);
                    ThemeSwatchBar bar;
                    bar.setLookAndFeel (&getPinkXPLookAndFeel());
                    bar.setVisible (true);
                    bar.refreshLabels();

                    for (int baseH : { 22, 30 })
                    {
                        const int h = PinkXP::ui (baseH);
                        for (int w : barWidths)
                        {
                            bar.setSize (w, h);
                            bar.resized();
                            ++directSamples;
                            juce::String err;
                            if (! auditBarDisjoint (bar, savedCount, err))
                            {
                                directOk = false;
                                if (firstErr.isEmpty())
                                    firstErr = juce::String ("direct lang=") + lang + " scale=" + juce::String (scale, 2)
                                             + " saved=" + juce::String (savedCount) + " size=" + juce::String (w) + "x" + juce::String (h)
                                             + " -> " + err;
                            }
                        }
                    }
                    bar.setLookAndFeel (nullptr);
                }
            }
        }

        // Verify T1.1e exact geometry contract (220x30 at 1.0x, 0 saved colors)
        PinkXP::setUiScale (1.0f);
        y2k::i18n::setLanguage ("zh-CN");
        seedSavedColors (0);
        ThemeSwatchBar t11eBar;
        t11eBar.setVisible (true);
        t11eBar.setSize (220, 30);
        const bool t11eOk = (t11eBar.getVisibleSwatchCountForTest() == 12)
                         && (t11eBar.getSwatchBoundsForTest (0).getX() == 28)
                         && t11eBar.getNameBoundsForTest().isEmpty()
                         && ! t11eBar.getStyleBoundsForTest().isEmpty()
                         && ! t11eBar.getStyleBoundsForTest().intersects (t11eBar.getSwatchBoundsForTest (5));
        check (t11eOk, "ThemeSwatchBar preserves T1.1e geometry (220x30 -> 12 swatches starting at x=28)");
        if (! directOk)
            std::printf ("  first direct failure: %s\n", firstErr.toRawUTF8());
        check (directOk && directSamples > 2000,
               "ThemeSwatchBar direct sweep (160..1920 x compact/normal x 0.75/1.0/1.3/1.5 x zh/en/ja x 0..9 saved) has 0 overlap & 0 OOB");
    }

    // ---- B) ModuleWorkspace full-footer narrow sweep: 240..1200 step 10 x {0,3,6,9} x {zh-CN,en} x {1.0,1.5} ----
    {
        bool wsOk = true;
        bool t17ContractsOk = true;
        int wsSamples = 0;
        juce::String firstWsErr;

        for (const char* lang : { "zh-CN", "en" })
        {
            y2k::i18n::setLanguage (lang);
            check (y2k::i18n::getCurrentLanguageCode() == lang, "ModuleWorkspace footer sweep switched language");
            for (float scale : { 1.0f, 1.5f })
            {
                PinkXP::setUiScale (scale);
                ModuleWorkspace ws;
                ws.setLookAndFeel (&getPinkXPLookAndFeel());
                ws.onOpenShareCardClicked = [] {};
                ws.onWorkshopClicked = [] {};
                ws.setWorkshopUiVisible (true);
                ws.setLayoutPresetUiVisible (true);
                ws.setAudioSourceUiVisible (true);
                ws.setVisible (true);
                auto* bar = dynamic_cast<ThemeSwatchBar*> (ws.findChildWithID ("footer-palette"));
                check (bar != nullptr, "ModuleWorkspace narrow sweep found footer-palette");

                for (int savedCount : { 0, 3, 6, 9 })
                {
                    seedSavedColors (savedCount);
                    for (int baseH : { 420, 180 })
                    {
                        const int h = PinkXP::ui (baseH);
                        for (int w = 240; w <= 1200; w += 10)
                        {
                            ws.setSize (w, h);
                            ws.resized();
                            ++wsSamples;
                            if (bar != nullptr && bar->isVisible())
                            {
                                juce::String err;
                                if (! auditBarDisjoint (*bar, savedCount, err))
                                {
                                    wsOk = false;
                                    if (firstWsErr.isEmpty())
                                        firstWsErr = juce::String ("ws lang=") + lang + " scale=" + juce::String (scale, 2)
                                                   + " saved=" + juce::String (savedCount) + " size=" + juce::String (w) + "x" + juce::String (h)
                                                   + " barW=" + juce::String (bar->getWidth()) + " -> " + err;
                                }
                                const auto tb = ws.getToolbarArea();
                                if (! tb.contains (bar->getBounds())
                                    || bar->getRight() > ws.getLayoutPresetDropdownForTest().getX())
                                {
                                    wsOk = false;
                                    if (firstWsErr.isEmpty())
                                        firstWsErr = juce::String ("ws toolbar containment/order fail at ")
                                                   + juce::String (w) + "x" + juce::String (h);
                                }
                            }
                        }

                        // Spot-check exact T17.2 widths when savedCount == 0 at 1.0x
                        if (savedCount == 0 && std::abs (scale - 1.0f) < 0.01f && bar != nullptr)
                        {
                            ws.setSize (1136, baseH);
                            ws.resized();
                            t17ContractsOk &= (bar->getVisibleSwatchCountForTest() == (baseH == 420 ? 12 : 8));
                            if (baseH == 420)
                            {
                                ws.setSize (410, 420);
                                ws.resized();
                                t17ContractsOk &= (bar->getVisibleSwatchCountForTest() == 4)
                                               && ! bar->getStyleBoundsForTest().isEmpty();
                            }
                        }
                    }
                }
                ws.setLookAndFeel (nullptr);
            }
        }

        if (! wsOk)
            std::printf ("  first ws failure: %s\n", firstWsErr.toRawUTF8());
        check (wsOk && wsSamples >= 3000,
               "ModuleWorkspace footer sweep (240..1200 step 10 x 420/180 x 0/3/6/9 saved x zh/en x 1.0/1.5) has 0 overlap & 0 OOB");
        check (t17ContractsOk,
               "ModuleWorkspace preserves T17.2 swatch counts (1136x420=12, 1136x180=8, 410x420=4) with 0 saved colors");
    }

    // ---- C) Visual audit strip (--render-swatch-narrow <outPng>) ----
    if (renderNarrowPng != juce::File {})
    {
        y2k::i18n::setLanguage ("zh-CN");
        PinkXP::applySkinVariant (PinkXP::SkinId::pixelClassic, 0);
        PinkXP::applyMatchingSkinPalette();
        y2k::ui::skinMenu::setMatchColours (false);
        seedSavedColors (9);
        lib.applyThemeAt (1);

        struct RowSpec { int winW; float scale; };
        const RowSpec rows[] {
            { 1100, 1.0f }, { 820, 1.0f }, { 760, 1.0f }, { 680, 1.0f },
            {  540, 1.0f }, { 500, 1.0f }, { 420, 1.0f }, { 340, 1.0f },
            { 1100, 1.5f }, { 820, 1.5f }, { 540, 1.5f }, { 420, 1.5f }
        };
        const int numRows = (int) (sizeof (rows) / sizeof (rows[0]));
        const int sheetW = 1140;
        const int padX = 16;
        int totalH = 38;
        for (int r = 0; r < numRows; ++r)
            totalH += (rows[r].scale > 1.2f ? 78 : 62);

        juce::Image sheet (juce::Image::ARGB, sheetW, totalH + 12, true, juce::SoftwareImageType {});
        juce::Graphics g (sheet);
        g.fillAll (juce::Colour (0xff14161e));
        g.setColour (juce::Colours::white);
        g.setFont (15.0f);
        g.drawText ("ThemeSwatchBar Narrow-Window Zero-Overlap Audit (zh-CN, 9 Saved User Colors)",
                    padX, 8, sheetW - 2 * padX, 22, juce::Justification::centredLeft);

        int curY = 38;
        for (int r = 0; r < numRows; ++r)
        {
            PinkXP::setUiScale (rows[r].scale);
            ModuleWorkspace ws;
            ws.setLookAndFeel (&getPinkXPLookAndFeel());
            ws.onOpenShareCardClicked = [] {};
            ws.onWorkshopClicked = [] {};
            ws.setWorkshopUiVisible (true);
            ws.setLayoutPresetUiVisible (true);
            ws.setAudioSourceUiVisible (true);
            ws.setVisible (true);
            const int winH = PinkXP::ui (420);
            ws.setSize (rows[r].winW, winH);
            ws.resized();

            auto* bar = dynamic_cast<ThemeSwatchBar*> (ws.findChildWithID ("footer-palette"));
            const auto tb = ws.getToolbarArea();
            const auto snap = ws.createComponentSnapshot (tb);

            juce::String info = "W=" + juce::String (rows[r].winW) + "px | scale=" + juce::String (rows[r].scale, 1) + "x";
            if (bar != nullptr)
            {
                const auto ell = bar->getOverflowBoundsForTest();
                const auto st  = bar->getStyleBoundsForTest();
                info += " | barW=" + juce::String (bar->getWidth())
                      + " | builtIn=" + juce::String (bar->getVisibleSwatchCountForTest())
                      + " user=" + juce::String (bar->getVisibleUserSwatchCountForTest());
                if (! ell.isEmpty())
                    info += " | ell=[" + juce::String (ell.getX()) + ".." + juce::String (ell.getRight()) + "]";
                else
                    info += " | ell=hidden";
                if (! st.isEmpty())
                    info += " | style=[" + juce::String (st.getX()) + ".." + juce::String (st.getRight()) + "]";
                else
                    info += " | style=hidden";
                if (! ell.isEmpty() && ! st.isEmpty())
                    info += " | gap=" + juce::String (st.getX() - ell.getRight()) + "px";
            }

            g.setColour (juce::Colour (0xffd2dcf0));
            g.setFont (12.0f);
            g.drawText (info, padX, curY, sheetW - 2 * padX, 16, juce::Justification::centredLeft);

            const int imgY = curY + 18;
            g.drawImageAt (snap, padX, imgY);
            g.setColour (juce::Colour (0x8844e0ff));
            g.drawRect (padX, imgY, snap.getWidth(), snap.getHeight(), 1);

            ws.setLookAndFeel (nullptr);
            curY += (rows[r].scale > 1.2f ? 78 : 62);
        }

        saveTestPng (sheet, renderNarrowPng);
        std::printf ("RENDERED_SWATCH_NARROW: %s\n", renderNarrowPng.getFullPathName().toRawUTF8());
    }

    while (lib.size() > 0) lib.removeTheme (0);
    tempLibFile.deleteFile();
    PinkXP::setUiScale (origScale);
    y2k::i18n::setLanguage (origLang);
}
} // namespace

int main (int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI juceInit;

    juce::File renderDir;
    juce::File renderSwatchNarrowPng;
    for (int i = 1; i + 1 < argc; ++i)
    {
        const juce::String arg (argv[i]);
        if (arg == "--render-v390-check")
            renderDir = juce::File::getCurrentWorkingDirectory().getChildFile (argv[i + 1]);
        else if (arg == "--render-swatch-narrow")
        {
            const juce::String p (argv[i + 1]);
            renderSwatchNarrowPng = juce::File::isAbsolutePath (p)
                                        ? juce::File (p)
                                        : juce::File::getCurrentWorkingDirectory().getChildFile (p);
        }
    }

    testHoldSlowMoMath();
    testOscilloscopeHoldTabAndFreeze();
    testPianoSineSynthDsp();
    testHarmonicRollPianoAndToybox();
    testHarmonicRollAntiFlickerScroll();
    testUniversalInteractTabAndPersistence();
    testV390Stage2Adjustments (renderDir);
    testThemeSwatchBarNarrowSweep (renderSwatchNarrowPng);

    if (gFailures == 0)
    {
        std::printf ("OSC_HARMONIC_TEST_ALL_OK\n");
        return 0;
    }
    std::printf ("OSC_HARMONIC_TEST_FAILED: %d\n", gFailures);
    return 1;
}
