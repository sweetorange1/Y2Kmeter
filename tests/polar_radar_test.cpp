#include "scoped_test_gui.h"
#include "source/analysis/AnalyserHub.h"
#include "source/ui/PinkXPStyle.h"
#include "source/ui/SkinCraft.h"
#include "source/ui/modules/VisualStageModule.h"
#include "source/ui/modules/LabRenderUtils.h"
#include "source/ui/ThemeExclusive.h"
#include "source/ui/palette/ThemeLibrary.h"
#include "source/ui/toys/ToyKit.h"

#include <algorithm>
#include <array>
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

void testMeshAndScatterParity()
{
    using namespace y2k::lab;
    const ColorVert a { 2, 3, 1, 0, 0, 0.25f }, b { 5, 6, 0, 1, 0, 0.5f }, c { 7, 8, 0, 0, 1, 1 };
    std::vector<float> vertices { -1.0f };
    appendClippedTri (vertices, a, b, c, { 0, 0, 10, 10 });
    check (vertices == std::vector<float> { -1, 2, 3, 1, 0, 0, 0.25f, 5, 6, 0, 1, 0, 0.5f, 7, 8, 0, 0, 1, 1 },
           "Mesh must preserve vertex order, colour channels and previous data");

    // Overlap is deliberate. Merging ellipses into a single path changes alpha.
    auto draw = [] (bool reuse)
    {
        juce::Image image (juce::Image::ARGB, 91, 63, true, juce::SoftwareImageType {});
        juce::Graphics g (image);
        g.addTransform (juce::AffineTransform::scale (1.25f));
        ScatterDots dots (g);
        for (int i = 0; i < 400; ++i)
        {
            const auto x = (float) (i % 73) - 1.75f;
            const auto y = (float) (i % 25) * 2.05f;
            const auto d = 0.85f + (float) (i % 7);
            g.setColour (i % 2 ? juce::Colour (0x55ff4477u) : juce::Colour (0x9977eeffu));
            if (reuse) dots.fill (x, y, d, d);
            else       g.fillEllipse (x, y, d, d);
        }
        return image;
    };
    auto reference = draw (false), actual = draw (true);
    juce::Image::BitmapData before (reference, juce::Image::BitmapData::readOnly);
    juce::Image::BitmapData after (actual, juce::Image::BitmapData::readOnly);
    for (int y = 0; y < actual.getHeight(); ++y)
        check (std::memcmp (before.getLinePointer (y), after.getLinePointer (y),
                            (size_t) actual.getWidth() * 4) == 0, "Scatter coverage at 125% must match JUCE");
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
    check (! vs->snapToPixels && vs->renderToLogical, "subpixel polar strokes use the filtered framebuffer");
    check (vs->logicalW == vs->canvasLocal.getWidth() && vs->logicalH == vs->canvasLocal.getHeight(),
           "framebuffer follows the visible canvas");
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

    // Short and long frames across pixel, glass and high-detail instrument skins.
    {
        TestPolarRadar radar (hub);
        radar.setThemeExclusive (true);
        radar.setParamValue ("polar_bars", 3);
        radar.setParamValue ("polar_react", 2.4);
        radar.setParamValue ("polar_speed", 2);
        AnalyserHub::FrameSnapshot input;
        input.activeMask = (1u << (int) AnalyserHub::Kind::Phase)
                         | (1u << (int) AnalyserHub::Kind::Oscilloscope);
        input.oscL.fill (0.f);
        input.oscR.fill (0.f);
        input.oscL.back() = 1.f;
        input.phase.width = 2.f;
        input.phase.correlation = -1.f;
        using Id = PinkXP::SkinId;
        for (auto skin : {Id::pixelClassic, Id::pinkXP, Id::chrome, Id::modern, Id::glass, Id::neon, Id::crt,
                          Id::blueberryMD, Id::midnightVCD, Id::dolphinDeck, Id::purikura, Id::basementRave,
                          Id::flipPhone, Id::airPop, Id::miniDV, Id::redline})
        {
            PinkXP::applySkin (skin);
            const int initial = PinkXP::getSkinVariant (skin);
            for (int variant = 0; variant <= int (skin == Id::pinkXP || skin == Id::chrome); ++variant)
            {
                PinkXP::applySkinVariant (skin, variant);
                for (int width : { 128, 410, 920 })
                {
                    radar.setSize (width, width * 2 / 3);
                    for (float dt : { 1.f/120, 1.f/30, .5f })
                    {
                        input.dtSec = dt;
                        radar.feedFrame (input);
                        radar.forceBuildGlSnapshot();
                        verifyVertexStream (radar.getGlSnapshot(), "exclusive polar geometry after resizing");
                    }
                }
            }
            PinkXP::applySkinVariant (skin, initial);
        }
    }

    // 4. Phase-wrap continuity test across phaseAngle = 2*pi and 4*pi (ALL 8 modes on Neon skin + Bezel Motifs)
    //    With rotationSpeed = 2.0 and quiet/steady audio, phaseAngle advances ~0.04117 rad/frame,
    //    crossing 2*pi around frame 152 and 4*pi around frame 305.
    //    Before the fix, Polar Wave / Lissajous Rose / Prism Kaleido / Vortex Tunnel / Neon bezel
    //    all spiked 5x..30x in single-frame visual diff at the 2*pi wrap.
    {
        auto fastRaster1x = [] (const GlDirectModuleBase::VertexStream& vs) -> std::vector<float>
        {
            const int w = juce::jmax (1, vs.canvasLocal.getWidth());
            const int h = juce::jmax (1, vs.canvasLocal.getHeight());
            std::vector<float> buf ((size_t) (w * h * 3), 0.0f);
            const float ox = (float) vs.canvasLocal.getX();
            const float oy = (float) vs.canvasLocal.getY();
            auto edgeFn = [] (float ax, float ay, float bx, float by, float px, float py) noexcept
            {
                return (px - ax) * (by - ay) - (py - ay) * (bx - ax);
            };
            const auto& v = vs.vertices;
            for (size_t i = 0; i + 17 < v.size(); i += 18)
            {
                const float x0 = v[i + 0] - ox, y0 = v[i + 1] - oy;
                const float r0 = v[i + 2], g0 = v[i + 3], b0 = v[i + 4], a0 = v[i + 5];
                const float x1 = v[i + 6] - ox, y1 = v[i + 7] - oy;
                const float r1 = v[i + 8], g1 = v[i + 9], b1 = v[i + 10], a1 = v[i + 11];
                const float x2 = v[i + 12] - ox, y2 = v[i + 13] - oy;
                const float r2 = v[i + 14], g2 = v[i + 15], b2 = v[i + 16], a2 = v[i + 17];
                const float area = edgeFn (x0, y0, x1, y1, x2, y2);
                if (std::abs (area) < 1.0e-5f) continue;
                const float invArea = 1.0f / area;
                const int minPx = juce::jlimit (0, w - 1, (int) std::floor (std::min ({ x0, x1, x2 })));
                const int maxPx = juce::jlimit (0, w - 1, (int) std::ceil  (std::max ({ x0, x1, x2 })));
                const int minPy = juce::jlimit (0, h - 1, (int) std::floor (std::min ({ y0, y1, y2 })));
                const int maxPy = juce::jlimit (0, h - 1, (int) std::ceil  (std::max ({ y0, y1, y2 })));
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
                        const float sa = juce::jlimit (0.0f, 1.0f, w0 * a0 + w1 * a1 + w2 * a2);
                        const float invA = 1.0f - sa;
                        float* dst = &buf[(size_t) ((py * w + px) * 3)];
                        dst[0] = (w0 * r0 + w1 * r1 + w2 * r2) * sa + dst[0] * invA;
                        dst[1] = (w0 * g0 + w1 * g1 + w2 * g2) * sa + dst[1] * invA;
                        dst[2] = (w0 * b0 + w1 * b1 + w2 * b2) * sa + dst[2] * invA;
                    }
                }
            }
            return buf;
        };

        auto frameDiff = [] (const std::vector<float>& a, const std::vector<float>& b) -> double
        {
            if (a.size() != b.size() || a.empty()) return 1.0e9;
            double sum = 0.0;
            for (size_t i = 0; i < a.size(); ++i)
                sum += std::abs ((double) a[i] - (double) b[i]);
            return sum / (double) a.size();
        };

        PinkXP::applyTheme (PinkXP::ThemeId::blackPink);
        PinkXP::applySkin (PinkXP::SkinId::neon);
        PinkXP::applyBackdropMode (PinkXP::BackdropMode::normal);

        AnalyserHub steadyHub;
        steadyHub.prepare (48000.0, 800);

        for (int m = 0; m < 8; ++m)
        {
            TestPolarRadar contMod (steadyHub);
            contMod.setBounds (0, 0, 148, 128);
            contMod.setParamValue ("polar_mode", (double) m);
            contMod.setParamValue ("polar_speed", 2.0);
            contMod.setParamValue ("polar_glitch", 0.0);
            contMod.setParamValue ("polar_reticle", 1.0);
            contMod.setParamValue ("polar_bars", 1.0);
            contMod.setParamValue ("polar_folds", 1.0);

            AnalyserHub::FrameSnapshot snap;
            snap.activeMask = (1u << (int) AnalyserHub::Kind::Spectrum)
                            | (1u << (int) AnalyserHub::Kind::Oscilloscope)
                            | (1u << (int) AnalyserHub::Kind::Phase);
            snap.dtSec = 1.0f / 60.0f;
            snap.phase.width = 0.55f;
            snap.phase.correlation = 0.70f;
            // Deterministic constant waveform so Polar Wave & Rose have strong visible shape
            for (int i = 0; i < AnalyserHub::oscilloscopeBufferSize; ++i)
            {
                const float ang = (float) i * 0.055f;
                snap.oscL[(size_t) i] = 0.55f * std::sin (ang) + 0.25f * std::sin (ang * 3.0f);
                snap.oscR[(size_t) i] = 0.55f * std::cos (ang) + 0.22f * std::sin (ang * 2.0f);
            }

            std::vector<double> diffs;
            std::vector<float> prevBuf;
            for (int f = 0; f < 330; ++f)
            {
                snap.tickCount = (juce::uint64) (f + 1);
                snap.timeSec = (double) (f + 1) / 60.0;
                contMod.feedFrame (snap);

                // Sample dense window around 2*pi (~frame 152) and 4*pi (~frame 305)
                const bool inWin1 = (f >= 138 && f <= 168);
                const bool inWin2 = (f >= 292 && f <= 322);
                if (inWin1 || inWin2)
                {
                    contMod.forceBuildGlSnapshot();
                    const auto vs = contMod.getGlSnapshot();
                    check (vs != nullptr, "continuity vertex stream valid");
                    if (vs != nullptr)
                    {
                        auto curBuf = fastRaster1x (*vs);
                        if (! prevBuf.empty() && f != 292)
                            diffs.push_back (frameDiff (prevBuf, curBuf));
                        prevBuf = std::move (curBuf);
                    }
                }
                else
                {
                    prevBuf.clear();
                }
            }

            check (! diffs.empty(), "continuity diff samples collected");
            if (! diffs.empty())
            {
                auto sorted = diffs;
                std::sort (sorted.begin(), sorted.end());
                const double med = sorted[sorted.size() / 2];
                const double mx  = sorted.back();
                const double threshold = juce::jmax (0.006, med * 2.6 + 0.0025);
                if (mx > threshold)
                {
                    std::printf ("Continuity spike mode=%d med=%.6f max=%.6f thr=%.6f\n",
                                 m, med, mx, threshold);
                }
                check (mx <= threshold, "no phase-wrap visual teleport across 2pi/4pi");
            }
        }
    }

    // 5. Verify 8-mode Polar Radar Toybox hit-test, actor creation, rendering, cap & expiry
    {
        juce::Component dummyEditor;
        ModuleWorkspace workspace;
        ToyDirector dir (dummyEditor, workspace, hub);

        PinkXP::applyTheme (PinkXP::ThemeId::blackPink);
        PinkXP::applySkin (PinkXP::SkinId::pinkXP);

        for (int m = 0; m < 8; ++m)
        {
            TestPolarRadar toyMod (hub);
            toyMod.setBounds (0, 0, 320, 260);
            toyMod.setParamValue ("polar_mode", (double) m);
            toyMod.setParamValue ("polar_folds", 1.0);
            feedMusicalAudio (hub, toyMod, 12);

            const auto content = toyMod.getContentBounds();
            const auto inside  = content.getCentre() + juce::Point<int> (36, -24);
            const auto outside = juce::Point<int> (2, 2);

            ToyHit hit;
            check (! toyMod.toyHitTest (outside, hit), "toyHitTest rejects outside canvas");
            check (toyMod.toyHitTest (inside, hit), "toyHitTest accepts inside canvas");
            check (hit.kind == 1 + m, "toyHitTest kind matches active visual mode");

            toyMod.toyState = std::make_unique<ModuleToyState> (toyMod, dir);
            ToyContext ctx;
            ctx.director = &dir;
            ctx.panel    = &toyMod;
            ctx.state    = toyMod.toyState.get();
            ctx.hit      = hit;

            toyMod.toyPoke (hit, ctx);
            check (toyMod.toyState->actors.size() == 1, "toyPoke spawns PolarRadarToyActor");

            // Step 15 frames and render into an image to ensure non-empty vector FX & valid bounds
            juce::Image toyImg (juce::Image::ARGB, 320, 260, true, juce::SoftwareImageType());
            bool boundsOk = true;
            for (int f = 0; f < 15; ++f)
            {
                toyMod.toyState->step (1.0f / 60.0f);
                for (const auto& a : toyMod.toyState->actors)
                {
                    const auto b = a->getBounds();
                    if (! std::isfinite (b.getX()) || ! std::isfinite (b.getY())
                        || ! std::isfinite (b.getWidth()) || ! std::isfinite (b.getHeight()))
                        boundsOk = false;
                }
            }
            check (boundsOk, "Toybox actor bounds strictly finite");
            {
                juce::Graphics tg (toyImg);
                toyMod.toyState->paint (tg);
            }
            int nonZeroPx = 0;
            for (int y = 0; y < toyImg.getHeight(); ++y)
                for (int x = 0; x < toyImg.getWidth(); ++x)
                    if (toyImg.getPixelAt (x, y).getAlpha() > 12)
                        ++nonZeroPx;
            check (nonZeroPx > 25, "Toybox actor paints visible fluorescent vector graphics");

            // Step past ttl to verify clean self-expiry (zero leaked actors)
            for (int f = 0; f < 150; ++f)
                toyMod.toyState->step (1.0f / 60.0f);
            check (toyMod.toyState->actors.empty(), "Toybox actor expires cleanly after ttl");
        }
    }

    // 6. Verify Shibuya Purikura Theme Exclusive: audio reactivity, backdrops, compact/wide/large & CPU fallback
    {
        PinkXP::applySkinVariant (PinkXP::SkinId::purikura, 0);
        PinkXP::applyMatchingSkinPalette();

        TestPolarRadar quietMod (hub);
        TestPolarRadar loudMod (hub);
        quietMod.setBounds (0, 0, 420, 320);
        loudMod.setBounds (0, 0, 420, 320);
        quietMod.setThemeExclusive (true);
        loudMod.setThemeExclusive (true);
        quietMod.setParamValue ("polar_color", 0.0);
        loudMod.setParamValue ("polar_color", 0.0);

        AnalyserHub::FrameSnapshot silentSnap;
        silentSnap.activeMask = (1u << (int) AnalyserHub::Kind::Spectrum)
                              | (1u << (int) AnalyserHub::Kind::Oscilloscope)
                              | (1u << (int) AnalyserHub::Kind::Phase);
        silentSnap.dtSec = 1.0f / 60.0f;
        silentSnap.phase.width = 0.25f;
        silentSnap.phase.correlation = 0.9f;
        for (int f = 0; f < 10; ++f)
        {
            silentSnap.tickCount = (juce::uint64) (f + 1);
            silentSnap.timeSec = (double) (f + 1) / 60.0;
            quietMod.feedFrame (silentSnap);
        }
        feedMusicalAudio (hub, loudMod, 80);

        for (auto bd : { PinkXP::BackdropMode::normal, PinkXP::BackdropMode::transparent, PinkXP::BackdropMode::greenScreen })
        {
            PinkXP::applyBackdropMode (bd);
            for (auto sz : { juce::Point<int> (128, 85), juce::Point<int> (420, 320), juce::Point<int> (640, 360) })
            {
                loudMod.setBounds (0, 0, sz.x, sz.y);
                loudMod.forceBuildGlSnapshot();
                verifyVertexStream (loudMod.getGlSnapshot(), "Purikura Polar Radar exclusive GL stream");
            }
        }

        PinkXP::applyBackdropMode (PinkXP::BackdropMode::normal);
        loudMod.setBounds (0, 0, 420, 320);
        quietMod.forceBuildGlSnapshot();
        loudMod.forceBuildGlSnapshot();
        const auto qVs = quietMod.getGlSnapshot();
        const auto lVs = loudMod.getGlSnapshot();
        check (qVs != nullptr && lVs != nullptr, "Purikura Polar Radar quiet/loud snapshots valid");
        if (qVs != nullptr && lVs != nullptr)
        {
            const auto qImg = rasterizeGlStream (*qVs);
            const auto lImg = rasterizeGlStream (*lVs);
            int changed = 0;
            for (int y = 4; y < lImg.getHeight() - 4; y += 2)
                for (int x = 4; x < lImg.getWidth() - 4; x += 2)
                    if (qImg.getPixelAt (x, y) != lImg.getPixelAt (x, y))
                        ++changed;
            check (changed >= 120, "Purikura Polar Radar must visibly react to live audio");
        }

        juce::Image cpuImg (juce::Image::ARGB, 420, 320, true, juce::SoftwareImageType());
        juce::Graphics cg (cpuImg);
        loudMod.renderCpu (cg, loudMod.getContentBounds());
    }

    // 7. Verify ALL 18 Theme Exclusive Polar Radar scenes:
    //    - finite & strictly clipped across Normal / Transparent / GreenScreen and compact / std / wide sizes
    //    - unmistakable audio reactivity AND true 360-deg azimuthal coverage (all 8 octants around center!)
    //    - visually distinct across all 18 themes (no accidental duplicates)
    //    - 100% GL / CPU rendering parity
    {
        struct ExclusiveStyleDef
        {
            int            index;
            PinkXP::SkinId skin;
            int            variant;
            const char*    name;
        };
        static constexpr ExclusiveStyleDef kExclusive18[18] = {
            {  0, PinkXP::SkinId::pixelClassic, 0, "00 Pixel Classic" },
            {  1, PinkXP::SkinId::pinkXP,       0, "01 Classic Desktop" },
            {  2, PinkXP::SkinId::pinkXP,       1, "02 Luna Desktop" },
            {  3, PinkXP::SkinId::chrome,       0, "03 Mirror Silver" },
            {  4, PinkXP::SkinId::chrome,       1, "04 Liquid Mercury" },
            {  5, PinkXP::SkinId::modern,       0, "05 Paper White" },
            {  6, PinkXP::SkinId::glass,        0, "06 Liquid Glass" },
            {  7, PinkXP::SkinId::neon,         0, "07 Neon Cyber" },
            {  8, PinkXP::SkinId::crt,          0, "08 CRT Terminal" },
            {  9, PinkXP::SkinId::blueberryMD,  0, "09 Blueberry MD" },
            { 10, PinkXP::SkinId::midnightVCD,  0, "10 Midnight VCD" },
            { 11, PinkXP::SkinId::dolphinDeck,  0, "11 Dolphin Deck" },
            { 12, PinkXP::SkinId::purikura,     0, "12 Shibuya Purikura" },
            { 13, PinkXP::SkinId::basementRave, 0, "13 B1 Rave" },
            { 14, PinkXP::SkinId::flipPhone,    0, "14 Flip Phone" },
            { 15, PinkXP::SkinId::airPop,       0, "15 Air Pop" },
            { 16, PinkXP::SkinId::miniDV,       0, "16 Mini DV" },
            { 17, PinkXP::SkinId::redline,      0, "17 Redline 02" }
        };

        AnalyserHub quietHub;
        quietHub.prepare (48000.0, 800);
        TestPolarRadar quietMod (quietHub);
        TestPolarRadar loudMod (hub);
        quietMod.setBounds (0, 0, 260, 220);
        loudMod.setBounds (0, 0, 260, 220);
        quietMod.setThemeExclusive (true);
        loudMod.setThemeExclusive (true);
        quietMod.setParamValue ("polar_color", 0.0);
        loudMod.setParamValue ("polar_color", 0.0);
        quietMod.setParamValue ("polar_reticle", 1.0);
        loudMod.setParamValue ("polar_reticle", 1.0);
        quietMod.setParamValue ("polar_bars", 2.0);
        loudMod.setParamValue ("polar_bars", 2.0);

        AnalyserHub::FrameSnapshot silentSnap;
        silentSnap.activeMask = (1u << (int) AnalyserHub::Kind::Spectrum)
                              | (1u << (int) AnalyserHub::Kind::Oscilloscope)
                              | (1u << (int) AnalyserHub::Kind::Phase);
        silentSnap.dtSec = 1.0f / 60.0f;
        silentSnap.phase.width = 0.20f;
        silentSnap.phase.correlation = 0.90f;
        for (int f = 0; f < 10; ++f)
        {
            silentSnap.tickCount = (juce::uint64) (f + 1);
            silentSnap.timeSec = (double) (f + 1) / 60.0;
            quietMod.feedFrame (silentSnap);
        }
        feedMusicalAudio (hub, loudMod, 84);

        constexpr int kThumbW = 32, kThumbH = 24;
        std::array<std::vector<float>, 18> thumbs;

        for (int idx = 0; idx < 18; ++idx)
        {
            const auto& def = kExclusive18[idx];
            PinkXP::applySkinVariant (def.skin, def.variant);
            PinkXP::applyMatchingSkinPalette();
            check (y2k::exclusive::index() == def.index, "exclusive style index matches canonical order");

            // Backdrops & aspect ratios
            for (auto bd : { PinkXP::BackdropMode::normal, PinkXP::BackdropMode::transparent, PinkXP::BackdropMode::greenScreen })
            {
                PinkXP::applyBackdropMode (bd);
                for (auto sz : { juce::Point<int> (128, 85), juce::Point<int> (260, 220), juce::Point<int> (520, 260) })
                {
                    loudMod.setBounds (0, 0, sz.x, sz.y);
                    loudMod.forceBuildGlSnapshot();
                    verifyVertexStream (loudMod.getGlSnapshot(), def.name);
                }
            }

            // Audio reactivity & true 360-deg azimuthal sound ring coverage
            PinkXP::applyBackdropMode (PinkXP::BackdropMode::normal);
            quietMod.setBounds (0, 0, 260, 220);
            loudMod.setBounds (0, 0, 260, 220);
            quietMod.forceBuildGlSnapshot();
            loudMod.forceBuildGlSnapshot();
            const auto qVs = quietMod.getGlSnapshot();
            const auto lVs = loudMod.getGlSnapshot();
            check (qVs != nullptr && lVs != nullptr, "18-exclusive quiet/loud snapshots valid");
            if (qVs == nullptr || lVs == nullptr)
                continue;

            const auto qImg = rasterizeGlStream (*qVs);
            const auto lImg = rasterizeGlStream (*lVs);
            const int w = lImg.getWidth();
            const int h = lImg.getHeight();
            const float cx = (float) w * 0.5f;
            const float cy = (float) h * 0.5f;
            const float minDim = (float) juce::jmin (w, h);

            int totalChanged = 0;
            int ringChanged = 0;
            double ringDistSum = 0.0;
            int octantChanged[8] = { 0, 0, 0, 0, 0, 0, 0, 0 };

            for (int y = 2; y < h - 2; ++y)
            {
                for (int x = 2; x < w - 2; ++x)
                {
                    const auto c0 = qImg.getPixelAt (x, y);
                    const auto c1 = lImg.getPixelAt (x, y);
                    const int diff = std::abs ((int) c0.getRed() - (int) c1.getRed())
                                   + std::abs ((int) c0.getGreen() - (int) c1.getGreen())
                                   + std::abs ((int) c0.getBlue() - (int) c1.getBlue());
                    if (diff > 12)
                    {
                        ++totalChanged;
                        const float dx = ((float) x + 0.5f) - cx;
                        const float dy = ((float) y + 0.5f) - cy;
                        const float dist = std::hypot (dx, dy);
                        if (dist >= minDim * 0.08f && dist <= minDim * 0.48f)
                        {
                            const float ang = std::atan2 (dy, dx) + juce::MathConstants<float>::pi;
                            const int oct = juce::jlimit (0, 7, (int) (ang / (juce::MathConstants<float>::twoPi / 8.0f)));
                            ++octantChanged[oct];
                            ringDistSum += (double) dist;
                            ++ringChanged;
                        }
                    }
                }
            }

            int minOctant = octantChanged[0];
            for (int o = 1; o < 8; ++o)
                minOctant = juce::jmin (minOctant, octantChanged[o]);
            const double meanRingR = (ringChanged > 0) ? (ringDistSum / (double) ringChanged) : 0.0;

            if (totalChanged < 220 || minOctant < 16
                || meanRingR < (double) minDim * 0.14 || meanRingR > (double) minDim * 0.44)
            {
                std::printf ("Exclusive polar ring check [%s]: total=%d ring=%d minOct=%d meanR=%.1f (minDim=%.0f)\n",
                             def.name, totalChanged, ringChanged, minOctant, meanRingR, minDim);
            }
            check (totalChanged >= 220, "exclusive polar radar reacts strongly to live audio");
            check (minOctant >= 16, "exclusive polar radar covers all 8 azimuthal octants (true 360-deg ring)");
            check (meanRingR >= (double) minDim * 0.14 && meanRingR <= (double) minDim * 0.44,
                   "exclusive polar radar audio motion forms a true centered ring");

            // GL / CPU fallback parity check
            juce::Image cpuImg (juce::Image::ARGB, 260, 220, true, juce::SoftwareImageType());
            {
                juce::Graphics cg (cpuImg);
                loudMod.renderCpu (cg, loudMod.getContentBounds());
            }
            double cpuGlDiffSum = 0.0;
            int cpuSamples = 0;
            const auto cb = lVs->canvasLocal;
            for (int y = 4; y < h - 4; y += 2)
            {
                for (int x = 4; x < w - 4; x += 2)
                {
                    const auto glC  = lImg.getPixelAt (x, y);
                    const auto cpuC = cpuImg.getPixelAt (cb.getX() + x, cb.getY() + y);
                    cpuGlDiffSum += (std::abs ((int) glC.getRed()   - (int) cpuC.getRed())
                                   + std::abs ((int) glC.getGreen() - (int) cpuC.getGreen())
                                   + std::abs ((int) glC.getBlue()  - (int) cpuC.getBlue())) / (3.0 * 255.0);
                    ++cpuSamples;
                }
            }
            const double cpuGlMad = (cpuSamples > 0) ? (cpuGlDiffSum / (double) cpuSamples) : 1.0;
            if (cpuGlMad >= 0.18)
                std::printf ("Exclusive GL/CPU parity [%s]: mad=%.4f\n", def.name, cpuGlMad);
            check (cpuGlMad < 0.18, "exclusive polar radar preserves GL/CPU rendering parity");

            // Store 32x24 thumbnail for cross-theme distinctness check
            auto& th = thumbs[(size_t) idx];
            th.resize ((size_t) (kThumbW * kThumbH * 3), 0.0f);
            for (int ty = 0; ty < kThumbH; ++ty)
            {
                const int sy = juce::jlimit (0, h - 1, (ty * h) / kThumbH);
                for (int tx = 0; tx < kThumbW; ++tx)
                {
                    const int sx = juce::jlimit (0, w - 1, (tx * w) / kThumbW);
                    const auto c = lImg.getPixelAt (sx, sy);
                    const size_t base = (size_t) ((ty * kThumbW + tx) * 3);
                    th[base + 0] = c.getFloatRed();
                    th[base + 1] = c.getFloatGreen();
                    th[base + 2] = c.getFloatBlue();
                }
            }
        }

        for (int i = 0; i < 18; ++i)
        {
            for (int j = i + 1; j < 18; ++j)
            {
                const auto& a = thumbs[(size_t) i];
                const auto& b = thumbs[(size_t) j];
                double sum = 0.0;
                for (size_t k = 0; k < a.size(); ++k)
                    sum += std::abs ((double) a[k] - (double) b[k]);
                const double mad = a.empty() ? 0.0 : (sum / (double) a.size());
                if (mad <= 0.015)
                    std::printf ("Distinctness collision: %s vs %s (mad=%.5f)\n",
                                 kExclusive18[i].name, kExclusive18[j].name, mad);
                check (mad > 0.015, "all 18 exclusive polar radar themes render visually distinct scenes");
            }
        }
        PinkXP::applyBackdropMode (PinkXP::BackdropMode::normal);
    }
}

void renderExclusive18ContactSheet (const juce::File& outFile)
{
    struct Slot
    {
        PinkXP::SkinId skin;
        int            variant;
        const char*    label;
    };
    static constexpr Slot kSlots[18] = {
        { PinkXP::SkinId::pixelClassic, 0, "00 Pixel Classic" },
        { PinkXP::SkinId::pinkXP,       0, "01 Classic Desktop" },
        { PinkXP::SkinId::pinkXP,       1, "02 Luna Desktop" },
        { PinkXP::SkinId::chrome,       0, "03 Mirror Silver" },
        { PinkXP::SkinId::chrome,       1, "04 Liquid Mercury" },
        { PinkXP::SkinId::modern,       0, "05 Paper White" },
        { PinkXP::SkinId::glass,        0, "06 Liquid Glass" },
        { PinkXP::SkinId::neon,         0, "07 Neon Cyber" },
        { PinkXP::SkinId::crt,          0, "08 CRT Terminal" },
        { PinkXP::SkinId::blueberryMD,  0, "09 Blueberry MD" },
        { PinkXP::SkinId::midnightVCD,  0, "10 Midnight VCD" },
        { PinkXP::SkinId::dolphinDeck,  0, "11 Dolphin Deck" },
        { PinkXP::SkinId::purikura,     0, "12 Shibuya Purikura" },
        { PinkXP::SkinId::basementRave, 0, "13 B1 Rave" },
        { PinkXP::SkinId::flipPhone,    0, "14 Flip Phone" },
        { PinkXP::SkinId::airPop,       0, "15 Air Pop" },
        { PinkXP::SkinId::miniDV,       0, "16 Mini DV" },
        { PinkXP::SkinId::redline,      0, "17 Redline 02" }
    };

    constexpr int cols    = 6;
    constexpr int rows    = 3;
    constexpr int cellW   = 320;
    constexpr int cellH   = 250;
    constexpr int pad     = 12;
    constexpr int headerH = 34;
    constexpr int lblH    = 22;
    const int sheetW = pad + cols * (cellW + pad);
    const int sheetH = headerH + pad + rows * (cellH + lblH + pad);

    juce::Image sheet (juce::Image::ARGB, sheetW, sheetH, true, juce::SoftwareImageType());
    juce::Graphics sg (sheet);
    sg.fillAll (juce::Colour (0xFF13151Cu));

    sg.setColour (juce::Colour (0xFFF4F6FCu));
    sg.setFont (juce::FontOptions (16.0f, juce::Font::bold));
    sg.drawText ("Polar Radar -- All 18 Theme Exclusive 360-deg Sound Rings (GL 2x SSAA, Live Audio)",
                 pad, 6, sheetW - pad * 2, headerH - 8, juce::Justification::centredLeft);

    AnalyserHub hub;
    hub.prepare (48000.0, 800);
    TestPolarRadar mod (hub);
    mod.setBounds (0, 0, cellW + 8, cellH + 28);
    mod.setThemeExclusive (true);
    mod.setParamValue ("polar_color", 0.0);
    mod.setParamValue ("polar_reticle", 1.0);
    mod.setParamValue ("polar_glitch", 1.0);
    mod.setParamValue ("polar_bars", 2.0);
    feedMusicalAudio (hub, mod, 84);

    PinkXP::applyBackdropMode (PinkXP::BackdropMode::normal);

    for (int i = 0; i < 18; ++i)
    {
        const int col = i % cols;
        const int row = i / cols;
        const int x = pad + col * (cellW + pad);
        const int y = headerH + pad + row * (cellH + lblH + pad);

        PinkXP::applySkinVariant (kSlots[i].skin, kSlots[i].variant);
        PinkXP::applyMatchingSkinPalette();
        mod.forceBuildGlSnapshot();

        sg.setColour (i == 12 ? juce::Colour (0xFFFF9BD2u) : juce::Colour (0xFFDCE4F5u));
        sg.setFont (juce::FontOptions (12.0f, juce::Font::bold));
        sg.drawText (kSlots[i].label, x, y, cellW, lblH - 2, juce::Justification::centredLeft);

        if (auto vs = mod.getGlSnapshot())
        {
            auto glImg = rasterizeGlStream (*vs);
            {
                juce::Graphics og (glImg);
                PinkXP::Craft::drawCanvasFinishOverlay (og, glImg.getBounds());
                mod.renderOverlay (og, glImg.getBounds());
            }
            sg.drawImage (glImg, x, y + lblH, cellW, cellH, 0, 0, glImg.getWidth(), glImg.getHeight());
            sg.setColour (juce::Colour (0x38FFFFFFu));
            sg.drawRect (x, y + lblH, cellW, cellH, 1);
        }
    }

    savePng (sheet, outFile);
}

void renderPurikuraShowcase (const juce::File& outFile)
{
    AnalyserHub hub;
    hub.prepare (48000.0, 800);

    constexpr int pad    = 14;
    constexpr int labelH = 22;
    constexpr int heroW  = 480, heroH = 420;
    constexpr int wideW  = 520, wideH = 280;
    constexpr int subW   = 252, subH  = 180;
    const int sheetW = pad + heroW + pad + wideW + pad;
    const int sheetH = pad + labelH + juce::jmax (heroH, wideH + pad + labelH + subH) + pad;

    juce::Image sheet (juce::Image::ARGB, sheetW, sheetH, true, juce::SoftwareImageType());
    juce::Graphics sg (sheet);
    sg.fillAll (juce::Colour (0xff17131d));

    PinkXP::applyBackdropMode (PinkXP::BackdropMode::normal);
    PinkXP::applySkinVariant (PinkXP::SkinId::purikura, 0);
    PinkXP::applyMatchingSkinPalette();

    auto drawGlTile = [&] (TestPolarRadar& mod, int x, int y, int w, int h, const char* title)
    {
        mod.setBounds (0, 0, w + 8, h + 28);
        mod.forceBuildGlSnapshot();

        sg.setColour (juce::Colour (0xffffeaf4));
        sg.setFont (juce::FontOptions (12.5f, juce::Font::bold));
        sg.drawText (title, x, y, w, labelH - 2, juce::Justification::centredLeft);

        if (auto vs = mod.getGlSnapshot())
        {
            auto glImg = rasterizeGlStream (*vs);
            {
                juce::Graphics og (glImg);
                PinkXP::Craft::drawCanvasFinishOverlay (og, glImg.getBounds());
                mod.renderOverlay (og, glImg.getBounds());
            }
            sg.drawImage (glImg, x, y + labelH, w, h, 0, 0, glImg.getWidth(), glImg.getHeight());
        }
    };

    // 1. Left Large Hero Close-Up (480x420)
    TestPolarRadar heroMod (hub);
    heroMod.setThemeExclusive (true);
    heroMod.setParamValue ("polar_color", 0.0);
    heroMod.setParamValue ("polar_reticle", 1.0);
    heroMod.setParamValue ("polar_bars", 2.0);
    feedMusicalAudio (hub, heroMod, 84);
    drawGlTile (heroMod, pad, pad, heroW, heroH, "Shibuya Purikura Polar Radar -- Hero Close-Up (GL 2x SSAA)");

    // 2. Top-Right Wide Aspect Layout (520x280)
    const int rightX = pad + heroW + pad;
    drawGlTile (heroMod, rightX, pad, wideW, wideH, "Wide Aspect Ratio Layout (GL 2x SSAA)");

    // 3. Bottom-Right Left Tile: Compact Size (252x180)
    const int botY = pad + labelH + wideH + pad;
    drawGlTile (heroMod, rightX, botY, subW, subH, "Compact Module Size (GL)");

    // 4. Bottom-Right Right Tile: CPU Fallback Parity (252x180)
    {
        const int cpuX = rightX + subW + (wideW - subW * 2);
        heroMod.setBounds (0, 0, subW + 8, subH + 28);
        sg.setColour (juce::Colour (0xffffeaf4));
        sg.setFont (juce::FontOptions (12.5f, juce::Font::bold));
        sg.drawText ("CPU Fallback Parity", cpuX, botY, subW, labelH - 2, juce::Justification::centredLeft);

        juce::Image cpuImg (juce::Image::ARGB, subW + 8, subH + 28, true, juce::SoftwareImageType());
        juce::Graphics cg (cpuImg);
        heroMod.renderCpu (cg, heroMod.getContentBounds());
        const auto cb = heroMod.getContentBounds();
        sg.drawImage (cpuImg, cpuX, botY + labelH, subW, subH,
                      cb.getX(), cb.getY(), cb.getWidth(), cb.getHeight());
    }

    savePng (sheet, outFile);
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

void renderToyboxShowcase (const juce::File& outFile)
{
    static constexpr const char* kModeNames[8] = {
        "0:Orbital Ring + Toy", "1:Sonic Sonar + Toy", "2:Wireframe 3D + Toy", "3:Polar Wave + Toy",
        "4:Lissajous Rose + Toy", "5:Vortex Tunnel + Toy", "6:Gravity Nebula + Toy", "7:Prism Kaleido + Toy"
    };

    constexpr int cellW = 280, cellH = 220, pad = 10, lblH = 22;
    const int sheetW = pad + 4 * (cellW + pad);
    const int sheetH = pad + 2 * (cellH + lblH + pad);
    juce::Image sheet (juce::Image::ARGB, sheetW, sheetH, true, juce::SoftwareImageType());
    juce::Graphics sg (sheet);
    sg.fillAll (juce::Colour (0xFF14151Au));

    AnalyserHub hub;
    hub.prepare (48000.0, 800);
    juce::Component dummyEditor;
    ModuleWorkspace workspace;
    ToyDirector dir (dummyEditor, workspace, hub);

    PinkXP::applyTheme (PinkXP::ThemeId::blackPink);
    PinkXP::applySkin (PinkXP::SkinId::neon);
    PinkXP::applyBackdropMode (PinkXP::BackdropMode::normal);

    for (int m = 0; m < 8; ++m)
    {
        const int col = m % 4, row = m / 4;
        const int x = pad + col * (cellW + pad);
        const int y = pad + row * (cellH + lblH + pad);

        TestPolarRadar mod (hub);
        mod.setBounds (0, 0, cellW + 8, cellH + 28);
        mod.setParamValue ("polar_mode", (double) m);
        mod.setParamValue ("polar_color", 0.0);
        mod.setParamValue ("polar_reticle", 1.0);
        mod.setParamValue ("polar_bars", 2.0);
        mod.setParamValue ("polar_folds", 1.0);
        feedMusicalAudio (hub, mod, 55);

        const auto canvas = mod.getContentBounds().reduced (4);
        const auto clickPos = canvas.getCentre() + juce::Point<int> (48, -28);
        ToyHit hit;
        mod.toyHitTest (clickPos, hit);
        mod.toyState = std::make_unique<ModuleToyState> (mod, dir);
        ToyContext ctx;
        ctx.director = &dir;
        ctx.panel    = &mod;
        ctx.state    = mod.toyState.get();
        ctx.hit      = hit;
        mod.toyPoke (hit, ctx);
        for (int f = 0; f < 16; ++f)
            mod.toyState->step (1.0f / 60.0f);

        mod.forceBuildGlSnapshot();

        sg.setColour (juce::Colour (0xFFF2F4FAu));
        sg.setFont (juce::FontOptions (11.5f, juce::Font::bold));
        sg.drawText (kModeNames[m], x, y, cellW, lblH, juce::Justification::centredLeft);

        if (auto vs = mod.getGlSnapshot())
        {
            auto glImg = rasterizeGlStream (*vs);
            {
                juce::Graphics og (glImg);
                PinkXP::Craft::drawCanvasFinishOverlay (og, glImg.getBounds());
                mod.renderOverlay (og, glImg.getBounds());
                og.addTransform (juce::AffineTransform::translation ((float) -vs->canvasLocal.getX(),
                                                                     (float) -vs->canvasLocal.getY()));
                mod.toyState->paint (og);
            }
            sg.drawImage (glImg, x, y + lblH, cellW, cellH, 0, 0, glImg.getWidth(), glImg.getHeight());
        }
    }
    savePng (sheet, outFile);
}
}

int main (int argc, char** argv)
{
    y2k::test::ScopedTestGui initialise;
    PinkXP::ThemeLibrary::instance().setLibraryFile (
        juce::File::getCurrentWorkingDirectory().getChildFile ("polar-radar-test.themeLibrary.xml"));

    if (argc >= 3 && std::strcmp (argv[1], "--render-preview") == 0)
    {
        const juce::File dir (argv[2]);
        render8x6Matrix (dir.getChildFile ("polar_8x6_dark.png"),  PinkXP::ThemeId::blackPink, "Polar Radar: 8 Modes x 6 Skins (Dark Theme: BlackPink)");
        render8x6Matrix (dir.getChildFile ("polar_8x6_light.png"), PinkXP::ThemeId::bubblegum, "Polar Radar: 8 Modes x 6 Skins (Light Theme: Bubblegum)");
        renderThemeShowcase (dir.getChildFile ("polar_themes.png"));
        renderToyboxShowcase (dir.getChildFile ("polar_toybox.png"));
        return 0;
    }
    if (argc >= 3 && std::strcmp (argv[1], "--render-purikura") == 0)
    {
        renderPurikuraShowcase (juce::File (argv[2]));
        return 0;
    }
    if (argc >= 3 && std::strcmp (argv[1], "--render-exclusive-18") == 0)
    {
        renderExclusive18ContactSheet (juce::File (argv[2]));
        return 0;
    }

    testMeshAndScatterParity();
    runUnitTests();
    PinkXP::applyBackdropMode (PinkXP::BackdropMode::normal);
    std::printf (failures == 0 ? "ALL_OK\n" : "FAILED: %d checks\n", failures);
    return failures == 0 ? 0 : 1;
}
