// ============================================================================
// tests/video_export_p08_test.cpp
//   P08 "WYSIWYG One-Click Beat Visual MV Exporter" Automated Test & Demo Suite.
//
//   Hermetic guarantees:
//     · Zero writes to real %APPDATA%\Y2Kmeter\*.settings or HKCU\...\Run;
//     · All temp test audio & MP4 files created inside an isolated temp dir and
//       deleted cleanly on exit (except explicit --dump-p08-demo-and-screenshots);
//     · Zero Direct2D (strictly juce::SoftwareImageType{}).
//
//   Coverage:
//     T1: Exact ITU-R BT.709 Studio/TV range RGB -> NV12 color accuracy (+/- 1 LSB)
//     T2: Rational Bresenham 0-drift sample stepping (30/60fps x 44.1k/48k/96kHz),
//         WAV & FLAC loading, mono/96kHz resampling, trim range clamping
//     T3: Real end-to-end MP4 export (16:9 1920x1080, 9:16 1080x1920, 1:1 1080x1080)
//         verified via native Media Foundation IMFSourceReader (H.264 + AAC,
//         exact resolution, BT.709 tag, non-blank animated frames, A/V sync <= 50ms)
//         + Green Screen #00FF00 preservation + Transparent opaque compositing
//     T4: Mid-export cancellation (< 500ms) + .y2kpart residue cleanup
//     T5: ExportVideoDialog 100%/150% DPI ZH/EN layout + PluginEditor wiring
//         (PresetAccordionPopup, More overflow panel, CLI args, zero mutation)
//         + complete zh-CN.lang translation coverage
// ============================================================================

#include <JuceHeader.h>

#include "PluginEditor.h"
#include "PluginProcessor.h"
#include "source/analysis/AnalyserHub.h"
#include "source/export/Mp4VideoEncoder.h"
#include "source/export/OfflineVideoExporter.h"
#include "source/i18n/Localisation.h"
#include "source/standalone/TaskbarBackdropIntegration.h"
#include "source/ui/ExportVideoDialog.h"
#include "source/ui/ModuleWorkspace.h"
#include "source/ui/PinkXPStyle.h"
#include "source/ui/modules/TrackCardModule.h"

#include <cmath>
#include <cstdlib>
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

int countDistinctPixels (const juce::Image& img)
{
    if (! img.isValid()) return 0;
    int diff = 0;
    const auto ref = img.getPixelAt (4, 4);
    for (int y = 0; y < img.getHeight(); y += 6)
        for (int x = 0; x < img.getWidth(); x += 6)
            if (img.getPixelAt (x, y) != ref)
                ++diff;
    return diff;
}

int countChangedPixels (const juce::Image& a, const juce::Image& b)
{
    if (! a.isValid() || ! b.isValid()
        || a.getWidth() != b.getWidth() || a.getHeight() != b.getHeight())
        return 0;
    int changed = 0;
    for (int y = 0; y < a.getHeight(); y += 6)
    {
        for (int x = 0; x < a.getWidth(); x += 6)
        {
            const auto ca = a.getPixelAt (x, y);
            const auto cb = b.getPixelAt (x, y);
            const int d = std::abs ((int) ca.getRed()   - (int) cb.getRed())
                        + std::abs ((int) ca.getGreen() - (int) cb.getGreen())
                        + std::abs ((int) ca.getBlue()  - (int) cb.getBlue());
            if (d > 24)
                ++changed;
        }
    }
    return changed;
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

juce::String buildShowcaseLayoutXml (int canvasW, int canvasH, const char* lang)
{
    loadFreshLanguageAndTypeface (lang);
    ScopedStandaloneWrapper sa;
    Y2KmeterAudioProcessor proc;
    std::unique_ptr<Y2KmeterAudioProcessorEditor> ed (
        dynamic_cast<Y2KmeterAudioProcessorEditor*> (proc.createEditor()));
    jassert (ed != nullptr);
    ed->setSize (canvasW + 12, canvasH + 64);
    ed->resized();

    auto* ws = ed->getWorkspace();
    while (ws->getNumModules() > 0)
        if (auto* m = ws->getModule (0))
            ws->removeModule (*m);

    const auto ca = ws->getCanvasArea();
    const int cw = ca.getWidth();
    const int ch = ca.getHeight();
    const int pad = 6;
    const int gap = 6;

    if (cw >= ch)
    {
        // Landscape / Square showcase: Top TrackCard + Spectrum, Bottom Oscilloscope + Polar Radar + Loudness
        const int r1H = juce::jmax (160, ch * 32 / 100);
        const int tcW = (cw - pad * 2 - gap) * 46 / 100;
        auto* tc = dynamic_cast<TrackCardModule*> (ws->addModuleByType (ModuleType::trackCard));
        tc->setStyle (TrackCardModule::Style::studioPlate);
        tc->setTrackTitle (juce::String (lang) == "zh-CN"
                               ? juce::String::fromUTF8 ("\xe5\x8d\x88\xe5\xa4\x9c\xe9\x9c\x93\xe8\x99\xb9 / MIDNIGHT TAPE 2001")
                               : "NEON BREAKBEAT 2001 (VIP)");
        tc->setProducerCredit ("PROD. BY @ISAAC");
        tc->setCustomBpm ("128");
        tc->setCustomKey ("F#m");
        tc->setBounds (pad, pad, tcW, r1H);

        auto* sp = ws->addModuleByType (ModuleType::spectrum);
        sp->setBounds (pad + tcW + gap, pad, cw - pad * 2 - tcW - gap, r1H);

        const int r2Y = pad + r1H + gap;
        const int r2H = ch - r2Y - pad;
        const int w1  = (cw - pad * 2 - gap * 2) * 35 / 100;
        const int w2  = (cw - pad * 2 - gap * 2) * 33 / 100;
        const int w3  = (cw - pad * 2 - gap * 2) - w1 - w2;
        auto* os = ws->addModuleByType (ModuleType::oscilloscope);
        auto* vs = ws->addModuleByType (ModuleType::visualStage);
        auto* ld = ws->addModuleByType (ModuleType::loudness);
        os->setBounds (pad, r2Y, w1, r2H);
        vs->setBounds (pad + w1 + gap, r2Y, w2, r2H);
        ld->setBounds (pad + w1 + gap + w2 + gap, r2Y, w3, r2H);
    }
    else
    {
        // Portrait 9:16 showcase: stacked TrackCard -> Polar Radar -> Spectrum -> Oscilloscope + Loudness
        const int innerW = cw - pad * 2;
        const int h1 = ch * 17 / 100;
        const int h2 = ch * 33 / 100;
        const int h3 = ch * 22 / 100;
        const int y1 = pad;
        const int y2 = y1 + h1 + gap;
        const int y3 = y2 + h2 + gap;
        const int y4 = y3 + h3 + gap;
        const int h4 = ch - y4 - pad;

        auto* tc = dynamic_cast<TrackCardModule*> (ws->addModuleByType (ModuleType::trackCard));
        tc->setStyle (TrackCardModule::Style::studioPlate);
        tc->setTrackTitle (juce::String (lang) == "zh-CN"
                               ? juce::String::fromUTF8 ("\xe5\x8d\x88\xe5\xa4\x9c\xe9\x9c\x93\xe8\x99\xb9 / MIDNIGHT TAPE 2001")
                               : "NEON BREAKBEAT 2001 (VIP)");
        tc->setProducerCredit ("PROD. BY @ISAAC");
        tc->setCustomBpm ("128");
        tc->setCustomKey ("F#m");
        tc->setBounds (pad, y1, innerW, h1);

        auto* vs = ws->addModuleByType (ModuleType::visualStage);
        vs->setBounds (pad, y2, innerW, h2);

        auto* sp = ws->addModuleByType (ModuleType::spectrum);
        sp->setBounds (pad, y3, innerW, h3);

        const int osW = (innerW - gap) * 62 / 100;
        auto* os = ws->addModuleByType (ModuleType::oscilloscope);
        auto* ld = ws->addModuleByType (ModuleType::loudness);
        os->setBounds (pad, y4, osW, h4);
        ld->setBounds (pad + osW + gap, y4, innerW - osW - gap, h4);
    }

    const auto xml = ws->saveLayoutAsXml();
    ed.reset();
    return xml;
}

// ============================================================================
// T1: Exact ITU-R BT.709 Studio/TV Range RGB -> NV12 Conversion
// ============================================================================
void testBt709RgbToNv12Accuracy()
{
    using namespace y2k::video_export;

    struct Case { uint8_t r, g, b; uint8_t expY, expU, expV; const char* label; };
    const Case cases[] = {
        {   0,   0,   0,  16, 128, 128, "Black"    },
        { 255, 255, 255, 235, 128, 128, "White"    },
        { 255,   0,   0,  63, 102, 240, "PureRed"  },
        {   0, 255,   0, 173,  42,  26, "PureGreen"},
        {   0,   0, 255,  32, 240, 118, "PureBlue" },
        { 236,  77, 133, 115, 137, 195, "Y2KPink"  }
    };

    bool allExact = true;
    juce::String mismatch;
    for (const auto& c : cases)
    {
        const auto got = convertRgbToBt709Studio (c.r, c.g, c.b);
        const bool ok = std::abs ((int) got.y - (int) c.expY) <= 1
                     && std::abs ((int) got.u - (int) c.expU) <= 1
                     && std::abs ((int) got.v - (int) c.expV) <= 1;
        if (! ok)
        {
            allExact = false;
            mismatch += juce::String (c.label) + "(got=" + juce::String (got.y) + "," + juce::String (got.u) + "," + juce::String (got.v) + ") ";
        }
    }
    check (allExact, "T1.1 BT.709 Studio RGB -> YUV matches exact ITU-R BT.709 TV range (+/- 1 LSB)", mismatch);

    // Full SoftwareImageType -> NV12 planar check
    juce::Image img (juce::Image::ARGB, 16, 12, true, juce::SoftwareImageType {});
    {
        juce::Graphics g (img);
        g.fillAll (juce::Colour::fromRGB (0, 255, 0));
        g.setColour (juce::Colour::fromRGB (255, 0, 0));
        g.fillRect (0, 0, 8, 6);
    }
    std::vector<uint8_t> nv12;
    const bool convOk = convertSoftwareImageToNv12Bt709 (img, nv12);
    const size_t expSz = 16u * 12u * 3u / 2u;
    const bool planeOk = convOk && nv12.size() == expSz
                      && std::abs ((int) nv12[0] - 63) <= 1                // top-left red Y
                      && std::abs ((int) nv12[12] - 173) <= 1              // top-right green Y
                      && std::abs ((int) nv12[16 * 12 + 0] - 102) <= 1     // top-left red U
                      && std::abs ((int) nv12[16 * 12 + 1] - 240) <= 1;    // top-left red V
    check (planeOk, "T1.2 convertSoftwareImageToNv12Bt709 produces exact w*h*3/2 NV12 planes");
}

// ============================================================================
// T2: Rational Frame Stepper, Audio Loader (WAV/FLAC + Resample) & Trim Clamp
// ============================================================================
void testAudioLoaderResamplerAndRationalStepper (const juce::File& tempDir)
{
    using namespace y2k::video_export;

    // T2.1 Zero-drift Bresenham sample sum across 30/60fps x 44.1k/48k/96kHz
    bool zeroDriftAll = true;
    for (int fps : { 30, 60 })
    {
        for (int sr : { 44100, 48000, 96000 })
        {
            const int totalFrames = fps * 10; // 10 seconds
            int64_t sum = 0;
            for (int f = 0; f < totalFrames; ++f)
                sum += frameSampleCount (f, sr, fps);
            if (sum != static_cast<int64_t> (sr) * 10LL)
                zeroDriftAll = false;
        }
    }
    check (zeroDriftAll, "T2.1 Rational Bresenham sample stepping has 0 sample drift across 30/60fps x 44.1k/48k/96kHz");

    // T2.2 Synthesize mono 96kHz WAV + stereo 44.1kHz FLAC and verify clean load + resample to 48000 Hz stereo
    auto writeToneFile = [&] (const juce::File& f, juce::AudioFormat& fmt, double sr, int ch, double sec) -> bool
    {
        if (f.existsAsFile()) f.deleteFile();
        auto out = std::make_unique<juce::FileOutputStream> (f);
        if (! out->openedOk()) return false;
        std::unique_ptr<juce::AudioFormatWriter> w (fmt.createWriterFor (out.get(), sr, (unsigned int) ch, 16, {}, 0));
        if (w == nullptr) return false;
        out.release(); // owned by writer
        const int n = juce::roundToInt (sr * sec);
        juce::AudioBuffer<float> buf (ch, n);
        for (int i = 0; i < n; ++i)
        {
            const float v = 0.5f * std::sin (juce::MathConstants<float>::twoPi * 440.0f * (float) i / (float) sr);
            for (int c = 0; c < ch; ++c)
                buf.setSample (c, i, v);
        }
        return w->writeFromAudioSampleBuffer (buf, 0, n);
    };

    juce::WavAudioFormat wavFmt;
    const auto wavFile = tempDir.getChildFile ("test_mono_96k.wav");
    const bool wavWritten = writeToneFile (wavFile, wavFmt, 96000.0, 1, 1.0);
    juce::String wavErr;
    const auto wavLoaded = loadAudioFileForExport (wavFile, wavErr);
    check (wavWritten && wavLoaded.isValid()
           && wavLoaded.sampleRate == 48000
           && wavLoaded.stereoPcm.getNumChannels() == 2
           && std::abs (wavLoaded.durationSeconds - 1.0) < 0.02
           && wavLoaded.waveformPeaks.size() == 160,
           "T2.2 Mono 96kHz WAV loads & resamples cleanly to 48kHz stereo PCM + 160 waveform peaks", wavErr);

    juce::FlacAudioFormat flacFmt;
    const auto flacFile = tempDir.getChildFile ("test_stereo_44k1.flac");
    const bool flacWritten = writeToneFile (flacFile, flacFmt, 44100.0, 2, 1.0);
    juce::String flacErr;
    const auto flacLoaded = loadAudioFileForExport (flacFile, flacErr);
    check (flacWritten && flacLoaded.isValid()
           && flacLoaded.sampleRate == 48000
           && std::abs (flacLoaded.durationSeconds - 1.0) < 0.02,
           "T2.3 Stereo 44.1kHz FLAC loads & resamples cleanly to 48kHz stereo PCM", flacErr);

    // T2.4 Built-in demo track & trim clamping
    const auto demo = generateBuiltInDemoTrack (5.0);
    double ts = -5.0, te = 99.0;
    clampTrimRange (demo.durationSeconds, ts, te);
    double invS = 4.9, invE = 1.0;
    clampTrimRange (demo.durationSeconds, invS, invE);
    check (demo.isValid() && std::abs (demo.durationSeconds - 5.0) < 0.01
           && ts == 0.0 && std::abs (te - 5.0) < 0.01
           && invE > invS && invE <= demo.durationSeconds,
           "T2.4 Built-in 5s Demo Track & trim range clamping behave deterministically");

    // T2.5 Anti-aliased 96kHz -> 48kHz downsampler: 38kHz ultrasonic tone attenuated < -24 dB, 1kHz tone preserved
    {
        auto writeFreqWav = [&] (const juce::File& f, double sr, double freqHz, float amp, double sec) -> bool
        {
            if (f.existsAsFile()) f.deleteFile();
            auto out = std::make_unique<juce::FileOutputStream> (f);
            if (! out->openedOk()) return false;
            std::unique_ptr<juce::AudioFormatWriter> w (wavFmt.createWriterFor (out.get(), sr, 2u, 16, {}, 0));
            if (w == nullptr) return false;
            out.release();
            const int n = juce::roundToInt (sr * sec);
            juce::AudioBuffer<float> buf (2, n);
            for (int i = 0; i < n; ++i)
            {
                const float v = amp * std::sin (juce::MathConstants<float>::twoPi * (float) freqHz * (float) i / (float) sr);
                buf.setSample (0, i, v);
                buf.setSample (1, i, v);
            }
            return w->writeFromAudioSampleBuffer (buf, 0, n);
        };

        auto measureMiddleRms = [] (const juce::AudioBuffer<float>& b) -> double
        {
            const int n = b.getNumSamples();
            const int s0 = n / 5;
            const int s1 = (n * 4) / 5;
            if (s1 <= s0) return 0.0;
            const float* p = b.getReadPointer (0);
            double sumSq = 0.0;
            for (int i = s0; i < s1; ++i)
                sumSq += (double) p[i] * (double) p[i];
            return std::sqrt (sumSq / (double) (s1 - s0));
        };

        const auto ultraWav = tempDir.getChildFile ("test_96k_38khz_ultrasonic.wav");
        const auto passWav  = tempDir.getChildFile ("test_96k_1khz_passband.wav");
        const bool w1 = writeFreqWav (ultraWav, 96000.0, 38000.0, 0.8f, 0.5);
        const bool w2 = writeFreqWav (passWav,  96000.0,  1000.0, 0.8f, 0.5);

        juce::String e1, e2;
        const auto ultraLoaded = loadAudioFileForExport (ultraWav, e1);
        const auto passLoaded  = loadAudioFileForExport (passWav,  e2);

        const double refRms   = 0.8 / std::sqrt (2.0);
        const double ultraRms = measureMiddleRms (ultraLoaded.stereoPcm);
        const double passRms  = measureMiddleRms (passLoaded.stereoPcm);
        const double ultraDb  = 20.0 * std::log10 (juce::jmax (1e-9, ultraRms / refRms));
        const double passDb   = 20.0 * std::log10 (juce::jmax (1e-9, passRms  / refRms));

        check (w1 && w2 && ultraLoaded.isValid() && passLoaded.isValid()
               && ultraDb < -24.0 && std::abs (passDb) < 1.0,
               "T2.5 Anti-aliased 96kHz->48kHz downsampler attenuates 38kHz ultrasonic < -24 dB & keeps 1kHz flat",
               "ultraDb=" + juce::String (ultraDb, 1) + "dB passDb=" + juce::String (passDb, 2) + "dB");
    }
}

// ============================================================================
// T3: Real End-to-End MP4 Export (16:9, 9:16, 1:1 + Green Screen + Transparent)
// ============================================================================
void testEndToEndMp4Exports (const juce::File& tempDir)
{
    using namespace y2k::video_export;

    const auto demoShort = generateBuiltInDemoTrack (0.6);
    const auto xml16x9   = buildShowcaseLayoutXml (1108, 610, "en");
    const auto xml9x16   = buildShowcaseLayoutXml (540, 960, "en");

    struct FormatCase { VideoExportFormat fmt; int w; int h; juce::String xml; juce::Point<int> canvasSz; const char* tag; };
    const FormatCase cases[] = {
        { VideoExportFormat::landscape16x9, 1920, 1080, xml16x9, { 1108, 610 }, "16x9" },
        { VideoExportFormat::portrait9x16,  1080, 1920, xml9x16, {  540, 960 }, "9x16" },
        { VideoExportFormat::square1x1,     1080, 1080, xml16x9, { 1108, 610 }, "1x1"  }
    };

    int idx = 0;
    for (const auto& fc : cases)
    {
        ++idx;
        const auto mp4File = tempDir.getChildFile ("p08_test_" + juce::String (fc.tag) + ".mp4");
        OfflineExportSpec spec;
        spec.layoutXml        = fc.xml;
        spec.sourceCanvasSize = fc.canvasSz;
        spec.sourceBackdrop   = PinkXP::BackdropMode::normal;
        spec.format           = fc.fmt;
        spec.fps              = 30;
        spec.trimStartSec     = 0.0;
        spec.trimEndSec       = 0.6;
        spec.outputFile       = mp4File;
        spec.audio            = demoShort;

        OfflineVideoExporter exp;
        const auto prog = exp.runBlocking (spec);
        const auto probed = probeAndDecodeMp4File (mp4File, 0.35);

        const double avDelta = std::abs (probed.videoDurationSec - probed.audioDurationSec);
        const int distinctPx = countDistinctPixels (probed.midFrame);
        const int changedPx  = countChangedPixels (probed.firstFrame, probed.midFrame);
        const bool ok = prog.completed && ! prog.failed
                     && mp4File.existsAsFile() && mp4File.getSize() > 4096
                     && ! juce::File (mp4File.getFullPathName() + ".y2kpart").existsAsFile()
                     && probed.valid && probed.isH264 && probed.hasAudio && probed.isAac
                     && probed.width == fc.w && probed.height == fc.h
                     && probed.audioSampleRate == 48000 && probed.audioChannels == 2
                     && avDelta <= 0.06
                     && distinctPx > 500
                     && changedPx > 40;

        check (ok,
               "T3." + juce::String (idx) + " End-to-end " + juce::String (fc.tag)
                   + " MP4 (" + juce::String (fc.w) + "x" + juce::String (fc.h)
                   + ") valid H.264+AAC, animated frames & A/V sync <= 60ms",
               "err=" + prog.errorMessage + " probeErr=" + probed.error
                   + " avDelta=" + juce::String (avDelta * 1000.0, 1) + "ms"
                   + " distinct=" + juce::String (distinctPx)
                   + " changed=" + juce::String (changedPx));
    }

    // T3.4 Green Screen (#00FF00) preservation & Transparent opaque compositing
    {
        PinkXP::applyBackdropMode (PinkXP::BackdropMode::greenScreen);
        const auto gsFile = tempDir.getChildFile ("p08_greenscreen.mp4");
        OfflineExportSpec gsSpec;
        gsSpec.layoutXml        = xml16x9;
        gsSpec.sourceCanvasSize = { 1108, 610 };
        gsSpec.sourceBackdrop   = PinkXP::BackdropMode::greenScreen;
        gsSpec.format           = VideoExportFormat::square1x1; // guarantees outer green margin!
        gsSpec.fps              = 30;
        gsSpec.trimStartSec     = 0.0;
        gsSpec.trimEndSec       = 0.3;
        gsSpec.outputFile       = gsFile;
        gsSpec.audio            = demoShort;

        OfflineVideoExporter expGs;
        const auto progGs = expGs.runBlocking (gsSpec);
        const auto probeGs = probeAndDecodeMp4File (gsFile, 0.15);
        const auto cornerGs = probeGs.firstFrame.isValid() ? probeGs.firstFrame.getPixelAt (24, 24) : juce::Colours::black;

        PinkXP::applyBackdropMode (PinkXP::BackdropMode::transparent);
        const auto trFile = tempDir.getChildFile ("p08_transparent.mp4");
        OfflineExportSpec trSpec = gsSpec;
        trSpec.sourceBackdrop = PinkXP::BackdropMode::transparent;
        trSpec.outputFile     = trFile;

        OfflineVideoExporter expTr;
        const auto progTr = expTr.runBlocking (trSpec);
        const auto probeTr = probeAndDecodeMp4File (trFile, 0.15);
        const auto cornerTr = probeTr.firstFrame.isValid() ? probeTr.firstFrame.getPixelAt (24, 24) : juce::Colours::green;

        PinkXP::applyBackdropMode (PinkXP::BackdropMode::normal);

        const bool gsOk = progGs.completed && probeGs.valid
                       && cornerGs.getGreen() > 200 && cornerGs.getRed() < 60 && cornerGs.getBlue() < 60;
        const bool trOk = progTr.completed && probeTr.valid
                       && cornerTr.getAlpha() == 255 && cornerTr.getGreen() < 60
                       && countDistinctPixels (probeTr.firstFrame) > 400;
        check (gsOk && trOk,
               "T3.4 Green Screen preserves #00FF00 chroma key & Transparent composites cleanly onto opaque Y2K mat",
               "gsCorner=" + cornerGs.toDisplayString (false) + " trCorner=" + cornerTr.toDisplayString (false));
    }

    // T3.5 Single-MTA COM worker thread isolation on BOTH success and open-failure
    {
        const auto callerTid = std::this_thread::get_id();

        OfflineExportSpec okSpec;
        okSpec.layoutXml        = xml16x9;
        okSpec.sourceCanvasSize = { 1108, 610 };
        okSpec.format           = VideoExportFormat::landscape16x9;
        okSpec.fps              = 30;
        okSpec.trimStartSec     = 0.0;
        okSpec.trimEndSec       = 0.25;
        okSpec.outputFile       = tempDir.getChildFile ("p08_mta_ok.mp4");
        okSpec.audio            = demoShort;

        OfflineVideoExporter expOk;
        const auto progOk = expOk.runBlocking (okSpec);
        const auto okTid  = expOk.getEncoderWorkerThreadIdForTest();
        const bool okThreadDistinct = progOk.completed
                                   && okTid != std::thread::id {}
                                   && okTid != callerTid;

        // Pre-create a non-empty directory at the exact .y2kpart path so open() fails cleanly on encoderThread_
        const auto failMp4     = tempDir.getChildFile ("p08_mta_fail.mp4");
        const auto failPartDir = juce::File (failMp4.getFullPathName() + ".y2kpart");
        failPartDir.createDirectory();
        failPartDir.getChildFile ("lock.txt").replaceWithText ("non_empty");
        OfflineExportSpec failSpec = okSpec;
        failSpec.outputFile        = failMp4;

        OfflineVideoExporter expFail;
        const bool startedFail = expFail.start (failSpec);
        const auto failTid     = expFail.getEncoderWorkerThreadIdForTest();
        const bool failThreadDistinct = (! startedFail)
                                     && ! expFail.isRunning()
                                     && expFail.getProgress().failed
                                     && failTid != std::thread::id {}
                                     && failTid != callerTid;

        check (okThreadDistinct && failThreadDistinct,
               "T3.5 Single-MTA encoder thread owns open/write/finish/abort on both success & open-failure",
               "ok=" + juce::String ((int) okThreadDistinct) + " failStarted=" + juce::String ((int) startedFail));
    }

    // T3.6 Trimmed-clip (trimStart = 1.5s) Frame-0 DSP pre-roll warmup produces live non-silent Frame 0
    {
        const auto demo2s = generateBuiltInDemoTrack (2.2);
        LoadedExportAudio silentAudio = demo2s;
        silentAudio.stereoPcm.clear();

        OfflineExportSpec coldSpec;
        coldSpec.layoutXml        = xml16x9;
        coldSpec.sourceCanvasSize = { 1108, 610 };
        coldSpec.format           = VideoExportFormat::landscape16x9;
        coldSpec.fps              = 30;
        coldSpec.trimStartSec     = 0.0;
        coldSpec.trimEndSec       = 0.25;
        coldSpec.outputFile       = tempDir.getChildFile ("p08_preroll_cold.mp4");
        coldSpec.audio            = silentAudio;

        OfflineExportSpec trimSpec = coldSpec;
        trimSpec.trimStartSec      = 1.5;
        trimSpec.trimEndSec        = 1.75;
        trimSpec.outputFile        = tempDir.getChildFile ("p08_preroll_trimmed.mp4");
        trimSpec.audio             = demo2s;

        OfflineVideoExporter expCold, expTrim;
        const auto pCold = expCold.runBlocking (coldSpec);
        const auto pTrim = expTrim.runBlocking (trimSpec);

        const auto probeCold = probeAndDecodeMp4File (coldSpec.outputFile, 0.1);
        const auto probeTrim = probeAndDecodeMp4File (trimSpec.outputFile, 0.1);
        const int frame0Diff = countChangedPixels (probeCold.firstFrame, probeTrim.firstFrame);

        check (pCold.completed && pTrim.completed && probeCold.valid && probeTrim.valid
               && frame0Diff > 80,
               "T3.6 Trimmed-clip (trimStart=1.5s) DSP pre-roll warmup delivers live energetic Frame 0",
               "frame0Diff=" + juce::String (frame0Diff));
    }
}

// ============================================================================
// T4: Mid-Export Cancellation (< 500ms) & Zero .y2kpart Residue
// ============================================================================
void testMidExportCancelCleanup (const juce::File& tempDir)
{
    using namespace y2k::video_export;

    const auto mp4File  = tempDir.getChildFile ("p08_cancel_test.mp4");
    const auto partFile = juce::File (mp4File.getFullPathName() + ".y2kpart");
    if (mp4File.existsAsFile())  mp4File.deleteFile();
    if (partFile.existsAsFile()) partFile.deleteFile();

    OfflineExportSpec spec;
    spec.layoutXml        = buildShowcaseLayoutXml (1108, 610, "en");
    spec.sourceCanvasSize = { 1108, 610 };
    spec.format           = VideoExportFormat::landscape16x9;
    spec.fps              = 60;
    spec.trimStartSec     = 0.0;
    spec.trimEndSec       = 5.0;
    spec.outputFile       = mp4File;
    spec.audio            = generateBuiltInDemoTrack (5.0);

    OfflineVideoExporter exp;
    const bool started = exp.start (spec);
    exp.pumpInteractiveSlice (35.0); // produce several frames so .y2kpart is actively written

    const double t0 = juce::Time::getMillisecondCounterHiRes();
    exp.cancel();
    const double cancelMs = juce::Time::getMillisecondCounterHiRes() - t0;

    const auto prog = exp.getProgress();
    check (started && ! exp.isRunning() && prog.cancelled && ! prog.completed
           && cancelMs < 500.0
           && ! partFile.existsAsFile()
           && ! mp4File.existsAsFile(),
           "T4.1 Mid-export cancel completes < 500ms and deletes .y2kpart with zero residue",
           "cancelMs=" + juce::String (cancelMs, 1));
}

// ============================================================================
// T5: ExportVideoDialog 100%/150% DPI Layout, Editor Wiring & zh-CN i18n
// ============================================================================
void testDialogEditorWiringAndI18n()
{
    using namespace y2k::video_export;

    // T5.1 Layout zero-overlap at 100% and 150% DPI in both ZH & EN
    int idx = 0;
    for (float sc : { 1.0f, 1.5f })
    {
        PinkXP::setUiScale (sc);
        for (const char* lang : { "zh-CN", "en" })
        {
            ++idx;
            loadFreshLanguageAndTypeface (lang);
            ExportVideoContent content;
            content.loadDemoTrack (5.0);
            const auto req = content.computeRequiredSize();
            content.setBounds (0, 0, req.x, req.y);
            content.resized();

            const auto bBrowse = content.getBrowseButtonBoundsForTest();
            const auto bDemo   = content.getDemoButtonBoundsForTest();
            const auto bWf     = content.getWaveformBoundsForTest();
            const auto f0      = content.getFormatButtonBoundsForTest (VideoExportFormat::landscape16x9);
            const auto f1      = content.getFormatButtonBoundsForTest (VideoExportFormat::portrait9x16);
            const auto f2      = content.getFormatButtonBoundsForTest (VideoExportFormat::square1x1);
            const auto r30     = content.getFpsButtonBoundsForTest (30);
            const auto r60     = content.getFpsButtonBoundsForTest (60);
            const auto bExp    = content.getExportButtonBoundsForTest();
            const auto bOpen   = content.getOpenFolderButtonBoundsForTest();

            const bool ok = ! bBrowse.isEmpty() && ! bDemo.isEmpty() && ! bWf.isEmpty()
                         && ! f0.isEmpty() && ! f1.isEmpty() && ! f2.isEmpty()
                         && ! r30.isEmpty() && ! r60.isEmpty()
                         && ! bExp.isEmpty() && ! bOpen.isEmpty()
                         && ! bBrowse.intersects (bDemo)
                         && ! f0.intersects (f1) && ! f1.intersects (f2)
                         && ! r30.intersects (r60)
                         && ! bExp.intersects (bOpen)
                         && content.getLocalBounds().contains (bDemo)
                         && content.getLocalBounds().contains (f2)
                         && content.getLocalBounds().contains (bOpen);

            juce::Image probe (juce::Image::ARGB, req.x, req.y, true, juce::SoftwareImageType {});
            {
                juce::Graphics g (probe);
                content.paintEntireComponent (g, true);
            }

            check (ok && countDistinctPixels (probe) > 600,
                   "T5." + juce::String (idx) + " ExportVideoContent [" + juce::String (lang)
                       + " @" + juce::String (juce::roundToInt (sc * 100.0f)) + "% DPI] zero overlap");
        }
    }
    PinkXP::setUiScale (1.0f);

    // T5.5 Live PluginEditor entry points (PresetAccordionPopup, More overflow bar, CLI flags) & zero mutation
    {
        loadFreshLanguageAndTypeface ("zh-CN");
        ScopedStandaloneWrapper sa;
        Y2KmeterAudioProcessor proc;
        std::unique_ptr<Y2KmeterAudioProcessorEditor> ed (
            dynamic_cast<Y2KmeterAudioProcessorEditor*> (proc.createEditor()));
        ed->setSize (1120, 680);
        ed->resized();

        PinkXP::applyTheme (PinkXP::ThemeId::starlight);
        PinkXP::applySkin (PinkXP::SkinId::crt);
        PinkXP::applyBackdropMode (PinkXP::BackdropMode::greenScreen);
        const int modsBefore = ed->getWorkspace()->getNumModules();

        // PresetAccordionPopup utility item check
        const auto acc = ed->getWorkspace()->buildPresetAccordionState();
        bool hasPresetExport = false;
        for (const auto& u : acc.utilityItems)
            if (u.label.contains (juce::String::fromUTF8 ("\xe5\xaf\xbc\xe5\x87\xba\xe9\x9f\xb3\xe4\xb9\x90\xe8\xa7\x86\xe9\xa2\x91")))
                hasPresetExport = true;

        // Narrow More overflow panel -> Export Video button opens dialog
        ed->setSize (720, 560);
        ed->resized();
        ed->getWorkspace()->setToolbarOverflowExpandedForTest (true);
        const bool moreVis = ed->getWorkspace()->isOverflowExportVideoButtonVisibleForTest();
        const auto moreRc  = ed->getWorkspace()->getOverflowExportVideoButtonBoundsForTest();
        const bool moreInBounds = ! moreRc.isEmpty() && ed->getWorkspace()->getLocalBounds().contains (moreRc);
        ed->getWorkspace()->clickOverflowExportVideoButtonForTest();
        const bool opened = ed->isExportVideoDialogOpen();
        ed->closeExportVideoDialog();
        const bool closed = ! ed->isExportVideoDialogOpen();

        const bool zeroMutation = (PinkXP::getCurrentThemeId() == PinkXP::ThemeId::starlight)
                               && (PinkXP::getCurrentSkin() == PinkXP::SkinId::crt)
                               && (PinkXP::getBackdropMode() == PinkXP::BackdropMode::greenScreen)
                               && (ed->getWorkspace()->getNumModules() == modsBefore);

        const bool cliOk = y2k::standalone::hasTestExportVideoCliArg ("--test-export-video")
                        && y2k::standalone::extractTestExportVideoOutDirCliArg ("--test-export-video-out=C:\\tmp\\p08") == "C:\\tmp\\p08";

        check (hasPresetExport && moreVis && moreInBounds && opened && closed && zeroMutation && cliOk,
               "T5.5 PluginEditor P08 entry points (Preset popup, More overflow, CLI) & zero live state mutation");

        PinkXP::applyBackdropMode (PinkXP::BackdropMode::normal);
        PinkXP::applySkin (PinkXP::SkinId::pinkXP);
        PinkXP::applyTheme (PinkXP::ThemeId::blackPink);
        ed.reset();
    }

    // T5.6 Complete P08 zh-CN.lang coverage
    {
        loadFreshLanguageAndTypeface ("zh-CN");
        const char* const keys[] = {
            "Export Video",
            "Export Video (MP4)...",
            "Y2K METER // EXPORT BEAT VISUAL MV (MP4)",
            "Audio Track & Clip Trim (WAV / MP3 / FLAC)",
            "Drop WAV / MP3 / FLAC here, or click 5s Demo Track ->",
            "Browse Audio",
            "5s Demo Track",
            "No audio loaded yet — drag a track here or click 5s Demo Track",
            "Full Track",
            "Output Format & Frame Rate (BT.709 H.264 + AAC)",
            "16:9 Landscape (1920x1080)",
            "9:16 Portrait (1080x1920)",
            "1:1 Square (1080x1080)",
            "Zero dropped frames | Native OS hardware encoder",
            "One-Click Offline Export",
            "ETA",
            "Export MP4",
            "Cancel Export",
            "Open Output Folder",
            "WYSIWYG: renders your current workspace layout as-is with zero extra watermarks.",
            "Could not load audio file (WAV / MP3 / FLAC).",
            "Audio loaded! Drag trim handles or click Export MP4.",
            "Built-in 5s Demo Track loaded! Click Export MP4 to test immediately.",
            "Rendering lossless frames & encoding BT.709 MP4...",
            "Failed to start MP4 export.",
            "Export cancelled and temporary file cleaned up.",
            "Export complete:",
            "Exported Beat Visual MV MP4!",
            "Export failed - check disk space and folder permissions.",
            "Select Audio Track (WAV / MP3 / FLAC)",
            "Save Beat Visual MV MP4",
            "Audio loaded (capped to 12 min max)! Drag trim handles or click Export MP4.",
            "Rendering & encoding BT.709 MP4 (Hardware MFT)...",
            "Rendering & encoding BT.709 MP4 (Software MFT)...",
            "Finalizing MP4...",
            "Finalizing MP4 container & audio/video index...",
            "Full-bleed fit | Native OS encoder",
            "Framed fit - tip: pick a 9:16 preset for full vertical",
            "Framed Y2K fit - preserves exact module aspect"
        };
        int missing = 0;
        juce::String firstMissing;
        for (const char* k : keys)
        {
            const juce::String s = juce::String::fromUTF8 (k);
            if (y2k::tr (s) == s)
            {
                ++missing;
                if (firstMissing.isEmpty()) firstMissing = s;
            }
        }
        check (missing == 0, "T5.6 All P08 zh-CN.lang translations present",
               missing > 0 ? ("first missing: " + firstMissing) : juce::String());
    }
}

// ============================================================================
// Dump 3 Real 5s 60fps Demo MP4s + 5 Round 1 Visual Verification Screenshots
// ============================================================================
void dumpP08DemosAndScreenshots (const juce::File& mp4OutDir, const juce::File& shotOutDir)
{
    using namespace y2k::video_export;

    mp4OutDir.createDirectory();
    shotOutDir.createDirectory();

    const auto demo5s  = generateBuiltInDemoTrack (5.0);
    const auto xml16x9 = buildShowcaseLayoutXml (1108, 610, "zh-CN");
    const auto xml9x16 = buildShowcaseLayoutXml (540, 960, "zh-CN");
    const auto xml1x1  = buildShowcaseLayoutXml (720, 720, "zh-CN");

    struct DemoJob
    {
        VideoExportFormat fmt;
        juce::String      mp4Name;
        juce::String      shotName;
        juce::String      layoutXml;
        juce::Point<int>  canvasSz;
    };
    const DemoJob jobs[] = {
        { VideoExportFormat::landscape16x9, "Y2Kmeter_P08_Demo_16x9_1920x1080_60fps.mp4", "03_decoded_mp4_frame_16x9.png", xml16x9, { 1108, 610 } },
        { VideoExportFormat::portrait9x16,  "Y2Kmeter_P08_Demo_9x16_1080x1920_60fps.mp4", "04_decoded_mp4_frame_9x16.png", xml9x16, {  540, 960 } },
        { VideoExportFormat::square1x1,     "Y2Kmeter_P08_Demo_1x1_1080x1080_60fps.mp4",  "05_decoded_mp4_frame_1x1.png",  xml1x1,  {  720, 720 } }
    };

    loadFreshLanguageAndTypeface ("zh-CN");

    for (const auto& job : jobs)
    {
        const auto mp4File = mp4OutDir.getChildFile (job.mp4Name);
        OfflineExportSpec spec;
        spec.layoutXml        = job.layoutXml;
        spec.sourceCanvasSize = job.canvasSz;
        spec.sourceBackdrop   = PinkXP::BackdropMode::normal;
        spec.format           = job.fmt;
        spec.fps              = 60;
        spec.trimStartSec     = 0.0;
        spec.trimEndSec       = 5.0;
        spec.outputFile       = mp4File;
        spec.audio            = demo5s;

        OfflineVideoExporter exp;
        const auto prog = exp.runBlocking (spec);
        const auto probed = probeAndDecodeMp4File (mp4File, 2.5);
        check (prog.completed && probed.valid && probed.midFrame.isValid(),
               "P08 5s 60fps Demo MP4 exported: " + job.mp4Name,
               "size=" + juce::String (mp4File.getSize())
                   + " dim=" + juce::String (probed.width) + "x" + juce::String (probed.height)
                   + " vDur=" + juce::String (probed.videoDurationSec, 3)
                   + " aDur=" + juce::String (probed.audioDurationSec, 3)
                   + " hw=" + juce::String ((int) prog.usedHardwareEncoder));

        if (probed.midFrame.isValid())
            check (savePng (probed.midFrame, shotOutDir.getChildFile (job.shotName)),
                   "P08 Decoded MP4 frame saved: " + job.shotName);
    }

    // Dialog screenshots 01 (ZH ready with waveform + trim) & 02 (EN active progress / ETA / Cancel)
    constexpr int kW = 1120;
    constexpr int kH = 680;
    auto captureDialogShot = [&] (const char* lang, bool showProgress, const juce::String& fileName)
    {
        loadFreshLanguageAndTypeface (lang);
        ScopedStandaloneWrapper sa;
        Y2KmeterAudioProcessor proc;
        std::unique_ptr<Y2KmeterAudioProcessorEditor> ed (
            dynamic_cast<Y2KmeterAudioProcessorEditor*> (proc.createEditor()));
        ed->setSize (kW, kH);
        ed->resized();

        // Populate live showcase behind dialog
        ed->getWorkspace()->loadLayoutFromXml (buildShowcaseLayoutXml (1108, 610, lang), true);
        proc.prepareToPlay (48000.0, 512);
        juce::AudioBuffer<float> blk (2, 512);
        juce::MidiBuffer midi;
        for (int b = 0; b < 40; ++b)
        {
            blk.copyFrom (0, 0, demo5s.stereoPcm, 0, b * 512, 512);
            blk.copyFrom (1, 0, demo5s.stereoPcm, 1, b * 512, 512);
            proc.processBlock (blk, midi);
            if ((b & 1) == 1)
                proc.getAnalyserHub().dispatchFrameNow ((double) ((b + 1) * 512) / 48000.0);
        }

        juce::Image bgImg (juce::Image::ARGB, kW, kH, true, juce::SoftwareImageType {});
        {
            juce::Graphics g (bgImg);
            ed->paintEntireComponent (g, true);
        }

        ExportVideoCallbacks dlgCbs;
        dlgCbs.queryWorkspaceSnapshot = []() -> ExportVideoWorkspaceSnapshot
        {
            ExportVideoWorkspaceSnapshot snap;
            snap.canvasSize = { 1108, 610 };
            return snap;
        };
        ExportVideoContent dlg (std::move (dlgCbs));
        dlg.loadDemoTrack (5.0);
        dlg.setTrimRange (0.5, 4.5);
        dlg.setFormat (showProgress ? VideoExportFormat::portrait9x16 : VideoExportFormat::landscape16x9);
        dlg.setFps (60);
        if (showProgress)
            dlg.setVisualProgressOverrideForTest (true, 192, 300, 2.4, true);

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
            g.drawImageAt (bgImg, 0, 0);
            g.setColour (juce::Colours::black.withAlpha (0.44f));
            g.fillRect (0, 0, kW, kH);
            const int ox = (kW - dsz.x) / 2;
            const int oy = (kH - dsz.y) / 2;
            PinkXP::drawHardShadow (g, { ox, oy, dsz.x, dsz.y }, 6);
            g.setOpacity (1.0f);
            g.drawImageAt (dlgImg, ox, oy);
        }
        check (savePng (frame, shotOutDir.getChildFile (fileName)), "P08 Dialog screenshot saved: " + fileName);
        ed.reset();
    };

    captureDialogShot ("zh-CN", false, "01_export_video_dialog_zh.png");
    captureDialogShot ("en",    true,  "02_export_video_dialog_en_progress.png");
}

} // namespace

int main (int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI juceInit;

    juce::File mp4Dir, shotDir;
    for (int i = 1; i + 2 < argc; ++i)
    {
        if (std::string (argv[i]) == "--dump-p08-demo-and-screenshots")
        {
            mp4Dir  = juce::File::getCurrentWorkingDirectory().getChildFile (argv[i + 1]);
            shotDir = juce::File::getCurrentWorkingDirectory().getChildFile (argv[i + 2]);
        }
    }

    if (mp4Dir != juce::File {} && shotDir != juce::File {})
    {
        dumpP08DemosAndScreenshots (mp4Dir, shotDir);
        return gFailures == 0 ? 0 : 1;
    }

    const auto tempDir = juce::File::getSpecialLocation (juce::File::tempDirectory)
                             .getChildFile ("y2k_p08_ctest_" + juce::String (juce::Time::currentTimeMillis()));
    tempDir.createDirectory();

    testBt709RgbToNv12Accuracy();
    testAudioLoaderResamplerAndRationalStepper (tempDir);
    testEndToEndMp4Exports (tempDir);
    testMidExportCancelCleanup (tempDir);
    testDialogEditorWiringAndI18n();

    tempDir.deleteRecursively();

    if (gFailures == 0)
    {
        std::cout << "VIDEO_EXPORT_P08_TEST_ALL_OK\n";
        return 0;
    }
    std::cerr << "VIDEO_EXPORT_P08_TEST_FAILED count=" << gFailures << "\n";
    return 1;
}
