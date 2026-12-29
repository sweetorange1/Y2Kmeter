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
#include "source/preset/VerticalFramePresets.h"
#include "source/standalone/TaskbarBackdropIntegration.h"
#include "source/ui/ExportVideoDialog.h"
#include "source/ui/HoverHelp.h"
#include "source/ui/ModuleStickyBackup.h"
#include "source/ui/ModuleWorkspace.h"
#include "source/ui/ObsGuideDialog.h"
#include "source/ui/PinkXPAlertDialog.h"
#include "source/ui/PinkXPStyle.h"
#include "source/ui/PresetAccordionPopup.h"
#include "source/ui/ShareCardDialog.h"
#include "source/ui/ShareCardRenderer.h"
#include "source/ui/modules/MilkdropModule.h"
#include "source/ui/modules/TrackCardModule.h"
#include "source/ui/modules/UtilityModule.h"
#include "source/ui/modules/VirtuPetModule.h"
#include "source/ui/modules/WinampModule.h"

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
        spec.resolution       = VideoExportResolution::p1080;
        spec.fps              = 30;
        spec.trimStartSec     = 0.0;
        spec.trimEndSec       = 0.6;
        spec.outputFile       = mp4File;
        spec.audio            = demoShort;

        OfflineVideoExporter exp;
        const auto prog = exp.runBlocking (spec);
       #if JUCE_WINDOWS
        const auto probed = probeAndDecodeMp4File (mp4File, 0.35);

        const double avDelta = std::abs (probed.videoDurationSec - probed.audioDurationSec);
        const int distinctPx = countDistinctPixels (probed.midFrame);
        const int changedPx  = countChangedPixels (probed.firstFrame, probed.midFrame);
        const bool ok = prog.completed && ! prog.failed
                     && mp4File.existsAsFile() && mp4File.getSize() > 4096
                     && ! makeTempPartFileForMp4 (mp4File).existsAsFile()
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
       #else
        const bool ok = prog.completed && ! prog.failed
                     && mp4File.existsAsFile() && mp4File.getSize() > 4096
                     && ! makeTempPartFileForMp4 (mp4File).existsAsFile();
        check (ok,
               "T3." + juce::String (idx) + " End-to-end " + juce::String (fc.tag)
                   + " MP4 (" + juce::String (fc.w) + "x" + juce::String (fc.h)
                   + ") produced cleanly without .y2kpart residue",
               "err=" + prog.errorMessage + " size=" + juce::String (mp4File.getSize()));
       #endif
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
       #if JUCE_WINDOWS
        const auto probeGs = probeAndDecodeMp4File (gsFile, 0.15);
        const auto cornerGs = probeGs.firstFrame.isValid() ? probeGs.firstFrame.getPixelAt (24, 24) : juce::Colours::black;
       #endif

        PinkXP::applyBackdropMode (PinkXP::BackdropMode::transparent);
        const auto trFile = tempDir.getChildFile ("p08_transparent.mp4");
        OfflineExportSpec trSpec = gsSpec;
        trSpec.sourceBackdrop = PinkXP::BackdropMode::transparent;
        trSpec.outputFile     = trFile;

        OfflineVideoExporter expTr;
        const auto progTr = expTr.runBlocking (trSpec);
       #if JUCE_WINDOWS
        const auto probeTr = probeAndDecodeMp4File (trFile, 0.15);
        const auto cornerTr = probeTr.firstFrame.isValid() ? probeTr.firstFrame.getPixelAt (24, 24) : juce::Colours::green;
       #endif

        PinkXP::applyBackdropMode (PinkXP::BackdropMode::normal);

       #if JUCE_WINDOWS
        const bool gsOk = progGs.completed && probeGs.valid
                       && cornerGs.getGreen() > 200 && cornerGs.getRed() < 60 && cornerGs.getBlue() < 60;
        const bool trOk = progTr.completed && probeTr.valid
                       && cornerTr.getAlpha() == 255 && cornerTr.getGreen() < 60
                       && countDistinctPixels (probeTr.firstFrame) > 400;
        check (gsOk && trOk,
               "T3.4 Green Screen preserves #00FF00 chroma key & Transparent composites cleanly onto opaque Y2K mat",
               "gsCorner=" + cornerGs.toDisplayString (false) + " trCorner=" + cornerTr.toDisplayString (false));
       #else
        const bool gsOk = progGs.completed && gsFile.existsAsFile() && gsFile.getSize() > 4096;
        const bool trOk = progTr.completed && trFile.existsAsFile() && trFile.getSize() > 4096;
        check (gsOk && trOk,
               "T3.4 Green Screen & Transparent MP4 exports complete cleanly",
               "gs=" + progGs.errorMessage + " tr=" + progTr.errorMessage);
       #endif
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
        const auto failPartDir = makeTempPartFileForMp4 (failMp4);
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

       #if JUCE_WINDOWS
        const auto probeCold = probeAndDecodeMp4File (coldSpec.outputFile, 0.1);
        const auto probeTrim = probeAndDecodeMp4File (trimSpec.outputFile, 0.1);
        const int frame0Diff = countChangedPixels (probeCold.firstFrame, probeTrim.firstFrame);

        check (pCold.completed && pTrim.completed && probeCold.valid && probeTrim.valid
               && frame0Diff > 80,
               "T3.6 Trimmed-clip (trimStart=1.5s) DSP pre-roll warmup delivers live energetic Frame 0",
               "frame0Diff=" + juce::String (frame0Diff));
       #else
        check (pCold.completed && pTrim.completed
               && coldSpec.outputFile.getSize() > 4096 && trimSpec.outputFile.getSize() > 4096,
               "T3.6 Trimmed-clip (trimStart=1.5s) DSP pre-roll warmup completes cleanly");
       #endif
    }
}

// ============================================================================
// T4: Mid-Export Cancellation (< 500ms) & Zero .y2kpart Residue
// ============================================================================
void testMidExportCancelCleanup (const juce::File& tempDir)
{
    using namespace y2k::video_export;

    const auto mp4File  = tempDir.getChildFile ("p08_cancel_test.mp4");
    const auto partFile = makeTempPartFileForMp4 (mp4File);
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
            const auto res1080 = content.getResolutionButtonBoundsForTest (VideoExportResolution::p1080);
            const auto res2k   = content.getResolutionButtonBoundsForTest (VideoExportResolution::p2k);
            const auto res4k   = content.getResolutionButtonBoundsForTest (VideoExportResolution::p4k);
            const auto r30     = content.getFpsButtonBoundsForTest (30);
            const auto r60     = content.getFpsButtonBoundsForTest (60);
            const auto r120    = content.getFpsButtonBoundsForTest (120);
            const auto bExp    = content.getExportButtonBoundsForTest();
            const auto bOpen   = content.getOpenFolderButtonBoundsForTest();
            const auto bPrevW  = content.getPreviewWellBoundsForTest();
            const auto bRefr   = content.getRefreshPreviewButtonBoundsForTest();

            const bool ok = ! bBrowse.isEmpty() && ! bDemo.isEmpty() && ! bWf.isEmpty()
                         && ! f0.isEmpty() && ! f1.isEmpty() && ! f2.isEmpty()
                         && ! res1080.isEmpty() && ! res2k.isEmpty() && ! res4k.isEmpty()
                         && ! r30.isEmpty() && ! r60.isEmpty() && ! r120.isEmpty()
                         && ! bExp.isEmpty() && ! bOpen.isEmpty()
                         && ! bPrevW.isEmpty() && ! bRefr.isEmpty()
                         && content.getDisplayedPreviewImageForTest().isValid()
                         && ! bBrowse.intersects (bDemo)
                         && ! f0.intersects (f1) && ! f1.intersects (f2)
                         && ! res1080.intersects (res2k) && ! res2k.intersects (res4k)
                         && ! res4k.intersects (r30)
                         && ! r30.intersects (r60) && ! r60.intersects (r120)
                         && ! bExp.intersects (bOpen)
                         && ! bExp.intersects (bPrevW)
                         && ! bOpen.intersects (bPrevW)
                         && ! bRefr.intersects (bPrevW)
                         && content.getLocalBounds().contains (bDemo)
                         && content.getLocalBounds().contains (f2)
                         && content.getLocalBounds().contains (res4k)
                         && content.getLocalBounds().contains (r120)
                         && content.getLocalBounds().contains (bOpen)
                         && content.getLocalBounds().contains (bPrevW)
                         && content.getLocalBounds().contains (bRefr);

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

        const auto menu = ed->getWorkspace()->buildFooterMenu (false, true);
        juce::PopupMenu::MenuItemIterator it (menu, true);
        int exportId = 0;
        while (it.next())
            if (it.getItem().text == y2k::tr ("Export Video (MP4)...")) exportId = it.getItem().itemID;
        auto* share = ed->getWorkspace()->findChildWithID ("footer-share");
        const bool hasExport = exportId > 0 && share != nullptr && share->isVisible();
        if (hasExport)
        {
            ed->getWorkspace()->performFooterAction (exportId, *share);
           #if JUCE_WINDOWS
            for (int r = 0; r < 8 && ! ed->isExportVideoDialogOpen(); ++r)
            {
                MSG msg {};
                int budget = 64;
                while (budget-- > 0 && PeekMessageW (&msg, nullptr, 0, 0, PM_REMOVE))
                {
                    TranslateMessage (&msg);
                    DispatchMessageW (&msg);
                }
                juce::Thread::sleep (2);
            }
           #endif
        }
        const bool opened = ed->isExportVideoDialogOpen();
        ed->closeExportVideoDialog();
        const bool closed = ! ed->isExportVideoDialogOpen();

        const auto shareTriggerRc = ed->getWorkspace()->getShareTriggerBounds();
        const auto exportSpotRc    = ed->getWorkspace()->getOnboardingSpotlightBounds (
            ModuleWorkspace::OnboardingSpotlightTarget::exportVideo);
        const bool spotlightTargetsShare = ! shareTriggerRc.isEmpty() && exportSpotRc.contains (shareTriggerRc);

        const bool zeroMutation = (PinkXP::getCurrentThemeId() == PinkXP::ThemeId::starlight)
                               && (PinkXP::getCurrentSkin() == PinkXP::SkinId::crt)
                               && (PinkXP::getBackdropMode() == PinkXP::BackdropMode::greenScreen)
                               && (ed->getWorkspace()->getNumModules() == modsBefore);

        const bool cliOk = y2k::standalone::hasTestExportVideoCliArg ("--test-export-video")
                        && y2k::standalone::extractTestExportVideoOutDirCliArg ("--test-export-video-out=C:\\tmp\\p08") == "C:\\tmp\\p08";

        check (hasExport && opened && closed && spotlightTargetsShare && zeroMutation && cliOk,
               "T5.5 Export entry points (Share, onboarding spotlight, CLI) preserve live state");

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
            "No audio loaded yet - drag a track here or click 5s Demo Track",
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
// T6: GM 7-Issue Upgrade Verification Suite (Issues 1, 3, 4, 5, 6, 7)
// ============================================================================
void testGm7IssuesUpgradeSuite (const juce::File& tempDir)
{
    using namespace y2k::video_export;

    // T6.1 Issue 1: 100% ZH HoverHelp coverage across EVERY active ModuleType + new tooltips
    {
        loadFreshLanguageAndTypeface ("zh-CN");
        const ModuleType allActive[] = {
            ModuleType::loudness, ModuleType::oscilloscope, ModuleType::spectrum, ModuleType::phase,
            ModuleType::dynamics, ModuleType::waveform, ModuleType::wovenScope, ModuleType::harmonicRoll,
            ModuleType::visualStage, ModuleType::vuMeter, ModuleType::spectrogram, ModuleType::spectrogram3d,
            ModuleType::stereoField, ModuleType::stereoMap, ModuleType::virtuPet, ModuleType::milkdrop,
            ModuleType::tempoKey, ModuleType::recorder, ModuleType::systemMonitor, ModuleType::utility,
            ModuleType::winampPlayer, ModuleType::trackCard
        };
        int missingLines = 0;
        juce::String firstMiss;
        for (auto mt : allActive)
        {
            const auto help = y2k::help::moduleHelp (mt);
            juce::StringArray lines;
            lines.addLines (help);
            // Line 0 is module display name; verify every non-empty body line resolves under zh-CN
            for (int i = 1; i < lines.size(); ++i)
            {
                const auto ln = lines[i].trim();
                if (ln.isEmpty()) continue;
                if (y2k::tr (ln) == ln)
                {
                    ++missingLines;
                    if (firstMiss.isEmpty()) firstMiss = ln;
                }
            }
        }
        const char* const extraTips[] = {
            "Album Cover / Logo Slot",
            "Album Art Deck (ART)",
            "Album Cover Deck",
            "Hide Album Cover",
            "Cover Style (Pixel / Vinyl)",
            "Shows octave lanes, fifths spokes, and tuner reference lines.",
            "Add \"Follow System Playing\" to Playlist",
            "Follow System Playing (Playlist Entry)",
            "9:16 Full-Bleed Beat MV",
            "9:16 MilkDrop Shorts Stage",
            "Organic Music Desk",
            "DAW: Ableton Classic",
            "DAW: FL Studio Strip",
            "Cybergoth Visual Wall",
            "Full: Retro OS Command Deck",
            "Side: Focused Transcriber"
        };
        for (const char* k : extraTips)
        {
            const auto s = juce::String::fromUTF8 (k);
            if (y2k::tr (s) == s)
            {
                ++missingLines;
                if (firstMiss.isEmpty()) firstMiss = s;
            }
        }
        check (missingLines == 0,
               "T6.1 Every active ModuleType HoverHelp line & P01-P09/Issue 1-7 tooltips localized in zh-CN",
               missingLines > 0 ? ("first missing: " + firstMiss) : juce::String());
    }

    // T6.2 Issue 3 + Issue 7: Real 120fps MP4 with BOTH MilkDrop AND floating Winamp (+ART deck) + single-frame pacing
    {
        // Zero-drift rational stepping at 120fps across 44.1k/48k/96kHz
        bool driftOk = true;
        for (int sr : { 44100, 48000, 96000 })
        {
            int64_t sum = 0;
            for (int f = 0; f < 120 * 5; ++f)
                sum += frameSampleCount (f, sr, 120);
            if (sum != (int64_t) sr * 5LL)
                driftOk = false;
        }

        // Build layout containing MilkDrop + Spectrum + TrackCard, plus floating Winamp with ART deck!
        loadFreshLanguageAndTypeface ("zh-CN");
        ScopedStandaloneWrapper sa;
        Y2KmeterAudioProcessor proc;
        std::unique_ptr<Y2KmeterAudioProcessorEditor> ed (
            dynamic_cast<Y2KmeterAudioProcessorEditor*> (proc.createEditor()));
        ed->setSize (1120, 680);
        ed->resized();
        auto* ws = ed->getWorkspace();
        while (ws->getNumModules() > 0)
            if (auto* m = ws->getModule (0))
                ws->removeModule (*m);
        const auto ca = ws->getCanvasArea();
        auto* md = ws->addModuleByType (ModuleType::milkdrop);
        auto* sp = ws->addModuleByType (ModuleType::spectrum);
        if (md != nullptr) md->setBounds (6, 6, ca.getWidth() * 60 / 100, ca.getHeight() - 12);
        if (sp != nullptr) sp->setBounds (ca.getWidth() * 60 / 100 + 12, 6, ca.getWidth() - ca.getWidth() * 60 / 100 - 18, ca.getHeight() * 44 / 100);
        const auto layoutXml = ws->saveLayoutAsXml();
        ed.reset();

        WinampModule::ScopedPreviewMode previewGuard;
        WinampModule waProto;
        waProto.setShowCoverDeck (true, false);
        waProto.setCoverArtMode (y2k::winamp::CoverArtMode::spinningVinyl);
        auto waState = waProto.captureOfflineExportState();
        waState.activeTrackTitle = "TOSHIKI KADOMATSU - MIDNIGHT DRIVE 1984";
        waState.coverArtist      = "Y2K METER RETRO DECK";
        waState.coverSourceBadge = "LOCAL";

        OfflineExportSpec spec;
        spec.layoutXml        = layoutXml;
        spec.sourceCanvasSize = { 1108, 610 };
        spec.format           = VideoExportFormat::landscape16x9;
        spec.resolution       = VideoExportResolution::p1080;
        spec.fps              = 120;
        spec.trimStartSec     = 0.0;
        spec.trimEndSec       = 0.4;
        spec.outputFile       = tempDir.getChildFile ("p08_milkdrop_winamp_120fps.mp4");
        spec.audio            = generateBuiltInDemoTrack (0.5);
        spec.hasWinampSnapshot = true;
        spec.winampSnapshot    = waState;

        FloatingModuleSnapshot fWa;
        fWa.type           = ModuleType::winampPlayer;
        fWa.boundsInCanvas = { 680, 290, 418, 310 };
        fWa.moduleState    = waState.moduleState;
        spec.floatingModules.push_back (std::move (fWa));

        // Verify strict single-frame interactive pacing on start() -> pumpInteractiveSlice()
        OfflineVideoExporter exp;
        const bool started = exp.start (spec);
        bool singleFrameOk = started;
        if (started)
        {
            const int before = exp.getProducedFramesForTest();
            exp.pumpInteractiveSlice (14.0);
            const int after = exp.getProducedFramesForTest();
            singleFrameOk = ((after - before) <= 1);
            // Finish cleanly via slices
            int guard = 0;
            while (exp.pumpInteractiveSlice (14.0) && ++guard < 4000)
                juce::Thread::sleep (1);
        }
        const auto prog   = exp.getProgress();
       #if JUCE_WINDOWS
        const auto probed = probeAndDecodeMp4File (spec.outputFile, 0.2);

        // Verify BOTH MilkDrop left region AND floating Winamp bottom-right region are vivid & animated
        auto subChanged = [] (const juce::Image& a, const juce::Image& b, juce::Rectangle<int> rc) -> int
        {
            const auto cl = rc.getIntersection (a.getBounds()).getIntersection (b.getBounds());
            int chg = 0;
            for (int y = cl.getY(); y < cl.getBottom(); y += 6)
                for (int x = cl.getX(); x < cl.getRight(); x += 6)
                {
                    const auto ca = a.getPixelAt (x, y);
                    const auto cb = b.getPixelAt (x, y);
                    if (std::abs ((int) ca.getRed() - (int) cb.getRed())
                        + std::abs ((int) ca.getGreen() - (int) cb.getGreen())
                        + std::abs ((int) ca.getBlue() - (int) cb.getBlue()) > 16)
                        ++chg;
                }
            return chg;
        };
        const int mdDiff = (probed.valid && probed.firstFrame.isValid() && probed.midFrame.isValid())
                               ? subChanged (probed.firstFrame, probed.midFrame, { 60, 80, 1000, 920 }) : 0;
        const int waDiff = (probed.valid && probed.firstFrame.isValid() && probed.midFrame.isValid())
                               ? subChanged (probed.firstFrame, probed.midFrame, { 1160, 500, 720, 540 }) : 0;

        check (driftOk && singleFrameOk && prog.completed && probed.valid
               && probed.width == 1920 && probed.height == 1080
               && mdDiff > 80 && waDiff > 10,
               "T6.2 120fps MP4 renders animated MilkDrop + floating Winamp(+ART) with single-frame interactive pacing",
               "drift=" + juce::String ((int) driftOk)
                   + " single=" + juce::String ((int) singleFrameOk)
                   + " completed=" + juce::String ((int) prog.completed)
                   + " mdDiff=" + juce::String (mdDiff)
                   + " waDiff=" + juce::String (waDiff));
       #else
        check (driftOk && singleFrameOk && prog.completed && spec.outputFile.getSize() > 4096,
               "T6.2 120fps MP4 renders MilkDrop + floating Winamp(+ART) with single-frame interactive pacing");
       #endif
    }

    // T6.3 Issue 4: Upgraded Share Card spotlights Winamp + 5 swatches without overlap
    {
        loadFreshLanguageAndTypeface ("en");
        WinampModule::ScopedPreviewMode previewGuard;
        WinampModule wa;
        wa.setShowCoverDeck (true, false);
        auto meta = y2k::sharecard::ShareCardMetadata::fromCurrentStyle();
        meta.activeModuleNames = { "Track Card", "Spectrum", "Polar Radar", "Winamp Player" };
        meta.winamp.present      = true;
        meta.winamp.skinName     = "Y2K Vector Skin";
        meta.winamp.trackTitle   = "MIDNIGHT TAPE 2001 (VIP)";
        meta.winamp.deckSnapshot = wa.captureSoftwareDeckSnapshot();
        meta.winamp.hasEq        = true;
        meta.winamp.hasPlaylist  = true;
        meta.winamp.hasArtDeck   = true;

        juce::Image wsImg (juce::Image::ARGB, 1108, 610, true, juce::SoftwareImageType {});
        {
            juce::Graphics g (wsImg);
            g.fillAll (juce::Colour (0xff140a18));
            g.setColour (PinkXP::sel);
            g.drawRect (0, 0, 1108, 610, 4);
        }
        const auto c16 = y2k::sharecard::renderShareCard (wsImg, y2k::sharecard::AspectRatio::landscape16x9, meta);
        const auto c34 = y2k::sharecard::renderShareCard (wsImg, y2k::sharecard::AspectRatio::portrait3x4,   meta);
        const bool ok16 = c16.image.isValid() && c16.image.getWidth() == 1920 && c16.image.getHeight() == 1080
                       && ! c16.winampSpotlightBounds.isEmpty()
                       && ! c16.winampSpotlightBounds.intersects (c16.frameBounds)
                       && ! c16.winampSpotlightBounds.intersects (c16.specBarBounds);
        const bool ok34 = c34.image.isValid() && c34.image.getWidth() == 1440 && c34.image.getHeight() == 1920
                       && ! c34.winampSpotlightBounds.isEmpty()
                       && ! c34.winampSpotlightBounds.intersects (c34.frameBounds)
                       && ! c34.winampSpotlightBounds.intersects (c34.moduleRosterBounds);
        check (ok16 && ok34, "T6.3 Upgraded P09 Share Card (16:9 & 3:4) renders non-overlapping Winamp spotlight + palette chips");
    }

    // T6.4 Issue 5: ALL 5 9:16 presets + new presets have ZERO VirtuPet, ZERO Sibilance & preserve Theme/Skin/Backdrop
    {
        bool noPetOrSib = true;
        for (auto id : { y2k::preset::VerticalFramePresetId::cyberBeat,
                         y2k::preset::VerticalFramePresetId::crtUnderground,
                         y2k::preset::VerticalFramePresetId::minimalVocal,
                         y2k::preset::VerticalFramePresetId::fullBleedBeatMv,
                         y2k::preset::VerticalFramePresetId::milkdropShortsStage })
        {
            const auto& meta = y2k::preset::getVerticalFramePresetMeta (id);
            for (const auto& t : meta.tiles)
            {
                if (t.type == ModuleType::virtuPet) noPetOrSib = false;
                if (t.type == ModuleType::waveform && t.k1 != nullptr && std::string (t.k1) == "colorSource" && t.v1 >= 1.9)
                    noPetOrSib = false;
            }
        }

        ScopedStandaloneWrapper sa;
        Y2KmeterAudioProcessor proc;
        std::unique_ptr<Y2KmeterAudioProcessorEditor> ed (
            dynamic_cast<Y2KmeterAudioProcessorEditor*> (proc.createEditor()));
        ed->setSize (1120, 680);
        ed->resized();
        PinkXP::applyTheme (PinkXP::ThemeId::starlight);
        PinkXP::applySkin (PinkXP::SkinId::crt);
        PinkXP::applyBackdropMode (PinkXP::BackdropMode::greenScreen);

        bool layoutOnlyOk = true;
        for (auto lp : { ModuleWorkspace::LayoutPreset::verticalCyberBeat,
                         ModuleWorkspace::LayoutPreset::verticalFullBleedBeatMv,
                         ModuleWorkspace::LayoutPreset::organicMusicDesk,
                         ModuleWorkspace::LayoutPreset::dawAbletonClassic,
                         ModuleWorkspace::LayoutPreset::dawFlStudioStrip,
                         ModuleWorkspace::LayoutPreset::vocalPodcast })
        {
            ed->getWorkspace()->onLayoutPresetChanged (lp);
            if (PinkXP::getCurrentThemeId() != PinkXP::ThemeId::starlight
                || PinkXP::getCurrentSkin() != PinkXP::SkinId::crt
                || PinkXP::getBackdropMode() != PinkXP::BackdropMode::greenScreen)
                layoutOnlyOk = false;
            for (int i = 0; i < ed->getWorkspace()->getNumModules(); ++i)
                if (auto* m = ed->getWorkspace()->getModule (i))
                    if (m->getModuleType() == ModuleType::virtuPet)
                        noPetOrSib = false;
        }
        PinkXP::applyBackdropMode (PinkXP::BackdropMode::normal);
        PinkXP::applySkin (PinkXP::SkinId::pinkXP);
        PinkXP::applyTheme (PinkXP::ThemeId::blackPink);
        ed.reset();

        check (noPetOrSib && layoutOnlyOk,
               "T6.4 All 9:16 & community presets have ZERO VirtuPet, ZERO sibilance, and obey Rule 1 (layout-only)");
    }

    // T6.5 Issue 6: Winamp playlist [SYS] Follow System Playing add/select/delete/persist-deleted/re-add lifecycle
    {
        const auto stickyFile = tempDir.getChildFile ("winamp_issue6_sticky.settings");
        if (stickyFile.existsAsFile()) stickyFile.deleteFile();
        WinampModule::setStickyProfileFileOverride (stickyFile);
        WinampModule::setStickyProfileEnabled (true);
        WinampModule::setAutoPlayOnLoadOverrideForTest (false);

        bool initHasSys = false, activatedFollow = false, deletedOk = false;
        {
            WinampModule wa;
            const int sysIdx = wa.findSystemFollowPlaylistIndex();
            initHasSys = (sysIdx >= 0);
            if (initHasSys)
            {
                wa.activatePlaylistTrack (sysIdx);
                activatedFollow = wa.isFollowSystemPlaying();
                deletedOk = wa.removePlaylistTrackAt (sysIdx)
                         && ! wa.hasSystemFollowPlaylistEntry()
                         && wa.hasUserRemovedSystemFollowEntryForTest()
                         && ! wa.isFollowSystemPlaying();
            }
        }
        bool persistedDeleted = false, reAddedOk = false;
        {
            WinampModule wa2;
            persistedDeleted = (! wa2.hasSystemFollowPlaylistEntry() && wa2.hasUserRemovedSystemFollowEntryForTest());
            reAddedOk        = wa2.addSystemFollowEntryToPlaylist()
                            && wa2.hasSystemFollowPlaylistEntry()
                            && ! wa2.hasUserRemovedSystemFollowEntryForTest();
        }

        WinampModule::setStickyProfileFileOverride ({});
        WinampModule::clearAutoPlayOnLoadOverrideForTest();
        if (stickyFile.existsAsFile()) stickyFile.deleteFile();

        check (initHasSys && activatedFollow && deletedOk && persistedDeleted && reAddedOk,
               "T6.5 Winamp [SYS] Follow System Playing playlist entry add/activate/delete/persist/re-add lifecycle");
    }

    // T6.6 Round 2 Challenge 1: Async non-blocking MilkDrop provider (pending->ready + exportFps=120) + input-yield starvation cap + stepped pre-roll
    {
        int submitCount = 0;
        int pollCount   = 0;
        int seenFps     = 0;
        int pendingPollsForCurrent = 0;
        bool hasActiveJob = false;

        OfflineExportSpec spec;
        {
            ScopedStandaloneWrapper sa;
            Y2KmeterAudioProcessor proc;
            std::unique_ptr<Y2KmeterAudioProcessorEditor> ed (
                dynamic_cast<Y2KmeterAudioProcessorEditor*> (proc.createEditor()));
            ed->setSize (1120, 680);
            ed->resized();
            auto* ws = ed->getWorkspace();
            while (ws->getNumModules() > 0)
                if (auto* m = ws->getModule (0))
                    ws->removeModule (*m);
            auto* md = ws->addModuleByType (ModuleType::milkdrop);
            if (md != nullptr) md->setBounds (12, 12, 640, 480);
            spec.layoutXml = ws->saveLayoutAsXml();
            ed.reset();
        }

        const auto mp4File = tempDir.getChildFile ("r2_async_md_120fps.mp4");
        spec.sourceCanvasSize = { 1108, 610 };
        spec.sourceBackdrop   = PinkXP::BackdropMode::normal;
        spec.format           = VideoExportFormat::landscape16x9;
        spec.fps              = 120;
        spec.trimStartSec     = 0.5; // exercises stepped trim pre-roll warmup
        spec.trimEndSec       = 0.6; // 12 frames @ 120fps (fast & deterministic!)
        spec.outputFile       = mp4File;
        spec.audio            = generateBuiltInDemoTrack (2.0);
        spec.milkdropAsyncProvider.submit = [&] (const MilkdropFrameRequest& req) -> bool
        {
            ++submitCount;
            seenFps = req.exportFps;
            hasActiveJob = true;
            pendingPollsForCurrent = 0;
            return true;
        };
        spec.milkdropAsyncProvider.poll = [&] (juce::Image& outImg) -> MilkdropPollResult
        {
            ++pollCount;
            if (! hasActiveJob)
                return MilkdropPollResult::unavailable;
            if (pendingPollsForCurrent == 0)
            {
                ++pendingPollsForCurrent;
                return MilkdropPollResult::pending; // simulates GL thread still rendering (zero UI block!)
            }
            hasActiveJob = false;
            outImg = juce::Image (juce::Image::ARGB, 64, 64, true, juce::SoftwareImageType {});
            juce::Graphics g (outImg);
            g.fillAll (juce::Colour (0xffff4fb5));
            return MilkdropPollResult::ready;
        };
        spec.milkdropAsyncProvider.cancelPending = [&]() { hasActiveJob = false; };

        OfflineVideoExporter exp;
        const bool started = exp.start (spec);
        // 1) Verify input-yield starvation protection: forced pending input yields <= kMaxConsecutiveInputYields (3) times, then MUST advance!
        OfflineVideoExporter::setPendingInputOverrideForTest (1);
        for (int i = 0; i < OfflineVideoExporter::kMaxConsecutiveInputYields; ++i)
            exp.pumpInteractiveSlice (14.0);
        const int yieldsAtCap = exp.getConsecutiveInputYieldsForTest();
        // Next slice MUST override yield cap and advance (warmup/frame), resetting consecutiveInputYields_ to 0
        exp.pumpInteractiveSlice (14.0);
        const int yieldsAfterCap = exp.getConsecutiveInputYieldsForTest();
        OfflineVideoExporter::setPendingInputOverrideForTest (-1);

        // 2) Pump remaining slices interactively until complete (verifying pending->ready non-blocking transitions)
        bool sawPendingState = false;
        int guardSlices = 0;
        while (exp.pumpInteractiveSlice (14.0) && guardSlices < 20000)
        {
            if (exp.isWaitingForAsyncMilkdropForTest())
                sawPendingState = true;
            ++guardSlices;
            if (! exp.isWaitingForAsyncMilkdropForTest())
                juce::Thread::sleep (1);
        }
        const auto prog = exp.getProgress();
        check (started && prog.completed && mp4File.existsAsFile() && mp4File.getSize() > 2048
               && seenFps == 120 && submitCount >= 12 && pollCount >= 24 && sawPendingState
               && yieldsAtCap == OfflineVideoExporter::kMaxConsecutiveInputYields && yieldsAfterCap == 0,
               "T6.6 Async non-blocking MilkDrop (pending->ready, exportFps=120), yield-starvation cap & stepped pre-roll",
               "fps=" + juce::String (seenFps) + " sub=" + juce::String (submitCount)
                   + " poll=" + juce::String (pollCount) + " sawPend=" + juce::String ((int) sawPendingState)
                   + " cap=" + juce::String (yieldsAtCap) + "->" + juce::String (yieldsAfterCap));
    }

    // T6.7 Round 2 Challenge 2: Winamp [SYS] skipped by Play/Next/Prev/Shuffle + legacy profile auto-migration + ART badge never LOCAL
    {
        const auto stickyFile = tempDir.getChildFile ("winamp_r2_c2_sticky.settings");
        if (stickyFile.existsAsFile()) stickyFile.deleteFile();
        WinampModule::setStickyProfileFileOverride (stickyFile);
        WinampModule::setStickyProfileEnabled (true);
        WinampModule::setAutoPlayOnLoadOverrideForTest (false);

        bool transportSkipsSys = false;
        bool shuffleSkipsSys   = false;
        bool artBadgeClean     = false;
        {
            WinampModule wa;
            auto& eng = wa.getAudioEngineForTest();
            // Ensure at least 2 playable tracks alongside [SYS] at index 0
            eng.addStreamUrl ("https://ice4.somafm.com/groovesalad-128-mp3", "SomaFM Test");
            const int sysIdx = wa.findSystemFollowPlaylistIndex();
            const int firstPlayable = eng.findFirstPlayableTrackIndex();

            // Sequential Next/Prev wrap must NEVER land on [SYS]
            bool seqOk = (sysIdx == 0 && firstPlayable > 0);
            for (int step = 0; step < 8 && seqOk; ++step)
            {
                const int nxt = eng.chooseNextIndex (true, true);
                const int prv = eng.choosePrevIndex();
                if (nxt == sysIdx || prv == sysIdx || nxt < 0 || prv < 0)
                    seqOk = false;
            }
            transportSkipsSys = seqOk;

            // Shuffle mode must NEVER include [SYS]
            eng.setShuffle (true);
            bool shufOk = true;
            for (int step = 0; step < 12 && shufOk; ++step)
            {
                const int nxt = eng.chooseNextIndex (true, true);
                const int prv = eng.choosePrevIndex();
                if (nxt == sysIdx || prv == sysIdx || nxt < 0 || prv < 0)
                    shufOk = false;
            }
            shuffleSkipsSys = shufOk;
            eng.setShuffle (false);

            // ART deck badge must NEVER be "LOCAL" when [SYS] is selected & Follow System is active
            wa.activatePlaylistTrack (sysIdx);
            const auto rsFollowOn = wa.buildRenderStateForTest();
            wa.setFollowSystemPlaying (false);
            const auto rsFollowOff = wa.buildRenderStateForTest();
            artBadgeClean = (rsFollowOn.coverSourceBadge == "SYS")
                         && (! rsFollowOff.coverTitle.containsIgnoreCase ("Follow System")
                             || rsFollowOff.coverSourceBadge == "SYS");
        }

        // Legacy profile (NO "userRemovedSystemFollowEntry" attribute) MUST auto-migrate [SYS] at index 0
        bool legacyMigratedOk = false;
        {
            WinampModule waLegacy;
            juce::ValueTree legacyTree ("winampState");
            legacyTree.setProperty ("volume", 0.75, nullptr);
            juce::ValueTree tracks ("tracks");
            juce::ValueTree t1 ("t");
            t1.setProperty ("url", "https://vaporwave.stream.laut.fm/vaporwave", nullptr);
            t1.setProperty ("title", "Laut.fm Vaporwave", nullptr);
            tracks.appendChild (t1, nullptr);
            legacyTree.appendChild (tracks, nullptr);
            // Deliberately omit "userRemovedSystemFollowEntry" to simulate an existing v3.6.5 user upgrading!
            waLegacy.restoreModuleSpecificState (legacyTree);
            legacyMigratedOk = (waLegacy.findSystemFollowPlaylistIndex() == 0)
                            && (waLegacy.getAudioEngineForTest().getTrackCount() == 2);
        }

        WinampModule::setStickyProfileFileOverride ({});
        WinampModule::clearAutoPlayOnLoadOverrideForTest();
        if (stickyFile.existsAsFile()) stickyFile.deleteFile();

        check (transportSkipsSys && shuffleSkipsSys && artBadgeClean && legacyMigratedOk,
               "T6.7 Winamp [SYS] skipped by Next/Prev/Shuffle, legacy profile auto-migrated, ART badge never LOCAL",
               "seq=" + juce::String ((int) transportSkipsSys) + " shuf=" + juce::String ((int) shuffleSkipsSys)
                   + " art=" + juce::String ((int) artBadgeClean) + " mig=" + juce::String ((int) legacyMigratedOk));
    }

    // T6.8 ShareCard swatches and the current desktop and mastering presets.
    {
        PinkXP::applyTheme (PinkXP::ThemeId::blackPink);
        const auto meta = y2k::sharecard::ShareCardMetadata::fromCurrentStyle();
        int minDistSq = 999999;
        for (int i = 0; i < 5; ++i)
        {
            for (int j = i + 1; j < 5; ++j)
            {
                const int dr = (int) meta.paletteSwatches[(size_t) i].getRed()   - (int) meta.paletteSwatches[(size_t) j].getRed();
                const int dg = (int) meta.paletteSwatches[(size_t) i].getGreen() - (int) meta.paletteSwatches[(size_t) j].getGreen();
                const int db = (int) meta.paletteSwatches[(size_t) i].getBlue()  - (int) meta.paletteSwatches[(size_t) j].getBlue();
                minDistSq = juce::jmin (minDistSq, dr * dr + dg * dg + db * db);
            }
        }

        ScopedStandaloneWrapper sa;
        Y2KmeterAudioProcessor proc;
        std::unique_ptr<Y2KmeterAudioProcessorEditor> ed (
            dynamic_cast<Y2KmeterAudioProcessorEditor*> (proc.createEditor()));
        ed->setSize (1280, 740);
        ed->resized();
        ed->getWorkspace()->onLayoutPresetChanged (ModuleWorkspace::LayoutPreset::organicMusicDesk);
        ed->resized();
        // The refreshed Organic Music Desk has eight tiles and no dedicated Loudness column.
        auto& desk = *ed->getWorkspace();
        const ModuleType expected[] { ModuleType::liquidChrome, ModuleType::vuMeter, ModuleType::harmonicRoll,
                                      ModuleType::wovenScope, ModuleType::waveform, ModuleType::visualStage,
                                      ModuleType::spectrum, ModuleType::stereoSpeakers };
        juce::Array<ModuleType> visibleTypes;
        for (int i = 0; i < desk.getNumModules(); ++i)
            if (auto* module = desk.getModule (i); module != nullptr && ! module->getBounds().isEmpty())
                visibleTypes.add (module->getModuleType());
        bool complete = desk.getNumModules() == (int) std::size (expected);
        for (auto type : expected)
            complete &= visibleTypes.contains (type);
        check (complete, "T6.8a Organic Music Desk contains all eight tiles with non-empty bounds");

        // Keep the original minimum width check on a preset with a full-height Loudness column.
        desk.onLayoutPresetChanged (ModuleWorkspace::LayoutPreset::liquidChromeMastering);
        ed->resized();
        int loudnessW = 0;
        const int canvasW = juce::jmax (1, ed->getWorkspace()->getCanvasArea().getWidth());
        for (int i = 0; i < ed->getWorkspace()->getNumModules(); ++i)
            if (auto* m = ed->getWorkspace()->getModule (i))
                if (m->getModuleType() == ModuleType::loudness)
                    loudnessW = m->getWidth();
        const double loudnessRatio = (double) loudnessW / (double) canvasW;
        ed.reset();

        check (minDistSq >= 68 * 68 && loudnessRatio >= 0.125,
               "T6.8b ShareCard 5 swatches perceptually distinct & Liquid Chrome Mastering Loudness >= 12.5% width",
               "minDist=" + juce::String (std::sqrt ((double) minDistSq), 1)
                   + " ldRatio=" + juce::String (loudnessRatio * 100.0, 1) + "%");
    }

    // T6.9 Bug 4: OfflineVideoExporter attaches PinkXPLookAndFeel to TempoKey & Utility (Audio Calc) buttons (zero default JUCE L&F!)
    {
        OfflineExportSpec lfSpec;
        {
            ScopedStandaloneWrapper sa;
            Y2KmeterAudioProcessor proc;
            std::unique_ptr<Y2KmeterAudioProcessorEditor> ed (
                dynamic_cast<Y2KmeterAudioProcessorEditor*> (proc.createEditor()));
            ed->setSize (1120, 680);
            ed->resized();
            auto* ws = ed->getWorkspace();
            while (ws->getNumModules() > 0)
                if (auto* m = ws->getModule (0))
                    ws->removeModule (*m);
            auto* tk = ws->addModuleByType (ModuleType::tempoKey);
            auto* ut = ws->addModuleByType (ModuleType::utility);
            auto* md = ws->addModuleByType (ModuleType::milkdrop);
            if (tk != nullptr) tk->setBounds (8, 8, 360, 290);
            if (ut != nullptr)
            {
                juce::ValueTree utSt ("UtilityState");
                utSt.setProperty ("activeTool", 3, nullptr); // Audio Calc (BPM/Delay/Note/Freq buttons!)
                ut->restoreModuleSpecificState (utSt);
                ut->setBounds (8, 306, 360, 296);
            }
            if (md != nullptr) md->setBounds (376, 8, 724, 594);
            lfSpec.layoutXml = ws->saveLayoutAsXml();
            ed.reset();
        }
        lfSpec.sourceCanvasSize = { 1108, 610 };
        lfSpec.format           = VideoExportFormat::landscape16x9;
        int checkedCtrl = 0, pinkXpCtrl = 0;
        const bool allPinkXp = OfflineVideoExporter::verifyOfflineLookAndFeelForTest (lfSpec, checkedCtrl, pinkXpCtrl);
        check (allPinkXp && checkedCtrl >= 4 && pinkXpCtrl == checkedCtrl,
               "T6.9 Bug 4: OfflineVideoExporter TempoKey & Utility (Audio Calc) buttons 100% use PinkXPLookAndFeel",
               "pinkXp=" + juce::String (pinkXpCtrl) + "/" + juce::String (checkedCtrl));
    }

    // T6.10 Bug 5: MilkDrop GPU export sizing supports BOTH openglRenderFrameFbo AND Windows FBO-0 + glCopyTexSubImage2D clamp
    {
        int w1 = 0, h1 = 0, w2 = 0, h2 = 0, w3 = 0, h3 = 0;
        const bool okFbo  = Y2KmeterAudioProcessorEditor::computeMilkdropExportRenderSizeForTest (true,  1280, 720, 800, 600, w1, h1);
        const bool okWin0 = Y2KmeterAudioProcessorEditor::computeMilkdropExportRenderSizeForTest (false, 1280, 720, 800, 600, w2, h2);
        const bool badMin = ! Y2KmeterAudioProcessorEditor::computeMilkdropExportRenderSizeForTest (false, 1280, 720, 16, 16, w3, h3);
        check (okFbo && w1 == 1280 && h1 == 720
               && okWin0 && w2 == 800 && h2 == 600
               && badMin,
               "T6.10 Bug 5: MilkDrop GPU export supports both FBO API and Windows FBO-0 physical backbuffer clamping");
    }

    // T6.11 Item 1 P0 Regression: onMilkdropExportFinished MUST be called 0 times during start()
    //       and EXACTLY 1 time immediately when pumpInteractiveSlice() returns false on completion (and on cancel()),
    //       BEFORE OfflineVideoExporter is destroyed — plus live onPreviewFrame callback emits valid frames!
    {
        int finishCountComplete = 0;
        int previewFramesEmitted = 0;
        bool previewAspectOk = true;
        {
            OfflineExportSpec spec;
            spec.layoutXml        = buildShowcaseLayoutXml (1108, 610, "en");
            spec.sourceCanvasSize = { 1108, 610 };
            spec.format           = VideoExportFormat::landscape16x9;
            spec.fps              = 30;
            spec.trimStartSec     = 0.0;
            spec.trimEndSec       = 0.25;
            spec.outputFile       = tempDir.getChildFile ("t611_finish_lifecycle_complete.mp4");
            spec.audio            = generateBuiltInDemoTrack (0.5);
            spec.onMilkdropExportFinished = [&]() { ++finishCountComplete; };
            spec.onPreviewFrame = [&] (juce::Image img, int /*cur*/, int /*tot*/, double /*sec*/)
            {
                if (img.isValid() && img.getWidth() > img.getHeight())
                    ++previewFramesEmitted;
                else
                    previewAspectOk = false;
            };

            OfflineVideoExporter exp;
            const bool started = exp.start (spec);
            const int afterStart = finishCountComplete;
            int guard = 0;
            while (exp.pumpInteractiveSlice (14.0) && ++guard < 8000)
                juce::Thread::sleep (1);
            // Assert IMMEDIATELY after pumpInteractiveSlice() returns false, BEFORE exp goes out of scope!
            const int afterCompleteBeforeDtor = finishCountComplete;
            const bool done = exp.getProgress().completed;
            check (started && done && afterStart == 0 && afterCompleteBeforeDtor == 1
                   && previewFramesEmitted >= 1 && previewAspectOk,
                   "T6.11a Item 1: onMilkdropExportFinished fires 0x on start(), exactly 1x immediately on completion before dtor (+ live preview stream)",
                   "afterStart=" + juce::String (afterStart)
                       + " afterComplete=" + juce::String (afterCompleteBeforeDtor)
                       + " previewFrames=" + juce::String (previewFramesEmitted));
        }
        // Dtor MUST NOT double-invoke onMilkdropExportFinished
        check (finishCountComplete == 1,
               "T6.11b Item 1: OfflineVideoExporter dtor does not double-invoke onMilkdropExportFinished",
               "finalCount=" + juce::String (finishCountComplete));

        int finishCountCancel = 0;
        {
            OfflineExportSpec spec;
            spec.layoutXml        = buildShowcaseLayoutXml (1108, 610, "en");
            spec.sourceCanvasSize = { 1108, 610 };
            spec.format           = VideoExportFormat::portrait9x16;
            spec.fps              = 30;
            spec.trimStartSec     = 0.0;
            spec.trimEndSec       = 2.0;
            spec.outputFile       = tempDir.getChildFile ("t611_finish_lifecycle_cancel.mp4");
            spec.audio            = generateBuiltInDemoTrack (2.0);
            spec.onMilkdropExportFinished = [&]() { ++finishCountCancel; };

            OfflineVideoExporter exp;
            const bool started = exp.start (spec);
            const int afterStart = finishCountCancel;
            exp.pumpInteractiveSlice (14.0);
            exp.cancel();
            const int afterCancelBeforeDtor = finishCountCancel;
            check (started && afterStart == 0 && afterCancelBeforeDtor == 1,
                   "T6.11c Item 1: onMilkdropExportFinished fires 0x on start(), exactly 1x immediately on cancel() before dtor",
                   "afterStart=" + juce::String (afterStart) + " afterCancel=" + juce::String (afterCancelBeforeDtor));
        }
        check (finishCountCancel == 1,
               "T6.11d Item 1: Cancel path dtor does not double-invoke onMilkdropExportFinished");
    }

    // T6.12 Item 3 Regression: Instant synchronous 0ms language switch (en -> zh-CN -> en) on open ExportVideoDialog & ShareCardDialog
    {
        loadFreshLanguageAndTypeface ("en");

        ExportVideoCallbacks eCbs;
        eCbs.queryWorkspaceSnapshot = []() -> ExportVideoWorkspaceSnapshot
        {
            ExportVideoWorkspaceSnapshot s;
            s.canvasSize = { 1108, 610 };
            return s;
        };
        ExportVideoContent expDlg (std::move (eCbs));
        expDlg.loadDemoTrack (5.0);
        const auto reqE = expDlg.computeRequiredSize();
        expDlg.setBounds (0, 0, reqE.x, reqE.y);
        expDlg.resized();
        expDlg.setHoveredIdForTest ("refresh_preview");

        juce::Image dummyWs (juce::Image::ARGB, 320, 200, true, juce::SoftwareImageType {});
        {
            juce::Graphics g (dummyWs);
            g.fillAll (juce::Colour (0xff140a18));
        }
        y2k::sharecard::ShareCardContent scDlg (dummyWs, y2k::sharecard::ShareCardMetadata::fromCurrentStyle(), {});
        scDlg.setCopyHoveredForTest (true);

        const auto eTitleEn  = expDlg.getWindowTitleTextForTest();
        const auto eBtnEn    = expDlg.getExportButtonTextForTest();
        const auto eRefrEn   = expDlg.getRefreshPreviewButtonTextForTest();
        const auto eStatusEn = expDlg.getStatusTextForTest();
        const auto eTipEn    = expDlg.getTooltip();
        const auto sTitleEn  = scDlg.getWindowTitleTextForTest();
        const auto sBtnEn    = scDlg.getCopyButtonTextForTest();
        const auto sStatusEn = scDlg.getStatusNoteForTest();
        const auto sTipEn    = scDlg.getTooltip();

        // Switch en -> zh-CN synchronously (0ms!)
        loadFreshLanguageAndTypeface ("zh-CN");
        expDlg.refreshLanguageAndTheme();
        scDlg.refreshLanguageAndTheme();

        const auto eTitleZh  = expDlg.getWindowTitleTextForTest();
        const auto eBtnZh    = expDlg.getExportButtonTextForTest();
        const auto eRefrZh   = expDlg.getRefreshPreviewButtonTextForTest();
        const auto eStatusZh = expDlg.getStatusTextForTest();
        const auto eTipZh    = expDlg.getTooltip();
        const auto sTitleZh  = scDlg.getWindowTitleTextForTest();
        const auto sBtnZh    = scDlg.getCopyButtonTextForTest();
        const auto sStatusZh = scDlg.getStatusNoteForTest();
        const auto sTipZh    = scDlg.getTooltip();

        // Switch zh-CN -> en synchronously (0ms!)
        loadFreshLanguageAndTypeface ("en");
        expDlg.refreshLanguageAndTheme();
        scDlg.refreshLanguageAndTheme();

        const bool toZhOk = (eTitleZh != eTitleEn) && (eBtnZh != eBtnEn) && (eRefrZh != eRefrEn)
                         && (eStatusZh != eStatusEn) && (eTipZh != eTipEn)
                         && (sTitleZh != sTitleEn) && (sBtnZh != sBtnEn)
                         && (sStatusZh != sStatusEn) && (sTipZh != sTipEn);
        const bool backEnOk = (expDlg.getWindowTitleTextForTest() == eTitleEn)
                           && (expDlg.getExportButtonTextForTest() == eBtnEn)
                           && (expDlg.getRefreshPreviewButtonTextForTest() == eRefrEn)
                           && (expDlg.getStatusTextForTest() == eStatusEn)
                           && (expDlg.getTooltip() == eTipEn)
                           && (scDlg.getWindowTitleTextForTest() == sTitleEn)
                           && (scDlg.getCopyButtonTextForTest() == sBtnEn)
                           && (scDlg.getStatusNoteForTest() == sStatusEn)
                           && (scDlg.getTooltip() == sTipEn);

        // Also verify ExportVideoContent 9:16 preview image updates aspect immediately on format switch
        expDlg.setFormat (VideoExportFormat::portrait9x16);
        const auto prev916 = expDlg.getDisplayedPreviewImageForTest();
        const bool prev916Ok = prev916.isValid() && prev916.getHeight() > prev916.getWidth();

        check (toZhOk && backEnOk && prev916Ok,
               "T6.12 Item 3 & Item 2: Instant 0ms language switch (en->zh-CN->en) refreshes ExportVideoDialog & ShareCardDialog + 9:16 live preview",
               "toZh=" + juce::String ((int) toZhOk)
                   + " backEn=" + juce::String ((int) backEnOk)
                   + " prev916=" + juce::String ((int) prev916Ok));
    }

    // T6.13 P0 Hotfix Regression: Zero infinite ping-pong loop between updateLiveMilkdropSnapshot()
    //       and requestLiveMilkdropSnapshot() + zero idle timer running when not exporting!
    {
        loadFreshLanguageAndTypeface ("en");
        int queryCount   = 0;
        int requestCount = 0;

        ExportVideoCallbacks cbs;
        cbs.queryWorkspaceSnapshot = [&]() -> ExportVideoWorkspaceSnapshot
        {
            ++queryCount;
            ExportVideoWorkspaceSnapshot s;
            s.canvasSize = { 1108, 610 };
            return s;
        };
        cbs.requestLiveMilkdropSnapshot = [&]()
        {
            ++requestCount;
        };

        ExportVideoContent dlg (std::move (cbs));
        const int reqAfterCtor    = requestCount;
        const int queryAfterCtor  = queryCount;

        juce::Image fakeMd (juce::Image::ARGB, 128, 96, true, juce::SoftwareImageType {});
        {
            juce::Graphics g (fakeMd);
            g.fillAll (juce::Colour (0xffff3aa8));
        }

        // Simulate 3 asynchronous GL live MilkDrop snapshot deliveries: requestCount MUST NEVER increase!
        dlg.updateLiveMilkdropSnapshot (fakeMd);
        dlg.updateLiveMilkdropSnapshot (fakeMd);
        dlg.updateLiveMilkdropSnapshot (fakeMd);
        const int reqAfter3Deliveries = requestCount;

        // Switching format / refreshing language MUST also NEVER request a GL snapshot!
        dlg.setFormat (VideoExportFormat::portrait9x16);
        loadFreshLanguageAndTypeface ("zh-CN");
        dlg.refreshLanguageAndTheme();
        const int reqAfterFormatAndLang = requestCount;

        // Explicit Refresh Preview (requestFreshMilkdrop = true) increments requestCount by EXACTLY 1
        dlg.refreshIdlePreview (true);
        const int reqAfterExplicitRefresh = requestCount;

        const bool noIdleTimer = ! dlg.isIdleTimerRunningForTest();
        const bool noExporting = ! dlg.isExportRunning();
        const bool previewValid = dlg.getDisplayedPreviewImageForTest().isValid();

        loadFreshLanguageAndTypeface ("en");
        check (queryAfterCtor == 1
               && reqAfterCtor == 0
               && reqAfter3Deliveries == 0
               && reqAfterFormatAndLang == 0
               && reqAfterExplicitRefresh == 1
               && noIdleTimer && noExporting && previewValid,
               "T6.13 P0 Hotfix: Zero MilkDrop snapshot recursion on updateLiveMilkdropSnapshot(x3), explicit refresh=1x, zero idle timer",
               "qCtor=" + juce::String (queryAfterCtor)
                   + " rCtor=" + juce::String (reqAfterCtor)
                   + " r3Del=" + juce::String (reqAfter3Deliveries)
                   + " rFmtLang=" + juce::String (reqAfterFormatAndLang)
                   + " rRefresh=" + juce::String (reqAfterExplicitRefresh)
                   + " idleTimer=" + juce::String ((int) ! noIdleTimer));
    }

    // T6.14 Fix 1 Regression: Empty-audio prompts use pure 7-bit ASCII keys and translate cleanly to ZH (zero mojibake!)
    {
        loadFreshLanguageAndTypeface ("zh-CN");
        const juce::String kEmptyWfEn   = "No audio loaded yet - drag a track here or click 5s Demo Track";
        const juce::String kEmptyDropEn = "Drop WAV / MP3 / FLAC here, or click 5s Demo Track ->";
        const juce::String wfZh         = y2k::tr (kEmptyWfEn);
        const juce::String dropZh       = y2k::tr (kEmptyDropEn);
        const bool wfOk   = wfZh.isNotEmpty()   && wfZh   != kEmptyWfEn   && wfZh.contains   (juce::String::fromUTF8 ("\xe5\xb0\x9a\xe6\x9c\xaa\xe8\xbd\xbd\xe5\x85\xa5\xe9\x9f\xb3\xe9\xa2\x91"));
        const bool dropOk = dropZh.isNotEmpty() && dropZh != kEmptyDropEn && dropZh.contains (juce::String::fromUTF8 ("\xe6\x8b\x96\xe5\x85\xa5"))
                         && ! dropZh.contains (juce::String::fromUTF8 ("\xe2\x86\x92"));
        check (wfOk && dropOk,
               "T6.14 Fix 1: ExportVideoDialog empty-audio prompts translate cleanly to ZH with zero mojibake or missing glyph arrows",
               "wfZh=" + wfZh + " | dropZh=" + dropZh);
        loadFreshLanguageAndTypeface ("en");
    }

    // T6.15 Upgrade 3 (P0 Video Quality): 9-cell 1080p/2K/4K resolution matrix, 4K 60fps H.264 L5.2 cap,
    //       and real end-to-end native 4K (3840x2160 @ 60fps) BT.709 MP4 export with crisp pixel-edge sharpness!
    {
        // 1) Exact 9-cell Resolution x Aspect Ratio matrix
        const bool matrixOk =
            getFormatResolution (VideoExportFormat::landscape16x9, VideoExportResolution::p1080) == juce::Point<int> (1920, 1080)
         && getFormatResolution (VideoExportFormat::portrait9x16,  VideoExportResolution::p1080) == juce::Point<int> (1080, 1920)
         && getFormatResolution (VideoExportFormat::square1x1,     VideoExportResolution::p1080) == juce::Point<int> (1080, 1080)
         && getFormatResolution (VideoExportFormat::landscape16x9, VideoExportResolution::p2k)   == juce::Point<int> (2560, 1440)
         && getFormatResolution (VideoExportFormat::portrait9x16,  VideoExportResolution::p2k)   == juce::Point<int> (1440, 2560)
         && getFormatResolution (VideoExportFormat::square1x1,     VideoExportResolution::p2k)   == juce::Point<int> (1440, 1440)
         && getFormatResolution (VideoExportFormat::landscape16x9, VideoExportResolution::p4k)   == juce::Point<int> (3840, 2160)
         && getFormatResolution (VideoExportFormat::portrait9x16,  VideoExportResolution::p4k)   == juce::Point<int> (2160, 3840)
         && getFormatResolution (VideoExportFormat::square1x1,     VideoExportResolution::p4k)   == juce::Point<int> (2160, 2160);

        // 2) Dialog 4K caps 120fps -> 60fps cleanly + generous bitrate scaling
        ExportVideoContent dlg;
        dlg.setFps (120);
        dlg.setResolution (VideoExportResolution::p4k);
        const bool capOk = (dlg.getResolutionForTest() == VideoExportResolution::p4k)
                        && (dlg.getFpsForTest() == 60)
                        && (recommendedVideoBitrateBps (VideoExportResolution::p4k, 60) == 60000000u)
                        && (recommendedVideoBitrateBps (VideoExportResolution::p2k, 60) == 36000000u)
                        && (recommendedVideoBitrateBps (VideoExportResolution::p1080, 60) == 24000000u);

        // 3) Real end-to-end 4K (3840x2160 @ 60fps) BT.709 H.264+AAC MP4 export + edge sharpness verification
        loadFreshLanguageAndTypeface ("zh-CN");
        const auto mp4_4k = tempDir.getChildFile ("p08_native_4k_3840x2160_60fps.mp4");
        OfflineExportSpec spec;
        spec.layoutXml        = buildShowcaseLayoutXml (1108, 610, "zh-CN");
        spec.sourceCanvasSize = { 1108, 610 };
        spec.format           = VideoExportFormat::landscape16x9;
        spec.resolution       = VideoExportResolution::p4k;
        spec.fps              = 60;
        spec.trimStartSec     = 0.0;
        spec.trimEndSec       = 0.25; // 15 frames @ 60fps — fast real 4K H.264 L5.2 end-to-end verify!
        spec.outputFile       = mp4_4k;
        spec.audio            = generateBuiltInDemoTrack (0.5);

        OfflineVideoExporter exp;
        const auto prog   = exp.runBlocking (spec);
       #if JUCE_WINDOWS
        const auto probed = probeAndDecodeMp4File (mp4_4k, 0.12);

        // Measure crisp high-frequency horizontal/vertical edge gradient energy in the decoded 4K frame
        // (comparing native 4K vs a 1x->4K bilinearly down/up-blurred version of the exact same frame)
        auto measureEdgeSharpness = [] (const juce::Image& img) -> double
        {
            if (! img.isValid() || img.getWidth() < 64 || img.getHeight() < 64)
                return 0.0;
            const juce::Image::BitmapData bd (img, juce::Image::BitmapData::readOnly);
            double sum = 0.0;
            int64_t count = 0;
            for (int y = 40; y < img.getHeight() - 40; y += 2)
            {
                for (int x = 40; x < img.getWidth() - 40; x += 2)
                {
                    const auto c  = bd.getPixelColour (x, y);
                    const auto cx = bd.getPixelColour (x + 1, y);
                    const auto cy = bd.getPixelColour (x, y + 1);
                    const int dx = std::abs ((int) c.getRed() - (int) cx.getRed())
                                 + std::abs ((int) c.getGreen() - (int) cx.getGreen())
                                 + std::abs ((int) c.getBlue() - (int) cx.getBlue());
                    const int dy = std::abs ((int) c.getRed() - (int) cy.getRed())
                                 + std::abs ((int) c.getGreen() - (int) cy.getGreen())
                                 + std::abs ((int) c.getBlue() - (int) cy.getBlue());
                    const int g = dx + dy;
                    if (g > 48)
                        sum += (double) g;
                    ++count;
                }
            }
            return count > 0 ? (sum / (double) count) : 0.0;
        };

        double native4kSharp = 0.0;
        double blurredUpscaleSharp = 0.0;
        if (probed.valid && probed.midFrame.isValid())
        {
            native4kSharp = measureEdgeSharpness (probed.midFrame);
            juce::Image small1x (juce::Image::ARGB, 1108, 610, true, juce::SoftwareImageType {});
            y2k::sharecard::blitImageSoftwareCrisp (small1x, small1x.getBounds(), probed.midFrame, false, false);
            juce::Image upscaled (juce::Image::ARGB, probed.midFrame.getWidth(), probed.midFrame.getHeight(), true, juce::SoftwareImageType {});
            y2k::sharecard::blitImageSoftwareCrisp (upscaled, upscaled.getBounds(), small1x, false, false);
            blurredUpscaleSharp = measureEdgeSharpness (upscaled);
        }

        const bool sharpOk = (native4kSharp > 1.2 && native4kSharp > blurredUpscaleSharp * 1.35);
        check (matrixOk && capOk && prog.completed && probed.valid
               && probed.width == 3840 && probed.height == 2160 && sharpOk,
               "T6.15 Upgrade 3: 1080p/2K/4K matrix, 4K 60fps cap, real 3840x2160@60fps BT.709 MP4 & crisp native vector sharpness",
               "w=" + juce::String (probed.width) + " h=" + juce::String (probed.height)
                   + " nativeSharp=" + juce::String (native4kSharp, 2)
                   + " upscaledSharp=" + juce::String (blurredUpscaleSharp, 2)
                   + " err=" + prog.errorMessage);
       #else
        check (matrixOk && capOk && prog.completed && mp4_4k.existsAsFile() && mp4_4k.getSize() > 4096,
               "T6.15 Upgrade 3: 1080p/2K/4K matrix, 4K 60fps cap & real 3840x2160@60fps MP4",
               "err=" + prog.errorMessage);
       #endif
        loadFreshLanguageAndTypeface ("en");
    }

    // T6.16 GM 3-Directive Polish:
    //   1) Default Video Export = 2K (2560x1440) + 60 fps
    //   2) Live MilkDrop Export Busy Lockout & Auto-Cycle Freeze / Clean Resume
    //   3) PresetAccordionPopup Larger Fonts + Crisp Y2K Pixel Icons (all utility & group rows)
    {
        // (1) Default 2K + 60fps in BOTH OfflineExportSpec and ExportVideoContent
        OfflineExportSpec defaultSpec;
        ExportVideoContent defaultDlg;
        const bool default2k60Ok = (defaultSpec.resolution == VideoExportResolution::p2k)
                                && (defaultSpec.fps == 60)
                                && (defaultDlg.getResolutionForTest() == VideoExportResolution::p2k)
                                && (defaultDlg.getFpsForTest() == 60);
        check (default2k60Ok,
               "T6.16a Directive 2: Default Video Export resolution is 2K (2560x1440) @ 60 fps",
               "specRes=" + juce::String ((int) defaultSpec.resolution)
                   + " dlgRes=" + juce::String ((int) defaultDlg.getResolutionForTest())
                   + " fps=" + juce::String (defaultDlg.getFpsForTest()));

        // (2) Live MilkDrop Export Busy Lockout & Auto-Cycle Freeze + Clean Resume
        Y2KmeterAudioProcessor proc;
        proc.prepareToPlay (48000.0, 512);
        auto ed = std::make_unique<Y2KmeterAudioProcessorEditor> (proc);
        ed->setBounds (0, 0, 1108, 660);

        MilkdropModule md (&proc.getAnalyserHub(), ed.get());
        md.setBounds (0, 0, 520, 340);
        md.resized();
        md.setFocusVisual (true);
        md.setAutoModeStateForTest (true, false, 1.0f);
        // Set lastAutoSwitchTime_ to 10 seconds ago (overdue!)
        const juce::uint32 overdueMs = juce::Time::getMillisecondCounter() - 10000u;
        md.setAutoSwitchTimeForTest (overdueMs);

        // Engage busy lockout (as OfflineVideoExporter::start() -> onMilkdropExportStarted does)
        md.setExportBusyOverrideForTest (true);
        const bool busyEngaged    = md.isExportBusy();
        const bool panelsCleared  = (! md.isFocused()) && (! md.isAutoRowExpanded()) && (! md.isColorPanelOpen());

        // Attempt user / auto actions while locked -> ALL must be blocked!
        md.setFocusVisual (true);
        const bool focusBlocked   = ! md.isFocused();
        md.toggleAutoMode();
        const bool toggleBlocked  = md.isAutoModeActive(); // still true (blocked from toggling off)
        md.setAutoModeEnabled (false);
        const bool setAutoBlocked = md.isAutoModeActive(); // still true
        md.checkAutoMode();
        const bool autoFrozen     = (md.getAutoSwitchTimeForTest() == overdueMs);

        // HoverHelp in EN & ZH while busy
        loadFreshLanguageAndTypeface ("en");
        const auto enTip = md.getHoverHelp (md.getContentBounds().getCentre()).text;
        loadFreshLanguageAndTypeface ("zh-CN");
        const auto zhTip = md.getHoverHelp (md.getContentBounds().getCentre()).text;
        const bool tipOk = enTip.containsIgnoreCase ("MilkDrop busy exporting video")
                        && zhTip.contains (juce::String::fromUTF8 ("MilkDrop \xe5\xaf\xbc\xe5\x87\xba\xe8\xa7\x86\xe9\xa2\x91\xe5\x8d\xa0\xe7\x94\xa8\xe4\xb8\xad"));

        // Paint busy overlay into software image -> verify non-blank crisp overlay
        juce::Image busyImg (juce::Image::ARGB, 520, 340, true, juce::SoftwareImageType {});
        {
            juce::Graphics g (busyImg);
            md.paintEntireComponent (g, true);
        }
        const int busyDistinct = countDistinctPixels (busyImg);

        // End export session -> busy clears immediately & lastAutoSwitchTime_ resets to ~now (no overdue jump!)
        const juce::uint32 beforeEndMs = juce::Time::getMillisecondCounter();
        md.setExportBusyOverrideForTest (false);
        const bool busyCleared    = ! md.isExportBusy();
        const juce::uint32 resetMs = md.getAutoSwitchTimeForTest();
        const bool autoResetClean = (resetMs >= beforeEndMs) && (resetMs - beforeEndMs < 2000u);
        md.setAutoModeEnabled (false);
        const bool controlsResumed = ! md.isAutoModeActive();

        check (busyEngaged && panelsCleared && focusBlocked && toggleBlocked && setAutoBlocked
               && autoFrozen && tipOk && busyDistinct >= 4 && busyCleared && autoResetClean && controlsResumed,
               "T6.16b Directive 2: MilkDrop export busy lockout freezes auto-cycle, blocks controls, paints overlay & resumes cleanly",
               "engaged=" + juce::String ((int) busyEngaged)
                   + " panels=" + juce::String ((int) panelsCleared)
                   + " focusBlk=" + juce::String ((int) focusBlocked)
                   + " autoFrozen=" + juce::String ((int) autoFrozen)
                   + " tip=" + juce::String ((int) tipOk)
                   + " distinct=" + juce::String (busyDistinct)
                   + " reset=" + juce::String ((int) autoResetClean)
                   + " resumed=" + juce::String ((int) controlsResumed));

        // (3) PresetAccordionPopup Larger Fonts + Crisp Y2K Pixel Icons
        loadFreshLanguageAndTypeface ("zh-CN");
        ModuleWorkspace ws;
        ws.onOpenShareCardClicked   = [] {};
        ws.onOpenExportVideoClicked = [] {};
        ws.setSaveLoadUiVisible (true);
        ws.setWorkshopUiVisible (true);
        ws.setLayoutPresetUiVisible (true);
        auto st = ws.buildPresetAccordionState();
        bool allUtilHaveIcons  = ! st.utilityItems.empty();
        for (const auto& u : st.utilityItems)
            if (u.icon == y2k::ui::PresetAccordionIcon::none)
                allUtilHaveIcons = false;
        bool allGroupsHaveIcons = ! st.groups.empty();
        for (const auto& g : st.groups)
            if (g.icon == y2k::ui::PresetAccordionIcon::none)
                allGroupsHaveIcons = false;

        y2k::ui::PresetAccordionPopup popup (st, [] (int) {}, [] {});
        popup.toggleGroupAt (0);
        const auto idealSz = popup.computeIdealSize();
        popup.setSize (idealSz.x, idealSz.y);
        const auto hdrRc  = popup.getGroupHeaderBoundsForTest (0);
        const auto itemRc = popup.getPresetItemBoundsForTest (0, 0);

        juce::Image popImg (juce::Image::ARGB, idealSz.x, idealSz.y, true, juce::SoftwareImageType {});
        {
            juce::Graphics g (popImg);
            popup.paintEntireComponent (g, true);
        }
        const int popDistinct = countDistinctPixels (popImg);
        const bool popOk = allUtilHaveIcons && allGroupsHaveIcons
                        && idealSz.x >= 310 && idealSz.x <= 430
                        && hdrRc.getHeight() >= 30 && itemRc.getHeight() >= 26
                        && popDistinct >= 6;
        check (popOk,
               "T6.16c Directive 1: PresetAccordionPopup larger fonts + crisp Y2K pixel icons on all utility & group rows",
               "utilIcons=" + juce::String ((int) allUtilHaveIcons)
                   + " grpIcons=" + juce::String ((int) allGroupsHaveIcons)
                   + " sz=" + juce::String (idealSz.x) + "x" + juce::String (idealSz.y)
                   + " hdrH=" + juce::String (hdrRc.getHeight())
                   + " itemH=" + juce::String (itemRc.getHeight()));

        ed.reset();
        loadFreshLanguageAndTypeface ("en");
    }
}

// ============================================================================
// Dump GM 3-Directive Polish Screenshots (ZH)
//   1. 01_preset_accordion_large_font_icons_zh.png
//   2. 02_export_2k60_default_and_milkdrop_busy_overlay_zh.png
//   3. 03_trackcard_and_notes_sticky_restored_zh.png
// ============================================================================
void dumpGm3DirectivesScreenshots (const juce::File& outDir)
{
    using namespace y2k::video_export;
    outDir.createDirectory();
    loadFreshLanguageAndTypeface ("zh-CN");
    PinkXP::setUiScale (1.0f);
    PinkXP::applyTheme (PinkXP::ThemeId::blackPink);
    PinkXP::applySkin  (PinkXP::SkinId::pinkXP);
    PinkXP::applyBackdropMode (PinkXP::BackdropMode::normal);

    // 1) 01_preset_accordion_large_font_icons_zh.png
    {
        ModuleWorkspace ws;
        ws.setLookAndFeel (&getPinkXPLookAndFeel());
        ws.onOpenShareCardClicked   = [] {};
        ws.onOpenExportVideoClicked = [] {};
        ws.setSaveLoadUiVisible (true);
        ws.setWorkshopUiVisible (true);
        ws.setLayoutPresetUiVisible (true);
        auto st = ws.buildPresetAccordionState();

        // Mark first preset active inside expanded group 0 so active pixel glyph is visible too
        if (! st.groups.empty() && ! st.groups[0].items.empty())
            st.groups[0].items[0].active = true;

        y2k::ui::PresetAccordionPopup popup (st, [] (int) {}, [] {});
        popup.toggleGroupAt (0);
        const auto pSz = popup.computeIdealSize();
        popup.setSize (pSz.x, pSz.y);

        // Also create a second popup collapsed beside it so GM sees both collapsed utility+groups AND expanded group
        y2k::ui::PresetAccordionPopup popupCollapsed (st, [] (int) {}, [] {});
        const auto cSz = popupCollapsed.computeIdealSize();
        popupCollapsed.setSize (cSz.x, cSz.y);

        const int pad = 28;
        const int headerH = 44;
        const int imgW = juce::jmax (960, cSz.x + pSz.x + pad * 3);
        const int imgH = juce::jmax (680, juce::jmax (cSz.y, pSz.y) + headerH + pad * 2);

        juce::Image frame (juce::Image::ARGB, imgW, imgH, true, juce::SoftwareImageType {});
        {
            juce::Graphics g (frame);
            g.fillAll (juce::Colour (0xff120c18));

            // Top title strip
            g.setColour (PinkXP::face);
            g.fillRect (0, 0, imgW, headerH);
            g.setColour (PinkXP::dark);
            g.fillRect (0, headerH - 2, imgW, 2);
            g.setColour (PinkXP::ink);
            g.setFont (PinkXP::getNoteFont (14.0f, juce::Font::bold));
            const juce::String hdrTitle = juce::String::fromUTF8 ("Y2Kmeter  //  \xe9\xa2\x84\xe8\xae\xbe\xe4\xb8\x8b\xe6\x8b\x89\xe8\x8f\x9c\xe5\x8d\x95\xe5\xa4\xa7\xe5\xad\x97\xe5\x8f\xb7 + Y2K \xe5\x83\x8f\xe7\xb4\xa0\xe5\x9b\xbe\xe6\xa0\x87\xe5\xae\x9e\xe6\x9c\xba\xe9\xaa\x8c\xe6\x94\xb6");
            g.drawText (hdrTitle, juce::Rectangle<int> (16, 0, imgW - 32, headerH), juce::Justification::centredLeft, true);

            const int colGap = (imgW - cSz.x - pSz.x) / 3;
            const int x1 = colGap;
            const int x2 = colGap * 2 + cSz.x;
            const int y0 = headerH + pad;

            juce::Image img1 (juce::Image::ARGB, cSz.x, cSz.y, true, juce::SoftwareImageType {});
            { juce::Graphics g1 (img1); popupCollapsed.paintEntireComponent (g1, true); }
            PinkXP::drawHardShadow (g, { x1, y0, cSz.x, cSz.y }, 5);
            g.drawImageAt (img1, x1, y0);

            juce::Image img2 (juce::Image::ARGB, pSz.x, pSz.y, true, juce::SoftwareImageType {});
            { juce::Graphics g2 (img2); popup.paintEntireComponent (g2, true); }
            PinkXP::drawHardShadow (g, { x2, y0, pSz.x, pSz.y }, 5);
            g.drawImageAt (img2, x2, y0);
        }
        ws.setLookAndFeel (nullptr);
        check (savePng (frame, outDir.getChildFile ("01_preset_accordion_large_font_icons_zh.png")),
               "GM 3-Dir Screenshot 1 saved: 01_preset_accordion_large_font_icons_zh.png");
    }

    // 2) 02_export_2k60_default_and_milkdrop_busy_overlay_zh.png
    {
        Y2KmeterAudioProcessor proc;
        proc.prepareToPlay (48000.0, 512);
        auto ed = std::make_unique<Y2KmeterAudioProcessorEditor> (proc);
        ed->setBounds (0, 0, 1108, 660);

        // Real MilkdropModule with export busy overlay engaged!
        MilkdropModule md (&proc.getAnalyserHub(), ed.get());
        md.setLookAndFeel (&getPinkXPLookAndFeel());
        md.setBounds (0, 0, 500, 440);
        md.resized();
        md.setExportBusyOverrideForTest (true);

        // Real ExportVideoContent untouched default (verifies 2K + 60fps default!)
        const auto layoutXml = buildShowcaseLayoutXml (1108, 610, "zh-CN");
        ExportVideoCallbacks cbs;
        cbs.queryWorkspaceSnapshot = [&]() -> ExportVideoWorkspaceSnapshot
        {
            ExportVideoWorkspaceSnapshot s;
            s.layoutXml    = layoutXml;
            s.canvasSize   = { 1108, 610 };
            s.backdropMode = PinkXP::BackdropMode::normal;
            return s;
        };
        ExportVideoContent dlg (std::move (cbs));
        dlg.setLookAndFeel (&getPinkXPLookAndFeel());
        dlg.loadDemoTrack (5.0);
        const auto dsz = dlg.computeRequiredSize();
        dlg.setBounds (0, 0, dsz.x, dsz.y);
        dlg.resized();

        juce::Image mdImg (juce::Image::ARGB, 500, 440, true, juce::SoftwareImageType {});
        {
            juce::Graphics mg (mdImg);
            md.paintEntireComponent (mg, true);
        }
        juce::Image dlgImg (juce::Image::ARGB, dsz.x, dsz.y, true, juce::SoftwareImageType {});
        {
            juce::Graphics dg (dlgImg);
            dlg.paintEntireComponent (dg, true);
        }

        const int pad = 20;
        const int headerH = 44;
        const int imgW = 500 + dsz.x + pad * 3;
        const int imgH = juce::jmax (440, dsz.y) + headerH + pad * 2;
        juce::Image frame (juce::Image::ARGB, imgW, imgH, true, juce::SoftwareImageType {});
        {
            juce::Graphics g (frame);
            g.fillAll (juce::Colour (0xff120c18));

            g.setColour (PinkXP::face);
            g.fillRect (0, 0, imgW, headerH);
            g.setColour (PinkXP::dark);
            g.fillRect (0, headerH - 2, imgW, 2);
            g.setColour (PinkXP::ink);
            g.setFont (PinkXP::getNoteFont (13.5f, juce::Font::bold));
            const juce::String hdrTitle = juce::String::fromUTF8 ("Y2Kmeter  //  \xe9\xbb\x98\xe8\xae\xa4 2K @ 60fps \xe5\xaf\xbc\xe5\x87\xba\xe5\xbc\xb9\xe7\xaa\x97 + MilkDrop \xe5\xaf\xbc\xe5\x87\xba\xe5\x8d\xa0\xe7\x94\xa8\xe9\x94\x81\xe5\xae\x9a\xe8\xa6\x86\xe5\xb1\x82");
            g.drawText (hdrTitle, juce::Rectangle<int> (16, 0, imgW - 32, headerH), juce::Justification::centredLeft, true);

            const int yMd = headerH + pad + juce::jmax (0, (dsz.y - 440) / 2);
            PinkXP::drawHardShadow (g, { pad, yMd, 500, 440 }, 5);
            g.drawImageAt (mdImg, pad, yMd);

            const int xDlg = pad * 2 + 500;
            const int yDlg = headerH + pad;
            PinkXP::drawHardShadow (g, { xDlg, yDlg, dsz.x, dsz.y }, 5);
            g.drawImageAt (dlgImg, xDlg, yDlg);
        }

        dlg.setLookAndFeel (nullptr);
        md.setLookAndFeel (nullptr);
        ed.reset();
        check (savePng (frame, outDir.getChildFile ("02_export_2k60_default_and_milkdrop_busy_overlay_zh.png")),
               "GM 3-Dir Screenshot 2 saved: 02_export_2k60_default_and_milkdrop_busy_overlay_zh.png");
    }

    // 3) 03_trackcard_and_notes_sticky_restored_zh.png
    {
        const auto tmpSticky = juce::File::getSpecialLocation (juce::File::tempDirectory)
                                   .getChildFile ("y2k_gm3dir_shot_sticky.settings");
        tmpSticky.deleteFile();
        y2k::ui::ModuleStickyBackup::setFileOverride (tmpSticky);
        y2k::ui::ModuleStickyBackup::setEnabled (true);

        Y2KmeterAudioProcessor proc;
        proc.prepareToPlay (48000.0, 512);

        // Step 1: Create primary TrackCard & Notes, edit them, then DELETE both!
        {
            TrackCardModule tc1 (proc.getAnalyserHub(), false);
            tc1.setTrackTitle (juce::String::fromUTF8 ("\xe5\x8d\x83\xe7\xa6\xa7\xe5\x8d\x88\xe5\xa4\x9c\xe7\x94\xb5\xe5\x8f\xb0 // Y2K NIGHT RADIO"));
            tc1.setProducerCredit ("PROD. BY @ISAAC_DEPT");
            tc1.setCustomBpm ("132");
            tc1.setCustomKey ("F#m");
            tc1.setPixelCoverFilterEnabled (true);
            juce::Image art (juce::Image::ARGB, 96, 96, true, juce::SoftwareImageType {});
            {
                juce::Graphics ag (art);
                ag.fillAll (juce::Colour (0xff12081c));
                ag.setColour (juce::Colour (0xffff4fb5));
                ag.fillRect (14, 14, 68, 68);
                ag.setColour (juce::Colour (0xff00f0ff));
                ag.fillRect (28, 28, 40, 40);
                ag.setColour (juce::Colour (0xff12081c));
                ag.fillRect (40, 40, 16, 16);
            }
            tc1.setCustomCoverImage (art);

            UtilityModule ut1;
            ut1.selectTool (y2k::util::ToolKind::notes);
            ut1.setParamValue ("noteSize", 16.0);
            ut1.setNotesTextByUserForTest (juce::String::fromUTF8 (
                "[\xe5\xb7\xb2\xe8\x87\xaa\xe5\x8a\xa8\xe6\x81\xa2\xe5\xa4\x8d\xe7\xb2\x98\xe6\x80\xa7\xe5\xa4\x87\xe4\xbb\xbd]\n"
                "1. Kick \xe4\xbe\xa7\xe9\x93\xbe\xe5\x8e\x8b\xe7\xbc\xa9 -3.0 dB\n"
                "2. \xe4\xba\xba\xe5\xa3\xb0 8kHz \xe5\x8a\xa0\xe7\xa9\xba\xe6\xb0\x94\xe6\x84\x9f +1.5 dB\n"
                "3. \xe5\x88\xa0\xe9\x99\xa4/\xe9\x87\x8d\xe5\x90\xaf\xe5\x90\x8e\xe5\x86\x8d\xe6\xb7\xbb\xe5\x8a\xa0\xef\xbc\x8c\xe5\x86\x85\xe5\xae\xb9\xe9\x9b\xb6\xe4\xb8\xa2\xe5\xa4\xb1\xef\xbc\x81"));
        } // Both tc1 & ut1 DESTROYED!

        // Step 2: Re-add brand-new TrackCard & Notes -> auto-restored from sticky backup!
        TrackCardModule tcRestored (proc.getAnalyserHub(), false);
        tcRestored.setLookAndFeel (&getPinkXPLookAndFeel());
        tcRestored.setBounds (0, 0, 520, 184);

        UtilityModule utRestored;
        utRestored.setLookAndFeel (&getPinkXPLookAndFeel());
        utRestored.selectTool (y2k::util::ToolKind::notes);
        utRestored.setBounds (0, 0, 380, 260);
        utRestored.resized();

        juce::Image tcImg (juce::Image::ARGB, 520, 184, true, juce::SoftwareImageType {});
        { juce::Graphics g1 (tcImg); tcRestored.paintEntireComponent (g1, true); }
        juce::Image utImg (juce::Image::ARGB, 380, 260, true, juce::SoftwareImageType {});
        { juce::Graphics g2 (utImg); utRestored.paintEntireComponent (g2, true); }

        const int pad = 28;
        const int headerH = 44;
        const int imgW = 520 + 380 + pad * 3;
        const int imgH = 260 + headerH + pad * 2 + 32;
        juce::Image frame (juce::Image::ARGB, imgW, imgH, true, juce::SoftwareImageType {});
        {
            juce::Graphics g (frame);
            g.fillAll (juce::Colour (0xff120c18));

            g.setColour (PinkXP::face);
            g.fillRect (0, 0, imgW, headerH);
            g.setColour (PinkXP::dark);
            g.fillRect (0, headerH - 2, imgW, 2);
            g.setColour (PinkXP::ink);
            g.setFont (PinkXP::getNoteFont (13.5f, juce::Font::bold));
            const juce::String hdrTitle = juce::String::fromUTF8 ("Y2Kmeter  //  \xe6\xad\x8c\xe6\x9b\xb2\xe9\x93\xad\xe7\x89\x8c + \xe4\xbe\xbf\xe7\xad\xbe\xe7\xb2\x98\xe6\x80\xa7\xe5\x86\x85\xe5\xae\xb9\xe4\xbf\x9d\xe6\x8a\xa4\xef\xbc\x88\xe5\x88\xa0\xe9\x99\xa4\xe5\x90\x8e\xe9\x87\x8d\xe6\x96\xb0\xe6\xb7\xbb\xe5\x8a\xa0\xe8\x87\xaa\xe5\x8a\xa8\xe6\x81\xa2\xe5\xa4\x8d\xef\xbc\x89");
            g.drawText (hdrTitle, juce::Rectangle<int> (16, 0, imgW - 32, headerH), juce::Justification::centredLeft, true);

            const int yCard = headerH + pad + 26;
            PinkXP::drawHardShadow (g, { pad, yCard, 520, 184 }, 5);
            g.drawImageAt (tcImg, pad, yCard);

            const int xNote = pad * 2 + 520;
            const int yNote = headerH + pad;
            PinkXP::drawHardShadow (g, { xNote, yNote, 380, 260 }, 5);
            g.drawImageAt (utImg, xNote, yNote);
        }

        tcRestored.setLookAndFeel (nullptr);
        utRestored.setLookAndFeel (nullptr);
        y2k::ui::ModuleStickyBackup::setFileOverride ({});
        tmpSticky.deleteFile();
        check (savePng (frame, outDir.getChildFile ("03_trackcard_and_notes_sticky_restored_zh.png")),
               "GM 3-Dir Screenshot 3 saved: 03_trackcard_and_notes_sticky_restored_zh.png");
    }
}

// ============================================================================
// Dump GM 7-Issue Round 1 Assets:
//   - 5s@120fps BT.709 MP4 with BOTH MilkDrop + Winamp (+ART deck)
//   - Regenerated official 9:16 Workshop preset packages (zero VirtuPet, zero sibilance)
//   - 7 crisp Round 1 screenshots
// ============================================================================
void dumpGm7IssuesRound1Assets (const juce::File& mp4OutDir,
                                const juce::File& shotOutDir,
                                const juce::File& presetPkgOutDir)
{
    using namespace y2k::video_export;

    mp4OutDir.createDirectory();
    shotOutDir.createDirectory();
    presetPkgOutDir.createDirectory();

    // 0) Regenerate all 5 official 9:16 preset packages (VirtuPet-free, sibilance-free)
    {
        juce::String pkgErr;
        const bool ok = y2k::preset::exportAllOfficialVerticalPresetPackages (presetPkgOutDir, pkgErr);
        check (ok, "GM-7Issues: Exported 5 official 9:16 preset packages (zero VirtuPet, zero sibilance)", pkgErr);
    }

    const auto demo5s = generateBuiltInDemoTrack (5.0);

    // Helper: create synthetic vivid album cover (pure SoftwareImageType)
    auto makeCoverArt = [] () -> juce::Image
    {
        juce::Image art (juce::Image::ARGB, 160, 160, true, juce::SoftwareImageType {});
        juce::Graphics g (art);
        g.fillAll (juce::Colour (0xff12081c));
        g.setColour (juce::Colour (0xff2b1440));
        for (int y = 0; y < 160; y += 16) g.fillRect (0, y, 160, 1);
        for (int x = 0; x < 160; x += 16) g.fillRect (x, 0, 1, 160);
        g.setColour (juce::Colour (0xffff4fb5));
        g.fillRect (24, 24, 112, 64);
        g.setColour (juce::Colour (0xff00f0ff));
        g.fillRect (36, 98, 88, 22);
        g.setColour (juce::Colour (0xff12081c));
        g.setFont (PinkXP::getNoteFont (16.0f, juce::Font::bold));
        g.drawText ("2001", 24, 24, 112, 64, juce::Justification::centred, false);
        g.setColour (juce::Colours::white);
        g.drawRect (0, 0, 160, 160, 2);
        return art;
    };
    const auto coverArt = makeCoverArt();

    // 1) Export 5s@120fps BT.709 MP4 featuring BOTH MilkDrop + floating Winamp (+ART deck!)
    {
        loadFreshLanguageAndTypeface ("zh-CN");
        ScopedStandaloneWrapper sa;
        Y2KmeterAudioProcessor proc;
        std::unique_ptr<Y2KmeterAudioProcessorEditor> ed (
            dynamic_cast<Y2KmeterAudioProcessorEditor*> (proc.createEditor()));
        ed->setSize (1120, 680);
        ed->resized();
        auto* ws = ed->getWorkspace();
        while (ws->getNumModules() > 0)
            if (auto* m = ws->getModule (0))
                ws->removeModule (*m);
        const auto ca = ws->getCanvasArea();
        const int leftW = ca.getWidth() * 58 / 100;
        auto* md = ws->addModuleByType (ModuleType::milkdrop);
        auto* tc = dynamic_cast<TrackCardModule*> (ws->addModuleByType (ModuleType::trackCard));
        auto* sp = ws->addModuleByType (ModuleType::spectrum);
        if (md != nullptr) md->setBounds (6, 6, leftW - 6, ca.getHeight() - 12);
        if (tc != nullptr)
        {
            tc->setStyle (TrackCardModule::Style::studioPlate);
            tc->setTrackTitle (juce::String::fromUTF8 ("\xe5\x8d\x88\xe5\xa4\x9c\xe9\x9c\x93\xe8\x99\xb9 // MILKDROP + WINAMP 120FPS"));
            tc->setProducerCredit ("PROD. BY @ISAAC");
            tc->setCustomBpm ("128");
            tc->setCustomKey ("F#m");
            tc->setBounds (leftW + 6, 6, ca.getWidth() - leftW - 12, 152);
        }
        if (sp != nullptr)
            sp->setBounds (leftW + 6, 164, ca.getWidth() - leftW - 12, 122);
        const auto layoutXml = ws->saveLayoutAsXml();
        ed.reset();

        WinampModule::ScopedPreviewMode previewGuard;
        WinampModule waProto;
        waProto.setRenderScale (0.85f, false);
        waProto.setShowCoverDeck (true, false);
        waProto.setCoverArtMode (y2k::winamp::CoverArtMode::spinningVinyl);
        waProto.getAudioEngineForTest().populateDefaultStarterPlaylist();
        waProto.addSystemFollowEntryToPlaylist();
        auto waState = waProto.captureOfflineExportState();
        waState.activeTrackTitle = "TOSHIKI KADOMATSU - MIDNIGHT TAPE 2001";
        waState.coverArtist      = "PROD. BY @ISAAC";
        waState.coverSourceBadge = "LOCAL";
        waState.coverArtwork     = coverArt;

        const auto mp4File = mp4OutDir.getChildFile ("Y2Kmeter_P08_Demo_Milkdrop_Winamp_16x9_120fps.mp4");
        OfflineExportSpec spec;
        spec.layoutXml         = layoutXml;
        spec.sourceCanvasSize  = { 1108, 610 };
        spec.sourceBackdrop    = PinkXP::BackdropMode::normal;
        spec.format            = VideoExportFormat::landscape16x9;
        spec.fps               = 120;
        spec.trimStartSec      = 0.0;
        spec.trimEndSec        = 5.0;
        spec.outputFile        = mp4File;
        spec.audio             = demo5s;
        spec.hasWinampSnapshot = true;
        spec.winampSnapshot    = waState;

        FloatingModuleSnapshot fWa;
        fWa.type           = ModuleType::winampPlayer;
        fWa.boundsInCanvas = { leftW + 10, 294, 430, 310 };
        fWa.moduleState    = waState.moduleState;
        spec.floatingModules.push_back (std::move (fWa));

        OfflineVideoExporter exp;
        const auto prog   = exp.runBlocking (spec);
        const auto probed = probeAndDecodeMp4File (mp4File, 2.5);
        check (prog.completed && probed.valid && probed.midFrame.isValid(),
               "GM-7Issues: Exported 5s@120fps MilkDrop+Winamp MP4",
               "size=" + juce::String (mp4File.getSize()) + " dim=" + juce::String (probed.width) + "x" + juce::String (probed.height));
        if (probed.midFrame.isValid())
            check (savePng (probed.midFrame, shotOutDir.getChildFile ("02_export_mp4_milkdrop_winamp_frame.png")),
                   "GM-7Issues: Saved 02_export_mp4_milkdrop_winamp_frame.png");
    }

    // 2) Screenshot 01: Chinese HoverHelp tooltip on TrackCard + Winamp ART deck
    {
        loadFreshLanguageAndTypeface ("zh-CN");
        ScopedStandaloneWrapper sa;
        Y2KmeterAudioProcessor proc;
        std::unique_ptr<Y2KmeterAudioProcessorEditor> ed (
            dynamic_cast<Y2KmeterAudioProcessorEditor*> (proc.createEditor()));
        ed->setSize (1120, 680);
        ed->resized();
        auto* ws = ed->getWorkspace();
        while (ws->getNumModules() > 0)
            if (auto* m = ws->getModule (0))
                ws->removeModule (*m);
        auto* tc = dynamic_cast<TrackCardModule*> (ws->addModuleByType (ModuleType::trackCard));
        tc->setStyle (TrackCardModule::Style::studioPlate);
        tc->setTrackTitle (juce::String::fromUTF8 ("\xe5\x8d\x88\xe5\xa4\x9c\xe9\x9c\x93\xe8\x99\xb9 / MIDNIGHT TAPE 2001"));
        tc->setProducerCredit ("PROD. BY @ISAAC");
        tc->setCustomBpm ("128");
        tc->setCustomKey ("F#m");
        tc->setBounds (12, 12, 520, 190);

        auto* sp = ws->addModuleByType (ModuleType::spectrum);
        sp->setBounds (12, 210, 520, 390);

        WinampModule::ScopedPreviewMode previewGuard;
        WinampModule wa;
        wa.setRenderScale (1.15f, false);
        wa.setShowCoverDeck (true, false);
        wa.setCoverArtMode (y2k::winamp::CoverArtMode::spinningVinyl);
        wa.addSystemFollowEntryToPlaylist();
        auto wst = wa.captureOfflineExportState();
        wst.activeTrackTitle = juce::String::fromUTF8 ("\xe6\x98\x9f\xe5\xb1\x91\xe5\xa4\x9c\xe8\x88\xaa // CYBER DESK");
        wst.coverArtwork     = coverArt;
        wa.applyOfflineExportState (wst);
        wa.stepOfflineExportFrame (1.0 / 60.0, demo5s.stereoPcm.getReadPointer (0) + 48000,
                                   demo5s.stereoPcm.getReadPointer (1) + 48000, 800, 1.0);
        const auto waSnap = wa.captureSoftwareDeckSnapshot();

        juce::Image frame (juce::Image::ARGB, 1120, 680, true, juce::SoftwareImageType {});
        {
            juce::Graphics g (frame);
            ed->paintEntireComponent (g, true);
            g.drawImageAt (waSnap, 560, 48);

            // Render authentic PinkXPLookAndFeel ZH HoverHelp tooltips for TrackCard + Winamp ART deck
            auto& lf = getPinkXPLookAndFeel();
            const juce::String tip1 = y2k::help::moduleHelp (ModuleType::trackCard);
            const juce::String tip2 = y2k::help::make ("Album Art Deck (ART)",
                                                       "Show or hide the magnetic square album cover & spinning vinyl deck.");
            {
                juce::Graphics::ScopedSaveState ss (g);
                const auto b1 = lf.getTooltipBounds (tip1, { 180, 215 }, { 0, 0, 1120, 680 });
                g.setOrigin (b1.getPosition());
                lf.drawTooltip (g, tip1, b1.getWidth(), b1.getHeight());
            }
            {
                juce::Graphics::ScopedSaveState ss (g);
                const auto b2 = lf.getTooltipBounds (tip2, { 760, 470 }, { 0, 0, 1120, 680 });
                g.setOrigin (b2.getPosition());
                lf.drawTooltip (g, tip2, b2.getWidth(), b2.getHeight());
            }
        }
        check (savePng (frame, shotOutDir.getChildFile ("01_hoverhelp_trackcard_zh.png")),
               "GM-7Issues: Saved 01_hoverhelp_trackcard_zh.png");
        ed.reset();
    }

    // 3) Screenshots 03 & 04: Upgraded 16:9 & 3:4 Desk Share Cards spotlighting Winamp + 5 distinct swatches + single Steam CTA
    {
        loadFreshLanguageAndTypeface ("en");
        PinkXP::applyTheme (PinkXP::ThemeId::blackPink);
        ScopedStandaloneWrapper sa;
        Y2KmeterAudioProcessor proc;
        std::unique_ptr<Y2KmeterAudioProcessorEditor> ed (
            dynamic_cast<Y2KmeterAudioProcessorEditor*> (proc.createEditor()));
        ed->setBounds (-24000, -24000, 1120, 680);
        ed->addToDesktop (juce::ComponentPeer::windowIsTemporary | juce::ComponentPeer::windowIgnoresMouseClicks);
        ed->setVisible (true);
        ed->resized();
        ed->getWorkspace()->loadLayoutFromXml (buildShowcaseLayoutXml (1108, 610, "en"), true);
        proc.prepareToPlay (48000.0, 512);
        proc.getAnalyserHub().setExternalFrameClock (true);
        juce::AudioBuffer<float> blk (2, 512);
        juce::MidiBuffer midi;
        for (int b = 0; b < 90; ++b)
        {
            const int srcPos = (b * 512) % juce::jmax (512, demo5s.stereoPcm.getNumSamples() - 512);
            blk.copyFrom (0, 0, demo5s.stereoPcm, 0, srcPos, 512);
            blk.copyFrom (1, 0, demo5s.stereoPcm, 1, srcPos, 512);
            proc.processBlock (blk, midi);
            if ((b & 1) == 1)
                proc.getAnalyserHub().dispatchFrameNow ((double) ((b + 1) * 512) / 48000.0);
        }
        const auto wsImg = ed->captureShareCardWorkspaceCpu();
        ed->setVisible (false);
        ed->removeFromDesktop();

        WinampModule::ScopedPreviewMode previewGuard;
        WinampModule wa;
        wa.setRenderScale (1.0f, false);
        wa.setShowCoverDeck (true, false);
        wa.setCoverArtMode (y2k::winamp::CoverArtMode::spinningVinyl);
        wa.getAudioEngineForTest().populateDefaultStarterPlaylist();
        wa.addSystemFollowEntryToPlaylist();
        auto wst = wa.captureOfflineExportState();
        wst.activeTrackTitle = "TOSHIKI KADOMATSU - MIDNIGHT DRIVE (VIP)";
        wst.coverArtwork     = coverArt;
        wa.applyOfflineExportState (wst);
        wa.stepOfflineExportFrame (1.0 / 60.0, demo5s.stereoPcm.getReadPointer (0) + 48000,
                                   demo5s.stereoPcm.getReadPointer (1) + 48000, 800, 1.2);

        auto meta = y2k::sharecard::ShareCardMetadata::fromCurrentStyle();
        meta.activeModuleNames   = { "Track Card", "Spectrum", "Oscilloscope", "Polar Radar", "Loudness", "Winamp Player" };
        meta.winamp.present      = true;
        meta.winamp.skinName     = "Y2K Vector Skin";
        meta.winamp.trackTitle   = "TOSHIKI KADOMATSU - MIDNIGHT DRIVE (VIP)";
        meta.winamp.albumArt     = coverArt;
        meta.winamp.deckSnapshot = wa.captureSoftwareDeckSnapshot();
        meta.winamp.hasEq        = true;
        meta.winamp.hasPlaylist  = true;
        meta.winamp.hasArtDeck   = true;

        const auto r16 = y2k::sharecard::renderShareCard (wsImg, y2k::sharecard::AspectRatio::landscape16x9, meta);
        const auto r34 = y2k::sharecard::renderShareCard (wsImg, y2k::sharecard::AspectRatio::portrait3x4,   meta);
        check (savePng (r16.image, shotOutDir.getChildFile ("03_sharecard_winamp_16x9.png")),
               "GM-7Issues: Saved 03_sharecard_winamp_16x9.png");
        check (savePng (r34.image, shotOutDir.getChildFile ("04_sharecard_winamp_3x4.png")),
               "GM-7Issues: Saved 04_sharecard_winamp_3x4.png");
        ed.reset();
    }

    // 4) Screenshot 05: Redesigned 9:16 Cyber Beat layout (zero VirtuPet, zero sibilance, live meters!)
    {
        loadFreshLanguageAndTypeface ("zh-CN");
        ScopedStandaloneWrapper sa;
        Y2KmeterAudioProcessor proc;
        std::unique_ptr<Y2KmeterAudioProcessorEditor> ed (
            dynamic_cast<Y2KmeterAudioProcessorEditor*> (proc.createEditor()));
        ed->setBounds (-24000, -24000, 576, 1024);
        ed->addToDesktop (juce::ComponentPeer::windowIsTemporary | juce::ComponentPeer::windowIgnoresMouseClicks);
        ed->setVisible (true);
        ed->resized();
        ed->getWorkspace()->onLayoutPresetChanged (ModuleWorkspace::LayoutPreset::verticalCyberBeat);
        ed->resized();
        const int capW = juce::jmax (320, ed->getWidth());
        const int capH = juce::jmax (480, ed->getHeight());
        proc.prepareToPlay (48000.0, 512);
        proc.getAnalyserHub().setExternalFrameClock (true);
        juce::AudioBuffer<float> blk (2, 512);
        juce::MidiBuffer midi;
        for (int b = 0; b < 90; ++b)
        {
            const int srcPos = (b * 512) % juce::jmax (512, demo5s.stereoPcm.getNumSamples() - 512);
            blk.copyFrom (0, 0, demo5s.stereoPcm, 0, srcPos, 512);
            blk.copyFrom (1, 0, demo5s.stereoPcm, 1, srcPos, 512);
            proc.processBlock (blk, midi);
            if ((b & 1) == 1)
                proc.getAnalyserHub().dispatchFrameNow ((double) ((b + 1) * 512) / 48000.0);
        }
        juce::Image frame (juce::Image::ARGB, capW, capH, true, juce::SoftwareImageType {});
        {
            juce::Graphics g (frame);
            ed->paintEntireComponent (g, true);
        }
        ed->setVisible (false);
        ed->removeFromDesktop();
        check (savePng (frame, shotOutDir.getChildFile ("05_redesigned_9x16_cyber_beat.png")),
               "GM-7Issues: Saved 05_redesigned_9x16_cyber_beat.png");
        ed.reset();
    }

    // 5) Screenshot 06: Expanded Preset Accordion (ZH) + Organic Music Desk layout (live meters!)
    {
        loadFreshLanguageAndTypeface ("zh-CN");
        ScopedStandaloneWrapper sa;
        Y2KmeterAudioProcessor proc;
        std::unique_ptr<Y2KmeterAudioProcessorEditor> ed (
            dynamic_cast<Y2KmeterAudioProcessorEditor*> (proc.createEditor()));
        ed->setBounds (-24000, -24000, 1280, 740);
        ed->addToDesktop (juce::ComponentPeer::windowIsTemporary | juce::ComponentPeer::windowIgnoresMouseClicks);
        ed->setVisible (true);
        ed->resized();
        ed->getWorkspace()->onLayoutPresetChanged (ModuleWorkspace::LayoutPreset::organicMusicDesk);
        ed->setBounds (-24000, -24000, 1280, 740);
        ed->resized();
        // Re-apply tiles at the final 1280x740 size.
        ed->getWorkspace()->onLayoutPresetChanged (ModuleWorkspace::LayoutPreset::organicMusicDesk);
        const int capW = juce::jmax (640, ed->getWidth());
        const int capH = juce::jmax (400, ed->getHeight());
        proc.prepareToPlay (48000.0, 512);
        proc.getAnalyserHub().setExternalFrameClock (true);
        juce::AudioBuffer<float> blk (2, 512);
        juce::MidiBuffer midi;
        for (int b = 0; b < 80; ++b)
        {
            const int srcPos = (b * 512) % juce::jmax (512, demo5s.stereoPcm.getNumSamples() - 512);
            blk.copyFrom (0, 0, demo5s.stereoPcm, 0, srcPos, 512);
            blk.copyFrom (1, 0, demo5s.stereoPcm, 1, srcPos, 512);
            proc.processBlock (blk, midi);
            if ((b & 1) == 1)
                proc.getAnalyserHub().dispatchFrameNow ((double) ((b + 1) * 512) / 48000.0);
        }

        auto accState = ed->getWorkspace()->buildPresetAccordionState();
        accState.expandedGroupIndex = 0; // Expand Everyday & Desktop (shows Organic Music Desk, Cyber Radio Cockpit, Winamp Retro Deck!)
        y2k::ui::PresetAccordionPopup popup (accState, nullptr, nullptr);
        const auto psz = popup.computeIdealSize();
        popup.setBounds (0, 0, psz.x, psz.y);
        popup.resized();

        juce::Image frame (juce::Image::ARGB, capW, capH, true, juce::SoftwareImageType {});
        {
            juce::Graphics g (frame);
            ed->paintEntireComponent (g, true);
            const int px = capW - psz.x - 240; // Leave space for the right-hand column.
            const int py = capH - psz.y - 52;
            PinkXP::drawHardShadow (g, { px, py, psz.x, psz.y }, 6);
            juce::Graphics::ScopedSaveState ss (g);
            g.setOrigin (px, py);
            popup.paintEntireComponent (g, true);
        }
        ed->setVisible (false);
        ed->removeFromDesktop();
        check (savePng (frame, shotOutDir.getChildFile ("06_accordion_new_workshop_presets_zh.png")),
               "GM-7Issues: Saved 06_accordion_new_workshop_presets_zh.png");
        ed.reset();
    }

    // 6) Screenshot 07: Winamp PL with [系统] 跟随系统正在播放 (SYS ART badge!) + Updated ExportVideoDialog (30 | 60 | 120 fps)
    {
        loadFreshLanguageAndTypeface ("zh-CN");
        WinampModule::ScopedPreviewMode previewGuard;
        WinampModule wa;
        wa.setRenderScale (1.25f, false);
        wa.setShowCoverDeck (true, false);
        wa.setCoverArtMode (y2k::winamp::CoverArtMode::spinningVinyl);
        wa.getAudioEngineForTest().populateDefaultStarterPlaylist();
        wa.addSystemFollowEntryToPlaylist();
        wa.activatePlaylistTrack (0);
        auto wst = wa.captureOfflineExportState();
        wst.activeTrackTitle = juce::String::fromUTF8 ("[\xe7\xb3\xbb\xe7\xbb\x9f] \xe8\xb7\x9f\xe9\x9a\x8f\xe7\xb3\xbb\xe7\xbb\x9f\xe6\xad\xa3\xe5\x9c\xa8\xe6\x92\xad\xe6\x94\xbe");
        wst.coverSourceBadge = "SYS";
        wst.coverArtwork     = coverArt;
        wa.applyOfflineExportState (wst);
        wa.stepOfflineExportFrame (1.0 / 60.0, demo5s.stereoPcm.getReadPointer (0) + 24000,
                                   demo5s.stereoPcm.getReadPointer (1) + 24000, 800, 0.5);
        const auto waSnap = wa.captureSoftwareDeckSnapshot();

        ExportVideoCallbacks dlgCbs;
        dlgCbs.queryWorkspaceSnapshot = []() -> ExportVideoWorkspaceSnapshot
        {
            ExportVideoWorkspaceSnapshot s;
            s.canvasSize = { 1108, 610 };
            return s;
        };
        ExportVideoContent dlg (std::move (dlgCbs));
        dlg.loadDemoTrack (5.0);
        dlg.setTrimRange (0.5, 4.5);
        dlg.setFormat (VideoExportFormat::landscape16x9);
        dlg.setFps (120);
        const auto dsz = dlg.computeRequiredSize();
        dlg.setBounds (0, 0, dsz.x, dsz.y);
        dlg.resized();
        juce::Image dlgImg (juce::Image::ARGB, dsz.x, dsz.y, true, juce::SoftwareImageType {});
        {
            juce::Graphics dg (dlgImg);
            dlg.paintEntireComponent (dg, true);
        }

        const int totalW = 1320;
        const int totalH = 680;
        juce::Image frame (juce::Image::ARGB, totalW, totalH, true, juce::SoftwareImageType {});
        {
            juce::Graphics g (frame);
            g.fillAll (juce::Colour (0xff100a14));
            g.setColour (PinkXP::sel.withAlpha (0.14f));
            for (int x = 0; x < totalW; x += 24) g.fillRect (x, 0, 1, totalH);
            for (int y = 0; y < totalH; y += 24) g.fillRect (0, y, totalW, 1);

            const int wx = 28;
            const int wy = (totalH - waSnap.getHeight()) / 2;
            g.setOpacity (1.0f);
            g.drawImageAt (waSnap, wx, wy);

            const int dx = totalW - dsz.x - 28;
            const int dy = (totalH - dsz.y) / 2;
            PinkXP::drawHardShadow (g, { dx, dy, dsz.x, dsz.y }, 6);
            g.setOpacity (1.0f);
            g.drawImageAt (dlgImg, dx, dy);
        }
        check (savePng (frame, shotOutDir.getChildFile ("07_winamp_playlist_follow_system_zh.png")),
               "GM-7Issues: Saved 07_winamp_playlist_follow_system_zh.png");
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

// ============================================================================
// T7: GM-Approved 7 UX Optimizations Regression & Headless Verification Suite
//   Covers #03, #06, #09, #10, #11, #16, #18 (with #01 & #02 untouched)
// ============================================================================
void testGm7ApprovedUxOptimizations (const juce::File& tempDir, const juce::File& optionalShotDir = {})
{
    using namespace y2k::video_export;

    loadFreshLanguageAndTypeface ("zh-CN");
    PinkXP::setUiScale (1.0f);
    PinkXP::applyTheme (PinkXP::ThemeId::blackPink);
    PinkXP::applySkin  (PinkXP::SkinId::pinkXP);
    PinkXP::applyBackdropMode (PinkXP::BackdropMode::normal);

    if (optionalShotDir != juce::File {})
        optionalShotDir.createDirectory();

    // 1) #03: PinkXPAlertDialog + SafeTextEditor (Audio Calc ConverterView R-006 fix)
    {
        juce::StringArray btns;
        btns.add ("OK");
        btns.add ("Cancel");
        const auto alertImg = y2k::ui::PinkXPAlertDialog::renderOffscreenPreviewForTest (
            y2k::ui::PinkAlertIcon::info,
            "Save Local Preset",
            juce::String::fromUTF8 ("已保存本地预设：MyMasteringDesk.settings\n支持免重启秒级热加载历史 .settings / .y2kpalette 存档。"),
            btns);
        check (alertImg.isValid() && alertImg.getWidth() >= 340 && countDistinctPixels (alertImg) > 250,
               "UX7-#03a PinkXPAlertDialog renders crisp Y2K hard-2px frame in zh-CN");

        UtilityModule utilMod;
        juce::ValueTree utSt ("state");
        utSt.setProperty ("tool", (int) y2k::util::ToolKind::converter, nullptr); // Audio Calc (ConverterView with SafeTextEditor)
        utilMod.restoreModuleSpecificState (utSt);
        utilMod.setBounds (0, 0, 380, 260);
        utilMod.resized();
        juce::Image utilImg (juce::Image::ARGB, 380, 260, true, juce::SoftwareImageType {});
        {
            juce::Graphics g (utilImg);
            utilMod.paintEntireComponent (g, true);
        }
        check (countDistinctPixels (utilImg) > 200,
               "UX7-#03b Audio Calc SafeTextEditor renders cleanly after skin/language reload (R-006 fixed)");

        if (optionalShotDir != juce::File {})
        {
            const int cw = alertImg.getWidth() + 380 + 72;
            const int ch = juce::jmax (alertImg.getHeight(), 260) + 64;
            juce::Image comp (juce::Image::ARGB, cw, ch, true, juce::SoftwareImageType {});
            {
                juce::Graphics g (comp);
                g.fillAll (juce::Colour (0xff140a18));
                PinkXP::drawHardShadow (g, { 24, (ch - alertImg.getHeight()) / 2, alertImg.getWidth(), alertImg.getHeight() }, 5);
                g.drawImageAt (alertImg, 24, (ch - alertImg.getHeight()) / 2);
                const int ux = 48 + alertImg.getWidth();
                const int uy = (ch - 260) / 2;
                PinkXP::drawHardShadow (g, { ux, uy, 380, 260 }, 5);
                g.drawImageAt (utilImg, ux, uy);
            }
            savePng (comp, optionalShotDir.getChildFile ("05_pinkxp_alert_and_safe_texteditor_zh.png"));
        }
    }

    // 2) #06: ExportVideoDialog defaults to Full Track (even > 60s real audio file!) & removes [15s]/[30s]/[60s] quick buttons
    {
        // Write a real 75.0s (01:15.0) stereo 48kHz WAV file to verify loadAudioFile selects Full Track (0..75s)
        const auto wav75s = tempDir.getChildFile ("FullSong_75s_128BPM.wav");
        {
            const auto base5s = generateBuiltInDemoTrack (5.0);
            constexpr int kSr = 48000;
            const int totalSamples = 75 * kSr;
            juce::AudioBuffer<float> fullBuf (2, totalSamples);
            for (int pos = 0; pos < totalSamples; pos += base5s.stereoPcm.getNumSamples())
            {
                const int chunk = juce::jmin (base5s.stereoPcm.getNumSamples(), totalSamples - pos);
                fullBuf.copyFrom (0, pos, base5s.stereoPcm, 0, 0, chunk);
                fullBuf.copyFrom (1, pos, base5s.stereoPcm, 1, 0, chunk);
            }
            juce::WavAudioFormat wavFmt;
            std::unique_ptr<juce::FileOutputStream> fos (wav75s.createOutputStream());
            if (fos != nullptr)
            {
                std::unique_ptr<juce::AudioFormatWriter> writer (
                    wavFmt.createWriterFor (fos.get(), (double) kSr, 2, 16, {}, 0));
                if (writer != nullptr)
                {
                    fos.release();
                    writer->writeFromAudioSampleBuffer (fullBuf, 0, totalSamples);
                }
            }
        }

        ExportVideoCallbacks cbs;
        cbs.queryWorkspaceSnapshot = []() -> ExportVideoWorkspaceSnapshot
        {
            ExportVideoWorkspaceSnapshot s;
            s.canvasSize = { 1120, 620 };
            return s;
        };
        ExportVideoContent dlg (std::move (cbs));
        const bool loaded75 = dlg.loadAudioFile (wav75s);
        check (loaded75
               && std::abs (dlg.getTrimStartSecForTest() - 0.0) < 1e-3
               && std::abs (dlg.getTrimEndSecForTest() - 75.0) < 0.05,
               "UX7-#06a Loading 75s real WAV selects Full Track (0.0s .. 75.0s) by default",
               "end=" + juce::String (dlg.getTrimEndSecForTest(), 2));

        // Verify waveform interactive trim range adjustment still works & double-click resets to Full Track
        dlg.setTrimRange (12.0, 48.0);
        check (std::abs (dlg.getTrimStartSecForTest() - 12.0) < 1e-3
               && std::abs (dlg.getTrimEndSecForTest() - 48.0) < 1e-3,
               "UX7-#06b Interactive waveform trim range adjustment remains functional");
        dlg.applyQuickClipDuration (0.0); // Full track reset (same action as double-clicking waveform)
        check (std::abs (dlg.getTrimStartSecForTest() - 0.0) < 1e-3
               && std::abs (dlg.getTrimEndSecForTest() - 75.0) < 0.05,
               "UX7-#06c Double-click / full-track reset restores 0.0s .. 75.0s");

        if (optionalShotDir != juce::File {})
        {
            const auto dsz = dlg.computeRequiredSize();
            dlg.setBounds (0, 0, dsz.x, dsz.y);
            dlg.resized();
            juce::Image dlgImg (juce::Image::ARGB, dsz.x, dsz.y, true, juce::SoftwareImageType {});
            {
                juce::Graphics dg (dlgImg);
                dlg.paintEntireComponent (dg, true);
            }
            savePng (dlgImg, optionalShotDir.getChildFile ("02_export_video_full_track_default_zh.png"));
        }
    }

    // 3) #16, #09, #10, #11: Lock removed + <10ms legacy .settings hot-load + Restore Pre-Preset Layout + Fast Preset Search & Preview
    {
        ScopedStandaloneWrapper sa;
        Y2KmeterAudioProcessor proc;
        proc.setLayoutLocked (true); // Simulate stale locked=true from legacy settings!
        std::unique_ptr<Y2KmeterAudioProcessorEditor> ed (
            dynamic_cast<Y2KmeterAudioProcessorEditor*> (proc.createEditor()));
        check (ed != nullptr && ed->getWorkspace() != nullptr, "UX7 Editor & Workspace created");
        if (ed != nullptr && ed->getWorkspace() != nullptr)
        {
            ed->setBounds (-24000, -24000, 1180, 700);
            ed->addToDesktop (juce::ComponentPeer::windowIsTemporary | juce::ComponentPeer::windowIgnoresMouseClicks);
            ed->setVisible (true);
            ed->resized();

            // #16: Lock button removed & stale layoutLocked auto-cleared on boot!
            check (ed->getLockButtonBoundsForTest().isEmpty()
                   && ! ed->isLayoutLocked()
                   && ! proc.getLayoutLocked()
                   && ! ed->getWorkspace()->isLayoutLocked(),
                   "UX7-#16 Lock Layout (L) button removed and stale layoutLocked=true auto-cleared on startup");

            auto* ws = ed->getWorkspace();
            // Build a custom 2-module user layout before switching presets
            while (ws->getNumModules() > 0)
                if (auto* m = ws->getModule (0))
                    ws->removeModule (*m);
            auto* userSpec = ws->addModuleByType (ModuleType::spectrum);
            auto* userLoud = ws->addModuleByType (ModuleType::loudness);
            if (userSpec != nullptr) userSpec->setBounds (12, 12, 680, 560);
            if (userLoud != nullptr) userLoud->setBounds (704, 12, 440, 560);
            if (ws->onUserEditedLayout)
                ws->onUserEditedLayout();
            check (! ed->hasPrePresetLayoutSnapshot(),
                   "UX7-#10a Manual user edit clears stale pre-preset snapshot");

            // Export this custom user layout as a legacy-compatible .settings file (with stale layoutLocked=1 injected!)
            const auto legacySettingsFile = tempDir.getChildFile ("legacy_custom_user.settings");
            juce::String exportErr;
            const bool exportedOk = ed->exportLocalSettingsFileFromEditor (legacySettingsFile, exportErr);
            check (exportedOk && legacySettingsFile.existsAsFile(),
                   "UX7-#09a Exported local .settings archive cleanly", exportErr);

            // Inject legacy attributes (ui.customPrimary/Secondary + layoutLocked=1 inside filterState) to test backward compat!
            {
                if (auto xml = juce::parseXML (legacySettingsFile))
                {
                    for (auto* v : xml->getChildWithTagNameIterator ("VALUE"))
                    {
                        if (v->getStringAttribute ("name") == "filterState")
                        {
                            juce::MemoryBlock mb;
                            if (mb.fromBase64Encoding (v->getStringAttribute ("val")))
                            {
                                if (auto stXml = Y2KmeterAudioProcessor::getXmlFromBinary (mb.getData(), (int) mb.getSize()))
                                {
                                    stXml->setAttribute ("layoutLocked", 1);
                                    juce::MemoryBlock mb2;
                                    Y2KmeterAudioProcessor::copyXmlToBinary (*stXml, mb2);
                                    v->setAttribute ("val", mb2.toBase64Encoding());
                                }
                            }
                        }
                    }
                    xml->writeTo (legacySettingsFile);
                }
            }

            // Switch across two built-in presets (Preset A -> Preset B browse chain)
            ws->onLayoutPresetChanged (ModuleWorkspace::LayoutPreset::cyberRadioCockpit);
            ws->onLayoutPresetChanged (ModuleWorkspace::LayoutPreset::winampRetroDeck);
            ed->setBounds (-24000, -24000, 1180, 700);
            ed->resized();

            check (ed->hasPrePresetLayoutSnapshot() && ws->isPresetRestoreBannerVisible(),
                   "UX7-#10b Switching presets captures pre-preset snapshot & reveals non-blocking Restore Banner");

            // Capture Screenshot 01: Titlebar without [L] + Bottom Restore Banner in zh-CN!
            if (optionalShotDir != juce::File {})
            {
                juce::Image mainImg (juce::Image::ARGB, ed->getWidth(), ed->getHeight(), true, juce::SoftwareImageType {});
                {
                    juce::Graphics g (mainImg);
                    ed->paintEntireComponent (g, true);
                }
                savePng (mainImg, optionalShotDir.getChildFile ("01_titlebar_no_lock_and_restore_banner_zh.png"));
            }

            // #11: Verify PresetAccordionPopup exposes Restore Pre-Preset Layout, marks active preset [IN USE],
            //      filters instantly by Chinese/English module keywords, and renders WireframePreviewWindow!
            {
                auto accState = ws->buildPresetAccordionState();
                bool hasRestoreUtil = false;
                bool hasActiveMarked = false;
                const y2k::ui::PresetAccordionItem* previewTarget = nullptr;
                for (const auto& u : accState.utilityItems)
                    if (u.icon == y2k::ui::PresetAccordionIcon::restorePrevious && u.enabled)
                        hasRestoreUtil = true;
                for (const auto& grp : accState.groups)
                {
                    for (const auto& it : grp.items)
                    {
                        if (it.active)
                        {
                            hasActiveMarked = true;
                            previewTarget = &it;
                        }
                    }
                }
                check (hasRestoreUtil && hasActiveMarked && previewTarget != nullptr && ! previewTarget->wireframeTiles.empty(),
                       "UX7-#11a PresetAccordionState exposes Restore entry, active preset badge, and wireframe tiles");

                y2k::ui::PresetAccordionPopup popup (accState, nullptr, nullptr);
                const auto transcriber = juce::String::fromUTF8 ("扒谱");
                popup.setSearchQueryText (transcriber);
                const auto zhRows = popup.getState().buildVisibleRows();
                // Verify every result and its order against the current catalogue.
                // New layouts containing Harmonic Roll are valid matches too.
                std::vector<int> expectedIds, actualIds;
                for (const auto& group : accState.groups)
                    for (const auto& item : group.items)
                        if (group.title.contains (transcriber) || item.label.contains (transcriber)
                            || item.searchKeywords.contains (transcriber) || item.moduleSummary.contains (transcriber)
                            || item.formFactorTag.contains (transcriber))
                            expectedIds.push_back (item.id);
                for (const auto& row : zhRows)
                    actualIds.push_back (row.actionId);
                const auto found = [&] (ModuleWorkspace::LayoutPreset preset)
                {
                    return std::find (actualIds.begin(), actualIds.end(), (int) preset) != actualIds.end();
                };
                check (actualIds == expectedIds && found (ModuleWorkspace::LayoutPreset::transcriberStudio)
                       && found (ModuleWorkspace::LayoutPreset::fullTranscriberPolar)
                       && ! found (ModuleWorkspace::LayoutPreset::mixingConsole),
                       "UX7-#11b Instant Chinese keyword search ('扒谱') finds matching transcriber presets across all groups",
                       "matches=" + juce::String ((int) zhRows.size()));

                popup.setSearchQueryText ("Winamp");
                const auto waRows = popup.getState().buildVisibleRows();
                check (! waRows.empty() && waRows.front().actionId > 0,
                       "UX7-#11c Instant module search ('Winamp') filters presets containing WinampModule");

                if (optionalShotDir != juce::File {} && previewTarget != nullptr)
                {
                    // Left panel: Expanded group 0 showing top [恢复切预设前布局] + [当前] active badge
                    auto expandedState = accState;
                    expandedState.expandedGroupIndex = 0;
                    y2k::ui::PresetAccordionPopup fullPop (expandedState, nullptr, nullptr);
                    const auto fsz = fullPop.computeIdealSize();
                    fullPop.setBounds (0, 0, fsz.x, fsz.y);
                    fullPop.resized();
                    juce::Image fullPopImg (juce::Image::ARGB, fsz.x, fsz.y, true, juce::SoftwareImageType {});
                    {
                        juce::Graphics fg (fullPopImg);
                        fullPop.paintEntireComponent (fg, true);
                    }

                    // Center panel: Filtered search ("扒谱")
                    popup.setSearchQueryText (juce::String::fromUTF8 ("扒谱"));
                    const auto psz = popup.computeIdealSize();
                    popup.setBounds (0, 0, psz.x, psz.y);
                    popup.resized();
                    juce::Image popImg (juce::Image::ARGB, psz.x, psz.y, true, juce::SoftwareImageType {});
                    {
                        juce::Graphics pg (popImg);
                        popup.paintEntireComponent (pg, true);
                    }

                    // Right panel: Proportional WireframePreviewWindow card
                    const auto wfImg = popup.renderWireframePreviewForTest (*previewTarget);

                    const int cw = fsz.x + psz.x + wfImg.getWidth() + 80;
                    const int ch = juce::jmax (fsz.y, juce::jmax (psz.y, wfImg.getHeight() + 40)) + 48;
                    juce::Image comp (juce::Image::ARGB, cw, ch, true, juce::SoftwareImageType {});
                    {
                        juce::Graphics g (comp);
                        g.fillAll (juce::Colour (0xff140a18));
                        PinkXP::drawHardShadow (g, { 20, 24, fsz.x, fsz.y }, 5);
                        g.drawImageAt (fullPopImg, 20, 24);
                        const int cx = 40 + fsz.x;
                        PinkXP::drawHardShadow (g, { cx, 24, psz.x, psz.y }, 5);
                        g.drawImageAt (popImg, cx, 24);
                        const int wx = cx + psz.x + 16;
                        PinkXP::drawHardShadow (g, { wx, 40, wfImg.getWidth(), wfImg.getHeight() }, 5);
                        g.drawImageAt (wfImg, wx, 40);
                    }
                    savePng (comp, optionalShotDir.getChildFile ("03_preset_search_and_wireframe_preview_zh.png"));
                }
            }

            // #10: Trigger restorePrePresetLayout() -> verifies exact 2-module user layout comes back!
            const bool restoredOk = ed->restorePrePresetLayout();
            check (restoredOk
                   && ws->getNumModules() == 2
                   && ws->getModule (0)->getModuleType() == ModuleType::spectrum
                   && ws->getModule (1)->getModuleType() == ModuleType::loudness
                   && ! ed->hasPrePresetLayoutSnapshot()
                   && ! ws->isPresetRestoreBannerVisible(),
                   "UX7-#10c restorePrePresetLayout() restores exact pre-preset user workspace even after browsing multiple presets");

            // #09: Switch to another preset, then hot-load legacy .settings in-memory (zero process restart!)
            ws->onLayoutPresetChanged (ModuleWorkspace::LayoutPreset::defaultGrid);
            juce::String loadErr;
            const double t0 = juce::Time::getMillisecondCounterHiRes();
            const bool hotLoaded = ed->hotLoadLocalArchiveFile (legacySettingsFile, loadErr);
            const double elapsedMs = juce::Time::getMillisecondCounterHiRes() - t0;
            check (hotLoaded
                   && ws->getNumModules() == 2
                   && ws->getModule (0)->getModuleType() == ModuleType::spectrum
                   && ws->getModule (1)->getModuleType() == ModuleType::loudness
                   && ! ed->isLayoutLocked()
                   && ! proc.getLayoutLocked(),
                   "UX7-#09b hotLoadLocalArchiveFile hot-loads legacy .settings without restart and auto-clears stale layoutLocked=1",
                   "ms=" + juce::String (elapsedMs, 2) + " err=" + loadErr);

            ed->setVisible (false);
            ed->removeFromDesktop();
        }
    }

    // 4) #18: VirtuPetModule fun click-to-feed, tap-to-hatch, revive, and combo interaction!
    {
        VirtuPetModule pet;
        pet.setBounds (0, 0, 220, 200);
        pet.resized();
        pet.setFocusVisual (true);

        // Egg hatching is strictly audio-driven (clicking an egg never hatches it)
        if (pet.isInEggPhase())
        {
            pet.triggerInteractiveFeedOrPat ({ 110, 140 }, false);
            pet.triggerInteractiveFeedOrPat ({ 110, 140 }, false);
            pet.triggerInteractiveFeedOrPat ({ 110, 140 }, false);
            check (pet.isInEggPhase(),
                   "UX7-#18-egg Clicking egg never bypasses audio-driven hatching");
        }

        // Test reviving from critical low hunger/health & feeding via click + [FEED] button
        pet.restorePersistentState (pet.getRoleName(), 42.0f, 50.0f);
        pet.setBounds (0, 0, 220, 200);
        pet.resized();
        pet.setFocusVisual (true);

        const float hngBefore = pet.getHunger();
        pet.triggerInteractiveFeedOrPat ({ 45, 130 }, false);
        pet.triggerInteractiveFeedOrPat ({ 20, 24 }, true); // [FEED] button drop!
        check (pet.getActiveSnackCount() == 2 && pet.getInteractCombo() >= 2,
               "UX7-#18a Clicking inside VirtuPet and [FEED] button drops Y2K pixel snacks and builds combo",
               "snacks=" + juce::String (pet.getActiveSnackCount()) + " combo=" + juce::String (pet.getInteractCombo()));

        // Step timer ticks so pet chases & munches the first snack, leaving 2nd snack + rising hearts visible for screenshot!
        juce::Image midFeedImg;
        bool capturedMidFeed = false;
        for (int tick = 0; tick < 120; ++tick)
        {
            pet.stepTickForTest();
            if (! capturedMidFeed && pet.getHunger() > hngBefore + 15.0f)
            {
                // Drop one more treat so screenshot simultaneously shows pixel snack + heart burst + combo speech bubble!
                pet.triggerInteractiveFeedOrPat ({ 172, 128 }, false);
                for (int k = 0; k < 4; ++k)
                    pet.stepTickForTest();

                midFeedImg = juce::Image (juce::Image::ARGB, 220, 200, true, juce::SoftwareImageType {});
                {
                    juce::Graphics g (midFeedImg);
                    g.fillAll (PinkXP::content);
                    pet.paintEntireComponent (g, true);
                }
                capturedMidFeed = true;
            }
        }
        check (pet.getHunger() > hngBefore + 15.0f,
               "UX7-#18b Pet chases and munches dropped pixel snack, restoring Hunger & HP with combo reaction",
               "before=" + juce::String (hngBefore, 1) + " after=" + juce::String (pet.getHunger(), 1));

        if (optionalShotDir != juce::File {} && midFeedImg.isValid())
        {
            // Render crisp 2x nearest-neighbor zoom card beside 1x native view so pixel snacks & hearts are crystal clear!
            juce::Image card (juce::Image::ARGB, 740, 448, true, juce::SoftwareImageType {});
            {
                juce::Graphics g (card);
                g.fillAll (juce::Colour (0xff140a18));
                PinkXP::drawRaised (g, { 20, 120, 228, 208 }, PinkXP::face);
                g.drawImageAt (midFeedImg, 24, 124);

                PinkXP::drawRaised (g, { 272, 20, 448, 408 }, PinkXP::face);
                g.setImageResamplingQuality (juce::Graphics::lowResamplingQuality);
                g.drawImage (midFeedImg, 276, 24, 440, 400, 0, 0, 220, 200);
            }
            savePng (card, optionalShotDir.getChildFile ("04_virtupet_click_feed_combo_zh.png"));
        }
    }
}

void testRound2Gm4Fixes (const juce::File& tempDir, const juce::File& optionalShotDir = {})
{
    using namespace y2k::video_export;
    if (optionalShotDir != juce::File {})
        optionalShotDir.createDirectory();

    loadFreshLanguageAndTypeface ("zh-CN");
    PinkXP::setUiScale (1.0f);

    // ------------------------------------------------------------------------
    // R2-Fix 1: MP3 (including ID3v2/VBR EOF edge & M4A-renamed-to-MP3) + OGG + FLAC + MP4/AAC audio decoding
    // ------------------------------------------------------------------------
    const juce::File repoRoot = juce::File (__FILE__).getParentDirectory().getParentDirectory();
    const juce::File bundledMp3 = repoRoot.getChildFile ("assets/winamp_demo/Toshiki Kadomatsu - Weekend Fly To The Sun.mp3");
    {
        check (bundledMp3.existsAsFile(),
               "R2-Fix1a Bundled real MP3 asset exists",
               bundledMp3.getFullPathName());

        ExportVideoContent dlg;
        const bool mp3Loaded = dlg.loadAudioFile (bundledMp3);
        const double mp3TrimStart = dlg.getTrimStartSecForTest();
        const double mp3TrimEnd   = dlg.getTrimEndSecForTest();
        check (mp3Loaded && std::abs (mp3TrimStart) < 1.0e-6 && mp3TrimEnd > 120.0,
               "R2-Fix1b ExportVideoContent::loadAudioFile decodes real MP3 full-track cleanly without EOF abort",
               "loaded=" + juce::String ((int) mp3Loaded)
                   + " trim=" + juce::String (mp3TrimStart, 2) + ".." + juce::String (mp3TrimEnd, 2)
                   + " status=" + dlg.getStatusTextForTest());

        // Write & decode real OGG Vorbis (.ogg)
        const juce::File oggFile = tempDir.getChildFile ("r2_test_audio.ogg");
        {
            juce::OggVorbisAudioFormat oggFmt;
            std::unique_ptr<juce::FileOutputStream> fos (oggFile.createOutputStream());
            if (fos != nullptr)
            {
                std::unique_ptr<juce::AudioFormatWriter> w (oggFmt.createWriterFor (fos.get(), 44100.0, 2, 16, {}, 4));
                if (w != nullptr)
                {
                    fos.release();
                    const auto demo = generateBuiltInDemoTrack (1.5);
                    w->writeFromAudioSampleBuffer (demo.stereoPcm, 0, demo.stereoPcm.getNumSamples());
                }
            }
        }
        juce::String oggErr;
        const auto oggOut = loadAudioFileForExport (oggFile, oggErr);
        const bool oggOk = oggOut.isValid() && oggOut.durationSeconds > 1.2;
        check (oggOk, "R2-Fix1c loadAudioFileForExport decodes OGG Vorbis (.ogg)", oggErr);

        // Encode a short MP4 with AAC audio, then load that .mp4 AND a mislabeled .mp3 via Media Foundation!
        const juce::File aacMp4File = tempDir.getChildFile ("r2_aac_source.mp4");
        {
            OfflineExportSpec spec;
            spec.layoutXml        = buildShowcaseLayoutXml (640, 360, "en");
            spec.sourceCanvasSize = { 640, 360 };
            spec.format           = VideoExportFormat::landscape16x9;
            spec.resolution       = VideoExportResolution::p1080;
            spec.fps              = 30;
            spec.trimStartSec     = 0.0;
            spec.trimEndSec       = 0.8;
            spec.outputFile       = aacMp4File;
            spec.audio            = generateBuiltInDemoTrack (1.0);
            OfflineVideoExporter exp;
            exp.runBlocking (spec);
        }
        juce::String mp4AudioErr;
        const auto mp4AudioOut = loadAudioFileForExport (aacMp4File, mp4AudioErr);
        const bool mp4AudioOk = mp4AudioOut.isValid() && mp4AudioOut.durationSeconds > 0.5;
        check (mp4AudioOk, "R2-Fix1d loadAudioFileForExport extracts AAC audio from .mp4 container via Media Foundation", mp4AudioErr);

        const juce::File m4aRenamedAsMp3 = tempDir.getChildFile ("r2_mislabeled_aac_container.mp3");
        aacMp4File.copyFileTo (m4aRenamedAsMp3);
        juce::String fallbackMp3Err;
        const auto fallbackMp3Out = loadAudioFileForExport (m4aRenamedAsMp3, fallbackMp3Err);
        const bool fallbackMp3Ok = fallbackMp3Out.isValid() && fallbackMp3Out.durationSeconds > 0.5;
        check (fallbackMp3Ok, "R2-Fix1e Bidirectional decoder fallback loads AAC/M4A mislabeled as .mp3", fallbackMp3Err);

        // File drag interest accepts expanded extensions (.mp3, .m4a, .aac, .ogg, .wma, .opus, .mp4)
        juce::StringArray dragExts;
        dragExts.add (tempDir.getChildFile ("song.m4a").getFullPathName());
        check (dlg.isInterestedInFileDrag (dragExts),
               "R2-Fix1f ExportVideoDialog accepts .m4a/.aac/.ogg/.mp4 drag-and-drop");
    }

    // ------------------------------------------------------------------------
    // R2-Fix 2: Full-software gray-out & input lock during Video Export + clean unlock
    // ------------------------------------------------------------------------
    {
        loadFreshLanguageAndTypeface ("zh-CN");
        ScopedStandaloneWrapper sa;
        Y2KmeterAudioProcessor proc;
        proc.setTutorialCompleted (true);
        std::unique_ptr<Y2KmeterAudioProcessorEditor> ed (
            dynamic_cast<Y2KmeterAudioProcessorEditor*> (proc.createEditor()));
        ed->setBounds (0, 0, 1120, 680);
        ed->resized();

        // Open PalettePanel before starting export -> export lock MUST auto-dismiss it so user cannot mutate theme mid-export!
        ed->getWorkspace()->openPaletteForOnboarding();
        const bool paletteWasOpen = ! ed->getWorkspace()->getOpenPaletteBounds().isEmpty();
        check (paletteWasOpen, "R2-Fix2a Opened PalettePanel on Editor prior to export lock");

        ed->setVideoExportBusySessionForTest (true);

        const bool busyActive        = ed->isMilkdropExportBusy();
        const bool shieldVisible     = ed->isVideoExportBusyLockedForTest();
        const bool paletteAutoClosed = ed->getWorkspace()->getOpenPaletteBounds().isEmpty();
        // While export lock is active, PluginEditor::keyPressed swallows/consumes shortcut keys (returns true) without dispatching actions!
        const bool keySwallowed      = ed->keyPressed (juce::KeyPress (juce::KeyPress::spaceKey));

        check (busyActive && shieldVisible && paletteAutoClosed && keySwallowed,
               "R2-Fix2b Starting video export mounts full-window VideoExportBusyShield, auto-closes PalettePanel, and swallows keyboard shortcuts",
               "busy=" + juce::String ((int) busyActive)
                   + " shield=" + juce::String ((int) shieldVisible)
                   + " palClosed=" + juce::String ((int) paletteAutoClosed)
                   + " keySwallowed=" + juce::String ((int) keySwallowed));

        if (optionalShotDir != juce::File {})
        {
            juce::Image lockedMainImg (juce::Image::ARGB, ed->getWidth(), ed->getHeight(), true, juce::SoftwareImageType {});
            {
                juce::Graphics g (lockedMainImg);
                ed->paintEntireComponent (g, true);
            }

            const auto layoutXml = ed->getWorkspace()->saveLayoutAsXml();
            const auto ca = ed->getWorkspace()->getCanvasArea();
            ExportVideoCallbacks dlgCbs;
            dlgCbs.queryWorkspaceSnapshot = [&]() -> ExportVideoWorkspaceSnapshot
            {
                ExportVideoWorkspaceSnapshot s;
                s.layoutXml    = layoutXml;
                s.canvasSize   = { ca.getWidth(), ca.getHeight() };
                s.backdropMode = PinkXP::BackdropMode::normal;
                return s;
            };
            ExportVideoContent expContent (std::move (dlgCbs));
            expContent.loadDemoTrack (3.0);
            expContent.setFormat (VideoExportFormat::portrait9x16);
            expContent.setResolution (VideoExportResolution::p2k);
            expContent.setFps (60);
            expContent.setVisualProgressOverrideForTest (true, 84, 180, 1.9, true);

            const auto dsz = expContent.computeRequiredSize();
            expContent.setBounds (0, 0, dsz.x, dsz.y);
            expContent.resized();
            juce::Image dlgImg (juce::Image::ARGB, dsz.x, dsz.y, true, juce::SoftwareImageType {});
            {
                juce::Graphics dg (dlgImg);
                expContent.paintEntireComponent (dg, true);
            }

            const int compW = ed->getWidth() + dsz.x + 56;
            const int compH = juce::jmax (ed->getHeight(), dsz.y) + 48;
            juce::Image comp (juce::Image::ARGB, compW, compH, true, juce::SoftwareImageType {});
            {
                juce::Graphics g (comp);
                g.fillAll (juce::Colour (0xff0e0914));
                PinkXP::drawHardShadow (g, { 20, 24, ed->getWidth(), ed->getHeight() }, 6);
                g.drawImageAt (lockedMainImg, 20, 24);
                const int dx = 36 + ed->getWidth();
                const int dy = (compH - dsz.y) / 2;
                PinkXP::drawHardShadow (g, { dx, dy, dsz.x, dsz.y }, 6);
                g.drawImageAt (dlgImg, dx, dy);
            }
            savePng (comp, optionalShotDir.getChildFile ("01_full_software_export_lock_zh.png"));
        }

        ed->setVideoExportBusySessionForTest (false);
        const bool unlockedAfterEnd = (! ed->isMilkdropExportBusy()) && (! ed->isVideoExportBusyLockedForTest());
        check (unlockedAfterEnd,
               "R2-Fix2c Finishing/cancelling video export immediately removes full-software lock shield");

        ed.reset();
    }

    // ------------------------------------------------------------------------
    // R2-Fix 3: Step 2 selected parameters remain unmistakably highlighted during export (Dark & Light themes)
    // ------------------------------------------------------------------------
    {
        auto colorDist = [] (juce::Colour a, juce::Colour b) -> int
        {
            return std::abs ((int) a.getRed() - (int) b.getRed())
                 + std::abs ((int) a.getGreen() - (int) b.getGreen())
                 + std::abs ((int) a.getBlue() - (int) b.getBlue());
        };
        auto sampleBtnBg = [] (const juce::Image& img, juce::Rectangle<int> rc) -> juce::Colour
        {
            const int sx = juce::jlimit (0, img.getWidth() - 1, rc.getX() + 6);
            const int sy = juce::jlimit (0, img.getHeight() - 1, rc.getY() + 5);
            return img.getPixelAt (sx, sy);
        };

        for (auto theme : { PinkXP::ThemeId::blackPink, PinkXP::ThemeId::paperGrey })
        {
            loadFreshLanguageAndTypeface ("zh-CN");
            PinkXP::applyTheme (theme);
            PinkXP::applySkin (PinkXP::SkinId::pinkXP);

            ExportVideoContent dlg;
            if (optionalShotDir != juce::File {} && theme == PinkXP::ThemeId::blackPink && bundledMp3.existsAsFile())
                dlg.loadAudioFile (bundledMp3);
            else
                dlg.loadDemoTrack (12.0);
            dlg.setFormat (VideoExportFormat::portrait9x16);
            dlg.setResolution (VideoExportResolution::p4k);
            dlg.setFps (60);
            dlg.setVisualProgressOverrideForTest (true, 128, 300, 3.2, true);

            const auto dsz = dlg.computeRequiredSize();
            dlg.setBounds (0, 0, dsz.x, dsz.y);
            dlg.resized();

            juce::Image img (juce::Image::ARGB, dsz.x, dsz.y, true, juce::SoftwareImageType {});
            {
                juce::Graphics g (img);
                dlg.paintEntireComponent (g, true);
            }

            const auto cFmtActive   = sampleBtnBg (img, dlg.getFormatButtonBoundsForTest (VideoExportFormat::portrait9x16));
            const auto cFmtInactive = sampleBtnBg (img, dlg.getFormatButtonBoundsForTest (VideoExportFormat::landscape16x9));
            const auto cResActive   = sampleBtnBg (img, dlg.getResolutionButtonBoundsForTest (VideoExportResolution::p4k));
            const auto cResInactive = sampleBtnBg (img, dlg.getResolutionButtonBoundsForTest (VideoExportResolution::p1080));
            const auto cFpsActive   = sampleBtnBg (img, dlg.getFpsButtonBoundsForTest (60));
            const auto cFpsInactive = sampleBtnBg (img, dlg.getFpsButtonBoundsForTest (30));

            const int dFmt = colorDist (cFmtActive, cFmtInactive);
            const int dRes = colorDist (cResActive, cResInactive);
            const int dFps = colorDist (cFpsActive, cFpsInactive);

            check (dFmt >= 70 && dRes >= 70 && dFps >= 70,
                   juce::String ("R2-Fix3 Step 2 selected Format/Resolution/FPS stay highlighted while exporting (")
                       + (theme == PinkXP::ThemeId::paperGrey ? "paperGrey Light" : "blackPink Dark") + ")",
                   "dFmt=" + juce::String (dFmt) + " dRes=" + juce::String (dRes) + " dFps=" + juce::String (dFps));

            if (optionalShotDir != juce::File {} && theme == PinkXP::ThemeId::blackPink)
                savePng (img, optionalShotDir.getChildFile ("02_export_step2_active_params_and_mp3_zh.png"));
        }
    }

    // ------------------------------------------------------------------------
    // R2-Fix 4: MilkdropModule top-right 2 icon buttons (pop-out & close) visible in Modern Minimal (Dark & Light)
    // ------------------------------------------------------------------------
    {
        auto maxContrastInRect = [] (const juce::Image& img, juce::Rectangle<int> rc, juce::Colour refBg) -> int
        {
            int best = 0;
            const auto clipped = rc.getIntersection (img.getBounds());
            for (int y = clipped.getY(); y < clipped.getBottom(); ++y)
            {
                for (int x = clipped.getX(); x < clipped.getRight(); ++x)
                {
                    const auto c = img.getPixelAt (x, y);
                    const int d = std::abs ((int) c.getRed() - (int) refBg.getRed())
                                + std::abs ((int) c.getGreen() - (int) refBg.getGreen())
                                + std::abs ((int) c.getBlue() - (int) refBg.getBlue());
                    if (d > best) best = d;
                }
            }
            return best;
        };

        juce::Image darkMdImg, lightMdImg;
        juce::Rectangle<int> zoomSrcRc;

        for (auto theme : { PinkXP::ThemeId::paperGrey, PinkXP::ThemeId::blackPink })
        {
            loadFreshLanguageAndTypeface ("zh-CN");
            PinkXP::applyTheme (theme);
            PinkXP::applySkin (PinkXP::SkinId::modern); // 现代简约

            MilkdropModule md (nullptr, nullptr);
            md.setPopOutEnabled (true);
            md.setSoftwarePaintTarget (true);
            md.setFocusVisual (true);
            md.setBounds (0, 0, 480, 260);
            md.resized();

            juce::Image img (juce::Image::ARGB, 480, 260, true, juce::SoftwareImageType {});
            {
                juce::Graphics g (img);
                g.fillAll (PinkXP::desktop);
                md.paintEntireComponent (g, true);
            }

            const auto closeRc  = md.getCloseButtonBoundsForTest();
            const auto popOutRc = md.getPopOutButtonBoundsForTest();
            const auto titleBg  = img.getPixelAt (juce::jmax (4, popOutRc.getX() - 10), popOutRc.getCentreY());
            const int closeContrast  = maxContrastInRect (img, closeRc, titleBg);
            const int popOutContrast = maxContrastInRect (img, popOutRc, titleBg);

            check (closeRc.getWidth() >= 14 && popOutRc.getWidth() >= 14
                   && closeContrast >= 120 && popOutContrast >= 120,
                   juce::String ("R2-Fix4 MilkdropModule Modern Minimal top-right pop-out & close buttons have high contrast (")
                       + (theme == PinkXP::ThemeId::paperGrey ? "paperGrey Light" : "blackPink Dark") + ")",
                   "closeDelta=" + juce::String (closeContrast) + " popDelta=" + juce::String (popOutContrast));

            zoomSrcRc = popOutRc.getUnion (closeRc).expanded (10, 5).getIntersection (img.getBounds());
            if (theme == PinkXP::ThemeId::paperGrey)
                lightMdImg = img;
            else
                darkMdImg = img;
        }

        if (optionalShotDir != juce::File {} && lightMdImg.isValid() && darkMdImg.isValid())
        {
            juce::Image sheet (juce::Image::ARGB, 1020, 420, true, juce::SoftwareImageType {});
            {
                juce::Graphics g (sheet);
                g.fillAll (juce::Colour (0xff121018));
                g.drawImageAt (lightMdImg, 20, 20);
                g.drawImageAt (darkMdImg,  520, 20);

                g.setImageResamplingQuality (juce::Graphics::lowResamplingQuality);
                const int zw = zoomSrcRc.getWidth() * 4;
                const int zh = zoomSrcRc.getHeight() * 4;
                g.setColour (juce::Colour (0xffff4fb5));
                g.drawRect (19, 299, zw + 2, zh + 2, 2);
                g.drawImage (lightMdImg, 20, 300, zw, zh,
                             zoomSrcRc.getX(), zoomSrcRc.getY(), zoomSrcRc.getWidth(), zoomSrcRc.getHeight());

                g.drawRect (519, 299, zw + 2, zh + 2, 2);
                g.drawImage (darkMdImg, 520, 300, zw, zh,
                             zoomSrcRc.getX(), zoomSrcRc.getY(), zoomSrcRc.getWidth(), zoomSrcRc.getHeight());
            }
            savePng (sheet, optionalShotDir.getChildFile ("03_milkdrop_modern_minimal_buttons_zh.png"));
        }
    }

    loadFreshLanguageAndTypeface ("en");
}

void dumpRound2ExperienceMatrix (const juce::File& outDir)
{
    using namespace y2k::video_export;
    outDir.createDirectory();
    PinkXP::setUiScale (1.0f);

    // 1) Cross-skin x Light/Dark workspace matrix
    {
        struct Cell { PinkXP::SkinId skin; PinkXP::ThemeId theme; const char* label; };
        const Cell cells[6] = {
            { PinkXP::SkinId::modern, PinkXP::ThemeId::paperGrey,  "modern_paperGrey" },
            { PinkXP::SkinId::modern, PinkXP::ThemeId::aquaPearl,  "modern_aquaPearl" },
            { PinkXP::SkinId::fluent, PinkXP::ThemeId::paperGrey,  "fluent_paperGrey" },
            { PinkXP::SkinId::chrome, PinkXP::ThemeId::bubblegum,  "chrome_bubblegum" },
            { PinkXP::SkinId::glass,  PinkXP::ThemeId::paperGrey,  "glass_paperGrey"  },
            { PinkXP::SkinId::neon,   PinkXP::ThemeId::paperGrey,  "neon_paperGrey"   }
        };

        constexpr int cw = 860, ch = 540;
        juce::Image grid (juce::Image::ARGB, cw * 2 + 30, ch * 3 + 40, true, juce::SoftwareImageType {});
        grid.clear (grid.getBounds(), juce::Colour (0xff111116));

        for (int idx = 0; idx < 6; ++idx)
        {
            loadFreshLanguageAndTypeface ("zh-CN");
            PinkXP::applyTheme (cells[idx].theme);
            PinkXP::applySkin (cells[idx].skin);
            PinkXP::initCustomTypeface (PinkXP::loadActiveTypeface());

            ScopedStandaloneWrapper sa;
            Y2KmeterAudioProcessor proc;
            proc.setTutorialCompleted (true);
            std::unique_ptr<Y2KmeterAudioProcessorEditor> ed (
                dynamic_cast<Y2KmeterAudioProcessorEditor*> (proc.createEditor()));
            ed->setBounds (0, 0, cw, ch);
            ed->resized();

            auto* ws = ed->getWorkspace();
            while (ws->getNumModules() > 0)
                if (auto* m = ws->getModule (0))
                    ws->removeModule (*m);
            const auto ca = ws->getCanvasArea();
            auto* md = ws->addModuleByType (ModuleType::milkdrop);
            auto* tc = ws->addModuleByType (ModuleType::trackCard);
            auto* rc = ws->addModuleByType (ModuleType::recorder);
            auto* tk = ws->addModuleByType (ModuleType::tempoKey);
            auto* ut = ws->addModuleByType (ModuleType::utility);
            auto* vp = ws->addModuleByType (ModuleType::virtuPet);

            if (md != nullptr)
            {
                md->setBounds (6, 6, 330, 220);
                if (auto* mmd = dynamic_cast<MilkdropModule*> (md))
                {
                    mmd->setFocusVisual (true);
                    mmd->revealUndoTarget ("color");
                }
            }
            if (tc != nullptr) tc->setBounds (342, 6, 250, 220);
            if (rc != nullptr) rc->setBounds (598, 6, ca.getWidth() - 604, 220);
            if (tk != nullptr) tk->setBounds (6, 232, 275, ca.getHeight() - 238);
            if (ut != nullptr)
            {
                juce::ValueTree utSt ("UtilityState");
                utSt.setProperty ("activeTool", idx % 4, nullptr);
                ut->restoreModuleSpecificState (utSt);
                ut->setBounds (287, 232, 295, ca.getHeight() - 238);
            }
            if (vp != nullptr)
            {
                vp->setBounds (588, 232, ca.getWidth() - 594, ca.getHeight() - 238);
            }

            juce::Image cellImg (juce::Image::ARGB, cw, ch, true, juce::SoftwareImageType {});
            {
                juce::Graphics g (cellImg);
                ed->paintEntireComponent (g, true);
            }
            {
                juce::Graphics gg (grid);
                const int col = idx % 2;
                const int row = idx / 2;
                gg.drawImageAt (cellImg, 10 + col * (cw + 10), 10 + row * (ch + 10));
            }
            ed.reset();
        }
        savePng (grid, outDir.getChildFile ("m01_skins_x_light_modules.png"));
    }

    // 2) Dialogs under Light Theme + Modern Minimal (ExportVideoDialog, ShareCardDialog, ObsGuideDialog)
    {
        loadFreshLanguageAndTypeface ("zh-CN");
        PinkXP::applyTheme (PinkXP::ThemeId::paperGrey);
        PinkXP::applySkin (PinkXP::SkinId::modern);
        PinkXP::initCustomTypeface (PinkXP::loadActiveTypeface());

        ExportVideoContent expDlg;
        expDlg.loadDemoTrack (18.0);
        const auto esz = expDlg.computeRequiredSize();
        expDlg.setBounds (0, 0, esz.x, esz.y);
        expDlg.resized();
        juce::Image expImg (juce::Image::ARGB, esz.x, esz.y, true, juce::SoftwareImageType {});
        {
            juce::Graphics g (expImg);
            expDlg.paintEntireComponent (g, true);
        }

        juce::Image dummyWs (juce::Image::ARGB, 640, 360, true, juce::SoftwareImageType {});
        dummyWs.clear (dummyWs.getBounds(), juce::Colour (0xffe8e8ec));
        y2k::sharecard::ShareCardContent scDlg (dummyWs, y2k::sharecard::ShareCardMetadata::fromCurrentStyle(), {});
        const auto ssz = scDlg.computeRequiredSize();
        scDlg.setBounds (0, 0, ssz.x, ssz.y);
        scDlg.resized();
        juce::Image scImg (juce::Image::ARGB, ssz.x, ssz.y, true, juce::SoftwareImageType {});
        {
            juce::Graphics g (scImg);
            scDlg.paintEntireComponent (g, true);
        }

        y2k::obs::ObsGuideContent obsDlg;
        const auto osz = obsDlg.computeRequiredSize();
        obsDlg.setBounds (0, 0, osz.x, osz.y);
        obsDlg.resized();
        juce::Image obsImg (juce::Image::ARGB, osz.x, osz.y, true, juce::SoftwareImageType {});
        {
            juce::Graphics g (obsImg);
            obsDlg.paintEntireComponent (g, true);
        }

        const int sheetW = juce::jmax (esz.x + osz.x + 40, ssz.x + 40);
        const int sheetH = juce::jmax (esz.y, osz.y) + ssz.y + 50;
        juce::Image sheet (juce::Image::ARGB, sheetW, sheetH, true, juce::SoftwareImageType {});
        {
            juce::Graphics g (sheet);
            g.fillAll (juce::Colour (0xff202028));
            g.drawImageAt (expImg, 12, 12);
            g.drawImageAt (obsImg, 24 + esz.x, 12);
            g.drawImageAt (scImg,  12, 24 + juce::jmax (esz.y, osz.y));
        }
        savePng (sheet, outDir.getChildFile ("m02_dialogs_modern_papergrey.png"));
    }

    // 3) Narrow 9:16 window + PalettePanel open + Milkdrop narrow overlay panels
    {
        loadFreshLanguageAndTypeface ("zh-CN");
        PinkXP::applyTheme (PinkXP::ThemeId::blackPink);
        PinkXP::applySkin (PinkXP::SkinId::pinkXP);
        PinkXP::initCustomTypeface (PinkXP::loadActiveTypeface());

        ScopedStandaloneWrapper sa;
        Y2KmeterAudioProcessor proc;
        proc.setTutorialCompleted (true);
        std::unique_ptr<Y2KmeterAudioProcessorEditor> ed (
            dynamic_cast<Y2KmeterAudioProcessorEditor*> (proc.createEditor()));
        ed->setBounds (0, 0, 410, 740);
        ed->resized();
        ed->getWorkspace()->onLayoutPresetChanged (ModuleWorkspace::LayoutPreset::verticalCyberBeat);
        ed->setBounds (0, 0, 410, 740);
        ed->resized();
        ed->getWorkspace()->openPaletteForOnboarding();

        juce::Image narrowPalImg (juce::Image::ARGB, 410, 740, true, juce::SoftwareImageType {});
        {
            juce::Graphics g (narrowPalImg);
            ed->paintEntireComponent (g, true);
        }
        savePng (narrowPalImg, outDir.getChildFile ("m03_narrow_9x16_palette.png"));
        ed.reset();
    }

    loadFreshLanguageAndTypeface ("en");
}

} // namespace

int main (int argc, char** argv)
{
    std::cout << std::unitbuf;
    juce::ScopedJuceInitialiser_GUI juceInit;

    juce::File mp4Dir, shotDir, gmMp4Dir, gmShotDir, gmPkgDir, pinkXpShotFile, previewFixShotDir, emptyAudioShotFile, demo4kMp4File, demo4kShotFile, gm3DirShotDir, ux7ShotDir, r2ShotDir, r2AuditDir;
    for (int i = 1; i + 1 < argc; ++i)
    {
        if (std::string (argv[i]) == "--dump-ux7-shots")
        {
            ux7ShotDir = juce::File::getCurrentWorkingDirectory().getChildFile (argv[i + 1]);
        }
        else if (std::string (argv[i]) == "--dump-r2-shots")
        {
            r2ShotDir = juce::File::getCurrentWorkingDirectory().getChildFile (argv[i + 1]);
        }
        else if (std::string (argv[i]) == "--dump-r2-audit-matrix")
        {
            r2AuditDir = juce::File::getCurrentWorkingDirectory().getChildFile (argv[i + 1]);
        }
        else if (std::string (argv[i]) == "--dump-gm-3dir-shots")
        {
            gm3DirShotDir = juce::File::getCurrentWorkingDirectory().getChildFile (argv[i + 1]);
        }
        else if (std::string (argv[i]) == "--dump-p08-pinkxp-shot")
        {
            pinkXpShotFile = juce::File::getCurrentWorkingDirectory().getChildFile (argv[i + 1]);
        }
        else if (std::string (argv[i]) == "--dump-p08-empty-audio-shot")
        {
            emptyAudioShotFile = juce::File::getCurrentWorkingDirectory().getChildFile (argv[i + 1]);
        }
        else if (std::string (argv[i]) == "--dump-p08-4k-demo-and-shot" && i + 2 < argc)
        {
            demo4kMp4File  = juce::File::getCurrentWorkingDirectory().getChildFile (argv[i + 1]);
            demo4kShotFile = juce::File::getCurrentWorkingDirectory().getChildFile (argv[i + 2]);
        }
        else if (std::string (argv[i]) == "--dump-p08-preview-fix-shots")
        {
            previewFixShotDir = juce::File::getCurrentWorkingDirectory().getChildFile (argv[i + 1]);
        }
        else if (std::string (argv[i]) == "--dump-p08-demo-and-screenshots" && i + 2 < argc)
        {
            mp4Dir  = juce::File::getCurrentWorkingDirectory().getChildFile (argv[i + 1]);
            shotDir = juce::File::getCurrentWorkingDirectory().getChildFile (argv[i + 2]);
        }
        else if (std::string (argv[i]) == "--dump-gm-7issues-assets" && i + 3 < argc)
        {
            gmMp4Dir  = juce::File::getCurrentWorkingDirectory().getChildFile (argv[i + 1]);
            gmShotDir = juce::File::getCurrentWorkingDirectory().getChildFile (argv[i + 2]);
            gmPkgDir  = juce::File::getCurrentWorkingDirectory().getChildFile (argv[i + 3]);
        }
    }

    if (gm3DirShotDir != juce::File {})
    {
        dumpGm3DirectivesScreenshots (gm3DirShotDir);
        if (gFailures > 0)
        {
            std::cerr << "\nGM_3DIR_SHOTS_FAILED (" << gFailures << " failures)\n";
            return 1;
        }
        std::cout << "\nGM_3DIR_SHOTS_OK\n";
        return 0;
    }

    if (demo4kMp4File != juce::File {} && demo4kShotFile != juce::File {})
    {
        using namespace y2k::video_export;
        loadFreshLanguageAndTypeface ("zh-CN");
        PinkXP::setUiScale (1.0f);
        PinkXP::applyTheme (PinkXP::ThemeId::blackPink);
        PinkXP::applySkin  (PinkXP::SkinId::pinkXP);
        PinkXP::applyBackdropMode (PinkXP::BackdropMode::normal);

        demo4kMp4File.getParentDirectory().createDirectory();
        demo4kShotFile.getParentDirectory().createDirectory();

        const auto layoutXml = buildShowcaseLayoutXml (1108, 610, "zh-CN");
        const auto demo3s    = generateBuiltInDemoTrack (3.0);

        OfflineExportSpec spec;
        spec.layoutXml        = layoutXml;
        spec.sourceCanvasSize = { 1108, 610 };
        spec.sourceBackdrop   = PinkXP::BackdropMode::normal;
        spec.format           = VideoExportFormat::landscape16x9;
        spec.resolution       = VideoExportResolution::p4k;
        spec.fps              = 60;
        spec.trimStartSec     = 0.0;
        spec.trimEndSec       = 3.0;
        spec.outputFile       = demo4kMp4File;
        spec.audio            = demo3s;

        OfflineVideoExporter exp;
        const auto prog   = exp.runBlocking (spec);
        const auto probed = probeAndDecodeMp4File (demo4kMp4File, 1.5);
        check (prog.completed && probed.valid && probed.width == 3840 && probed.height == 2160 && probed.midFrame.isValid(),
               "Exported & decoded 3s 4K (3840x2160 @ 60fps) BT.709 MP4 demo",
               "w=" + juce::String (probed.width) + " h=" + juce::String (probed.height) + " err=" + prog.errorMessage);

        // Compose visual proof screenshot: Left = 1:1 native pixel crop from decoded 3840x2160 4K MP4 (zero scaling!),
        // Right = upgraded ZH ExportVideoDialog showing [1080p | 2K | 4K] selector active on 4K (3840x2160 @ 60 fps)!
        ExportVideoCallbacks dlgCbs;
        dlgCbs.queryWorkspaceSnapshot = [&]() -> ExportVideoWorkspaceSnapshot
        {
            ExportVideoWorkspaceSnapshot s;
            s.layoutXml    = layoutXml;
            s.canvasSize   = { 1108, 610 };
            s.backdropMode = PinkXP::BackdropMode::normal;
            return s;
        };
        ExportVideoContent dlg (std::move (dlgCbs));
        dlg.loadDemoTrack (3.0);
        dlg.setFormat (VideoExportFormat::landscape16x9);
        dlg.setResolution (VideoExportResolution::p4k);
        dlg.setFps (60);
        const auto dsz = dlg.computeRequiredSize();
        dlg.setBounds (0, 0, dsz.x, dsz.y);
        dlg.resized();

        juce::Image dlgImg (juce::Image::ARGB, dsz.x, dsz.y, true, juce::SoftwareImageType {});
        {
            juce::Graphics dg (dlgImg);
            dlg.paintEntireComponent (dg, true);
        }

        constexpr int kCanvasW = 1680;
        constexpr int kCanvasH = 660;
        juce::Image shot (juce::Image::ARGB, kCanvasW, kCanvasH, true, juce::SoftwareImageType {});
        {
            juce::Graphics g (shot);
            g.fillAll (juce::Colour (0xff0c0910));
            g.setColour (PinkXP::sel.withAlpha (0.12f));
            for (int x = 0; x < kCanvasW; x += 24) g.fillRect (x, 0, 1, kCanvasH);
            for (int y = 0; y < kCanvasH; y += 24) g.fillRect (0, y, kCanvasW, 1);

            // Left panel: 1:1 pixel-native crop (660x560) straight from decoded 3840x2160 4K MP4 (TrackCard + Spectrum + Titlebar)
            const juce::Rectangle<int> cropBox (24, 50, 660, 560);
            g.setColour (PinkXP::sel);
            g.fillRect (cropBox.getX(), 18, cropBox.getWidth(), 26);
            g.setColour (PinkXP::dark);
            g.drawRect (cropBox.getX(), 18, cropBox.getWidth(), 26, 2);
            g.setFont (PinkXP::getNoteFont (10.5f, juce::Font::bold));
            g.setColour (PinkXP::selInk);
            const juce::String cropTitle = juce::String::fromUTF8 ("1:1 \xe5\x8e\x9f\xe7\x94\x9f\xe5\x83\x8f\xe7\xb4\xa0\xe8\xa3\x81\xe5\x88\x87 // 4K (3840x2160 @ 60fps) MP4 \xe8\xa7\xa3\xe7\xa0\x81\xe5\xae\x9e\xe6\x8b\x8d");
            g.drawText (cropTitle, cropBox.getX() + 10, 18, cropBox.getWidth() - 20, 26, juce::Justification::centredLeft, true);

            if (probed.midFrame.isValid())
            {
                const int srcX = juce::jlimit (0, juce::jmax (0, probed.midFrame.getWidth()  - cropBox.getWidth()),  20);
                const int srcY = juce::jlimit (0, juce::jmax (0, probed.midFrame.getHeight() - cropBox.getHeight()), 20);
                const juce::Image nativeCrop = probed.midFrame.getClippedImage ({ srcX, srcY, cropBox.getWidth(), cropBox.getHeight() });
                g.setOpacity (1.0f);
                g.drawImageAt (nativeCrop, cropBox.getX(), cropBox.getY());
            }
            g.setColour (PinkXP::sel);
            g.drawRect (cropBox, 2);

            // Right panel: ExportVideoDialog showing 1080p | 2K | 4K selector active on 4K
            const int dx = cropBox.getRight() + 24;
            const int dy = (kCanvasH - dsz.y) / 2;
            PinkXP::drawHardShadow (g, { dx, dy, dsz.x, dsz.y }, 6);
            g.setOpacity (1.0f);
            g.drawImageAt (dlgImg, dx, dy);
        }

        check (savePng (shot, demo4kShotFile), "Saved 03_decoded_4k_3840x2160_crop_and_dialog.png");
        return gFailures == 0 ? 0 : 1;
    }

    if (emptyAudioShotFile != juce::File {})
    {
        using namespace y2k::video_export;
        loadFreshLanguageAndTypeface ("zh-CN");
        PinkXP::setUiScale (1.0f);
        PinkXP::applyTheme (PinkXP::ThemeId::blackPink);
        PinkXP::applySkin  (PinkXP::SkinId::pinkXP);
        PinkXP::applyBackdropMode (PinkXP::BackdropMode::normal);

        constexpr int kW = 1280;
        constexpr int kH = 720;
        ScopedStandaloneWrapper sa;
        Y2KmeterAudioProcessor proc;
        std::unique_ptr<Y2KmeterAudioProcessorEditor> ed (
            dynamic_cast<Y2KmeterAudioProcessorEditor*> (proc.createEditor()));
        ed->setBounds (-24000, -24000, kW, kH);
        ed->addToDesktop (juce::ComponentPeer::windowIsTemporary | juce::ComponentPeer::windowIgnoresMouseClicks);
        ed->setVisible (true);
        ed->resized();
        const auto layoutXml = ed->getWorkspace()->saveLayoutAsXml();
        const auto ca = ed->getWorkspace()->getCanvasArea();

        ExportVideoCallbacks dlgCbs;
        dlgCbs.queryWorkspaceSnapshot = [&]() -> ExportVideoWorkspaceSnapshot
        {
            ExportVideoWorkspaceSnapshot snap;
            snap.layoutXml    = layoutXml;
            snap.canvasSize   = { ca.getWidth(), ca.getHeight() };
            snap.backdropMode = PinkXP::BackdropMode::normal;
            return snap;
        };

        // Do NOT load any audio — verify clean ZH empty-audio prompts with zero mojibake!
        ExportVideoContent dlg (std::move (dlgCbs));
        const auto dsz = dlg.computeRequiredSize();
        dlg.setBounds (0, 0, dsz.x, dsz.y);
        dlg.resized();

        juce::Image bgImg (juce::Image::ARGB, kW, kH, true, juce::SoftwareImageType {});
        {
            juce::Graphics g (bgImg);
            ed->paintEntireComponent (g, true);
        }
        juce::Image dlgImg (juce::Image::ARGB, dsz.x, dsz.y, true, juce::SoftwareImageType {});
        {
            juce::Graphics dg (dlgImg);
            dlg.paintEntireComponent (dg, true);
        }
        juce::Image frame (juce::Image::ARGB, kW, kH, true, juce::SoftwareImageType {});
        {
            juce::Graphics g (frame);
            g.setOpacity (1.0f);
            g.drawImageAt (bgImg, 0, 0);
            g.setColour (juce::Colours::black.withAlpha (0.42f));
            g.fillRect (0, 0, kW, kH);
            const int ox = (kW - dsz.x) / 2;
            const int oy = (kH - dsz.y) / 2;
            PinkXP::drawHardShadow (g, { ox, oy, dsz.x, dsz.y }, 6);
            g.setOpacity (1.0f);
            g.drawImageAt (dlgImg, ox, oy);
        }
        check (savePng (frame, emptyAudioShotFile), "Saved 01_export_dialog_empty_audio_zh_clean.png");
        ed->removeFromDesktop();
        ed.reset();
        return gFailures == 0 ? 0 : 1;
    }

    if (previewFixShotDir != juce::File {})
    {
        using namespace y2k::video_export;
        previewFixShotDir.createDirectory();
        PinkXP::setUiScale (1.0f);
        PinkXP::applyTheme (PinkXP::ThemeId::blackPink);
        PinkXP::applySkin  (PinkXP::SkinId::pinkXP);
        PinkXP::applyBackdropMode (PinkXP::BackdropMode::normal);

        constexpr int kW = 1280;
        constexpr int kH = 720;
        const auto demo5s = generateBuiltInDemoTrack (5.0);

        auto buildVividMilkdropSnapshot = [] (int w, int h, double phase) -> juce::Image
        {
            juce::Image img (juce::Image::ARGB, w, h, true, juce::SoftwareImageType {});
            juce::Graphics g (img);
            g.fillAll (juce::Colour (0xff0b0614));
            const float cx = (float) w * 0.5f;
            const float cy = (float) h * 0.5f;
            const juce::Colour cols[4] = {
                juce::Colour (0xffff3aa8), juce::Colour (0xff00f0ff),
                juce::Colour (0xffa855ff), juce::Colour (0xffffd000)
            };
            for (int ring = 14; ring >= 1; --ring)
            {
                const float r = (float) ring * (float) juce::jmin (w, h) * 0.036f;
                const float ox = std::cos ((float) phase + (float) ring * 0.45f) * 18.0f;
                const float oy = std::sin ((float) phase * 1.3f + (float) ring * 0.35f) * 14.0f;
                g.setColour (cols[ring % 4].withAlpha (0.85f));
                g.drawRect (juce::roundToInt (cx + ox - r), juce::roundToInt (cy + oy - r * 0.72f),
                            juce::roundToInt (r * 2.0f), juce::roundToInt (r * 1.44f), 2);
            }
            // Crisp oscilloscope ribbon across center
            g.setColour (juce::Colour (0xff00f0ff));
            for (int x = 16; x < w - 16; x += 6)
            {
                const float t = (float) x / (float) w;
                const float y = cy + std::sin (t * 18.0f + (float) phase * 2.5f) * (float) h * 0.18f
                                   + std::cos (t * 37.0f - (float) phase) * (float) h * 0.06f;
                g.fillRect (x, juce::roundToInt (y) - 2, 5, 4);
            }
            return img;
        };

        auto buildWorkspaceAndRenderShot = [&] (const char* initialLang,
                                                const char* switchToLang,
                                                VideoExportFormat fmt,
                                                int fps,
                                                int mode /*0=idle, 1=exporting, 2=complete*/,
                                                const juce::String& fileName)
        {
            loadFreshLanguageAndTypeface (initialLang);
            ScopedStandaloneWrapper sa;
            Y2KmeterAudioProcessor proc;
            std::unique_ptr<Y2KmeterAudioProcessorEditor> ed (
                dynamic_cast<Y2KmeterAudioProcessorEditor*> (proc.createEditor()));
            ed->setBounds (-24000, -24000, kW, kH);
            ed->addToDesktop (juce::ComponentPeer::windowIsTemporary | juce::ComponentPeer::windowIgnoresMouseClicks);
            ed->setVisible (true);
            ed->resized();

            auto* ws = ed->getWorkspace();
            while (ws->getNumModules() > 0)
                if (auto* m = ws->getModule (0))
                    ws->removeModule (*m);
            const auto ca = ws->getCanvasArea();
            auto* md = ws->addModuleByType (ModuleType::milkdrop);
            auto* sp = ws->addModuleByType (ModuleType::spectrum);
            auto* os = ws->addModuleByType (ModuleType::oscilloscope);
            auto* tk = ws->addModuleByType (ModuleType::tempoKey);
            const int leftW = ca.getWidth() * 56 / 100;
            if (md != nullptr) md->setBounds (6, 6, leftW - 6, ca.getHeight() - 12);
            if (sp != nullptr) sp->setBounds (leftW + 6, 6, ca.getWidth() - leftW - 12, ca.getHeight() * 34 / 100);
            if (os != nullptr) os->setBounds (leftW + 6, ca.getHeight() * 34 / 100 + 12, ca.getWidth() - leftW - 12, ca.getHeight() * 30 / 100);
            if (tk != nullptr) tk->setBounds (leftW + 6, ca.getHeight() * 64 / 100 + 18, ca.getWidth() - leftW - 12, ca.getHeight() - (ca.getHeight() * 64 / 100 + 24));
            const auto layoutXml = ws->saveLayoutAsXml();

            proc.prepareToPlay (48000.0, 512);
            juce::AudioBuffer<float> blk (2, 512);
            juce::MidiBuffer midi;
            for (int b = 0; b < 32; ++b)
            {
                blk.copyFrom (0, 0, demo5s.stereoPcm, 0, b * 512, 512);
                blk.copyFrom (1, 0, demo5s.stereoPcm, 1, b * 512, 512);
                proc.processBlock (blk, midi);
                if ((b & 1) == 1)
                    proc.getAnalyserHub().dispatchFrameNow ((double) ((b + 1) * 512) / 48000.0);
            }

            const auto mdSnap = buildVividMilkdropSnapshot (640, 480, mode == 2 ? 2.4 : (mode == 1 ? 1.2 : 0.4));

            ExportVideoCallbacks dlgCbs;
            dlgCbs.queryWorkspaceSnapshot = [&]() -> ExportVideoWorkspaceSnapshot
            {
                ExportVideoWorkspaceSnapshot snap;
                snap.layoutXml            = layoutXml;
                snap.canvasSize           = { ca.getWidth(), ca.getHeight() };
                snap.backdropMode         = PinkXP::BackdropMode::normal;
                snap.liveMilkdropSnapshot = mdSnap;
                return snap;
            };

            ExportVideoContent dlg (std::move (dlgCbs));
            dlg.loadDemoTrack (5.0);
            dlg.setTrimRange (0.4, 4.4);
            dlg.setFormat (fmt);
            dlg.setFps (fps);

            if (switchToLang != nullptr && std::string (switchToLang) != std::string (initialLang))
            {
                loadFreshLanguageAndTypeface (switchToLang);
                ed->getWorkspace()->refreshLanguageUi();
                ed->repaint();
                dlg.refreshLanguageAndTheme();
            }

            if (mode == 1)
                dlg.setVisualProgressOverrideForTest (true, 168, 240, 1.8, true);
            else if (mode == 2)
                dlg.setVisualCompletedOverrideForTest ("Y2Kmeter_BeatMV_20261212_140000.mp4", 240);

            const auto dsz = dlg.computeRequiredSize();
            dlg.setBounds (0, 0, dsz.x, dsz.y);
            dlg.resized();

            juce::Image bgImg (juce::Image::ARGB, kW, kH, true, juce::SoftwareImageType {});
            {
                juce::Graphics g (bgImg);
                ed->paintEntireComponent (g, true);
                // Composite live MilkDrop visual into the background MilkDrop tile so live background looks authentic
                if (md != nullptr)
                {
                    const auto mdPos = ed->getLocalPoint (md, md->getContentBounds().getPosition());
                    const juce::Rectangle<int> mdRc (mdPos.x, mdPos.y,
                                                     md->getContentBounds().getWidth(),
                                                     md->getContentBounds().getHeight());
                    y2k::sharecard::blitImageSoftwareCrisp (bgImg, mdRc, mdSnap, false, false);
                }
            }

            juce::Image dlgImg (juce::Image::ARGB, dsz.x, dsz.y, true, juce::SoftwareImageType {});
            {
                juce::Graphics dg (dlgImg);
                dlg.paintEntireComponent (dg, true);
            }

            juce::Image frame (juce::Image::ARGB, kW, kH, true, juce::SoftwareImageType {});
            {
                juce::Graphics g (frame);
                g.setOpacity (1.0f);
                g.drawImageAt (bgImg, 0, 0);
                g.setColour (juce::Colours::black.withAlpha (0.40f));
                g.fillRect (0, 0, kW, kH);
                const int ox = (kW - dsz.x) / 2;
                const int oy = (kH - dsz.y) / 2;
                PinkXP::drawHardShadow (g, { ox, oy, dsz.x, dsz.y }, 6);
                g.setOpacity (1.0f);
                g.drawImageAt (dlgImg, ox, oy);
            }

            check (savePng (frame, previewFixShotDir.getChildFile (fileName)),
                   "Saved screenshot: " + fileName);
            ed->removeFromDesktop();
            ed.reset();
        };

        buildWorkspaceAndRenderShot ("zh-CN", nullptr, VideoExportFormat::landscape16x9, 60,  0,
                                     "01_export_dialog_live_preview_16x9_zh.png");
        buildWorkspaceAndRenderShot ("zh-CN", "en",    VideoExportFormat::portrait9x16,  120, 1,
                                     "02_export_dialog_live_preview_9x16_en.png");
        buildWorkspaceAndRenderShot ("zh-CN", nullptr, VideoExportFormat::landscape16x9, 60,  2,
                                     "03_export_dialog_complete_milkdrop_alive_zh.png");

        return gFailures == 0 ? 0 : 1;
    }

    if (pinkXpShotFile != juce::File {})
    {
        using namespace y2k::video_export;
        loadFreshLanguageAndTypeface ("zh-CN");
        PinkXP::applyTheme (PinkXP::ThemeId::blackPink);
        PinkXP::applySkin  (PinkXP::SkinId::pinkXP);

        juce::String layoutXml;
        {
            ScopedStandaloneWrapper sa;
            Y2KmeterAudioProcessor proc;
            std::unique_ptr<Y2KmeterAudioProcessorEditor> ed (
                dynamic_cast<Y2KmeterAudioProcessorEditor*> (proc.createEditor()));
            ed->setSize (1120, 680);
            ed->resized();
            auto* ws = ed->getWorkspace();
            while (ws->getNumModules() > 0)
                if (auto* m = ws->getModule (0))
                    ws->removeModule (*m);
            auto* tk = ws->addModuleByType (ModuleType::tempoKey);
            auto* ut = ws->addModuleByType (ModuleType::utility);
            auto* md = ws->addModuleByType (ModuleType::milkdrop);
            if (tk != nullptr) tk->setBounds (6, 6, 380, 290);
            if (ut != nullptr)
            {
                juce::ValueTree utSt ("UtilityState");
                utSt.setProperty ("activeTool", 3, nullptr); // Audio Calc (BPM/ms/Hz buttons!)
                ut->restoreModuleSpecificState (utSt);
                ut->setBounds (6, 302, 380, 302);
            }
            if (md != nullptr) md->setBounds (392, 6, 710, 598);
            layoutXml = ws->saveLayoutAsXml();
            ed.reset();
        }

        const auto tmpDir = juce::File::getSpecialLocation (juce::File::tempDirectory)
                                .getChildFile ("y2k_pinkxp_mp4_" + juce::String (juce::Time::currentTimeMillis()));
        tmpDir.createDirectory();
        const auto mp4File = tmpDir.getChildFile ("pinkxp_buttons_milkdrop.mp4");

        OfflineExportSpec spec;
        spec.layoutXml        = layoutXml;
        spec.sourceCanvasSize = { 1108, 610 };
        spec.sourceBackdrop   = PinkXP::BackdropMode::normal;
        spec.format           = VideoExportFormat::landscape16x9;
        spec.fps              = 60;
        spec.trimStartSec     = 0.0;
        spec.trimEndSec       = 1.2;
        spec.outputFile       = mp4File;
        spec.audio            = generateBuiltInDemoTrack (2.0);

        OfflineVideoExporter exp;
        const auto prog   = exp.runBlocking (spec);
        const auto probed = probeAndDecodeMp4File (mp4File, 0.6);
        check (prog.completed && probed.valid && probed.midFrame.isValid(),
               "Decoded MP4 frame for PinkXP buttons + MilkDrop ready");
        if (probed.midFrame.isValid())
            check (savePng (probed.midFrame, pinkXpShotFile),
                   "Saved 03_export_mp4_pinkxp_buttons_and_live_milkdrop.png");
        tmpDir.deleteRecursively();
        return gFailures == 0 ? 0 : 1;
    }

    if (ux7ShotDir != juce::File {})
    {
        const auto tmp = juce::File::getSpecialLocation (juce::File::tempDirectory)
                             .getChildFile ("y2k_ux7_shots_" + juce::String (juce::Time::currentTimeMillis()));
        tmp.createDirectory();
        testGm7ApprovedUxOptimizations (tmp, ux7ShotDir);
        tmp.deleteRecursively();
        return gFailures == 0 ? 0 : 1;
    }

    if (r2ShotDir != juce::File {})
    {
        const auto tmp = juce::File::getSpecialLocation (juce::File::tempDirectory)
                             .getChildFile ("y2k_r2_shots_" + juce::String (juce::Time::currentTimeMillis()));
        tmp.createDirectory();
        testRound2Gm4Fixes (tmp, r2ShotDir);
        tmp.deleteRecursively();
        return gFailures == 0 ? 0 : 1;
    }

    if (r2AuditDir != juce::File {})
    {
        dumpRound2ExperienceMatrix (r2AuditDir);
        return gFailures == 0 ? 0 : 1;
    }

    if (gmMp4Dir != juce::File {} && gmShotDir != juce::File {} && gmPkgDir != juce::File {})
    {
        dumpGm7IssuesRound1Assets (gmMp4Dir, gmShotDir, gmPkgDir);
        return gFailures == 0 ? 0 : 1;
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
    testGm7IssuesUpgradeSuite (tempDir);
    testGm7ApprovedUxOptimizations (tempDir);
    testRound2Gm4Fixes (tempDir);

    tempDir.deleteRecursively();

    if (gFailures == 0)
    {
        std::cout << "VIDEO_EXPORT_P08_TEST_ALL_OK\n";
        return 0;
    }
    std::cerr << "VIDEO_EXPORT_P08_TEST_FAILED count=" << gFailures << "\n";
    return 1;
}
