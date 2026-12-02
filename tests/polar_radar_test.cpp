#include "source/analysis/AnalyserHub.h"
#include "source/ui/PinkXPStyle.h"
#include "source/ui/SkinCraft.h"
#include "source/ui/modules/VisualStageModule.h"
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

class TestPolarRadar : public VisualStageModule
{
public:
    using VisualStageModule::VisualStageModule;

    void feedFrame (const AnalyserHub::FrameSnapshot& frame)
    {
        processFrameSnapshot (frame);
    }

    void forceBuildGlSnapshot()
    {
        buildGlSnapshot();
    }

    void renderOverlay (juce::Graphics& g, juce::Rectangle<int> canvas)
    {
        paintGlOverlay (g, canvas);
    }

    void renderCpu (juce::Graphics& g, juce::Rectangle<int> content)
    {
        paintLegacyContent (g, content);
    }
};

// Feed rich multi-band musical stereo audio through the REAL AnalyserHub FFT + Osc + Phase pipeline
void feedMusicalAudio (AnalyserHub& hub, TestPolarRadar& mod, int numFrames = 110)
{
    constexpr double sr = 48000.0;
    constexpr int hop = 800; // 60 fps @ 48 kHz
    std::vector<float> bufL ((size_t) hop, 0.0f);
    std::vector<float> bufR ((size_t) hop, 0.0f);

    std::vector<float> ringL ((size_t) AnalyserHub::oscilloscopeBufferSize, 0.0f);
    std::vector<float> ringR ((size_t) AnalyserHub::oscilloscopeBufferSize, 0.0f);
    juce::uint64 total = 0;

    AnalyserHub::FrameSnapshot snap;
    snap.activeMask = (1u << (int) AnalyserHub::Kind::Spectrum)
                    | (1u << (int) AnalyserHub::Kind::Oscilloscope)
                    | (1u << (int) AnalyserHub::Kind::Phase);
    snap.dtSec = 1.0f / 60.0f;

    for (int f = 0; f < numFrames; ++f)
    {
        for (int i = 0; i < hop; ++i)
        {
            const double t = (double) (total + (juce::uint64) i) / sr;
            const double beat = std::fmod (t * 2.1, 1.0);
            const double kick = std::exp (-beat * 7.0);
            const double hat  = std::exp (-std::fmod (t * 8.4, 1.0) * 18.0);
            const double pad  = 0.45 + 0.35 * std::sin (2.0 * juce::MathConstants<double>::pi * 0.55 * t);

            // Sub bass + sweeping chord + shimmering stereo air
            const double sub  = 0.58 * std::sin (2.0 * juce::MathConstants<double>::pi * (55.0 + 45.0 * kick) * t) * (0.25 + 0.75 * kick);
            const double midL = 0.28 * std::sin (2.0 * juce::MathConstants<double>::pi * 261.6 * t)
                              + 0.22 * std::sin (2.0 * juce::MathConstants<double>::pi * 392.0 * t + 0.4)
                              + 0.16 * std::sin (2.0 * juce::MathConstants<double>::pi * 659.3 * t + 0.8);
            const double midR = 0.28 * std::sin (2.0 * juce::MathConstants<double>::pi * 263.5 * t + 1.0)
                              + 0.22 * std::sin (2.0 * juce::MathConstants<double>::pi * 390.2 * t + 1.8)
                              + 0.16 * std::sin (2.0 * juce::MathConstants<double>::pi * 662.0 * t + 2.1);
            const double hiL  = 0.18 * (std::sin (2.0 * juce::MathConstants<double>::pi * 2400.0 * t)
                                      + std::sin (2.0 * juce::MathConstants<double>::pi * 5400.0 * t)) * (0.3 + 0.7 * hat);
            const double hiR  = 0.18 * (std::sin (2.0 * juce::MathConstants<double>::pi * 2460.0 * t + 1.2)
                                      + std::sin (2.0 * juce::MathConstants<double>::pi * 5520.0 * t + 0.7)) * (0.3 + 0.7 * hat);

            bufL[(size_t) i] = (float) juce::jlimit (-0.98, 0.98, sub + midL * pad + hiL);
            bufR[(size_t) i] = (float) juce::jlimit (-0.98, 0.98, sub + midR * pad + hiR);
        }

        hub.pushStereo (bufL.data(), bufR.data(), hop, 2);

        const int win = AnalyserHub::oscilloscopeBufferSize;
        std::memmove (ringL.data(), ringL.data() + hop, sizeof (float) * (size_t) (win - hop));
        std::memmove (ringR.data(), ringR.data() + hop, sizeof (float) * (size_t) (win - hop));
        std::memcpy (ringL.data() + (win - hop), bufL.data(), sizeof (float) * (size_t) hop);
        std::memcpy (ringR.data() + (win - hop), bufR.data(), sizeof (float) * (size_t) hop);

        total += (juce::uint64) hop;
        std::copy (ringL.begin(), ringL.end(), snap.oscL.begin());
        std::copy (ringR.begin(), ringR.end(), snap.oscR.begin());
        snap.oscTotalSamples = total;
        snap.phase.width = 0.58f;
        snap.phase.correlation = 0.65f;
        snap.tickCount = (juce::uint64) (f + 1);
        snap.timeSec = (double) (f + 1) / 60.0;

        mod.feedFrame (snap);
    }
}

void verifyVertexStream (const std::shared_ptr<const GlDirectModuleBase::VertexStream>& vs,
                         const char* tag)
{
    check (vs != nullptr, tag);
    if (vs == nullptr) return;
    check (! vs->vertices.empty(), "vertex stream must not be empty");
    check ((vs->vertices.size() % 18) == 0, "vertex stream must contain complete triangles");

    const float minX = (float) vs->canvasLocal.getX() - 0.5f;
    const float maxX = (float) vs->canvasLocal.getRight() + 0.5f;
    const float minY = (float) vs->canvasLocal.getY() - 0.5f;
    const float maxY = (float) vs->canvasLocal.getBottom() + 0.5f;

    bool allFinite = true, allInBounds = true, allColorValid = true;
    for (size_t i = 0; i < vs->vertices.size(); i += 6)
    {
        const float x = vs->vertices[i + 0], y = vs->vertices[i + 1];
        const float r = vs->vertices[i + 2], g = vs->vertices[i + 3], b = vs->vertices[i + 4], a = vs->vertices[i + 5];
        if (! (std::isfinite (x) && std::isfinite (y) && std::isfinite (r)
               && std::isfinite (g) && std::isfinite (b) && std::isfinite (a)))
        {
            allFinite = false; break;
        }
        if (x < minX || x > maxX || y < minY || y > maxY) allInBounds = false;
        if (r < -0.001f || r > 1.001f || g < -0.001f || g > 1.001f
            || b < -0.001f || b > 1.001f || a < -0.001f || a > 1.001f)
            allColorValid = false;
    }
    check (allFinite, "all GL vertices finite");
    check (allInBounds, "all GL vertices strictly clipped inside canvasLocal");
    check (allColorValid, "all GL vertex RGBA valid");
}

// Software 2x SSAA GL triangle rasterizer matching GL_SRC_ALPHA / GL_ONE_MINUS_SRC_ALPHA
juce::Image rasterizeGlStream (const GlDirectModuleBase::VertexStream& vs)
{
    const int w = juce::jmax (1, vs.canvasLocal.getWidth());
    const int h = juce::jmax (1, vs.canvasLocal.getHeight());
    const int sw = w * 2, sh = h * 2;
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
        if (std::abs (area) < 1.0e-5f) continue;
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
                if (w0 < -1.0e-4f || w1 < -1.0e-4f || w2 < -1.0e-4f) continue;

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
                for (int dx = 0; dx < 2; ++dx)
                {
                    const float* p = &buf[(size_t) (((y * 2 + dy) * sw + (x * 2 + dx)) * 4)];
                    r += p[0]; g += p[1]; b += p[2];
                }
            img.setPixelAt (x, y, juce::Colour::fromFloatRGBA (
                juce::jlimit (0.0f, 1.0f, r * 0.25f),
                juce::jlimit (0.0f, 1.0f, g * 0.25f),
                juce::jlimit (0.0f, 1.0f, b * 0.25f), 1.0f));
        }
    }
    return img;
}

void savePng (const juce::Image& img, const juce::File& file)
{
    file.getParentDirectory().createDirectory();
    juce::FileOutputStream os (file);
    if (os.openedOk())
    {
        os.setPosition (0);
        os.truncate();
        juce::PNGImageFormat png;
        png.writeImageToStream (img, os);
        std::printf ("PNG_WRITTEN: %s\n", file.getFullPathName().toRawUTF8());
    }
}

void runUnitTests()
{
    AnalyserHub hub;
    hub.prepare (48000.0, 800);
    TestPolarRadar mod (hub);
    mod.setBounds (0, 0, 320, 260);
    mod.setParamValue ("polar_color", 0.0);

    // 1. Verify unified 2-tab drawer (Visual | Tuning) with >= 7 visible rows in ALL 8 modes
    for (int m = 0; m < 8; ++m)
    {
        mod.setParamValue ("polar_mode", (double) m);
        std::vector<ParamDef> defs;
        mod.buildParamDefs (defs);
        int visVisual = 0, visTuning = 0, other = 0;
        for (const auto& d : defs)
        {
            const bool vis = (! d.visibleIf || d.visibleIf());
            if (! vis) continue;
            if (d.group == "Visual")      ++visVisual;
            else if (d.group == "Tuning") ++visTuning;
            else                          ++other;
        }
        check (other == 0, "all params belong strictly to Visual or Tuning");
        check (visVisual >= 3, "Visual tab has >= 3 rows");
        check (visTuning == 4, "Tuning tab has 4 rows");
        check ((visVisual + visTuning) >= 7, "total visible rows > 6 so 2 tabs never collapse");
    }

    // 2. Verify save/restore roundtrip
    mod.setParamValue ("polar_mode", 7.0);
    mod.setParamValue ("polar_folds", 2.0);
    mod.setParamValue ("polar_bars", 3.0);
    mod.setParamValue ("polar_color", 1.0);
    const auto st = mod.saveModuleSpecificState();
    TestPolarRadar restored (hub);
    restored.restoreModuleSpecificState (st);
    check ((int) restored.getParamValue ("polar_mode") == 7, "roundtrip mode");
    check ((int) restored.getParamValue ("polar_folds") == 2, "roundtrip folds");
    check ((int) restored.getParamValue ("polar_bars") == 3, "roundtrip bars");
    check ((int) restored.getParamValue ("polar_color") == 1, "roundtrip color");

    // 3. Verify ALL 8 modes x ALL 6 skins x Normal/GreenScreen GL vertex streams
    const PinkXP::SkinId skins[6] = {
        PinkXP::SkinId::pinkXP, PinkXP::SkinId::chrome, PinkXP::SkinId::modern,
        PinkXP::SkinId::glass,  PinkXP::SkinId::neon,   PinkXP::SkinId::crt
    };
    PinkXP::applyTheme (PinkXP::ThemeId::blackPink);
    for (int m = 0; m < 8; ++m)
    {
        mod.setParamValue ("polar_mode", (double) m);
        feedMusicalAudio (hub, mod, 25);
        for (auto sk : skins)
        {
            PinkXP::applySkin (sk);
            PinkXP::applyBackdropMode (PinkXP::BackdropMode::normal);
            mod.forceBuildGlSnapshot();
            verifyVertexStream (mod.getGlSnapshot(), "normal GL vertex stream");

            PinkXP::applyBackdropMode (PinkXP::BackdropMode::greenScreen);
            mod.forceBuildGlSnapshot();
            verifyVertexStream (mod.getGlSnapshot(), "greenScreen GL vertex stream");
        }
    }
    PinkXP::applyBackdropMode (PinkXP::BackdropMode::normal);
}

void render8x6Matrix (const juce::File& outFile, PinkXP::ThemeId themeId, const char* headerTitle)
{
    static constexpr const char* kModeNames[8] = {
        "0:Orbital Ring", "1:Sonic Sonar", "2:Wireframe 3D", "3:Polar Wave",
        "4:Lissajous Rose", "5:Vortex Tunnel", "6:Gravity Nebula", "7:Prism Kaleido"
    };
    static constexpr const char* kSkinNames[6] = {
        "Pixel XP", "Chrome", "Modern", "Glass", "Neon", "CRT"
    };
    static constexpr PinkXP::SkinId kSkins[6] = {
        PinkXP::SkinId::pinkXP, PinkXP::SkinId::chrome, PinkXP::SkinId::modern,
        PinkXP::SkinId::glass,  PinkXP::SkinId::neon,   PinkXP::SkinId::crt
    };

    constexpr int cellW = 240, cellH = 200;
    constexpr int pad = 8, headerH = 26, rowLabelW = 122, colLabelH = 22;
    const int sheetW = rowLabelW + 6 * (cellW + pad) + pad;
    const int sheetH = headerH + colLabelH + 8 * (cellH + pad) + pad;

    juce::Image sheet (juce::Image::ARGB, sheetW, sheetH, true, juce::SoftwareImageType());
    juce::Graphics sg (sheet);
    sg.fillAll (juce::Colour (0xFF14151Au));
    sg.setColour (juce::Colour (0xFFF2F4FAu));
    sg.setFont (juce::FontOptions (15.0f, juce::Font::bold));
    sg.drawText (headerTitle, 12, 4, sheetW - 24, headerH - 4, juce::Justification::centredLeft);

    for (int c = 0; c < 6; ++c)
    {
        const int x = rowLabelW + c * (cellW + pad);
        sg.setColour (juce::Colour (0xFFB8C4DCu));
        sg.setFont (juce::FontOptions (12.0f, juce::Font::bold));
        sg.drawText (kSkinNames[c], x, headerH, cellW, colLabelH, juce::Justification::centred);
    }

    AnalyserHub hub;
    hub.prepare (48000.0, 800);
    TestPolarRadar mod (hub);
    mod.setBounds (0, 0, cellW + 8, cellH + 28);
    mod.setParamValue ("polar_color", 0.0); // Theme mode so Theme + Skin both show
    mod.setParamValue ("polar_reticle", 1.0);
    mod.setParamValue ("polar_glitch", 1.0);
    mod.setParamValue ("polar_bars", 2.0);
    mod.setParamValue ("polar_folds", 1.0);

    PinkXP::applyBackdropMode (PinkXP::BackdropMode::normal);
    PinkXP::applyTheme (themeId);

    for (int m = 0; m < 8; ++m)
    {
        const int y = headerH + colLabelH + m * (cellH + pad);
        sg.setColour (juce::Colour (0xFFDCE4F2u));
        sg.setFont (juce::FontOptions (11.5f, juce::Font::bold));
        sg.drawText (kModeNames[m], 6, y, rowLabelW - 10, cellH, juce::Justification::centredRight);

        mod.setParamValue ("polar_mode", (double) m);
        if (m == 2) mod.setParamValue ("polar_wireShape", 0.0); // Icosahedron
        feedMusicalAudio (hub, mod, 72);

        for (int c = 0; c < 6; ++c)
        {
            PinkXP::applySkin (kSkins[c]);
            mod.forceBuildGlSnapshot();
            if (auto vs = mod.getGlSnapshot())
            {
                auto glImg = rasterizeGlStream (*vs);
                {
                    juce::Graphics og (glImg);
                    PinkXP::Craft::drawCanvasFinishOverlay (og, glImg.getBounds());
                    mod.renderOverlay (og, glImg.getBounds());
                }
                const int x = rowLabelW + c * (cellW + pad);
                sg.drawImage (glImg, x, y, cellW, cellH, 0, 0, glImg.getWidth(), glImg.getHeight());
            }
        }
    }

    savePng (sheet, outFile);
}

void renderThemeShowcase (const juce::File& outFile)
{
    struct Slot { const char* name; PinkXP::ThemeId theme; PinkXP::SkinId skin; int mode; };
    const Slot slots[8] = {
        { "BlackPink / PixelXP / Orbital",      PinkXP::ThemeId::blackPink,    PinkXP::SkinId::pinkXP, 0 },
        { "Bubblegum / PixelXP / Prism",        PinkXP::ThemeId::bubblegum,    PinkXP::SkinId::pinkXP, 7 },
        { "Starlight / Neon / Nebula",          PinkXP::ThemeId::starlight,    PinkXP::SkinId::neon,   6 },
        { "CyberLilac / Neon / Tunnel",         PinkXP::ThemeId::cyberLilac,   PinkXP::SkinId::neon,   5 },
        { "AquaPearl / Glass / Rose",           PinkXP::ThemeId::aquaPearl,    PinkXP::SkinId::glass,  4 },
        { "MatchaSoda / Chrome / Wireframe",    PinkXP::ThemeId::matchaSoda,   PinkXP::SkinId::chrome, 2 },
        { "CrimsonNoir / CRT / Sonar",          PinkXP::ThemeId::crimsonNoir,  PinkXP::SkinId::crt,    1 },
        { "PaperGrey / Modern / PolarWave",     PinkXP::ThemeId::paperGrey,    PinkXP::SkinId::modern, 3 },
    };

    constexpr int cellW = 300, cellH = 240, pad = 10, lblH = 22;
    const int sheetW = pad + 4 * (cellW + pad);
    const int sheetH = pad + 2 * (cellH + lblH + pad);
    juce::Image sheet (juce::Image::ARGB, sheetW, sheetH, true, juce::SoftwareImageType());
    juce::Graphics sg (sheet);
    sg.fillAll (juce::Colour (0xFF14151Au));

    AnalyserHub hub;
    hub.prepare (48000.0, 800);
    TestPolarRadar mod (hub);
    mod.setBounds (0, 0, cellW + 8, cellH + 28);
    mod.setParamValue ("polar_color", 0.0);
    mod.setParamValue ("polar_reticle", 1.0);
    PinkXP::applyBackdropMode (PinkXP::BackdropMode::normal);

    for (int i = 0; i < 8; ++i)
    {
        const int col = i % 4, row = i / 4;
        const int x = pad + col * (cellW + pad);
        const int y = pad + row * (cellH + lblH + pad);
        PinkXP::applyTheme (slots[i].theme);
        PinkXP::applySkin (slots[i].skin);
        mod.setParamValue ("polar_mode", (double) slots[i].mode);
        feedMusicalAudio (hub, mod, 72);
        mod.forceBuildGlSnapshot();

        sg.setColour (juce::Colour (0xFFF2F4FAu));
        sg.setFont (juce::FontOptions (11.5f, juce::Font::bold));
        sg.drawText (slots[i].name, x, y, cellW, lblH, juce::Justification::centredLeft);

        if (auto vs = mod.getGlSnapshot())
        {
            auto glImg = rasterizeGlStream (*vs);
            {
                juce::Graphics og (glImg);
                PinkXP::Craft::drawCanvasFinishOverlay (og, glImg.getBounds());
                mod.renderOverlay (og, glImg.getBounds());
            }
            sg.drawImage (glImg, x, y + lblH, cellW, cellH, 0, 0, glImg.getWidth(), glImg.getHeight());
        }
    }
    savePng (sheet, outFile);
}
}

int main (int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI initialise;
    PinkXP::ThemeLibrary::instance().setLibraryFile (
        juce::File::getCurrentWorkingDirectory().getChildFile ("polar-radar-test.themeLibrary.xml"));

    if (argc >= 3 && std::strcmp (argv[1], "--render-preview") == 0)
    {
        const juce::File dir (argv[2]);
        render8x6Matrix (dir.getChildFile ("polar_8x6_dark.png"),  PinkXP::ThemeId::blackPink, "Polar Radar: 8 Modes x 6 Skins (Dark Theme: BlackPink)");
        render8x6Matrix (dir.getChildFile ("polar_8x6_light.png"), PinkXP::ThemeId::bubblegum, "Polar Radar: 8 Modes x 6 Skins (Light Theme: Bubblegum)");
        renderThemeShowcase (dir.getChildFile ("polar_themes.png"));
        return 0;
    }

    runUnitTests();
    PinkXP::applyBackdropMode (PinkXP::BackdropMode::normal);
    std::printf (failures == 0 ? "ALL_OK\n" : "FAILED: %d checks\n", failures);
    return failures == 0 ? 0 : 1;
}
