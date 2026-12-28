#include "source/analysis/AnalyserHub.h"
#include "source/ui/PinkXPStyle.h"
#include "source/ui/ThemeExclusive.h"
#include "source/ui/modules/WovenScopeModule.h"
#include "source/ui/palette/SkinPalettes.h"
#include "source/ui/palette/ThemeLibrary.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace
{
int failures = 0;

void check (bool cond, const char* msg)
{
    if (! cond)
    {
        std::printf ("FAIL: %s\n", msg);
        ++failures;
    }
}

class TestWovenScope : public WovenScopeModule
{
public:
    using WovenScopeModule::WovenScopeModule;

    void feedFrame (const AnalyserHub::FrameSnapshot& frame)
    {
        processFrameSnapshot (frame);
    }

    void forceBuildGlSnapshot()
    {
        buildGlSnapshot();
    }

    void renderCpu (juce::Graphics& g, juce::Rectangle<int> content)
    {
        paintLegacyContent (g, content);
    }
};

// Feed ~1.8 seconds of lively stereo musical signal (sub bass + harmonic chord + transient pluck + stereo spread)
void feedSyntheticAudio (TestWovenScope& mod, int numFrames = 110)
{
    constexpr double sr = 48000.0;
    constexpr int hop = 800; // 60 fps @ 48kHz
    constexpr int win = AnalyserHub::oscilloscopeBufferSize;

    std::vector<float> ringL ((size_t) win, 0.0f);
    std::vector<float> ringR ((size_t) win, 0.0f);
    juce::uint64 total = 0;

    AnalyserHub::FrameSnapshot snap;
    snap.activeMask = (1u << (int) AnalyserHub::Kind::Oscilloscope)
                    | (1u << (int) AnalyserHub::Kind::Spectrum);
    snap.dtSec = 1.0f / 60.0f;

    for (int f = 0; f < numFrames; ++f)
    {
        // Shift ring left by hop and synthesize fresh stereo audio
        std::memmove (ringL.data(), ringL.data() + hop, sizeof (float) * (size_t) (win - hop));
        std::memmove (ringR.data(), ringR.data() + hop, sizeof (float) * (size_t) (win - hop));

        for (int i = 0; i < hop; ++i)
        {
            const double t = (double) (total + (juce::uint64) i) / sr;
            // Pulsing rhythmic envelope (kick/snare transient + smooth sustain)
            const double beatPhase = std::fmod (t * 2.2, 1.0);
            const double kickEnv   = std::exp (-beatPhase * 6.5);
            const double swellEnv  = 0.38 + 0.45 * (0.5 + 0.5 * std::sin (2.0 * juce::MathConstants<double>::pi * 0.65 * t));
            const double env       = juce::jlimit (0.05, 1.0, 0.28 * swellEnv + 0.72 * kickEnv);

            const double bass = 0.52 * std::sin (2.0 * juce::MathConstants<double>::pi * 92.0 * t);
            const double midL = 0.34 * std::sin (2.0 * juce::MathConstants<double>::pi * 276.0 * t)
                              + 0.20 * std::sin (2.0 * juce::MathConstants<double>::pi * 414.0 * t + 0.4);
            const double midR = 0.34 * std::sin (2.0 * juce::MathConstants<double>::pi * 278.5 * t + 0.9)
                              + 0.20 * std::sin (2.0 * juce::MathConstants<double>::pi * 411.0 * t + 1.5);
            const double airL = 0.16 * std::sin (2.0 * juce::MathConstants<double>::pi * 1680.0 * t) * kickEnv;
            const double airR = 0.16 * std::sin (2.0 * juce::MathConstants<double>::pi * 1720.0 * t + 1.1) * kickEnv;

            ringL[(size_t) (win - hop + i)] = (float) ((bass + midL + airL) * env * 0.78);
            ringR[(size_t) (win - hop + i)] = (float) ((bass + midR + airR) * env * 0.78);
        }

        total += (juce::uint64) hop;
        std::copy (ringL.begin(), ringL.end(), snap.oscL.begin());
        std::copy (ringR.begin(), ringR.end(), snap.oscR.begin());
        snap.oscTotalSamples = total;
        snap.tickCount = (juce::uint64) (f + 1);
        snap.timeSec = (double) (f + 1) / 60.0;
        // Slowly glide pitch from C3 (48) to G5 (79) so Pitch colormap shows chord movement
        snap.pitch.noteNumber = 48.0f + 31.0f * (0.5f + 0.5f * std::sin ((float) f * 0.08f));
        snap.pitch.confidence = 0.86f;

        mod.feedFrame (snap);
    }
}

void verifyVertexStream (const std::shared_ptr<const GlDirectModuleBase::VertexStream>& vs,
                         const char* tag)
{
    check (vs != nullptr, tag);
    if (vs == nullptr) return;
    check (vs->renderToLogical, "renderToLogical must stay true for zero-flicker 2x SSAA");
    check (! vs->snapToPixels, "snapToPixels must stay false in logical FBO mode");
    check (! vs->vertices.empty(), "vertex stream must not be empty");
    check ((vs->vertices.size() % 18) == 0, "vertex stream must contain complete 6-float triangles");

    const float minX = (float) vs->canvasLocal.getX() - 0.5f;
    const float maxX = (float) vs->canvasLocal.getRight() + 0.5f;
    const float minY = (float) vs->canvasLocal.getY() - 0.5f;
    const float maxY = (float) vs->canvasLocal.getBottom() + 0.5f;

    bool allFinite = true;
    bool allInBounds = true;
    bool allColorValid = true;
    for (size_t i = 0; i < vs->vertices.size(); i += 6)
    {
        const float x = vs->vertices[i + 0];
        const float y = vs->vertices[i + 1];
        const float r = vs->vertices[i + 2];
        const float g = vs->vertices[i + 3];
        const float b = vs->vertices[i + 4];
        const float a = vs->vertices[i + 5];
        if (! (std::isfinite (x) && std::isfinite (y) && std::isfinite (r)
               && std::isfinite (g) && std::isfinite (b) && std::isfinite (a)))
        {
            allFinite = false;
            break;
        }
        if (x < minX || x > maxX || y < minY || y > maxY)
            allInBounds = false;
        if (r < -0.001f || r > 1.001f || g < -0.001f || g > 1.001f
            || b < -0.001f || b > 1.001f || a < -0.001f || a > 1.001f)
            allColorValid = false;
    }
    check (allFinite, "all GL vertices must be finite");
    check (allInBounds, "all GL vertices must stay clipped inside canvasLocal");
    check (allColorValid, "all GL vertex RGBA must stay in [0, 1]");
}

// Software-rasterize exact GL VertexStream (x,y,r,g,b,a) triangles at 2x SSAA with GL_SRC_ALPHA / GL_ONE_MINUS_SRC_ALPHA
juce::Image rasterizeGlStream (const GlDirectModuleBase::VertexStream& vs)
{
    const int w = juce::jmax (1, vs.logicalW);
    const int h = juce::jmax (1, vs.logicalH);
    const int sw = w * 2;
    const int sh = h * 2;
    std::vector<float> buf ((size_t) (sw * sh * 4), 0.0f);
    for (int i = 0; i < sw * sh; ++i)
        buf[(size_t) (i * 4 + 3)] = 1.0f;

    const float ox = (float) vs.canvasLocal.getX();
    const float oy = (float) vs.canvasLocal.getY();

    auto edgeFn = [] (float ax, float ay, float bx, float by, float px, float py) noexcept
    {
        return (px - ax) * (by - ay) - (py - ay) * (bx - ax);
    };

    const auto& v = vs.vertices;
    for (size_t i = 0; i + 17 < v.size(); i += 18)
    {
        const float x0 = (v[i + 0] - ox) * 2.0f, y0 = (v[i + 1] - oy) * 2.0f;
        const float r0 = v[i + 2], g0 = v[i + 3], b0 = v[i + 4], a0 = v[i + 5];
        const float x1 = (v[i + 6] - ox) * 2.0f, y1 = (v[i + 7] - oy) * 2.0f;
        const float r1 = v[i + 8], g1 = v[i + 9], b1 = v[i + 10], a1 = v[i + 11];
        const float x2 = (v[i + 12] - ox) * 2.0f, y2 = (v[i + 13] - oy) * 2.0f;
        const float r2 = v[i + 14], g2 = v[i + 15], b2 = v[i + 16], a2 = v[i + 17];

        const float area = edgeFn (x0, y0, x1, y1, x2, y2);
        if (std::abs (area) < 1.0e-5f)
            continue;
        const float invArea = 1.0f / area;

        const int minPx = juce::jlimit (0, sw - 1, (int) std::floor (std::min ({ x0, x1, x2 })));
        const int maxPx = juce::jlimit (0, sw - 1, (int) std::ceil  (std::max ({ x0, x1, x2 })));
        const int minPy = juce::jlimit (0, sh - 1, (int) std::floor (std::min ({ y0, y1, y2 })));
        const int maxPy = juce::jlimit (0, sh - 1, (int) std::ceil  (std::max ({ y0, y1, y2 })));

        for (int py = minPy; py <= maxPy; ++py)
        {
            const float fy = (float) py + 0.5f;
            for (int px = minPx; px <= maxPx; ++px)
            {
                const float fx = (float) px + 0.5f;
                const float w0 = edgeFn (x1, y1, x2, y2, fx, fy) * invArea;
                const float w1 = edgeFn (x2, y2, x0, y0, fx, fy) * invArea;
                const float w2 = 1.0f - w0 - w1;
                if (w0 < -1.0e-4f || w1 < -1.0e-4f || w2 < -1.0e-4f)
                    continue;

                const float sr = w0 * r0 + w1 * r1 + w2 * r2;
                const float sg = w0 * g0 + w1 * g1 + w2 * g2;
                const float sb = w0 * b0 + w1 * b1 + w2 * b2;
                const float sa = juce::jlimit (0.0f, 1.0f, w0 * a0 + w1 * a1 + w2 * a2);

                float* dst = &buf[(size_t) ((py * sw + px) * 4)];
                const float invA = 1.0f - sa;
                dst[0] = sr * sa + dst[0] * invA;
                dst[1] = sg * sa + dst[1] * invA;
                dst[2] = sb * sa + dst[2] * invA;
                dst[3] = sa + dst[3] * invA;
            }
        }
    }

    juce::Image img (juce::Image::ARGB, w, h, true, juce::SoftwareImageType());
    for (int y = 0; y < h; ++y)
    {
        for (int x = 0; x < w; ++x)
        {
            float r = 0.0f, g = 0.0f, b = 0.0f;
            for (int dy = 0; dy < 2; ++dy)
            {
                for (int dx = 0; dx < 2; ++dx)
                {
                    const float* p = &buf[(size_t) (((y * 2 + dy) * sw + (x * 2 + dx)) * 4)];
                    r += p[0]; g += p[1]; b += p[2];
                }
            }
            img.setPixelAt (x, y, juce::Colour::fromFloatRGBA (
                juce::jlimit (0.0f, 1.0f, r * 0.25f),
                juce::jlimit (0.0f, 1.0f, g * 0.25f),
                juce::jlimit (0.0f, 1.0f, b * 0.25f), 1.0f));
        }
    }
    return img;
}

void runUnitTests()
{
    AnalyserHub hub;
    hub.prepare (48000.0, 512);
    TestWovenScope mod (hub);
    mod.setBounds (0, 0, 480, 150);

    // 1. Default flagship preset = Silk Ribbon + Theme
    check (mod.getStylePreset() == WovenScopeModule::StylePreset::silkRibbon, "default preset should be Silk Ribbon");
    check (mod.getColorMap() == WovenScopeModule::ColorMap::theme, "default colormap should be Theme");
    check (mod.getHistoryStyle() == WovenScopeModule::HistoryStyle::solid, "Silk Ribbon uses Solid history");
    check (mod.getSeamStyle() == WovenScopeModule::SeamStyle::smooth, "Silk Ribbon uses Smooth seam");
    check (! mod.usesStudioDarkCanvas(), "Theme follows global skin polarity (not forced dark)");

    // 2. All 5 presets & their linked colormaps
    mod.applyStylePreset (WovenScopeModule::StylePreset::cyberLoom, false);
    check (mod.getColorMap() == WovenScopeModule::ColorMap::miniMeter, "Cyber Loom links MiniMeter");
    check (mod.getHistoryStyle() == WovenScopeModule::HistoryStyle::bars, "Cyber Loom uses Bars");
    check (mod.getSeamStyle() == WovenScopeModule::SeamStyle::loomHead, "Cyber Loom uses Loom Head");
    check (mod.getLayerSlot (0).mode == WovenScopeModule::LayerMode::band, "Cyber Loom primary is Band");
    check (mod.usesStudioDarkCanvas(), "MiniMeter uses deep studio dark canvas");

    mod.applyStylePreset (WovenScopeModule::StylePreset::dnaHelix, false);
    check (mod.getColorMap() == WovenScopeModule::ColorMap::plasma, "DNA Helix links Plasma");
    check (mod.getWeaveSymmetry(), "DNA Helix enables Helix symmetry");
    check (mod.getLayerSlot (0).mode == WovenScopeModule::LayerMode::stereo, "DNA Helix primary is Stereo");

    // 3. Independent ColorMap override preserves preset geometry
    mod.setColorMap (WovenScopeModule::ColorMap::ice);
    check (mod.getColorMap() == WovenScopeModule::ColorMap::ice, "ColorMap switched to Ice");
    check (mod.getStylePreset() == WovenScopeModule::StylePreset::custom, "ColorMap change flips preset to Custom");
    check (mod.getWeaveSymmetry(), "ColorMap change preserves Helix symmetry");
    check (mod.getLayerSlot (0).mode == WovenScopeModule::LayerMode::stereo, "ColorMap change preserves Stereo layer");
    check (mod.getHistoryStyle() == WovenScopeModule::HistoryStyle::solid, "ColorMap change preserves Solid history");

    mod.applyStylePreset (WovenScopeModule::StylePreset::studioOled, false);
    check (mod.getColorMap() == WovenScopeModule::ColorMap::mono, "Studio OLED links Mono");
    check (mod.getSyncMode() == WovenScopeModule::SyncMode::pitch, "Studio OLED uses Pitch sync");
    check (mod.getLayerSlot (0).mode == WovenScopeModule::LayerMode::cycle, "Studio OLED primary is Cycle");

    mod.applyStylePreset (WovenScopeModule::StylePreset::thermalBraid, false);
    check (mod.getColorMap() == WovenScopeModule::ColorMap::inferno, "Thermal Braid links Inferno");
    check (mod.getSeamStyle() == WovenScopeModule::SeamStyle::loomHead, "Thermal Braid uses Loom Head");

    // 4. Studio dark canvas polarity across all 11 colormaps
    for (int i = 0; i < WovenScopeModule::kNumColorMaps; ++i)
    {
        const auto cm = (WovenScopeModule::ColorMap) i;
        mod.setColorMap (cm);
        const bool expectDark = (cm != WovenScopeModule::ColorMap::theme
                              && cm != WovenScopeModule::ColorMap::dualAccent
                              && cm != WovenScopeModule::ColorMap::pitch);
        check (mod.usesStudioDarkCanvas() == expectDark, "studio dark canvas polarity matches colormap");
    }

    // 5. ParamDefs check
    std::vector<ParamDef> defs;
    mod.buildParamDefs (defs);
    bool foundPreset = false, foundColorMap = false, foundOldOledTint = false;
    for (const auto& d : defs)
    {
        if (d.id == "stylePreset")
        {
            foundPreset = true;
            check (d.choices.size() == 6, "stylePreset must expose 6 choices (Custom + 5 presets)");
        }
        if (d.id == "colorMap")
        {
            foundColorMap = true;
            check (d.choices.size() == 12, "colorMap must expose 11 standard choices plus Pitch");
        }
        if (d.id == "oledTint" || d.id == "colorMode")
            foundOldOledTint = true;
    }
    check (foundPreset, "stylePreset param present");
    check (foundColorMap, "colorMap param present");
    check (! foundOldOledTint, "legacy oledTint/colorMode params removed from drawer");

    // 6. Save/restore roundtrip (including framework "state" tag required by ModuleWorkspace)
    mod.applyStylePreset (WovenScopeModule::StylePreset::cyberLoom, false);
    mod.setColorMap (WovenScopeModule::ColorMap::viridis);
    mod.setSplitRatio (0.63f);
    const auto saved = mod.saveModuleSpecificState();
    check (saved.hasType ("state"), "saveModuleSpecificState() must use framework 'state' ValueTree tag");
    check (saved.getProperty ("splitRatio").isDouble(), "float state properties should serialize as double");
    TestWovenScope restored (hub);
    restored.restoreModuleSpecificState (saved);
    check (restored.getColorMap() == WovenScopeModule::ColorMap::viridis, "roundtrip preserves ColorMap::viridis");
    check (restored.getStylePreset() == WovenScopeModule::StylePreset::custom, "roundtrip preserves Custom preset");
    check (restored.getSeamStyle() == WovenScopeModule::SeamStyle::loomHead, "roundtrip preserves Loom Head");
    check (restored.getLayerSlot (0).mode == WovenScopeModule::LayerMode::band, "roundtrip preserves Band layer");
    check (std::abs (restored.getParamValue ("splitRatio") - 0.63) < 0.001, "roundtrip preserves splitRatio");

    // 7. Legacy state migration (old colorMode + oledTint + stylePreset)
    {
        juce::ValueTree legacy ("WovenScopeState");
        legacy.setProperty ("colorMode", 1, nullptr); // old OLED
        legacy.setProperty ("oledTint", 4, nullptr);  // old Ice Cyan
        legacy.setProperty ("stylePreset", 2, nullptr); // old OLED Loom
        TestWovenScope migrated (hub);
        migrated.restoreModuleSpecificState (legacy);
        check (migrated.getColorMap() == WovenScopeModule::ColorMap::ice, "legacy OLED Ice Cyan migrates to Ice");
        check (migrated.getStylePreset() == WovenScopeModule::StylePreset::studioOled, "legacy OLED Loom migrates to Studio OLED");

        juce::ValueTree legacyPitch ("WovenScopeState");
        legacyPitch.setProperty ("colorMode", 2, nullptr); // old Pitch
        legacyPitch.setProperty ("stylePreset", 3, nullptr); // old Triple Weave
        migrated.restoreModuleSpecificState (legacyPitch);
        check (migrated.getColorMap() == WovenScopeModule::ColorMap::pitch, "legacy Pitch migrates to ColorMap::pitch");
        check (migrated.getStylePreset() == WovenScopeModule::StylePreset::custom, "legacy Triple Weave migrates cleanly to Custom");
    }

    // 8. Full headless audio ingestion + GL VertexStream + CPU fallback verification
    feedSyntheticAudio (mod, 95);
    const PinkXP::ThemeId themes[2] = { PinkXP::ThemeId::bubblegum, PinkXP::ThemeId::cyberLilac };
    const PinkXP::BackdropMode backdrops[3] = {
        PinkXP::BackdropMode::normal,
        PinkXP::BackdropMode::transparent,
        PinkXP::BackdropMode::greenScreen
    };

    for (auto th : themes)
    {
        PinkXP::applyTheme (th);
        for (auto bd : backdrops)
        {
            PinkXP::applyBackdropMode (bd);
            for (int p = 1; p < WovenScopeModule::kNumStylePresets; ++p)
            {
                mod.applyStylePreset ((WovenScopeModule::StylePreset) p, false);
                mod.forceBuildGlSnapshot();
                verifyVertexStream (mod.getGlSnapshot(), "preset GL vertex stream");

                juce::Image img (juce::Image::ARGB, 480, 150, true, juce::SoftwareImageType());
                juce::Graphics g (img);
                mod.renderCpu (g, mod.getContentBounds());
            }
        }
    }

    // Also test Pitch colormap GL snapshot & CPU fallback
    PinkXP::applyBackdropMode (PinkXP::BackdropMode::normal);
    mod.setColorMap (WovenScopeModule::ColorMap::pitch);
    mod.forceBuildGlSnapshot();
    verifyVertexStream (mod.getGlSnapshot(), "Pitch colormap GL vertex stream");

    // 9. Theme Exclusive across ALL 18 visual themes: finite clipped GL + CPU + audio reactivity + seam linkage
    {
        using Skin = PinkXP::SkinId;
        struct ThemeEntry { Skin skin; int variant; const char* name; };
        constexpr ThemeEntry kAll18[18] = {
            { Skin::pixelClassic, 0, "00 Pixel Classic" },
            { Skin::pinkXP,       0, "01 Classic Desktop" },
            { Skin::pinkXP,       1, "02 Luna Desktop" },
            { Skin::chrome,       0, "03 Mirror Silver" },
            { Skin::chrome,       1, "04 Liquid Mercury" },
            { Skin::modern,       0, "05 Paper White" },
            { Skin::glass,        0, "06 Liquid Glass" },
            { Skin::neon,         0, "07 Neon Cyber" },
            { Skin::crt,          0, "08 CRT Terminal" },
            { Skin::blueberryMD,  0, "09 Blueberry MD" },
            { Skin::midnightVCD,  0, "10 Midnight VCD" },
            { Skin::dolphinDeck,  0, "11 Dolphin Deck" },
            { Skin::purikura,     0, "12 Shibuya Purikura" },
            { Skin::basementRave, 0, "13 B1 Rave" },
            { Skin::flipPhone,    0, "14 Flip Phone" },
            { Skin::airPop,       0, "15 Air Pop" },
            { Skin::miniDV,       0, "16 Mini DV" },
            { Skin::redline,      0, "17 Redline 02" }
        };

        TestWovenScope quietMod (hub);
        TestWovenScope loudMod (hub);
        quietMod.setBounds (0, 0, 480, 180);
        loudMod.setBounds (0, 0, 480, 180);
        quietMod.applyStylePreset (WovenScopeModule::StylePreset::silkRibbon, false);
        loudMod.applyStylePreset (WovenScopeModule::StylePreset::silkRibbon, false);
        quietMod.setThemeExclusive (true);
        loudMod.setThemeExclusive (true);

        // Feed quiet silence frames to quietMod and punchy beat audio to loudMod
        feedSyntheticAudio (loudMod, 111);
        {
            AnalyserHub::FrameSnapshot silentSnap;
            silentSnap.activeMask = (1u << (int) AnalyserHub::Kind::Oscilloscope);
            silentSnap.dtSec = 1.0f / 60.0f;
            for (int f = 0; f < 8; ++f)
            {
                silentSnap.oscTotalSamples = (juce::uint64) ((f + 1) * 800);
                silentSnap.tickCount = (juce::uint64) (f + 1);
                quietMod.feedFrame (silentSnap);
            }
        }

        for (int i = 0; i < 18; ++i)
        {
            PinkXP::applySkinVariant (kAll18[i].skin, kAll18[i].variant);
            PinkXP::applyMatchingSkinPalette();
            check (y2k::exclusive::index() == i, "exclusive theme index must match 0..17 table");

            for (auto bd : backdrops)
            {
                PinkXP::applyBackdropMode (bd);
                loudMod.setSplitRatio (0.50f);
                loudMod.forceBuildGlSnapshot();
                verifyVertexStream (loudMod.getGlSnapshot(), kAll18[i].name);

                juce::Image cpuImg (juce::Image::ARGB, 480, 180, true, juce::SoftwareImageType());
                juce::Graphics cg (cpuImg);
                loudMod.renderCpu (cg, loudMod.getContentBounds());
            }

            // Verify strong audio reactivity in Normal backdrop: loud beat vs quiet differs substantially in upper hero area!
            PinkXP::applyBackdropMode (PinkXP::BackdropMode::normal);
            quietMod.forceBuildGlSnapshot();
            loudMod.forceBuildGlSnapshot();
            const auto qVs = quietMod.getGlSnapshot();
            const auto lVs = loudMod.getGlSnapshot();
            check (qVs != nullptr && lVs != nullptr, "exclusive quiet/loud snapshots valid");
            if (qVs != nullptr && lVs != nullptr)
            {
                const auto qImg = rasterizeGlStream (*qVs);
                const auto lImg = rasterizeGlStream (*lVs);
                int heroChanged = 0;
                const int heroH = (int) ((float) lImg.getHeight() * 0.58f);
                for (int y = 2; y < heroH; y += 2)
                    for (int x = 2; x < lImg.getWidth() - 2; x += 2)
                        if (qImg.getPixelAt (x, y) != lImg.getPixelAt (x, y))
                            ++heroChanged;
                check (heroChanged >= 40, "theme exclusive hero must visibly react to audio across all 18 themes");
            }
        }
        PinkXP::applyBackdropMode (PinkXP::BackdropMode::normal);
    }
}

void renderPurikuraCloseup (const juce::File& outFile)
{
    AnalyserHub hub;
    hub.prepare (48000.0, 512);

    constexpr int pad    = 16;
    constexpr int labelH = 24;
    constexpr int heroW  = 960;
    constexpr int heroH  = 340;
    constexpr int subW   = (heroW - pad) / 2;
    constexpr int subH   = 186;

    const int sheetW = heroW + pad * 2;
    const int sheetH = pad + labelH + heroH + pad + labelH + subH + pad;
    juce::Image sheet (juce::Image::ARGB, sheetW, sheetH, true, juce::SoftwareImageType());
    juce::Graphics sg (sheet);
    sg.fillAll (juce::Colour (0xff17131d));

    PinkXP::applyBackdropMode (PinkXP::BackdropMode::normal);
    PinkXP::applySkinVariant (PinkXP::SkinId::purikura, 0);
    PinkXP::applyMatchingSkinPalette();

    // 1. Large Crisp Hero Close-Up (Energetic Beat Frame)
    {
        TestWovenScope heroMod (hub);
        heroMod.setBounds (0, 0, heroW, heroH);
        heroMod.applyStylePreset (WovenScopeModule::StylePreset::silkRibbon, false);
        heroMod.setThemeExclusive (true);
        feedSyntheticAudio (heroMod, 111);
        heroMod.forceBuildGlSnapshot();

        sg.setColour (juce::Colour (0xffffeaf4));
        sg.setFont (juce::FontOptions (14.0f, juce::Font::bold));
        sg.drawText ("Shibuya Purikura WovenScope -- Handcrafted Sticker Wings Close-Up (Beat Frame, GL 2x SSAA)",
                     pad, pad, heroW, labelH - 2, juce::Justification::centredLeft);

        if (auto vs = heroMod.getGlSnapshot())
        {
            auto glImg = rasterizeGlStream (*vs);
            sg.drawImageAt (glImg, pad + vs->canvasLocal.getX(), pad + labelH + vs->canvasLocal.getY());
        }
    }

    const int row2Y = pad + labelH + heroH + pad;

    // 2. Bottom-Left: Resting / Quiet State
    {
        TestWovenScope quietMod (hub);
        quietMod.setBounds (0, 0, subW, subH);
        quietMod.applyStylePreset (WovenScopeModule::StylePreset::silkRibbon, false);
        quietMod.setThemeExclusive (true);
        AnalyserHub::FrameSnapshot silentSnap;
        silentSnap.activeMask = (1u << (int) AnalyserHub::Kind::Oscilloscope);
        silentSnap.dtSec = 1.0f / 60.0f;
        for (int f = 0; f < 10; ++f)
        {
            silentSnap.oscTotalSamples = (juce::uint64) ((f + 1) * 800);
            silentSnap.tickCount = (juce::uint64) (f + 1);
            quietMod.feedFrame (silentSnap);
        }
        quietMod.forceBuildGlSnapshot();

        sg.setColour (juce::Colour (0xffffeaf4));
        sg.setFont (juce::FontOptions (12.5f, juce::Font::bold));
        sg.drawText ("Resting / Quiet Wings State (GL)", pad, row2Y, subW, labelH - 2, juce::Justification::centredLeft);

        if (auto vs = quietMod.getGlSnapshot())
        {
            auto glImg = rasterizeGlStream (*vs);
            sg.drawImageAt (glImg, pad + vs->canvasLocal.getX(), row2Y + labelH + vs->canvasLocal.getY());
        }
    }

    // 3. Bottom-Right: CPU Fallback Parity Render
    {
        TestWovenScope cpuMod (hub);
        cpuMod.setBounds (0, 0, subW, subH);
        cpuMod.applyStylePreset (WovenScopeModule::StylePreset::silkRibbon, false);
        cpuMod.setThemeExclusive (true);
        feedSyntheticAudio (cpuMod, 111);

        const int rx = pad + subW + pad;
        sg.setColour (juce::Colour (0xffffeaf4));
        sg.setFont (juce::FontOptions (12.5f, juce::Font::bold));
        sg.drawText ("Standard Size CPU Fallback Parity", rx, row2Y, subW, labelH - 2, juce::Justification::centredLeft);

        juce::Image cpuImg (juce::Image::ARGB, subW, subH, true, juce::SoftwareImageType());
        juce::Graphics cg (cpuImg);
        cpuMod.renderCpu (cg, cpuMod.getContentBounds());
        const auto cb = cpuMod.getContentBounds().reduced (1);
        sg.drawImage (cpuImg, rx + cb.getX(), row2Y + labelH + cb.getY(), cb.getWidth(), cb.getHeight(),
                      cb.getX(), cb.getY(), cb.getWidth(), cb.getHeight());
    }

    outFile.getParentDirectory().createDirectory();
    juce::FileOutputStream os (outFile);
    if (os.openedOk())
    {
        os.setPosition (0);
        os.truncate();
        juce::PNGImageFormat png;
        png.writeImageToStream (sheet, os);
        std::printf ("PURIKURA_WOVEN_WRITTEN: %s\n", outFile.getFullPathName().toRawUTF8());
    }
}

void renderExclusive18Sheet (const juce::File& outFile)
{
    AnalyserHub hub;
    hub.prepare (48000.0, 512);
    TestWovenScope mod (hub);
    constexpr int cellW = 460;
    constexpr int cellH = 176;
    constexpr int pad   = 14;
    constexpr int labelH = 22;
    mod.setBounds (0, 0, cellW, cellH);
    mod.applyStylePreset (WovenScopeModule::StylePreset::silkRibbon, false);
    mod.setThemeExclusive (true);
    feedSyntheticAudio (mod, 111);

    using Skin = PinkXP::SkinId;
    struct Entry { Skin skin; int variant; const char* title; };
    constexpr Entry kAll18[18] = {
        { Skin::pixelClassic, 0, "00 Pixel Classic" },
        { Skin::pinkXP,       0, "01 Classic Desktop" },
        { Skin::pinkXP,       1, "02 Luna Desktop" },
        { Skin::chrome,       0, "03 Mirror Silver" },
        { Skin::chrome,       1, "04 Liquid Mercury" },
        { Skin::modern,       0, "05 Paper White" },
        { Skin::glass,        0, "06 Liquid Glass" },
        { Skin::neon,         0, "07 Neon Cyber" },
        { Skin::crt,          0, "08 CRT Terminal" },
        { Skin::blueberryMD,  0, "09 Blueberry MD" },
        { Skin::midnightVCD,  0, "10 Midnight VCD" },
        { Skin::dolphinDeck,  0, "11 Dolphin Deck" },
        { Skin::purikura,     0, "12 Shibuya Purikura" },
        { Skin::basementRave, 0, "13 B1 Rave" },
        { Skin::flipPhone,    0, "14 Flip Phone" },
        { Skin::airPop,       0, "15 Air Pop" },
        { Skin::miniDV,       0, "16 Mini DV" },
        { Skin::redline,      0, "17 Redline 02" }
    };

    constexpr int cols = 3;
    constexpr int rows = 6;
    const int sheetW = pad + cols * (cellW + pad);
    const int sheetH = pad + rows * (cellH + labelH + pad);
    juce::Image sheet (juce::Image::ARGB, sheetW, sheetH, true, juce::SoftwareImageType());
    juce::Graphics sg (sheet);
    sg.fillAll (juce::Colour (0xff0e1016));
    PinkXP::applyBackdropMode (PinkXP::BackdropMode::normal);

    for (int i = 0; i < 18; ++i)
    {
        const int c = i % cols;
        const int r = i / cols;
        const int x = pad + c * (cellW + pad);
        const int y = pad + r * (cellH + labelH + pad);

        PinkXP::applySkinVariant (kAll18[i].skin, kAll18[i].variant);
        PinkXP::applyMatchingSkinPalette();
        mod.setBounds (0, 0, cellW, cellH);
        mod.forceBuildGlSnapshot();

        sg.setColour (juce::Colour (0xffeef2fa));
        sg.setFont (juce::FontOptions (13.0f, juce::Font::bold));
        sg.drawText (kAll18[i].title, x, y, cellW, labelH - 2, juce::Justification::centredLeft);

        if (auto vs = mod.getGlSnapshot())
        {
            auto glImg = rasterizeGlStream (*vs);
            sg.drawImageAt (glImg, x + vs->canvasLocal.getX(), y + labelH + vs->canvasLocal.getY());
        }
    }

    outFile.getParentDirectory().createDirectory();
    juce::FileOutputStream os (outFile);
    if (os.openedOk())
    {
        os.setPosition (0);
        os.truncate();
        juce::PNGImageFormat png;
        png.writeImageToStream (sheet, os);
        std::printf ("EXCLUSIVE18_WRITTEN: %s\n", outFile.getFullPathName().toRawUTF8());
    }
}

void renderPreviewSheet (const juce::File& outFile)
{
    AnalyserHub hub;
    hub.prepare (48000.0, 512);
    TestWovenScope mod (hub);
    constexpr int cellW = 500;
    constexpr int cellH = 148;
    constexpr int pad   = 14;
    constexpr int labelH = 22;
    mod.setBounds (0, 0, cellW, cellH);

    // Feed audio in Band + Stereo + Pitch-enabled context, landing right on an energetic beat hit!
    mod.applyStylePreset (WovenScopeModule::StylePreset::cyberLoom, false);
    feedSyntheticAudio (mod, 111);

    struct RowSpec
    {
        const char* title;
        PinkXP::ThemeId theme;
        WovenScopeModule::StylePreset preset;
        bool overrideColor;
        WovenScopeModule::ColorMap color;
        bool useCpu;
    };

    const RowSpec items[] = {
        // Left col: 5 flagship presets on Dark Theme (Black Pink)
        { "1. Silk Ribbon (Dark Theme: Black Pink)",  PinkXP::ThemeId::blackPink,  WovenScopeModule::StylePreset::silkRibbon,   false, WovenScopeModule::ColorMap::theme,     false },
        { "2. Cyber Loom (MiniMeter Studio Dark)",    PinkXP::ThemeId::blackPink,  WovenScopeModule::StylePreset::cyberLoom,    false, WovenScopeModule::ColorMap::miniMeter, false },
        { "3. DNA Helix (Plasma Studio Dark)",        PinkXP::ThemeId::blackPink,  WovenScopeModule::StylePreset::dnaHelix,     false, WovenScopeModule::ColorMap::plasma,    false },
        { "4. Studio OLED (Mono + Pitch Sync)",       PinkXP::ThemeId::blackPink,  WovenScopeModule::StylePreset::studioOled,   false, WovenScopeModule::ColorMap::mono,      false },
        { "5. Thermal Braid (Inferno Studio Dark)",   PinkXP::ThemeId::blackPink,  WovenScopeModule::StylePreset::thermalBraid, false, WovenScopeModule::ColorMap::inferno,   false },

        // Right col: Light Theme (Bubblegum), Dual-Accent Dark (Cyber Lilac), Ice, Viridis, CPU Parity
        { "6. Silk Ribbon (Light Theme: Bubblegum)",  PinkXP::ThemeId::bubblegum,  WovenScopeModule::StylePreset::silkRibbon,   false, WovenScopeModule::ColorMap::theme,     false },
        { "7. Silk Ribbon (Dual-Accent: Cyber Lilac)",PinkXP::ThemeId::cyberLilac, WovenScopeModule::StylePreset::silkRibbon,   false, WovenScopeModule::ColorMap::theme,     false },
        { "8. DNA Helix + Ice Colormap",              PinkXP::ThemeId::bubblegum,  WovenScopeModule::StylePreset::dnaHelix,     true,  WovenScopeModule::ColorMap::ice,       false },
        { "9. Cyber Loom + Viridis Colormap",         PinkXP::ThemeId::bubblegum,  WovenScopeModule::StylePreset::cyberLoom,    true,  WovenScopeModule::ColorMap::viridis,   false },
        { "10. Thermal Braid (CPU Fallback Parity)",  PinkXP::ThemeId::blackPink,  WovenScopeModule::StylePreset::thermalBraid, false, WovenScopeModule::ColorMap::inferno,   true  },
    };

    constexpr int cols = 2;
    constexpr int rows = 5;
    const int sheetW = pad + cols * (cellW + pad);
    const int sheetH = pad + rows * (cellH + labelH + pad);
    juce::Image sheet (juce::Image::ARGB, sheetW, sheetH, true, juce::SoftwareImageType());
    juce::Graphics sg (sheet);
    sg.fillAll (juce::Colour (0xff121318));
    PinkXP::applySkin (PinkXP::SkinId::modern);
    PinkXP::applyBackdropMode (PinkXP::BackdropMode::normal);

    for (int idx = 0; idx < 10; ++idx)
    {
        const auto& it = items[idx];
        const int c = idx / rows;
        const int r = idx % rows;
        const int x = pad + c * (cellW + pad);
        const int y = pad + r * (cellH + labelH + pad);

        PinkXP::applyTheme (it.theme);
        mod.applyStylePreset (it.preset, false);
        if (it.overrideColor)
            mod.setColorMap (it.color);
        mod.setBounds (0, 0, cellW, cellH);
        mod.forceBuildGlSnapshot();

        sg.setColour (juce::Colour (0xffe8edf7));
        sg.setFont (juce::FontOptions (13.0f, juce::Font::bold));
        sg.drawText (it.title, x, y, cellW, labelH - 2, juce::Justification::centredLeft);

        if (it.useCpu)
        {
            juce::Image cpuImg (juce::Image::ARGB, cellW, cellH, true, juce::SoftwareImageType());
            juce::Graphics cg (cpuImg);
            mod.renderCpu (cg, mod.getContentBounds());
            const auto cb = mod.getContentBounds().reduced (1);
            sg.drawImage (cpuImg, x + cb.getX(), y + labelH + cb.getY(), cb.getWidth(), cb.getHeight(),
                          cb.getX(), cb.getY(), cb.getWidth(), cb.getHeight());
        }
        else if (auto vs = mod.getGlSnapshot())
        {
            auto glImg = rasterizeGlStream (*vs);
            sg.drawImageAt (glImg, x + vs->canvasLocal.getX(), y + labelH + vs->canvasLocal.getY());
        }
    }

    outFile.getParentDirectory().createDirectory();
    juce::FileOutputStream os (outFile);
    if (os.openedOk())
    {
        os.setPosition (0);
        os.truncate();
        juce::PNGImageFormat png;
        png.writeImageToStream (sheet, os);
        std::printf ("PREVIEW_WRITTEN: %s\n", outFile.getFullPathName().toRawUTF8());
    }
}
}

int main (int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI initialise;
    PinkXP::ThemeLibrary::instance().setLibraryFile (
        juce::File::getCurrentWorkingDirectory().getChildFile ("woven-scope-test.themeLibrary.xml"));

    if (argc >= 3 && std::strcmp (argv[1], "--render-preview") == 0)
    {
        renderPreviewSheet (juce::File (argv[2]));
        return 0;
    }
    if (argc >= 3 && std::strcmp (argv[1], "--render-exclusive-18") == 0)
    {
        renderExclusive18Sheet (juce::File (argv[2]));
        return 0;
    }
    if (argc >= 3 && std::strcmp (argv[1], "--render-purikura") == 0)
    {
        renderPurikuraCloseup (juce::File (argv[2]));
        return 0;
    }

    runUnitTests();
    PinkXP::applyBackdropMode (PinkXP::BackdropMode::normal);
    std::printf (failures == 0 ? "ALL_OK\n" : "FAILED: %d checks\n", failures);
    return failures == 0 ? 0 : 1;
}
