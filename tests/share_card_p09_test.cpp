// ============================================================================
// tests/share_card_p09_test.cpp
//   P09 "3-Second Desk Share Card" Hermetic Automated Regression Suite +
//   5-PNG Visual Verification Generator (--dump-p09-screenshots <dir>).
//
//   Coverage:
//     T1: ShareCardRenderer pure-CPU composition across all 3 aspect ratios
//         (Current / 16:9 1920x1080 / 3:4 1440x1920), Transparent & Green Screen
//         backing compositing, non-blank pixels, zero WS #ID / share-code leakage.
//     T2: ClipboardImage pure-memory CF_DIB (v3 BITMAPINFOHEADER, bottom-up BGRX,
//         alpha-composited opaque) + PNG serialization & hermetic OS guard.
//     T3: ShareCardContent dialog layout across ZH/EN x 100%/150% DPI, strictly
//         2 bottom action buttons, ratio switching, and UAF-safe Esc close.
//     T4: Live PluginEditor wiring: Ctrl+Shift+S shortcut, TextEditor focus guard,
//         PresetAccordionPopup utility entry, --test-share-card CLI parser, and
//         zero theme/skin/backdrop/chrome/layout mutation on open/close.
//     T5: Complete P09 zh-CN.lang i18n translation coverage.
// ============================================================================

#include <JuceHeader.h>

#include "PluginEditor.h"
#include "PluginProcessor.h"
#include "source/i18n/Localisation.h"
#include "source/standalone/TaskbarBackdropIntegration.h"
#include "source/ui/ClipboardImage.h"
#include "source/ui/ModuleWorkspace.h"
#include "source/ui/PinkXPStyle.h"
#include "source/ui/ShareCardDialog.h"
#include "source/ui/ShareCardRenderer.h"
#include "source/ui/modules/TrackCardModule.h"

#include <cmath>
#include <cstdint>
#include <iostream>
#include <memory>
#include <string>
#include <vector>

namespace
{

int gFailures = 0;

void check (bool cond, const juce::String& name, const juce::String& detail = {})
{
    if (cond)
    {
        std::cout << "[PASS] " << name << "\n";
        return;
    }
    ++gFailures;
    std::cerr << "[FAIL] " << name;
    if (detail.isNotEmpty())
        std::cerr << " :: " << detail;
    std::cerr << "\n";
}

struct ScopedStandaloneWrapper
{
    ScopedStandaloneWrapper()  { juce::AudioProcessor::setTypeOfNextNewPlugin (juce::AudioProcessor::wrapperType_Standalone); }
    ~ScopedStandaloneWrapper() { juce::AudioProcessor::setTypeOfNextNewPlugin (juce::AudioProcessor::wrapperType_Undefined); }
};

void loadFreshLanguageAndTypeface (const char* langCode)
{
    y2k::i18n::setLanguage (langCode);
    PinkXP::applySkin (PinkXP::SkinId::pinkXP);
    PinkXP::applyTheme (PinkXP::ThemeId::blackPink);
    PinkXP::applyBackdropMode (PinkXP::BackdropMode::normal);
    PinkXP::initCustomTypeface (PinkXP::loadActiveTypeface());
}

void pushSyntheticMusicalAudio (Y2KmeterAudioProcessor& proc)
{
    constexpr double kSr = 48000.0;
    constexpr int kBlock = 512;
    proc.prepareToPlay (kSr, kBlock);

    juce::AudioBuffer<float> buf (2, kBlock);
    juce::MidiBuffer midi;
    double p1 = 0.0, p2 = 0.0, p3 = 0.0, p4 = 0.0;
    double simSec = 0.0;
    for (int blk = 0; blk < 72; ++blk)
    {
        auto* l = buf.getWritePointer (0);
        auto* r = buf.getWritePointer (1);
        const float env = 0.65f + 0.35f * std::sin ((float) blk * 0.25f);
        for (int i = 0; i < kBlock; ++i)
        {
            const float s1 = env * 0.34f * std::sin ((float) p1);
            const float s2 = env * 0.20f * std::sin ((float) p2);
            const float s3 = env * 0.14f * std::sin ((float) p3);
            const float s4 = env * 0.08f * std::sin ((float) p4);
            l[i] = s1 + s2 + s3 + s4;
            r[i] = s1 * 0.90f - s2 * 0.55f + s3 * 1.05f - s4 * 0.80f;
            p1 += 2.0 * juce::MathConstants<double>::pi * 165.0  / kSr;
            p2 += 2.0 * juce::MathConstants<double>::pi * 440.0  / kSr;
            p3 += 2.0 * juce::MathConstants<double>::pi * 1320.0 / kSr;
            p4 += 2.0 * juce::MathConstants<double>::pi * 3520.0 / kSr;
        }
        proc.processBlock (buf, midi);
        simSec += (double) kBlock / kSr;
        if ((blk % 2) == 1)
            proc.getAnalyserHub().dispatchFrameNow (simSec);
    }
    proc.getAnalyserHub().dispatchFrameNow (simSec + 0.02);
}

int countDistinctPixels (const juce::Image& img)
{
    if (! img.isValid()) return 0;
    int diff = 0;
    const auto ref = img.getPixelAt (4, 4);
    for (int y = 0; y < img.getHeight(); y += 4)
        for (int x = 0; x < img.getWidth(); x += 4)
            if (img.getPixelAt (x, y) != ref)
                ++diff;
    return diff;
}

bool savePng (const juce::Image& img, const juce::File& file)
{
    file.getParentDirectory().createDirectory();
    if (file.existsAsFile())
        file.deleteFile();
    juce::FileOutputStream out (file);
    if (! out.openedOk())
        return false;
    juce::PNGImageFormat png;
    return png.writeImageToStream (img, out);
}

juce::Image captureEditorLive (Y2KmeterAudioProcessor& proc,
                               Y2KmeterAudioProcessorEditor& ed,
                               int w, int h)
{
    ed.setBounds (-20000, -20000, w, h);
    ed.addToDesktop (juce::ComponentPeer::windowIsTemporary);
    ed.setVisible (true);
   #if JUCE_WINDOWS
    if (auto* peer = ed.getPeer())
        if (peer->getAvailableRenderingEngines().size() > 1)
            peer->setCurrentRenderingEngine (0);
   #endif
    ed.resized();

    pushSyntheticMusicalAudio (proc);

    juce::Image img (juce::Image::ARGB, w, h, true, juce::SoftwareImageType {});
    {
        juce::Graphics g (img);
        ed.paintEntireComponent (g, true);
    }

    ed.setVisible (false);
    ed.removeFromDesktop();
    return img;
}

uint32_t readLe32 (const std::vector<uint8_t>& buf, size_t off)
{
    return static_cast<uint32_t> (buf[off])
         | (static_cast<uint32_t> (buf[off + 1]) << 8)
         | (static_cast<uint32_t> (buf[off + 2]) << 16)
         | (static_cast<uint32_t> (buf[off + 3]) << 24);
}

uint16_t readLe16 (const std::vector<uint8_t>& buf, size_t off)
{
    return static_cast<uint16_t> (buf[off])
         | (static_cast<uint16_t> (buf[off + 1]) << 8);
}

// ============================================================================
// T1: Pure-CPU ShareCardRenderer (All 3 Aspect Ratios + Transparent & Green Screen)
// ============================================================================
void testShareCardRendererAllRatiosAndBackdrops()
{
    using namespace y2k::sharecard;
    loadFreshLanguageAndTypeface ("en");

    // Synthetic vibrant 1120x680 workspace capture (pure SoftwareImageType)
    juce::Image fakeWs (juce::Image::ARGB, 1120, 680, true, juce::SoftwareImageType {});
    {
        juce::Graphics g (fakeWs);
        g.fillAll (juce::Colour (0xff140c18));
        g.setColour (juce::Colour (0xffec4d85));
        g.fillRect (40, 40, 480, 260);
        g.setColour (juce::Colour (0xff4ef0ff));
        g.fillRect (560, 40, 520, 260);
        g.setColour (juce::Colour (0xff3cae58));
        g.fillRect (40, 340, 1040, 280);
    }

    auto meta = ShareCardMetadata::fromCurrentStyle();

    // T1.1 Current ratio
    const auto rCur = renderShareCard (fakeWs, AspectRatio::current, meta);
    check (rCur.image.isValid()
           && rCur.image.getWidth() >= 640 && rCur.image.getHeight() >= 420
           && (rCur.image.getWidth() % 2 == 0) && (rCur.image.getHeight() % 2 == 0)
           && ! rCur.frameBounds.isEmpty()
           && ! rCur.specBarBounds.isEmpty()
           && ! rCur.steamBadgeBounds.isEmpty()
           && ! rCur.frameBounds.intersects (rCur.specBarBounds)
           && rCur.leftSpecText == "Y2K METER // FREE & OPEN-SOURCE"
           && ! rCur.leftSpecText.containsIgnoreCase ("WS #")
           && ! rCur.rightSpecText.containsIgnoreCase ("WS #")
           && ! rCur.rightSpecText.containsIgnoreCase ("Y2KT4")
           && countDistinctPixels (rCur.image) > 1000,
           "T1.1 Current ratio ShareCard renders crisp, non-overlapping, zero WS #ID");

    // T1.2 16:9 Landscape (exact 1920x1080)
    const auto r16x9 = renderShareCard (fakeWs, AspectRatio::landscape16x9, meta);
    check (r16x9.image.isValid()
           && r16x9.image.getWidth() == 1920 && r16x9.image.getHeight() == 1080
           && ! r16x9.frameBounds.intersects (r16x9.specBarBounds)
           && r16x9.specBarBounds.contains (r16x9.steamBadgeBounds)
           && countDistinctPixels (r16x9.image) > 2000,
           "T1.2 16:9 Landscape ShareCard outputs exact 1920x1080 with crisp STEAM badge");

    // T1.3 3:4 Portrait (exact 1440x1920, tight side margins, active module roster)
    meta.activeModuleNames = { "Track Card", "Spectrum", "Oscilloscope", "Polar Radar", "Loudness" };
    const auto r3x4 = renderShareCard (fakeWs, AspectRatio::portrait3x4, meta);
    check (r3x4.image.isValid()
           && r3x4.image.getWidth() == 1440 && r3x4.image.getHeight() == 1920
           && r3x4.frameBounds.getWidth() >= 1340
           && ! r3x4.moduleRosterBounds.isEmpty()
           && ! r3x4.frameBounds.intersects (r3x4.moduleRosterBounds)
           && ! r3x4.moduleRosterBounds.intersects (r3x4.specBarBounds)
           && ! r3x4.frameBounds.intersects (r3x4.specBarBounds)
           && r3x4.specBarBounds.contains (r3x4.steamBadgeBounds)
           && countDistinctPixels (r3x4.image) > 2000,
           "T1.3 3:4 Portrait ShareCard outputs exact 1440x1920 with tight margins & active module rack");

    // T1.4 Transparent backdrop compositing (alpha=0 corners become opaque dark Y2K backing, pink module preserved)
    {
        juce::Image transWs (juce::Image::ARGB, 640, 400, true, juce::SoftwareImageType {});
        {
            juce::Graphics g (transWs);
            g.setColour (juce::Colour (0xffec4d85));
            g.fillRect (220, 120, 200, 160);
        }
        auto tMeta = meta;
        tMeta.sourceBackdrop = PinkXP::BackdropMode::transparent;
        const auto res = renderShareCard (transWs, AspectRatio::landscape16x9, tMeta);
        const auto cornerPx = res.image.getPixelAt (res.frameBounds.getX() + 14, res.frameBounds.getY() + 14);
        const auto centerPx = res.image.getPixelAt (res.frameBounds.getCentreX(), res.frameBounds.getCentreY());
        check (cornerPx.getAlpha() == 255 && cornerPx.getBrightness() < 0.25f
               && centerPx.getRed() > 180 && centerPx.getAlpha() == 255,
               "T1.4 Transparent capture composites cleanly onto opaque Y2K showcase backing");
    }

    // T1.5 Green Screen (#00FF00) chroma-key compositing (zero blinding #00FF00 pixels left inside frame!)
    {
        juce::Image greenWs (juce::Image::ARGB, 640, 400, true, juce::SoftwareImageType {});
        {
            juce::Graphics g (greenWs);
            g.fillAll (juce::Colour (0xff00ff00));
            g.setColour (juce::Colour (0xffec4d85));
            g.fillRect (220, 120, 200, 160);
        }
        auto gMeta = meta;
        gMeta.sourceBackdrop = PinkXP::BackdropMode::greenScreen;
        const auto res = renderShareCard (greenWs, AspectRatio::landscape16x9, gMeta);
        int pureGreenRemaining = 0;
        const auto inner = res.frameBounds.reduced (8);
        for (int y = inner.getY(); y < inner.getBottom(); y += 4)
        {
            for (int x = inner.getX(); x < inner.getRight(); x += 4)
            {
                const auto px = res.image.getPixelAt (x, y);
                if (px.getGreen() >= 242 && px.getRed() <= 16 && px.getBlue() <= 16)
                    ++pureGreenRemaining;
            }
        }
        const auto centerPx = res.image.getPixelAt (res.frameBounds.getCentreX(), res.frameBounds.getCentreY());
        check (pureGreenRemaining == 0 && centerPx.getRed() > 180,
               "T1.5 Green Screen (#00FF00) capture keys cleanly onto Y2K backing while preserving opaque modules",
               "greenLeft=" + juce::String (pureGreenRemaining));
    }

    // T1.6 Default filename format
    const auto fn = makeDefaultShareCardFilename (juce::Time (2026, 11, 11, 20, 30, 45, 0, true));
    check (fn.startsWith ("Y2Kmeter_ShareCard_") && fn.endsWith (".png") && fn.length() == 38,
           "T1.6 Default Share Card filename matches Y2Kmeter_ShareCard_YYYYMMDD_HHMMSS.png", fn);

    // T1.7 Green-Screen 1.15x bilinear upscale ZERO neon-green fringe halo along module border
    {
        juce::Image src (juce::Image::ARGB, 200, 120, true, juce::SoftwareImageType {});
        {
            juce::Graphics g (src);
            g.fillAll (juce::Colour (0xff00ff00));
            // Solid dark-magenta module (g = 12) over pure chroma green (#00FF00)
            g.setColour (juce::Colour (0xffd80c78));
            g.fillRect (40, 20, 120, 80);
        }
        // 1.15x upscale destination over dark mat (g = 10)
        const int dw = 230;
        const int dh = 138;
        juce::Image dst (juce::Image::ARGB, dw, dh, true, juce::SoftwareImageType {});
        {
            juce::Graphics g (dst);
            g.fillAll (juce::Colour (0xff100a14));
        }
        blitImageSoftwareCrisp (dst, { 0, 0, dw, dh }, src, false, /*keyGreenScreen=*/true);

        uint8_t maxGreenBleed = 0;
        for (int y = 0; y < dh; ++y)
        {
            for (int x = 0; x < dw; ++x)
            {
                const auto px = dst.getPixelAt (x, y);
                if (px.getGreen() > maxGreenBleed)
                    maxGreenBleed = px.getGreen();
            }
        }
        const auto midPx = dst.getPixelAt (dw / 2, dh / 2);
        check (maxGreenBleed < 32 && midPx.getRed() > 190 && midPx.getBlue() > 90,
               "T1.7 Green-Screen 1.15x bilinear upscale has ZERO green fringe halo (maxG < 32)",
               "maxG=" + juce::String ((int) maxGreenBleed));
    }

    // T1.8 Light-Theme crisp high-contrast light mat & dark-ink spec bar
    {
        PinkXP::applyTheme (PinkXP::ThemeId::paperGrey);
        auto lightMeta = ShareCardMetadata::fromCurrentStyle();
        lightMeta.activeModuleNames = { "Spectrum", "Oscilloscope" };
        const auto res = renderShareCard (fakeWs, AspectRatio::landscape16x9, lightMeta);
        const auto matPx  = res.image.getPixelAt (18, 18);
        const auto barPx  = res.image.getPixelAt (res.specBarBounds.getCentreX(), res.specBarBounds.getY() + 10);
        int darkInkInBar = 0;
        for (int y = res.specBarBounds.getY() + 6; y < res.specBarBounds.getBottom() - 6; y += 2)
            for (int x = 20; x < 520; x += 2)
                if (res.image.getPixelAt (x, y).getPerceivedBrightness() < 0.25f)
                    ++darkInkInBar;

        check (res.usedLightMat
               && matPx.getPerceivedBrightness() > 0.78f
               && barPx.getPerceivedBrightness() > 0.75f
               && darkInkInBar > 120,
               "T1.8 Light theme exports crisp high-contrast light pixel-grid mat & dark-ink spec bar",
               "matB=" + juce::String (matPx.getPerceivedBrightness(), 2)
                   + " barB=" + juce::String (barPx.getPerceivedBrightness(), 2)
                   + " darkInk=" + juce::String (darkInkInBar));

        // Restore default Black Pink theme
        PinkXP::applyTheme (PinkXP::ThemeId::blackPink);
    }
}

// ============================================================================
// T2: Pure-Memory CF_DIB v3 + PNG Clipboard Serialization (Hermetic, Zero OS Touch)
// ============================================================================
void testClipboardImageSerializersHermetic()
{
    using namespace y2k::clipboard;

    // 4x3 test image:
    //   (0, 0) top-left     = Red   (255, 0, 0, 255)
    //   (1, 0) top-second   = Semi  (200, 100, 50, 128) -> premultiplied over black (~100, 50, 25, 255)
    //   (3, 2) bottom-right = Blue  (0, 0, 255, 255)
    juce::Image img (juce::Image::ARGB, 4, 3, true, juce::SoftwareImageType {});
    {
        juce::Image::BitmapData bd (img, juce::Image::BitmapData::writeOnly);
        for (int y = 0; y < 3; ++y)
            for (int x = 0; x < 4; ++x)
                bd.setPixelColour (x, y, juce::Colours::black);
        bd.setPixelColour (0, 0, juce::Colour::fromRGBA (255, 0, 0, 255));
        bd.setPixelColour (1, 0, juce::Colour::fromRGBA (200, 100, 50, 128));
        bd.setPixelColour (3, 2, juce::Colour::fromRGBA (0, 0, 255, 255));
    }

    std::vector<uint8_t> dib;
    const bool dibOk = encodeOpaqueDibV3 (img, dib);
    const bool hdrOk = dibOk
                    && dib.size() == (40u + 4u * 3u * 4u)
                    && readLe32 (dib, 0)  == 40u   // biSize
                    && readLe32 (dib, 4)  == 4u    // biWidth
                    && readLe32 (dib, 8)  == 3u    // biHeight (positive bottom-up!)
                    && readLe16 (dib, 12) == 1u    // biPlanes
                    && readLe16 (dib, 14) == 32u   // biBitCount
                    && readLe32 (dib, 16) == 0u    // BI_RGB
                    && readLe32 (dib, 20) == 48u;  // biSizeImage
    check (hdrOk, "T2.1 encodeOpaqueDibV3 produces exact 40-byte bottom-up 32bpp BI_RGB BITMAPINFOHEADER");

    // Verify bottom-up BGRX pixel order:
    //   DIB row 0 = image row y=2 -> pixel (3,2) is at offset 40 + (0*4 + 3)*4 = 52 -> B=255, G=0, R=0, X=255
    //   DIB row 2 = image row y=0 -> pixel (0,0) is at offset 40 + (2*4 + 0)*4 = 72 -> B=0, G=0, R=255, X=255
    //   DIB row 2, x=1 (offset 76) -> semi-transparent (200,100,50,128) composited over black with alpha=0xFF
    const bool pxBottomRightBlue = dibOk && dib[52] == 255 && dib[53] == 0 && dib[54] == 0 && dib[55] == 255;
    const bool pxTopLeftRed      = dibOk && dib[72] == 0 && dib[73] == 0 && dib[74] == 255 && dib[75] == 255;
    const bool pxSemiPremul      = dibOk && dib[79] == 255
                                && std::abs ((int) dib[78] - 100) <= 2
                                && std::abs ((int) dib[77] - 50)  <= 2
                                && std::abs ((int) dib[76] - 25)  <= 2;
    check (pxBottomRightBlue && pxTopLeftRed && pxSemiPremul,
           "T2.2 encodeOpaqueDibV3 writes exact bottom-up BGRX rows with opaque 0xFF alpha");

    std::vector<uint8_t> png;
    const bool pngOk = encodePngBytes (img, png);
    const bool pngSig = pngOk && png.size() > 24
                     && png[0] == 0x89u && png[1] == 'P' && png[2] == 'N' && png[3] == 'G';
    juce::Image decoded;
    if (pngSig)
        decoded = juce::ImageFileFormat::loadFrom (png.data(), png.size());
    check (pngSig && decoded.isValid() && decoded.getWidth() == 4 && decoded.getHeight() == 3,
           "T2.3 encodePngBytes produces valid decodable PNG matching exact dimensions");

    check (! copyImageToSystemClipboard (img, /*allowOsClipboardMutation=*/false),
           "T2.4 copyImageToSystemClipboard strictly respects allowOsClipboardMutation=false (hermetic)");

    // T2.5 Odd-width (641x421) DIB stride & PNG round-trip safety
    {
        constexpr int ow = 641;
        constexpr int oh = 421;
        juce::Image oddImg (juce::Image::ARGB, ow, oh, true, juce::SoftwareImageType {});
        {
            juce::Image::BitmapData bd (oddImg, juce::Image::BitmapData::writeOnly);
            for (int y = 0; y < oh; ++y)
                for (int x = 0; x < ow; ++x)
                    bd.setPixelColour (x, y, juce::Colour::fromRGB (0x18, 0x10, 0x20));
            bd.setPixelColour (0,      0,      juce::Colour::fromRGB (250, 10, 20));  // top-left
            bd.setPixelColour (ow - 1, 0,      juce::Colour::fromRGB (10, 240, 30));  // top-right
            bd.setPixelColour (0,      oh - 1, juce::Colour::fromRGB (20, 30, 245));  // bottom-left
            bd.setPixelColour (ow - 1, oh - 1, juce::Colour::fromRGB (235, 220, 15)); // bottom-right
        }
        std::vector<uint8_t> oddDib;
        const bool okDib = encodeOpaqueDibV3 (oddImg, oddDib);
        const size_t expectedSz = 40u + (size_t) ow * (size_t) oh * 4u;
        auto dibPixelMatches = [&] (int x, int y, uint8_t r, uint8_t g, uint8_t b)
        {
            const size_t row = (size_t) (oh - 1 - y);
            const size_t off = 40u + (row * (size_t) ow + (size_t) x) * 4u;
            return off + 3u < oddDib.size()
                && oddDib[off + 0] == b && oddDib[off + 1] == g
                && oddDib[off + 2] == r && oddDib[off + 3] == 255u;
        };
        const bool oddDibValid = okDib
                              && oddDib.size() == expectedSz
                              && readLe32 (oddDib, 4) == (uint32_t) ow
                              && readLe32 (oddDib, 8) == (uint32_t) oh
                              && dibPixelMatches (0, 0, 250, 10, 20)
                              && dibPixelMatches (ow - 1, 0, 10, 240, 30)
                              && dibPixelMatches (0, oh - 1, 20, 30, 245)
                              && dibPixelMatches (ow - 1, oh - 1, 235, 220, 15);

        std::vector<uint8_t> oddPng;
        const bool okPng = encodePngBytes (oddImg, oddPng);
        juce::Image decOdd;
        if (okPng)
            decOdd = juce::ImageFileFormat::loadFrom (oddPng.data(), oddPng.size());
        const bool oddPngValid = okPng && decOdd.isValid()
                              && decOdd.getWidth() == ow && decOdd.getHeight() == oh
                              && decOdd.getPixelAt (ow - 1, oh - 1).getRed() == 235;

        check (oddDibValid && oddPngValid,
               "T2.5 Odd-width (641x421) encodeOpaqueDibV3 & encodePngBytes preserve exact stride and corner pixels");
    }
}

// ============================================================================
// T3: ShareCardContent Dialog Layout (ZH/EN x 100%/150% DPI + Esc UAF Safety)
// ============================================================================
void testShareCardDialogLayoutAndInteractions()
{
    using namespace y2k::sharecard;

    juce::Image fakeWs (juce::Image::ARGB, 960, 540, true, juce::SoftwareImageType {});
    {
        juce::Graphics g (fakeWs);
        g.fillAll (juce::Colour (0xff140c18));
        g.setColour (juce::Colour (0xffec4d85));
        g.fillRect (40, 40, 880, 460);
    }

    int idx = 0;
    for (float sc : { 1.0f, 1.5f })
    {
        PinkXP::setUiScale (sc);
        for (const char* lang : { "zh-CN", "en" })
        {
            ++idx;
            loadFreshLanguageAndTypeface (lang);

            ShareCardCallbacks cbs;
            cbs.allowOsClipboardMutation = false;
            ShareCardContent content (fakeWs, ShareCardMetadata::fromCurrentStyle(), cbs);
            const auto req = content.computeRequiredSize();
            content.setBounds (0, 0, req.x, req.y);
            content.resized();

            const auto r0 = content.getRatioButtonBoundsForTest (AspectRatio::current);
            const auto r1 = content.getRatioButtonBoundsForTest (AspectRatio::landscape16x9);
            const auto r2 = content.getRatioButtonBoundsForTest (AspectRatio::portrait3x4);
            const auto recRc  = content.getRecaptureButtonBoundsForTest();
            const auto copyRc = content.getCopyButtonBoundsForTest();
            const auto saveRc = content.getSaveButtonBoundsForTest();
            const auto prevRc = content.getPreviewWellBoundsForTest();

            const bool layoutOk = ! r0.isEmpty() && ! r1.isEmpty() && ! r2.isEmpty() && ! recRc.isEmpty()
                               && ! copyRc.isEmpty() && ! saveRc.isEmpty() && ! prevRc.isEmpty()
                               && ! r0.intersects (r1) && ! r1.intersects (r2) && ! r0.intersects (r2)
                               && ! r2.intersects (recRc)
                               && ! copyRc.intersects (saveRc)
                               && ! prevRc.intersects (copyRc) && ! prevRc.intersects (saveRc)
                               && content.getLocalBounds().contains (r0)
                               && content.getLocalBounds().contains (r2)
                               && content.getLocalBounds().contains (recRc)
                               && content.getLocalBounds().contains (copyRc)
                               && content.getLocalBounds().contains (saveRc);

            // Switch all 3 ratios & render pure SoftwareImageType
            content.setAspectRatio (AspectRatio::landscape16x9);
            const bool is16x9 = (content.getRenderedResult().image.getWidth() == 1920
                                 && content.getRenderedResult().image.getHeight() == 1080);
            content.setAspectRatio (AspectRatio::portrait3x4);
            const bool is3x4 = (content.getRenderedResult().image.getWidth() == 1440
                                && content.getRenderedResult().image.getHeight() == 1920);
            content.setAspectRatio (AspectRatio::current);

            juce::Image probe (juce::Image::ARGB, req.x, req.y, true, juce::SoftwareImageType {});
            {
                juce::Graphics g (probe);
                content.paintEntireComponent (g, true);
            }

            check (layoutOk && is16x9 && is3x4 && countDistinctPixels (probe) > 600,
                   "T3." + juce::String (idx) + " ShareCardContent [" + juce::String (lang)
                       + " @" + juce::String (juce::roundToInt (sc * 100.0f)) + "% DPI] zero overlap & ratio switching");
        }
    }
    PinkXP::setUiScale (1.0f);
    loadFreshLanguageAndTypeface ("zh-CN");

    // UAF-safe Esc close callback (destroy component inside callback)
    int closeCalls = 0;
    {
        ShareCardCallbacks cbs;
        cbs.allowOsClipboardMutation = false;
        std::unique_ptr<ShareCardContent> c;
        cbs.onCloseRequested = [&]() { ++closeCalls; c.reset(); };
        c = std::make_unique<ShareCardContent> (fakeWs, ShareCardMetadata::fromCurrentStyle(), cbs);
        c->keyPressed (juce::KeyPress (juce::KeyPress::escapeKey));
        check (closeCalls == 1 && c == nullptr, "T3.5 Esc key fires UAF-safe close callback cleanly");
    }

    // T3.6 Recapture button & R / F5 shortcuts update live preview in-place
    {
        int recapCalls = 0;
        ShareCardCallbacks cbs;
        cbs.allowOsClipboardMutation = false;
        std::unique_ptr<ShareCardContent> c;
        cbs.onRecaptureRequested = [&]()
        {
            ++recapCalls;
            juce::Image fresh (juce::Image::ARGB, 960, 540, true, juce::SoftwareImageType {});
            {
                juce::Graphics g (fresh);
                g.fillAll (juce::Colour (0xff20d8ff));
            }
            if (c != nullptr)
                c->setCapturedWorkspace (fresh, ShareCardMetadata::fromCurrentStyle());
        };
        c = std::make_unique<ShareCardContent> (fakeWs, ShareCardMetadata::fromCurrentStyle(), cbs);
        const auto req = c->computeRequiredSize();
        c->setBounds (0, 0, req.x, req.y);
        c->resized();

        const auto beforePx = c->getRenderedResult().image.getPixelAt (
            c->getRenderedResult().frameBounds.getCentreX(),
            c->getRenderedResult().frameBounds.getCentreY());
        const bool rKeyOk  = c->keyPressed (juce::KeyPress ('R', juce::ModifierKeys::noModifiers, 0));
        const bool f5KeyOk = c->keyPressed (juce::KeyPress (juce::KeyPress::F5Key));
        const auto afterPx = c->getRenderedResult().image.getPixelAt (
            c->getRenderedResult().frameBounds.getCentreX(),
            c->getRenderedResult().frameBounds.getCentreY());

        check (rKeyOk && f5KeyOk && recapCalls == 2
               && beforePx.getRed() > 180 && afterPx.getBlue() > 200,
               "T3.6 Recapture callback (R / F5) refreshes live preview image in-place");
    }
}

// ============================================================================
// T4: Live PluginEditor Wiring, Zero State Mutation, Ctrl+Shift+S & CLI Flag
// ============================================================================
void testEditorIntegrationZeroMutationAndShortcuts()
{
    loadFreshLanguageAndTypeface ("zh-CN");
    ScopedStandaloneWrapper sa;
    Y2KmeterAudioProcessor proc;
    std::unique_ptr<Y2KmeterAudioProcessorEditor> ed (
        dynamic_cast<Y2KmeterAudioProcessorEditor*> (proc.createEditor()));
    if (ed == nullptr || ed->getWorkspace() == nullptr)
    {
        check (false, "T4.0 Standalone Editor available for P09 integration test");
        return;
    }

    ed->setSize (1120, 680);
    ed->resized();

    // Set distinctive non-default theme / skin / backdrop / chrome before opening Share Card
    PinkXP::applyTheme (PinkXP::ThemeId::starlight);
    PinkXP::applySkin (PinkXP::SkinId::crt);
    PinkXP::applyBackdropMode (PinkXP::BackdropMode::greenScreen);
    ed->setChromeVisible (true);
    const int modCountBefore = ed->getWorkspace()->getNumModules();

    // Trigger via Ctrl+Shift+S (macOS Cmd+Shift+S)
   #if JUCE_MAC
    const juce::KeyPress shareKey ('S', juce::ModifierKeys::commandModifier | juce::ModifierKeys::shiftModifier, 0);
   #else
    const juce::KeyPress shareKey ('S', juce::ModifierKeys::ctrlModifier | juce::ModifierKeys::shiftModifier, 0);
   #endif
    const bool handled = ed->keyPressed (shareKey);
    const bool opened  = ed->isShareCardDialogOpen();
    bool renderedValid = false;
    if (auto* dlg = ed->getShareCardDialogForTest())
        if (auto* content = dlg->getShareCardContent())
            renderedValid = content->getRenderedResult().image.isValid()
                         && countDistinctPixels (content->getRenderedResult().image) > 500;

    ed->closeShareCardDialog();
    const bool closed = ! ed->isShareCardDialogOpen();
    const bool zeroMutation = (PinkXP::getCurrentThemeId() == PinkXP::ThemeId::starlight)
                           && (PinkXP::getCurrentSkin() == PinkXP::SkinId::crt)
                           && (PinkXP::getBackdropMode() == PinkXP::BackdropMode::greenScreen)
                           && ed->isChromeVisible()
                           && (ed->getWorkspace()->getNumModules() == modCountBefore);

    check (handled && opened && renderedValid && closed && zeroMutation,
           "T4.1 Ctrl+Shift+S opens live ShareCardDialog with valid render and ZERO theme/skin/backdrop/chrome/layout mutation");

    // Verify PresetAccordionPopup exposes Desk Share Card entry cleanly
    const auto accState = ed->getWorkspace()->buildPresetAccordionState();
    bool hasShareUtility = false;
    for (const auto& u : accState.utilityItems)
        if (u.label.contains (juce::String::fromUTF8 ("\xe6\xa1\x8c\xe6\x90\xad\xe5\x88\x86\xe4\xba\xab\xe5\x8d\xa1")))
            hasShareUtility = true;
    check (hasShareUtility, "T4.2 PresetAccordionPopup exposes Desk Share Card utility entry");

    // Verify CLI self-test parser
    check (y2k::standalone::hasTestShareCardCliArg ("--test-share-card")
           && y2k::standalone::hasTestShareCardCliArg ("Y2Kmeter.exe --preview-share-card")
           && ! y2k::standalone::hasTestShareCardCliArg ("--backdrop=normal"),
           "T4.3 hasTestShareCardCliArg detects --test-share-card cleanly");

    // Verify Spacebar is NOT consumed by Share Card shortcut logic
    const bool spaceStolen = ed->keyPressed (juce::KeyPress (juce::KeyPress::spaceKey));
    check (! spaceStolen && ! ed->isShareCardDialogOpen(),
           "T4.4 Spacebar never triggers Share Card dialog (DAW playback safe)");

    // T4.5 Clean canvas-only capture excludes top titlebar & bottom utility toolbar + More overflow entry works
    const auto cropLogical = ed->getShareCardCaptureCropLogical();
    const auto cpuCap      = ed->captureShareCardWorkspaceCpu();
    const bool cleanCanvasCrop = cropLogical.getY() > 0
                              && cropLogical.getHeight() < ed->getHeight() - 40
                              && cpuCap.getWidth() == cropLogical.getWidth()
                              && cpuCap.getHeight() == cropLogical.getHeight();

    // Narrow window triggers More overflow panel -> Share Card button visible & clickable
    ed->setSize (720, 560);
    ed->resized();
    ed->getWorkspace()->setToolbarOverflowExpandedForTest (true);
    const bool overflowVisible = ed->getWorkspace()->isOverflowShareCardButtonVisibleForTest();
    const auto overflowBounds  = ed->getWorkspace()->getOverflowShareCardButtonBoundsForTest();
    const bool overflowInBounds = ! overflowBounds.isEmpty()
                               && ed->getWorkspace()->getLocalBounds().contains (overflowBounds);
    ed->getWorkspace()->clickOverflowShareCardButtonForTest();
    const bool openedFromMore = ed->isShareCardDialogOpen();
    ed->closeShareCardDialog();
    ed->setSize (1120, 680);
    ed->resized();

    check (cleanCanvasCrop && overflowVisible && overflowInBounds && openedFromMore,
           "T4.5 Clean canvas-only capture excludes chrome/toolbar AND More overflow panel opens ShareCardDialog",
           "cropH=" + juce::String (cropLogical.getHeight()) + " edH=" + juce::String (ed->getHeight())
               + " overflowVis=" + juce::String ((int) overflowVisible)
               + " openedFromMore=" + juce::String ((int) openedFromMore));

    // Restore defaults
    PinkXP::applyBackdropMode (PinkXP::BackdropMode::normal);
    PinkXP::applySkin (PinkXP::SkinId::pinkXP);
    PinkXP::applyTheme (PinkXP::ThemeId::blackPink);
    ed.reset();
}

// ============================================================================
// T5: P09 zh-CN.lang Complete Translation Coverage
// ============================================================================
void testP09I18nCoverage()
{
    loadFreshLanguageAndTypeface ("zh-CN");
    const char* const keys[] = {
        "Desk Share Card",
        "Desk Share Card (Ctrl+Shift+S)",
        "Desk Share Card (Cmd+Shift+S)",
        "Y2K METER // DESK SHARE CARD",
        "Current",
        "16:9 Landscape",
        "3:4 Portrait",
        "Copy to Clipboard",
        "Save PNG",
        "Save Desk Share Card PNG",
        "Workspace only - zero desktop wallpaper captured. 1 click to copy or save PNG.",
        "Copied to clipboard! Press Ctrl+V in WeChat / QQ / Discord / Xiaohongshu.",
        "Copied to clipboard! Press Cmd+V in WeChat / QQ / Discord / Xiaohongshu.",
        "Share card copied to clipboard!",
        "Could not write to clipboard - try Save PNG instead.",
        "Saved PNG:",
        "Saved Desk Share Card PNG!",
        "Failed to save PNG file - check folder permissions.",
        "Share Card",
        "Recapture",
        "Recapturing live workspace frame..."
    };

    int missing = 0;
    juce::String firstMissing;
    for (const char* k : keys)
    {
        const juce::String s (k);
        if (y2k::tr (s) == s)
        {
            ++missing;
            if (firstMissing.isEmpty()) firstMissing = s;
        }
    }
    check (missing == 0, "T5.1 All P09 zh-CN.lang translations present",
           missing > 0 ? ("first missing: " + firstMissing) : juce::String());
}

// ============================================================================
// 5 Round 1 Visual Verification Screenshots (--dump-p09-screenshots <dir>)
// ============================================================================
void dumpP09Screenshots (const juce::File& outDir)
{
    using namespace y2k::sharecard;
    outDir.createDirectory();

    constexpr int kW = 1120;
    constexpr int kH = 680;

    auto buildShowcaseWorkspaceCapture = [&] (const char* lang,
                                              juce::Image& outFullWindowBg,
                                              juce::Image& outCleanCanvas,
                                              ShareCardMetadata& outMeta)
    {
        loadFreshLanguageAndTypeface (lang);
        ScopedStandaloneWrapper sa;
        Y2KmeterAudioProcessor proc;
        std::unique_ptr<Y2KmeterAudioProcessorEditor> ed (
            dynamic_cast<Y2KmeterAudioProcessorEditor*> (proc.createEditor()));
        jassert (ed != nullptr);
        ed->setSize (kW, kH);
        ed->resized();

        auto* ws = ed->getWorkspace();
        while (ws->getNumModules() > 0)
            if (auto* m = ws->getModule (0))
                ws->removeModule (*m);

        const int cw  = ws->getWidth();
        const int ch  = ws->getHeight() - 36;
        const int pad = 6;
        const int gap = 6;

        // Top row: TrackCard (46%) + Spectrum (54%)
        const int r1H = 188;
        const int tcW = (cw - pad * 2 - gap) * 46 / 100;
        auto* tc = dynamic_cast<TrackCardModule*> (ws->addModuleByType (ModuleType::trackCard));
        tc->setStyle (TrackCardModule::Style::studioPlate);
        tc->setTrackTitle (juce::String (lang) == "zh-CN"
                               ? juce::String::fromUTF8 ("午夜霓虹 / MIDNIGHT TAPE 2001")
                               : "NEON BREAKBEAT 2001 (VIP)");
        tc->setProducerCredit ("PROD. BY @ISAAC");
        tc->setCustomBpm ("140");
        tc->setCustomKey ("F#m");
        tc->setPeakDbOverrideForTest (true, -8.0f);
        tc->setBounds (pad, pad, tcW, r1H);

        auto* spec = ws->addModuleByType (ModuleType::spectrum);
        spec->setBounds (pad + tcW + gap, pad, cw - pad * 2 - tcW - gap, r1H);

        // Bottom row: Oscilloscope + Polar Radar + Loudness
        const int r2Y = pad + r1H + gap;
        const int r2H = ch - r2Y - pad;
        const int w1  = (cw - pad * 2 - gap * 2) * 36 / 100;
        const int w2  = (cw - pad * 2 - gap * 2) * 32 / 100;
        const int w3  = (cw - pad * 2 - gap * 2) - w1 - w2;
        auto* osc   = ws->addModuleByType (ModuleType::oscilloscope);
        auto* stage = ws->addModuleByType (ModuleType::visualStage);
        auto* loud  = ws->addModuleByType (ModuleType::loudness);
        osc->setBounds   (pad, r2Y, w1, r2H);
        stage->setBounds (pad + w1 + gap, r2Y, w2, r2H);
        loud->setBounds  (pad + w1 + gap + w2 + gap, r2Y, w3, r2H);

        outMeta                   = ShareCardMetadata::fromCurrentStyle();
        outMeta.activeModuleNames = ws->getActiveModuleDisplayNames();
        outFullWindowBg           = captureEditorLive (proc, *ed, kW, kH);
        outCleanCanvas            = ed->captureShareCardWorkspaceCpu();
        ed.reset();
    };

    auto dumpDialogComposite = [&] (const char* lang,
                                    AspectRatio ratio,
                                    const juce::Image& fullWindowBg,
                                    const juce::Image& cleanCanvas,
                                    const ShareCardMetadata& meta,
                                    const juce::String& fileName)
    {
        loadFreshLanguageAndTypeface (lang);
        ShareCardCallbacks cbs;
        cbs.allowOsClipboardMutation = false;
        ShareCardContent dlg (cleanCanvas, meta, cbs);
        dlg.setAspectRatio (ratio);
        const auto dsz = dlg.computeRequiredSize();
        dlg.setBounds (0, 0, dsz.x, dsz.y);
        dlg.resized();

        juce::Image dlgImg (juce::Image::ARGB, dsz.x, dsz.y, true, juce::SoftwareImageType {});
        {
            juce::Graphics dg (dlgImg);
            dlg.paintEntireComponent (dg, true);
        }

        juce::Image frame (juce::Image::ARGB, kW, kH, true, juce::SoftwareImageType {});
        {
            juce::Graphics g (frame);
            g.drawImageAt (fullWindowBg, 0, 0);
            g.setColour (juce::Colours::black.withAlpha (0.44f));
            g.fillRect (0, 0, kW, kH);
            const int ox = (kW - dsz.x) / 2;
            const int oy = (kH - dsz.y) / 2;
            PinkXP::drawHardShadow (g, { ox, oy, dsz.x, dsz.y }, 6);
            g.setOpacity (1.0f);
            g.drawImageAt (dlgImg, ox, oy);
        }
        check (savePng (frame, outDir.getChildFile (fileName)), "P09 Screenshot saved: " + fileName);
    };

    juce::Image zhBg, zhCanvas, enBg, enCanvas;
    ShareCardMetadata zhMeta, enMeta;
    buildShowcaseWorkspaceCapture ("zh-CN", zhBg, zhCanvas, zhMeta);
    buildShowcaseWorkspaceCapture ("en",    enBg, enCanvas, enMeta);

    // 1..3: Dialog screenshots (Current ZH, 16:9 EN, 3:4 ZH)
    dumpDialogComposite ("zh-CN", AspectRatio::current,       zhBg, zhCanvas, zhMeta, "01_share_card_dialog_current_zh.png");
    dumpDialogComposite ("en",    AspectRatio::landscape16x9, enBg, enCanvas, enMeta, "02_share_card_dialog_16x9_en.png");
    dumpDialogComposite ("zh-CN", AspectRatio::portrait3x4,   zhBg, zhCanvas, zhMeta, "03_share_card_dialog_3x4_zh.png");

    // 4 & 5: Actual full-resolution exported Share Card PNGs (1920x1080 & 1440x1920)
    loadFreshLanguageAndTypeface ("zh-CN");
    const auto full16x9 = renderShareCard (zhCanvas, AspectRatio::landscape16x9, zhMeta);
    const auto full3x4  = renderShareCard (zhCanvas, AspectRatio::portrait3x4,   zhMeta);
    check (savePng (full16x9.image, outDir.getChildFile ("04_exported_png_16x9_full.png")),
           "P09 Screenshot saved: 04_exported_png_16x9_full.png");
    check (savePng (full3x4.image, outDir.getChildFile ("05_exported_png_3x4_full.png")),
           "P09 Screenshot saved: 05_exported_png_3x4_full.png");
}

} // namespace

int main (int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI juceInit;

    juce::File dumpDir;
    for (int i = 1; i + 1 < argc; ++i)
    {
        if (std::string (argv[i]) == "--dump-p09-screenshots")
            dumpDir = juce::File::getCurrentWorkingDirectory().getChildFile (argv[i + 1]);
    }

    if (dumpDir != juce::File {})
    {
        dumpP09Screenshots (dumpDir);
        return gFailures == 0 ? 0 : 1;
    }

    testShareCardRendererAllRatiosAndBackdrops();
    testClipboardImageSerializersHermetic();
    testShareCardDialogLayoutAndInteractions();
    testEditorIntegrationZeroMutationAndShortcuts();
    testP09I18nCoverage();

    if (gFailures == 0)
    {
        std::cout << "SHARE_CARD_P09_TEST_ALL_OK\n";
        return 0;
    }
    std::cerr << "SHARE_CARD_P09_TEST_FAILED count=" << gFailures << "\n";
    return 1;
}
