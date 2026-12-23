#include "source/analysis/AnalyserHub.h"
#include "source/analysis/PianoSineSynth.h"
#include "source/i18n/Localisation.h"
#include "source/ui/HoldSlowMo.h"
#include "source/ui/ModuleControlDrawer.h"
#include "source/ui/PinkXPStyle.h"
#include "source/ui/modules/HarmonicRollModule.h"
#include "source/ui/modules/OscilloscopeModule.h"
#include "source/ui/modules/RecorderModule.h"
#include "source/ui/modules/SpectrumModule.h"
#include "source/ui/modules/UtilityModule.h"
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
} // namespace

int main()
{
    juce::ScopedJuceInitialiser_GUI juceInit;

    testHoldSlowMoMath();
    testOscilloscopeHoldTabAndFreeze();
    testPianoSineSynthDsp();
    testHarmonicRollPianoAndToybox();
    testHarmonicRollAntiFlickerScroll();
    testUniversalInteractTabAndPersistence();

    if (gFailures == 0)
    {
        std::printf ("OSC_HARMONIC_TEST_ALL_OK\n");
        return 0;
    }
    std::printf ("OSC_HARMONIC_TEST_FAILED: %d\n", gFailures);
    return 1;
}
