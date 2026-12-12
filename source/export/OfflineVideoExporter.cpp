#include "source/export/OfflineVideoExporter.h"
#include "source/ui/ModuleStickyBackup.h"

#include "PluginProcessor.h"
#include "source/analysis/AnalyserHub.h"
#include "source/ui/GlDirectModule.h"
#include "source/ui/ModuleWorkspace.h"
#include "source/ui/ShareCardRenderer.h"
#include "source/ui/modules/DynamicsModule.h"
#include "source/ui/modules/FineSplitModules.h"
#include "source/ui/modules/HarmonicRollModule.h"
#include "source/ui/modules/LoudnessModule.h"
#include "source/ui/modules/OscilloscopeModule.h"
#include "source/ui/modules/PhaseModule.h"
#include "source/ui/modules/RecorderModule.h"
#include "source/ui/modules/Spectrogram3DModule.h"
#include "source/ui/modules/SpectrogramModule.h"
#include "source/ui/modules/SpectrumModule.h"
#include "source/ui/modules/StereoFieldModule.h"
#include "source/ui/modules/StereoMapModule.h"
#include "source/ui/modules/SystemMonitorModule.h"
#include "source/ui/modules/TempoKeyModule.h"
#include "source/ui/modules/TrackCardModule.h"
#include "source/ui/modules/UtilityModule.h"
#include "source/ui/modules/VirtuPetModule.h"
#include "source/ui/modules/VisualStageModule.h"
#include "source/ui/modules/WaveformModule.h"
#include "source/ui/modules/WinampModule.h"
#include "source/ui/modules/WovenScopeModule.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#if JUCE_WINDOWS
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #include <windows.h>
 #include <dwmapi.h>
 #pragma comment(lib, "dwmapi.lib")
#endif

namespace y2k::video_export
{
namespace
{

constexpr int kWaveformBins = 160;
constexpr size_t kMaxQueuedFrames = 4;

void computeWaveformPeaks (const juce::AudioBuffer<float>& stereo, std::vector<float>& outPeaks)
{
    outPeaks.assign ((size_t) kWaveformBins, 0.0f);
    const int n = stereo.getNumSamples();
    if (n <= 0 || stereo.getNumChannels() <= 0)
        return;

    const float* ch0 = stereo.getReadPointer (0);
    const float* ch1 = stereo.getNumChannels() > 1 ? stereo.getReadPointer (1) : ch0;

    float maxPeak = 1e-4f;
    for (int b = 0; b < kWaveformBins; ++b)
    {
        const int s0 = static_cast<int> ((static_cast<int64_t> (b) * n) / kWaveformBins);
        const int s1 = static_cast<int> ((static_cast<int64_t> (b + 1) * n) / kWaveformBins);
        const int step = juce::jmax (1, (s1 - s0) / 512);
        float pk = 0.0f;
        for (int i = s0; i < s1; i += step)
        {
            const float a = std::abs (ch0[i]);
            const float c = std::abs (ch1[i]);
            pk = juce::jmax (pk, juce::jmax (a, c));
        }
        outPeaks[(size_t) b] = pk;
        maxPeak = juce::jmax (maxPeak, pk);
    }

    const float inv = 1.0f / maxPeak;
    for (auto& v : outPeaks)
        v = juce::jlimit (0.0f, 1.0f, v * inv);
}

// Offline MilkDrop placeholder panel: keeps exact native Y2K titlebar & 2px frame while
// blitting either real GPU projectM-4 frames (from PluginEditor) or a beat-reactive software fallback.
class OfflineMilkdropPanel final : public ModulePanel
{
public:
    OfflineMilkdropPanel() : ModulePanel (ModuleType::milkdrop)
    {
        setSoftwarePaintTarget (true);
        setPopOutEnabled (false);
    }

    void setRenderedFrame (juce::Image img) noexcept { frameImg_ = std::move (img); }

    void paintContent (juce::Graphics& g, juce::Rectangle<int> contentBounds) override
    {
        if (contentBounds.isEmpty())
            return;
        g.setColour (juce::Colour (0xff0b0612));
        g.fillRect (contentBounds);
        if (frameImg_.isValid())
        {
            g.setImageResamplingQuality (juce::Graphics::mediumResamplingQuality);
            g.drawImage (frameImg_, contentBounds.toFloat(), juce::RectanglePlacement::stretchToFit);
        }
    }

private:
    juce::Image frameImg_;
};

// Beat-reactive software MilkDrop fallback for headless/CLI/CTest runs when no GPU GL context is active.
// Produces vivid, genuinely audio-reactive kaleidoscopic plasma & neon rings (pure SoftwareImageType).
juce::Image renderBeatReactiveMilkdropFallback (const float* pcmL,
                                                const float* pcmR,
                                                int numSamples,
                                                int targetW,
                                                int targetH,
                                                double t)
{
    const int w = juce::jlimit (64, 480, targetW / 2);
    const int h = juce::jlimit (64, 360, targetH / 2);
    juce::Image img (juce::Image::ARGB, w, h, true, juce::SoftwareImageType {});

    float bass = 0.0f, mid = 0.0f, treb = 0.0f;
    if (pcmL != nullptr && numSamples > 4)
    {
        const float* rPtr = (pcmR != nullptr) ? pcmR : pcmL;
        float prev = 0.0f;
        float lowAcc = 0.0f, midAcc = 0.0f, hiAcc = 0.0f;
        float lp = 0.0f;
        const int evalN = juce::jmin (numSamples, 512);
        for (int i = 0; i < evalN; ++i)
        {
            const float x = 0.5f * (pcmL[i] + rPtr[i]);
            lp = lp * 0.92f + x * 0.08f;
            const float diff = x - prev;
            prev = x;
            lowAcc += lp * lp;
            midAcc += (x - lp) * (x - lp);
            hiAcc  += diff * diff;
        }
        bass = juce::jlimit (0.0f, 1.5f, std::sqrt (lowAcc / (float) evalN) * 4.5f);
        mid  = juce::jlimit (0.0f, 1.5f, std::sqrt (midAcc / (float) evalN) * 3.8f);
        treb = juce::jlimit (0.0f, 1.5f, std::sqrt (hiAcc  / (float) evalN) * 5.0f);
    }

    const float cx = (float) w * 0.5f;
    const float cy = (float) h * 0.5f;
    const float invR = 1.0f / juce::jmax (1.0f, std::min (cx, cy));
    const float tf = (float) t;
    const float ringSpeed = 4.2f + bass * 3.0f;
    const float swirlAmt  = 1.4f + mid * 2.2f;

    juce::Image::BitmapData bd (img, juce::Image::BitmapData::writeOnly);
    for (int y = 0; y < h; ++y)
    {
        const float dy = ((float) y - cy) * invR;
        for (int x = 0; x < w; ++x)
        {
            const float dx = ((float) x - cx) * invR;
            const float r  = std::sqrt (dx * dx + dy * dy);
            const float a  = std::atan2 (dy, dx);
            const float foldA = std::abs (std::fmod (a + 3.14159265f + tf * 0.45f, 1.04719755f) - 0.52359878f);

            const float w1 = std::sin (r * (9.0f + bass * 4.0f) - tf * ringSpeed);
            const float w2 = std::cos (foldA * 12.0f + r * swirlAmt - tf * 2.3f);
            const float w3 = std::sin ((dx * std::cos (tf * 0.7f) - dy * std::sin (tf * 0.7f)) * 7.5f + tf * 3.1f);
            const float v  = 0.5f + 0.5f * std::tanh ((w1 * 0.55f + w2 * 0.35f + w3 * 0.25f) * (1.2f + bass * 0.8f));

            const float pulse = std::exp (-std::abs (r - (0.35f + 0.28f * bass)) * 9.0f) * (0.65f + treb * 0.6f);
            const float rr = juce::jlimit (0.0f, 1.0f, 0.14f + 0.86f * v * (0.75f + 0.25f * std::sin (tf + r * 3.0f)) + pulse * 0.6f);
            const float gg = juce::jlimit (0.0f, 1.0f, 0.06f + 0.52f * std::pow (v, 1.8f) + pulse * 0.9f);
            const float bb = juce::jlimit (0.0f, 1.0f, 0.24f + 0.74f * (1.0f - v * 0.45f) * (0.6f + 0.4f * mid) + pulse * 0.8f);

            bd.setPixelColour (x, y, juce::Colour::fromFloatRGBA (rr, gg, bb, 1.0f));
        }
    }
    return img;
}

void fillSolidRectSoftware (juce::Image& img, juce::Rectangle<int> rc, juce::Colour col) noexcept
{
    const auto clipped = rc.getIntersection (img.getBounds());
    if (clipped.isEmpty())
        return;
    juce::Image::BitmapData bd (img, juce::Image::BitmapData::writeOnly);
    for (int y = clipped.getY(); y < clipped.getBottom(); ++y)
        for (int x = clipped.getX(); x < clipped.getRight(); ++x)
            bd.setPixelColour (x, y, col);
}

void drawHardRectSoftware (juce::Image& img, juce::Rectangle<int> rc, int thickness, juce::Colour col) noexcept
{
    if (thickness <= 0 || rc.isEmpty())
        return;
    fillSolidRectSoftware (img, { rc.getX(), rc.getY(), rc.getWidth(), thickness }, col);
    fillSolidRectSoftware (img, { rc.getX(), rc.getBottom() - thickness, rc.getWidth(), thickness }, col);
    fillSolidRectSoftware (img, { rc.getX(), rc.getY(), thickness, rc.getHeight() }, col);
    fillSolidRectSoftware (img, { rc.getRight() - thickness, rc.getY(), thickness, rc.getHeight() }, col);
}

std::unique_ptr<ModulePanel> createOfflineModuleForExport (Y2KmeterAudioProcessor& proc,
                                                           ModuleType type,
                                                           bool isPluginHost,
                                                           const OfflineExportSpec& spec)
{
    if (isRetiredModuleType (type))
    {
        juce::ValueTree seed;
        const auto survivor = resolveRetiredModuleType (type, seed);
        auto panel = createOfflineModuleForExport (proc, survivor, isPluginHost, spec);
        if (panel != nullptr && seed.isValid())
            panel->restoreModuleSpecificState (seed);
        return panel;
    }

    auto configureSoftwareOffline = [] (std::unique_ptr<ModulePanel> panel) -> std::unique_ptr<ModulePanel>
    {
        if (panel == nullptr)
            return nullptr;
        panel->setSoftwarePaintTarget (true);
        panel->setPopOutEnabled (false);
        if (auto* gmod = dynamic_cast<GlDirectModuleBase*> (panel.get()))
            gmod->setGlHostAvailable (false);
        return panel;
    };

    auto& hub = proc.getAnalyserHub();
    switch (type)
    {
        case ModuleType::loudness:       return configureSoftwareOffline (std::make_unique<LoudnessModule> (hub));
        case ModuleType::oscilloscope:   return configureSoftwareOffline (std::make_unique<OscilloscopeModule> (hub));
        case ModuleType::spectrum:       return configureSoftwareOffline (std::make_unique<SpectrumModule> (hub));
        case ModuleType::phase:          return configureSoftwareOffline (std::make_unique<PhaseModule> (hub));
        case ModuleType::dynamics:       return configureSoftwareOffline (std::make_unique<DynamicsModule> (hub));
        case ModuleType::waveform:       return configureSoftwareOffline (std::make_unique<WaveformModule> (hub));
        case ModuleType::wovenScope:     return configureSoftwareOffline (std::make_unique<WovenScopeModule> (hub));
        case ModuleType::harmonicRoll:   return configureSoftwareOffline (std::make_unique<HarmonicRollModule> (hub));
        case ModuleType::visualStage:    return configureSoftwareOffline (std::make_unique<VisualStageModule> (hub));
        case ModuleType::vuMeter:        return configureSoftwareOffline (std::make_unique<VuMeterModule> (hub));
        case ModuleType::spectrogram:    return configureSoftwareOffline (std::make_unique<SpectrogramModule> (hub));
        case ModuleType::spectrogram3d:  return configureSoftwareOffline (std::make_unique<Spectrogram3DModule> (hub));
        case ModuleType::stereoField:    return configureSoftwareOffline (std::make_unique<StereoFieldModule> (hub));
        case ModuleType::stereoMap:      return configureSoftwareOffline (std::make_unique<StereoMapModule> (hub));
        case ModuleType::virtuPet:       return configureSoftwareOffline (std::make_unique<VirtuPetModule>());
        case ModuleType::tempoKey:       return configureSoftwareOffline (std::make_unique<TempoKeyModule> (hub));
        case ModuleType::recorder:       return configureSoftwareOffline (std::make_unique<RecorderModule> (hub));
        case ModuleType::systemMonitor:  return configureSoftwareOffline (std::make_unique<SystemMonitorModule>());
        case ModuleType::utility:        return configureSoftwareOffline (std::make_unique<UtilityModule>());
        case ModuleType::winampPlayer:
        {
            if (isPluginHost)
                return nullptr;
            // ScopedPreviewMode guarantees zero live audio device opening or winamp_profile.settings writes
            WinampModule::ScopedPreviewMode previewGuard;
            auto mod = std::make_unique<WinampModule>();
            if (spec.hasWinampSnapshot)
                mod->applyOfflineExportState (spec.winampSnapshot);
            return configureSoftwareOffline (std::move (mod));
        }
        case ModuleType::milkdrop:
            // Dedicated offline MilkDrop frame panel (driven by live GPU projectM-4 provider or beat-reactive software fallback)
            return std::make_unique<OfflineMilkdropPanel>();
        case ModuleType::trackCard:
        {
            auto mod = std::make_unique<TrackCardModule> (hub, isPluginHost);
            return configureSoftwareOffline (std::move (mod));
        }
        default:
            return nullptr;
    }
}

void drawHardPixelGridMat (juce::Graphics& g,
                           juce::Rectangle<int> area,
                           juce::Colour bg,
                           juce::Colour gridCol,
                           int step)
{
    g.setColour (bg);
    g.fillRect (area);
    g.setColour (gridCol);
    for (int x = area.getX() + step; x < area.getRight(); x += step)
        g.fillRect (x, area.getY(), 1, area.getHeight());
    for (int y = area.getY() + step; y < area.getBottom(); y += step)
        g.fillRect (area.getX(), y, area.getWidth(), 1);
}

void drawCornerTick (juce::Graphics& g, int cx, int cy, int arm, juce::Colour col)
{
    g.setColour (col);
    g.fillRect (cx - arm, cy, arm * 2 + 1, 1);
    g.fillRect (cx, cy - arm, 1, arm * 2 + 1);
}

inline int16_t floatSampleToInt16 (float s) noexcept
{
    if (! std::isfinite (s))
        return 0;
    const float clamped = juce::jlimit (-1.0f, 1.0f, s);
    return static_cast<int16_t> (juce::jlimit (-32768, 32767, juce::roundToInt (clamped * 32767.0f)));
}

} // namespace

// ============================================================================
// Audio Loader (WAV / MP3 / FLAC -> 48000 Hz Stereo PCM)
// ============================================================================
LoadedExportAudio loadAudioFileForExport (const juce::File& file, juce::String& errorOut)
{
    LoadedExportAudio out;
    errorOut.clear();

    if (! file.existsAsFile())
    {
        errorOut = "Audio file does not exist.";
        return out;
    }

    juce::AudioFormatManager fm;
    fm.registerBasicFormats();

    std::unique_ptr<juce::AudioFormatReader> reader (fm.createReaderFor (file));
    if (reader == nullptr)
    {
        errorOut = "Unsupported or unreadable audio file (supported: WAV, MP3, FLAC).";
        return out;
    }

    const double srcRate = reader->sampleRate;
    const int64_t srcLen = reader->lengthInSamples;
    const int srcCh      = (int) reader->numChannels;
    if (srcRate < 8000.0 || srcRate > 384000.0 || srcLen <= 0 || srcCh <= 0)
    {
        errorOut = "Audio file has invalid sample rate, channel count, or zero duration.";
        return out;
    }

    // Cap single export source cleanly to 12 minutes to prevent multi-GB RAM spikes on corrupt headers
    const int64_t maxSrcSamples = static_cast<int64_t> (srcRate * 720.0);
    const bool    truncated     = (srcLen > maxSrcSamples);
    const int64_t readSamples   = juce::jmin (srcLen, maxSrcSamples);

    constexpr int kReadChunk = 16384;
    juce::AudioBuffer<float> chunkBuf (juce::jmax (2, srcCh), kReadChunk);
    const bool needResample  = (std::abs (srcRate - (double) kExportTargetSampleRate) >= 0.5);
    const bool needAntiAlias = (srcRate > 48500.0);

    if (! needResample)
    {
        out.stereoPcm.setSize (2, (int) readSamples, false, true, false);
        int64_t pos = 0;
        while (pos < readSamples)
        {
            const int todo = (int) juce::jmin<int64_t> (kReadChunk, readSamples - pos);
            chunkBuf.clear (0, todo);
            if (! reader->read (&chunkBuf, 0, todo, pos, true, true))
            {
                errorOut = "Failed to decode PCM samples from audio file.";
                return out;
            }
            out.stereoPcm.copyFrom (0, (int) pos, chunkBuf, 0, 0, todo);
            out.stereoPcm.copyFrom (1, (int) pos, chunkBuf, srcCh > 1 ? 1 : 0, 0, todo);
            pos += todo;
        }
    }
    else
    {
        const double speedRatio = srcRate / (double) kExportTargetSampleRate;
        const int dstSamples = juce::jmax (1, static_cast<int> (std::llround ((double) readSamples / speedRatio)));
        out.stereoPcm.setSize (2, dstSamples, false, true, false);

        // 8th-order Butterworth anti-aliasing low-pass (~20.5 kHz) when downsampling from >48 kHz
        // (eliminates ultrasonic foldback aliasing to < -40 dB at 38 kHz while keeping 20Hz-19kHz flat)
        static constexpr double kButterworth8Q[4] = {
            0.5097955791041592,
            0.6013448869350453,
            0.8999762231364156,
            2.5629154477415061
        };
        juce::IIRFilter aaFilter[2][4];
        if (needAntiAlias)
        {
            const double cutoffHz = juce::jmin (20500.0, srcRate * 0.45);
            for (int ch = 0; ch < 2; ++ch)
            {
                for (int st = 0; st < 4; ++st)
                {
                    aaFilter[ch][st].setCoefficients (
                        juce::IIRCoefficients::makeLowPass (srcRate, cutoffHz, kButterworth8Q[st]));
                    aaFilter[ch][st].reset();
                }
            }
        }

        juce::LagrangeInterpolator interp[2];
        interp[0].reset();
        interp[1].reset();

        std::vector<float> inRing[2];
        inRing[0].reserve ((size_t) kReadChunk * 2u);
        inRing[1].reserve ((size_t) kReadChunk * 2u);

        int64_t srcPos = 0;
        int     dstPos = 0;
        int     avail  = 0;

        while (dstPos < dstSamples)
        {
            if (srcPos < readSamples && avail < kReadChunk)
            {
                const int toRead = (int) juce::jmin<int64_t> (kReadChunk, readSamples - srcPos);
                chunkBuf.clear (0, toRead);
                if (! reader->read (&chunkBuf, 0, toRead, srcPos, true, true))
                {
                    errorOut = "Failed to decode PCM samples from audio file.";
                    return out;
                }

                const float* src0 = chunkBuf.getReadPointer (0);
                const float* src1 = chunkBuf.getReadPointer (srcCh > 1 ? 1 : 0);
                const int prevAvail = avail;
                inRing[0].resize ((size_t) (prevAvail + toRead));
                inRing[1].resize ((size_t) (prevAvail + toRead));
                std::memcpy (inRing[0].data() + prevAvail, src0, (size_t) toRead * sizeof (float));
                std::memcpy (inRing[1].data() + prevAvail, src1, (size_t) toRead * sizeof (float));

                if (needAntiAlias)
                {
                    for (int ch = 0; ch < 2; ++ch)
                        for (int st = 0; st < 4; ++st)
                            aaFilter[ch][st].processSamples (inRing[ch].data() + prevAvail, toRead);
                }

                avail  += toRead;
                srcPos += toRead;
            }

            const bool atEof = (srcPos >= readSamples);
            int outCount = 0;
            if (! atEof)
            {
                const int usableIn = juce::jmax (0, avail - 64);
                outCount = juce::jmin (dstSamples - dstPos,
                                       static_cast<int> (std::floor ((double) usableIn / speedRatio)));
                if (outCount <= 0)
                    continue;
            }
            else
            {
                outCount = dstSamples - dstPos;
                if (outCount <= 0)
                    break;
            }

            const int usedL = interp[0].process (speedRatio, inRing[0].data(),
                                                 out.stereoPcm.getWritePointer (0) + dstPos,
                                                 outCount, avail, 0);
            const int usedR = interp[1].process (speedRatio, inRing[1].data(),
                                                 out.stereoPcm.getWritePointer (1) + dstPos,
                                                 outCount, avail, 0);
            const int used = juce::jlimit (0, avail, juce::jmax (usedL, usedR));
            const int rem  = avail - used;
            if (rem > 0 && used > 0)
            {
                std::memmove (inRing[0].data(), inRing[0].data() + used, (size_t) rem * sizeof (float));
                std::memmove (inRing[1].data(), inRing[1].data() + used, (size_t) rem * sizeof (float));
            }
            avail = rem;
            inRing[0].resize ((size_t) avail);
            inRing[1].resize ((size_t) avail);
            dstPos += outCount;
        }
    }

    out.displayName               = file.getFileName();
    out.sourceFile                = file;
    out.isBuiltInDemo             = false;
    out.wasTruncatedToMaxDuration = truncated;
    out.sampleRate                = kExportTargetSampleRate;
    out.originalRate              = juce::roundToInt (srcRate);
    out.originalChannels          = srcCh;
    out.numSamples                = out.stereoPcm.getNumSamples();
    out.durationSeconds           = (double) out.numSamples / (double) kExportTargetSampleRate;
    computeWaveformPeaks (out.stereoPcm, out.waveformPeaks);
    return out;
}

// ============================================================================
// Built-In 1-Click Musical Demo Track (128 BPM Electronic Y2K Breakbeat)
// ============================================================================
LoadedExportAudio generateBuiltInDemoTrack (double durationSeconds)
{
    const double dur = juce::jlimit (0.5, 60.0, durationSeconds);
    const int sr = kExportTargetSampleRate;
    const int n  = juce::jmax (1, static_cast<int> (std::llround (dur * (double) sr)));

    LoadedExportAudio out;
    out.displayName      = "Y2K_Demo_Breakbeat_128BPM.wav";
    out.isBuiltInDemo    = true;
    out.sampleRate       = sr;
    out.originalRate     = sr;
    out.originalChannels = 2;
    out.numSamples       = n;
    out.durationSeconds  = (double) n / (double) sr;
    out.stereoPcm.setSize (2, n, false, true, false);

    float* L = out.stereoPcm.getWritePointer (0);
    float* R = out.stereoPcm.getWritePointer (1);

    constexpr double bpm      = 128.0;
    constexpr double beatSec  = 60.0 / bpm;
    constexpr double step16   = beatSec * 0.25;
    constexpr double twoPi    = juce::MathConstants<double>::twoPi;

    // 4-bar chord roots (F#m -> D -> A -> E) in Hz
    static constexpr double kBassHz[4]   = { 92.50, 73.42, 110.00, 82.41 };
    static constexpr double kChordHz[4][3] = {
        { 185.00, 220.00, 277.18 }, // F#m
        { 146.83, 185.00, 220.00 }, // D
        { 220.00, 277.18, 329.63 }, // A
        { 164.81, 207.65, 246.94 }  // E
    };
    static constexpr double kArpHz[8] = {
        369.99, 440.00, 554.37, 659.25, 739.99, 880.00, 1108.73, 1318.51
    };

    uint32_t rng = 0x2001BEEFu;
    auto nextNoise = [&rng]() -> float
    {
        rng = rng * 1664525u + 1013904223u;
        return (static_cast<float> ((rng >> 8) & 0xFFFFu) / 32767.5f) - 1.0f;
    };

    double kickPhase = 0.0;
    double bassPhase = 0.0;
    double arpPhase  = 0.0;
    double cPhase[3] = { 0.0, 0.0, 0.0 };
    double cDet[3]   = { 0.0, 0.0, 0.0 };

    for (int i = 0; i < n; ++i)
    {
        const double t        = (double) i / (double) sr;
        const int    stepIdx  = static_cast<int> (std::floor (t / step16));
        const double stepT    = t - (double) stepIdx * step16;
        const int    stepInBar = stepIdx & 15;
        const int    barIdx   = (stepIdx / 16) & 3;

        // 1) Punchy 808 Kick on breakbeat steps 0, 6, 8, 14
        float kick = 0.0f;
        const bool isKickStep = (stepInBar == 0 || stepInBar == 6 || stepInBar == 8 || stepInBar == 14);
        if (isKickStep)
        {
            const double env = std::exp (-stepT * 14.0);
            const double fKick = 46.0 + 130.0 * std::exp (-stepT * 38.0);
            kickPhase += twoPi * fKick / (double) sr;
            kick = static_cast<float> (std::sin (kickPhase) * env * 0.56);
        }
        else if (stepT < 0.002)
        {
            kickPhase = 0.0;
        }

        // 2) Crisp Snare on steps 4 and 12
        float snareL = 0.0f, snareR = 0.0f;
        if (stepInBar == 4 || stepInBar == 12)
        {
            const double bodyEnv  = std::exp (-stepT * 24.0);
            const double noiseEnv = std::exp (-stepT * 18.0);
            const float body = static_cast<float> (std::sin (twoPi * 210.0 * stepT) * bodyEnv * 0.24);
            const float nz1 = nextNoise() * static_cast<float> (noiseEnv * 0.26);
            const float nz2 = nextNoise() * static_cast<float> (noiseEnv * 0.26);
            snareL = body + nz1;
            snareR = body + nz2;
        }

        // 3) 16th-note Hi-Hats (alternating stereo width)
        const double hatDecay = ((stepInBar & 1) == 1) ? 45.0 : 80.0;
        const float hatAmp = static_cast<float> (std::exp (-stepT * hatDecay) * (((stepInBar & 1) == 1) ? 0.14 : 0.08));
        const float hat = (nextNoise() - 0.5f * nextNoise()) * hatAmp;
        const float hatPan = ((stepInBar & 1) == 1) ? 0.72f : 0.28f;

        // 4) Driving sub/saw bass
        const double bassHz = kBassHz[barIdx];
        bassPhase += bassHz / (double) sr;
        if (bassPhase >= 1.0) bassPhase -= 1.0;
        const double bassEnv = 0.55 + 0.45 * std::exp (-stepT * 9.0);
        const float bassSaw = static_cast<float> ((2.0 * bassPhase - 1.0) * 0.16 + std::sin (twoPi * bassPhase) * 0.22);
        const float bass = bassSaw * static_cast<float> (bassEnv);

        // 5) Wide stereo detuned synth chords
        float chordL = 0.0f, chordR = 0.0f;
        const double chordPulse = 0.45 + 0.55 * std::sin (twoPi * t * (bpm / 60.0) * 0.5);
        for (int c = 0; c < 3; ++c)
        {
            const double f0 = kChordHz[barIdx][c];
            cPhase[c] += twoPi * f0 / (double) sr;
            cDet[c]   += twoPi * (f0 * 1.006) / (double) sr;
            const float vL = static_cast<float> (std::sin (cPhase[c]) + 0.35 * std::sin (2.0 * cPhase[c]));
            const float vR = static_cast<float> (std::sin (cDet[c])   + 0.35 * std::sin (2.0 * cDet[c]));
            chordL += vL * 0.065f;
            chordR += vR * 0.065f;
        }
        chordL *= static_cast<float> (chordPulse);
        chordR *= static_cast<float> (chordPulse);

        // 6) Sparkling Y2K arpeggio across 370Hz..1320Hz + harmonics
        const double arpHz = kArpHz[stepIdx & 7];
        arpPhase += twoPi * arpHz / (double) sr;
        const double arpEnv = std::exp (-stepT * 16.0);
        const float arpSig = static_cast<float> ((std::sin (arpPhase) + 0.4 * std::sin (2.0 * arpPhase) + 0.2 * std::sin (3.0 * arpPhase)) * arpEnv * 0.14);
        const float arpPan = 0.5f + 0.42f * std::sin ((float) (t * 2.1));

        // Gentle fade-in (10ms) and fade-out (40ms) to avoid clicks
        float edgeGain = 1.0f;
        if (t < 0.01)
            edgeGain = static_cast<float> (t / 0.01);
        else if (dur - t < 0.04)
            edgeGain = static_cast<float> (juce::jmax (0.0, (dur - t) / 0.04));

        const float mixL = (kick + bass + snareL + chordL + hat * (1.0f - hatPan) + arpSig * (1.0f - arpPan)) * edgeGain;
        const float mixR = (kick + bass + snareR + chordR + hat * hatPan          + arpSig * arpPan)          * edgeGain;

        L[i] = std::tanh (mixL * 1.15f) * 0.88f;
        R[i] = std::tanh (mixR * 1.15f) * 0.88f;
    }

    computeWaveformPeaks (out.stereoPcm, out.waveformPeaks);
    return out;
}

void clampTrimRange (double totalDurationSec, double& trimStartSec, double& trimEndSec) noexcept
{
    if (totalDurationSec <= 0.0)
    {
        trimStartSec = 0.0;
        trimEndSec   = 0.0;
        return;
    }
    trimStartSec = juce::jlimit (0.0, totalDurationSec, trimStartSec);
    trimEndSec   = juce::jlimit (0.0, totalDurationSec, trimEndSec);
    if (trimEndSec <= trimStartSec + 0.1)
    {
        trimEndSec = juce::jmin (totalDurationSec, trimStartSec + juce::jmin (totalDurationSec, 1.0));
        if (trimEndSec <= trimStartSec + 0.05)
            trimStartSec = juce::jmax (0.0, trimEndSec - juce::jmin (totalDurationSec, 1.0));
    }
}

juce::String makeDefaultExportVideoFilename (juce::Time now)
{
    return "Y2Kmeter_BeatMV_" + now.formatted ("%Y%m%d_%H%M%S") + ".mp4";
}

// ============================================================================
// OfflineVideoExporter Implementation
// ============================================================================
OfflineVideoExporter::OfflineVideoExporter() = default;

OfflineVideoExporter::~OfflineVideoExporter()
{
    cancel();
}

bool OfflineVideoExporter::initializeOfflineWorkspace (const OfflineExportSpec& spec, juce::String& errorOut)
{
    // Offline export workspaces must NEVER register as sticky Primary or touch user's module_sticky_backup.settings
    y2k::ui::ModuleStickyBackup::ScopedSuppress stickySuppress;

    // Item 1 P0 fix: clean up any leftover offline workspace objects ONLY — NEVER invoke/clear
    // the NEW spec_.onMilkdropExportFinished before Frame 0 is even rendered!
    teardownOfflineWorkspace (false);

    offlineProc_ = std::make_unique<Y2KmeterAudioProcessor>();
    offlineProc_->prepareToPlay ((double) kExportTargetSampleRate, 512);
    offlineProc_->getAnalyserHub().setExternalFrameClock (true);

    offlineWorkspace_ = std::make_unique<ModuleWorkspace>();
    // Bug 4: Attach PinkXPLookAndFeel immediately so EVERY button/combo/slider in TempoKey, Utility, Recorder, etc.
    // renders in authentic Y2K PinkXP styling instead of default JUCE LookAndFeel_V4!
    offlineWorkspace_->setLookAndFeel (&getPinkXPLookAndFeel());
    offlineWorkspace_->setChromeVisible (false);
    Y2KmeterAudioProcessor* procPtr = offlineProc_.get();
    const bool pluginHost = spec.isPluginHost;
    offlineWorkspace_->setModuleFactory ([procPtr, pluginHost, &spec] (ModuleType t) -> std::unique_ptr<ModulePanel>
    {
        return createOfflineModuleForExport (*procPtr, t, pluginHost, spec);
    });

    const int srcW = juce::jlimit (320, 2560, spec.sourceCanvasSize.x > 0 ? spec.sourceCanvasSize.x : 1108);
    const int srcH = juce::jlimit (240, 2560, spec.sourceCanvasSize.y > 0 ? spec.sourceCanvasSize.y : 610);
    srcW_ = srcW;
    srcH_ = srcH;
    // Attach to an offscreen, non-interactive, DWM-cloaked temporary desktop peer so JUCE
    // isShowing() == true for every module (Spectrum / Oscilloscope / AnalyserHub listeners)
    // with ZERO visible flash, ZERO taskbar icon, ZERO Direct2D, and ZERO OpenGL contention!
    offlineWorkspace_->setBounds (-24000, -24000, srcW, srcH);
    offlineWorkspace_->addToDesktop (juce::ComponentPeer::windowIsTemporary
                                     | juce::ComponentPeer::windowIgnoresMouseClicks);
   #if JUCE_WINDOWS
    if (auto* peer = offlineWorkspace_->getPeer())
    {
        if (peer->getAvailableRenderingEngines().size() > 1)
            peer->setCurrentRenderingEngine (0);
        if (auto* hwnd = reinterpret_cast<HWND> (peer->getNativeHandle()))
        {
            constexpr DWORD kDwmwaCloak = 13;
            const BOOL cloak = TRUE;
            DwmSetWindowAttribute (hwnd, kDwmwaCloak, &cloak, sizeof (cloak));
        }
    }
   #endif
    offlineWorkspace_->setVisible (true);
    offlineWorkspace_->resized();

    bool loadedLayout = false;
    if (spec.layoutXml.isNotEmpty())
        loadedLayout = offlineWorkspace_->loadLayoutFromXml (spec.layoutXml, true);

    if (! loadedLayout || offlineWorkspace_->getNumModules() == 0)
    {
        // Graceful fallback showcase if user layout had zero dockable modules
        auto* sp = offlineWorkspace_->addModuleByType (ModuleType::spectrum);
        auto* os = offlineWorkspace_->addModuleByType (ModuleType::oscilloscope);
        auto* ld = offlineWorkspace_->addModuleByType (ModuleType::loudness);
        const int pad = 6;
        const int gap = 6;
        const int topH = (srcH - pad * 2 - gap) * 52 / 100;
        if (sp != nullptr) sp->setBounds (pad, pad, srcW - pad * 2, topH);
        const int botY = pad + topH + gap;
        const int botH = srcH - botY - pad;
        const int osW  = (srcW - pad * 2 - gap) * 62 / 100;
        if (os != nullptr) os->setBounds (pad, botY, osW, botH);
        if (ld != nullptr) ld->setBounds (pad + osW + gap, botY, srcW - pad * 2 - osW - gap, botH);
    }

    // Composite any visible floating modules (e.g. always-floating Winamp, detached MilkDrop / meters)
    // directly into the offline workspace at their canvas-mapped bounds (on top of docked tiles!)
    for (const auto& fm : spec.floatingModules)
    {
        auto panel = createOfflineModuleForExport (*offlineProc_, fm.type, spec.isPluginHost, spec);
        if (panel == nullptr)
            continue;
        if (fm.type != ModuleType::winampPlayer && fm.moduleState.isValid())
            panel->restoreModuleSpecificState (fm.moduleState);
        else if (fm.type == ModuleType::winampPlayer && ! spec.hasWinampSnapshot && fm.moduleState.isValid())
        {
            WinampModule::ScopedPreviewMode previewGuard;
            panel->restoreModuleSpecificState (fm.moduleState);
        }

        const int fw = juce::jlimit (48, srcW, fm.boundsInCanvas.getWidth()  > 0 ? fm.boundsInCanvas.getWidth()  : panel->getWidth());
        const int fh = juce::jlimit (32, srcH, fm.boundsInCanvas.getHeight() > 0 ? fm.boundsInCanvas.getHeight() : panel->getHeight());
        const int fx = juce::jlimit (0, juce::jmax (0, srcW - fw), fm.boundsInCanvas.getX());
        const int fy = juce::jlimit (0, juce::jmax (0, srcH - fh), fm.boundsInCanvas.getY());
        panel->setBounds (fx, fy, fw, fh);
        auto* raw = panel.get();
        offlineWorkspace_->addModule (std::move (panel), /*autoPosition*/ false);
        if (raw != nullptr)
        {
            raw->setBounds (fx, fy, fw, fh);
            raw->toFront (false);
        }
    }

    // Ensure every cloned module inherits PinkXPLookAndFeel, paints cleanly on pure SoftwareImageType,
    // and index Winamp / MilkDrop panels
    offlineWinampPanels_.clear();
    offlineMilkdropPanels_.clear();
    for (int i = 0; i < offlineWorkspace_->getNumModules(); ++i)
    {
        if (auto* m = offlineWorkspace_->getModule (i))
        {
            m->setLookAndFeel (&getPinkXPLookAndFeel());
            m->setSoftwarePaintTarget (true);
            if (auto* gmod = dynamic_cast<GlDirectModuleBase*> (m))
                gmod->setGlHostAvailable (false);
            if (auto* wa = dynamic_cast<WinampModule*> (m))
                offlineWinampPanels_.push_back (wa);
            else if (m->getModuleType() == ModuleType::milkdrop)
                offlineMilkdropPanels_.push_back (m);
        }
    }
    offlineWorkspace_->sendLookAndFeelChange();

    // Compute exact aspect-preserving framing onto target resolution (NEVER stretches or squishes!)
    const double srcAspect = (double) srcW / (double) juce::jmax (1, srcH);
    const double dstAspect = (double) outW_ / (double) juce::jmax (1, outH_);
    const double aspectDiff = std::abs (srcAspect - dstAspect) / juce::jmax (0.01, dstAspect);

    const bool isGreenScreen = (spec.sourceBackdrop == PinkXP::BackdropMode::greenScreen);
    const bool isLightTheme  = (PinkXP::face.getPerceivedBrightness() >= 0.45f);
    usedLightMat_            = isLightTheme;
    isGreenScreenMat_        = isGreenScreen;
    bezelInnerCol_           = PinkXP::sel;
    bezelOuterCol_           = PinkXP::dark;

    const bool fullBleedFit  = (aspectDiff <= 0.14);
    drawFrameBezel_          = (! fullBleedFit && ! isGreenScreen);

    // Scale margins, bezel & mat grid proportionally across 1080p / 2K / 4K so framing matches identically
    const double resScale = static_cast<double> (juce::jmin (outW_, outH_)) / 1080.0;
    const int bezelPx = juce::jmax (4, juce::roundToInt (4.0 * resScale));
    const int marginX = fullBleedFit ? 0 : juce::roundToInt (((outW_ >= 1400) ? 44.0 : 28.0) * resScale);
    const int marginY = fullBleedFit ? 0 : juce::roundToInt (((outH_ >= 1400) ? 48.0 : 36.0) * resScale);
    const int availW  = juce::jmax (64, outW_ - marginX * 2 - (drawFrameBezel_ ? bezelPx * 2 : 0));
    const int availH  = juce::jmax (64, outH_ - marginY * 2 - (drawFrameBezel_ ? bezelPx * 2 : 0));

    const float scaleX = (float) availW / (float) srcW;
    const float scaleY = (float) availH / (float) srcH;
    canvasDrawScale_   = juce::jmin (scaleX, scaleY);

    const int drawW = juce::jmax (64, juce::roundToInt ((float) srcW * canvasDrawScale_));
    const int drawH = juce::jmax (64, juce::roundToInt ((float) srcH * canvasDrawScale_));
    canvasDrawRc_   = juce::Rectangle<int> (0, 0, outW_, outH_).withSizeKeepingCentre (drawW, drawH);
    bezelFrameRc_   = canvasDrawRc_.expanded (bezelPx);

    // Pre-bake static showcase mat ONCE per export (pure SoftwareImageType, zero gradients)
    staticBackdrop_ = juce::Image (juce::Image::ARGB, outW_, outH_, true, juce::SoftwareImageType {});
    {
        juce::Graphics bg (staticBackdrop_);
        if (isGreenScreen)
        {
            // Preserve exact #00FF00 chroma green across the full frame for downstream keying!
            bg.fillAll (juce::Colour (0xff00ff00));
        }
        else
        {
            const int matGridStep  = juce::jmax (16, juce::roundToInt (32.0 * resScale));
            const int wellGridStep = juce::jmax (12, juce::roundToInt (24.0 * resScale));
            const juce::Colour matBg = isLightTheme
                                           ? PinkXP::content.interpolatedWith (juce::Colour (0xfff6f4f8), 0.40f)
                                           : PinkXP::desktop.interpolatedWith (juce::Colour (0xff0b0810), 0.78f);
            const juce::Colour matGrid = isLightTheme
                                             ? PinkXP::dark.withAlpha (0.10f)
                                             : PinkXP::sel.withAlpha (0.13f);
            drawHardPixelGridMat (bg, { 0, 0, outW_, outH_ }, matBg, matGrid, matGridStep);

            if (drawFrameBezel_)
            {
                const int outerPad = juce::jmax (10, juce::roundToInt (10.0 * resScale));
                const int outerStroke = juce::jmax (2, juce::roundToInt (2.0 * resScale));
                const int tickOff  = juce::jmax (22, juce::roundToInt (22.0 * resScale));
                const int tickArm  = juce::jmax (6,  juce::roundToInt (6.0 * resScale));
                const int shadOff  = juce::jmax (8,  juce::roundToInt (8.0 * resScale));

                // Crisp outer Y2K frame around the showcase mat (hard edges, 0px corner radius)
                bg.setColour (isLightTheme ? PinkXP::dark.withAlpha (0.35f) : PinkXP::sel.withAlpha (0.40f));
                bg.drawRect (juce::Rectangle<int> (0, 0, outW_, outH_).reduced (outerPad), outerStroke);

                const juce::Colour crossCol = isLightTheme ? PinkXP::dark.withAlpha (0.50f) : PinkXP::sel.withAlpha (0.55f);
                drawCornerTick (bg, tickOff, tickOff, tickArm, crossCol);
                drawCornerTick (bg, outW_ - tickOff, tickOff, tickArm, crossCol);
                drawCornerTick (bg, tickOff, outH_ - tickOff, tickArm, crossCol);
                drawCornerTick (bg, outW_ - tickOff, outH_ - tickOff, tickArm, crossCol);

                // Hard pixel offset shadow behind the framed live workspace (0px blur!)
                bg.setColour (isLightTheme ? PinkXP::dark.withAlpha (0.85f) : juce::Colour (0xff050308));
                bg.fillRect (bezelFrameRc_.translated (shadOff, shadOff));

                // Clean opaque well behind workspace (handles Transparent mode with zero black-alpha corruption!)
                const juce::Colour wellBg   = isLightTheme ? PinkXP::content : juce::Colour (0xff0f0a14);
                const juce::Colour wellGrid = isLightTheme ? PinkXP::dark.withAlpha (0.08f) : PinkXP::sel.withAlpha (0.14f);
                drawHardPixelGridMat (bg, canvasDrawRc_, wellBg, wellGrid, wellGridStep);
            }
            else
            {
                // Full-bleed opaque backing inside canvas area (handles Transparent backdrop cleanly)
                const juce::Colour wellBg   = isLightTheme ? PinkXP::content : juce::Colour (0xff0f0a14);
                const juce::Colour wellGrid = isLightTheme ? PinkXP::dark.withAlpha (0.08f) : PinkXP::sel.withAlpha (0.12f);
                drawHardPixelGridMat (bg, canvasDrawRc_, wellBg, wellGrid, wellGridStep);
            }
        }
    }

    scratchAudioBuf_.setSize (2, 512, false, true, false);
    errorOut.clear();
    return true;
}

void OfflineVideoExporter::teardownOfflineWorkspace (bool invokeExportFinishedCallback)
{
    if (mdAsyncPending_ && spec_.milkdropAsyncProvider.cancelPending)
        spec_.milkdropAsyncProvider.cancelPending();
    mdAsyncPending_ = false;
    offlineWinampPanels_.clear();
    offlineMilkdropPanels_.clear();
    if (offlineWorkspace_ != nullptr)
    {
        // Bug 4 L&F lifetime hygiene: clear LookAndFeel on every module & workspace BEFORE destruction
        for (int i = 0; i < offlineWorkspace_->getNumModules(); ++i)
            if (auto* m = offlineWorkspace_->getModule (i))
                m->setLookAndFeel (nullptr);
        offlineWorkspace_->setLookAndFeel (nullptr);
        offlineWorkspace_->setVisible (false);
        offlineWorkspace_->removeFromDesktop();
    }
    offlineWorkspace_.reset();
    offlineProc_.reset();
    staticBackdrop_ = {};
    if (invokeExportFinishedCallback)
    {
        spec_.onMilkdropExportStarted = nullptr;
        if (auto cb = std::move (spec_.onMilkdropExportFinished))
        {
            spec_.onMilkdropExportFinished = nullptr;
            cb();
        }
    }
}

juce::Image OfflineVideoExporter::renderSinglePreviewFrame (const OfflineExportSpec& spec, int maxPreviewEdge)
{
    OfflineExportSpec previewSpec = spec;
    // Strictly read-only idle preview: NEVER touch live MilkDrop export session or callbacks!
    previewSpec.milkdropAsyncProvider    = {};
    previewSpec.milkdropFrameProvider    = {};
    previewSpec.onMilkdropExportStarted  = nullptr;
    previewSpec.onMilkdropExportFinished = nullptr;
    previewSpec.onPreviewFrame           = nullptr;

    y2k::ui::ModuleStickyBackup::ScopedSuppress stickySuppress;
    OfflineVideoExporter probe;
    probe.spec_ = previewSpec;
    // For instant (<10ms) idle UI preview thumbnails (<=640px), cap preview rasterization at 1080p aspect-exact dims
    // while real video exports ALWAYS rasterize natively at full 1080p / 2K / 4K!
    const auto res = getFormatResolution (previewSpec.format, VideoExportResolution::p1080);
    probe.outW_ = res.x;
    probe.outH_ = res.y;

    juce::String err;
    if (! probe.initializeOfflineWorkspace (previewSpec, err) || probe.offlineWorkspace_ == nullptr)
    {
        probe.teardownOfflineWorkspace (false);
        return {};
    }

    // Feed a short vivid audio snippet so meters, spectrum, oscilloscope, loudness & Winamp EQ are alive
    // P0 hotfix: cache the 0.6s fallback demo track ONCE so idle preview refreshes never re-synthesize PCM!
    static const LoadedExportAudio kCachedPreviewDemo = generateBuiltInDemoTrack (0.6);
    const LoadedExportAudio* audioSrc = previewSpec.audio.isValid() ? &previewSpec.audio : &kCachedPreviewDemo;

    const int64_t startSample = previewSpec.audio.isValid()
        ? juce::jlimit<int64_t> (0, juce::jmax<int64_t> (0, audioSrc->numSamples - 512),
                                 static_cast<int64_t> (std::llround (juce::jmax (0.0, previewSpec.trimStartSec) * (double) kExportTargetSampleRate)))
        : 0;

    std::vector<float> lastL (512, 0.0f), lastR (512, 0.0f);
    if (probe.offlineProc_ != nullptr && audioSrc->isValid())
    {
        const float* srcL = audioSrc->stereoPcm.getReadPointer (0);
        const float* srcR = audioSrc->stereoPcm.getReadPointer (1);
        constexpr int kWarmBlocks = 14;
        for (int b = 0; b < kWarmBlocks; ++b)
        {
            probe.scratchAudioBuf_.setSize (2, 512, false, false, true);
            float* dstL = probe.scratchAudioBuf_.getWritePointer (0);
            float* dstR = probe.scratchAudioBuf_.getWritePointer (1);
            for (int i = 0; i < 512; ++i)
            {
                const int64_t idx = startSample + (int64_t) b * 512 + i;
                const float sl = (idx >= 0 && idx < audioSrc->numSamples) ? srcL[idx] : 0.0f;
                const float sr = (idx >= 0 && idx < audioSrc->numSamples) ? srcR[idx] : 0.0f;
                dstL[i] = sl;
                dstR[i] = sr;
                if (b + 1 == kWarmBlocks)
                {
                    lastL[(size_t) i] = sl;
                    lastR[(size_t) i] = sr;
                }
            }
            probe.offlineProc_->processBlock (probe.scratchAudioBuf_, probe.emptyMidi_);
            const double t = static_cast<double> ((b + 1) * 512) / static_cast<double> (kExportTargetSampleRate);
            probe.offlineProc_->getAnalyserHub().dispatchFrameNow (t);
            for (auto* wa : probe.offlineWinampPanels_)
                if (wa != nullptr)
                    wa->stepOfflineExportFrame (512.0 / (double) kExportTargetSampleRate, dstL, dstR, 512, t);
        }
    }

    for (auto* mdBase : probe.offlineMilkdropPanels_)
    {
        if (auto* md = dynamic_cast<OfflineMilkdropPanel*> (mdBase))
        {
            const auto cb = md->getContentBounds();
            const int mw  = juce::jmax (64, cb.getWidth());
            const int mh  = juce::jmax (64, cb.getHeight());
            if (previewSpec.liveMilkdropSnapshot.isValid())
                md->setRenderedFrame (previewSpec.liveMilkdropSnapshot);
            else
                md->setRenderedFrame (renderBeatReactiveMilkdropFallback (lastL.data(), lastR.data(), 512, mw, mh, 0.42));
        }
    }

    juce::Image srcCanvas;
    probe.renderSourceCanvasFrameInto (srcCanvas);

    juce::Image fullFrame (juce::Image::ARGB, probe.outW_, probe.outH_, true, juce::SoftwareImageType {});
    probe.compositeSourceOntoOutputFrame (srcCanvas, fullFrame);

    const int maxEdge = juce::jlimit (120, 1280, maxPreviewEdge);
    int pw = probe.outW_;
    int ph = probe.outH_;
    if (pw >= ph && pw > maxEdge)
    {
        ph = juce::jmax (64, juce::roundToInt ((double) maxEdge * (double) probe.outH_ / (double) probe.outW_));
        pw = maxEdge;
    }
    else if (ph > pw && ph > maxEdge)
    {
        pw = juce::jmax (64, juce::roundToInt ((double) maxEdge * (double) probe.outW_ / (double) probe.outH_));
        ph = maxEdge;
    }

    juce::Image previewImg (juce::Image::ARGB, pw, ph, true, juce::SoftwareImageType {});
    y2k::sharecard::blitImageSoftwareCrisp (previewImg, previewImg.getBounds(), fullFrame, false, false);

    probe.teardownOfflineWorkspace (false);
    return previewImg;
}

bool OfflineVideoExporter::verifyOfflineLookAndFeelForTest (const OfflineExportSpec& spec,
                                                            int& outCheckedControls,
                                                            int& outPinkXpControls)
{
    outCheckedControls = 0;
    outPinkXpControls  = 0;

    y2k::ui::ModuleStickyBackup::ScopedSuppress stickySuppress;
    OfflineVideoExporter probe;
    probe.spec_ = spec;
    const auto res = getFormatResolution (spec.format, spec.resolution);
    probe.outW_ = res.x;
    probe.outH_ = res.y;
    juce::String err;
    if (! probe.initializeOfflineWorkspace (spec, err) || probe.offlineWorkspace_ == nullptr)
        return false;

    std::function<void (juce::Component*)> walk = [&] (juce::Component* comp)
    {
        if (comp == nullptr) return;
        if (dynamic_cast<juce::Button*> (comp) != nullptr
            || dynamic_cast<juce::ComboBox*> (comp) != nullptr
            || dynamic_cast<juce::Slider*> (comp) != nullptr)
        {
            ++outCheckedControls;
            if (dynamic_cast<PinkXPLookAndFeel*> (&comp->getLookAndFeel()) != nullptr)
                ++outPinkXpControls;
        }
        for (int i = 0; i < comp->getNumChildComponents(); ++i)
            walk (comp->getChildComponent (i));
    };
    walk (probe.offlineWorkspace_.get());
    probe.teardownOfflineWorkspace (false);
    return (outCheckedControls > 0 && outCheckedControls == outPinkXpControls);
}

namespace
{
    std::atomic<int> gPendingInputOverrideForTest { -1 };
}

void OfflineVideoExporter::setPendingInputOverrideForTest (int mode) noexcept
{
    gPendingInputOverrideForTest.store (mode, std::memory_order_release);
}

bool OfflineVideoExporter::hasPendingOsUserInput() noexcept
{
    const int ov = gPendingInputOverrideForTest.load (std::memory_order_acquire);
    if (ov >= 0)
        return (ov != 0);
   #if JUCE_WINDOWS
    // Check ONLY HIWORD (currently queued unread messages) for clicks/keys — NEVER QS_MOUSEMOVE!
    return (HIWORD (::GetQueueStatus (QS_MOUSEBUTTON | QS_KEY)) != 0);
   #else
    return false;
   #endif
}

bool OfflineVideoExporter::start (const OfflineExportSpec& spec)
{
    cancel();
    teardownOfflineWorkspace (false);

    spec_ = spec;
    const auto res = getFormatResolution (spec_.format, spec_.resolution);
    outW_ = res.x;
    outH_ = res.y;
    spec_.fps = sanitizeExportFpsForResolution (spec_.fps, spec_.resolution);

    if (! spec_.audio.isValid())
    {
        std::lock_guard<std::mutex> lk (errorMutex_);
        lastError_ = "No valid audio loaded for export.";
        workerFailed_.store (true, std::memory_order_release);
        teardownOfflineWorkspace (true);
        return false;
    }

    clampTrimRange (spec_.audio.durationSeconds, spec_.trimStartSec, spec_.trimEndSec);
    trimStartSample_ = juce::jlimit<int64_t> (0, spec_.audio.numSamples,
                                              static_cast<int64_t> (std::llround (spec_.trimStartSec * (double) kExportTargetSampleRate)));
    trimEndSample_   = juce::jlimit<int64_t> (trimStartSample_, spec_.audio.numSamples,
                                              static_cast<int64_t> (std::llround (spec_.trimEndSec * (double) kExportTargetSampleRate)));

    const double clipDurSec = static_cast<double> (trimEndSample_ - trimStartSample_) / (double) kExportTargetSampleRate;
    totalFrames_            = juce::jmax (1, static_cast<int> (std::llround (clipDurSec * (double) spec_.fps)));
    producedFrames_         = 0;
    simTimeSec_             = 0.0;
    simTimeOffsetSec_       = 0.0;
    consecutiveInputYields_ = 0;
    mdAsyncPending_         = false;
    mdPendingSinceMs_       = 0.0;
    startWallSec_           = juce::Time::getMillisecondCounterHiRes() * 0.001;

    cancelRequested_.store (false, std::memory_order_release);
    workerFailed_.store (false, std::memory_order_release);
    finalizing_.store (false, std::memory_order_release);
    completed_.store (false, std::memory_order_release);
    cancelled_.store (false, std::memory_order_release);
    encodedFrames_.store (0, std::memory_order_release);
    usedHwEncoder_.store (false, std::memory_order_release);
    encoderWorkerThreadId_ = {};
    producerFinished_      = false;
    pendingQueue_.clear();
    {
        std::lock_guard<std::mutex> lk (errorMutex_);
        lastError_.clear();
    }

    juce::String initErr;
    if (! initializeOfflineWorkspace (spec_, initErr))
    {
        std::lock_guard<std::mutex> lk (errorMutex_);
        lastError_ = initErr.isNotEmpty() ? initErr : "Failed to initialize offline render workspace.";
        workerFailed_.store (true, std::memory_order_release);
        teardownOfflineWorkspace (true);
        return false;
    }

    // Prepare stepped trim pre-roll warmup (stepped incrementally in pumpInteractiveSlice so start() never stalls UI!)
    prepareTrimPreRollWarmup();

    pendingEncCfg_ = {};
    pendingEncCfg_.outputFile      = spec_.outputFile;
    pendingEncCfg_.width           = outW_;
    pendingEncCfg_.height          = outH_;
    pendingEncCfg_.fps             = spec_.fps;
    pendingEncCfg_.sampleRate      = kExportTargetSampleRate;
    pendingEncCfg_.numChannels     = 2;
    pendingEncCfg_.videoBitrateBps = recommendedVideoBitrateBps (spec_.resolution, spec_.fps);
    pendingEncCfg_.audioBitrateBps = 192000u;

    {
        std::lock_guard<std::mutex> lk (openMutex_);
        openReady_     = false;
        openSucceeded_ = false;
    }

    // Spawn dedicated MTA worker thread that owns the ENTIRE COM / Media Foundation lifecycle
    // (CoInitializeEx(COINIT_MULTITHREADED) -> open -> WriteSample -> finish/abort -> CoUninitialize).
    encoderThread_ = std::thread ([this]() { encoderWorkerLoop(); });

    bool openedOk = false;
    {
        std::unique_lock<std::mutex> lk (openMutex_);
        openCv_.wait (lk, [this]() { return openReady_; });
        openedOk = openSucceeded_;
    }

    if (! openedOk)
    {
        if (encoderThread_.joinable())
            encoderThread_.join();
        teardownOfflineWorkspace (true);
        workerFailed_.store (true, std::memory_order_release);
        return false;
    }

    if (spec_.onMilkdropExportStarted)
        spec_.onMilkdropExportStarted();

    running_.store (true, std::memory_order_release);
    return true;
}

void OfflineVideoExporter::prepareTrimPreRollWarmup()
{
    simTimeOffsetSec_ = 0.0;
    warmStartSample_  = 0;
    warmTotalSamples_ = 0;
    warmTotalFrames_  = 0;
    warmFramesDone_   = 0;
    if (trimStartSample_ <= 0 || offlineProc_ == nullptr || ! spec_.audio.isValid())
        return;

    warmStartSample_  = juce::jmax<int64_t> (0, trimStartSample_ - (int64_t) kExportTargetSampleRate);
    warmTotalSamples_ = trimStartSample_ - warmStartSample_;
    if (warmTotalSamples_ <= 0)
        return;

    warmTotalFrames_ = juce::jmax (1, static_cast<int> (std::llround (
        ((double) warmTotalSamples_ / (double) kExportTargetSampleRate) * (double) spec_.fps)));
}

bool OfflineVideoExporter::stepTrimPreRollWarmup (int maxSteps)
{
    if (warmFramesDone_ >= warmTotalFrames_ || offlineProc_ == nullptr || ! spec_.audio.isValid())
        return true;

    const float* srcL = spec_.audio.stereoPcm.getReadPointer (0);
    const float* srcR = spec_.audio.stereoPcm.getReadPointer (1);
    const int limit = (maxSteps <= 0) ? warmTotalFrames_ : juce::jmin (warmTotalFrames_, warmFramesDone_ + maxSteps);

    for (int wf = warmFramesDone_; wf < limit; ++wf)
    {
        const int64_t w0 = (static_cast<int64_t> (wf) * warmTotalSamples_) / warmTotalFrames_;
        const int64_t w1 = (static_cast<int64_t> (wf + 1) * warmTotalSamples_) / warmTotalFrames_;
        const int wCount = static_cast<int> (juce::jmax<int64_t> (0, w1 - w0));

        int offset = 0;
        while (offset < wCount)
        {
            const int chunk = juce::jmin (512, wCount - offset);
            scratchAudioBuf_.setSize (2, chunk, false, false, true);
            float* dstL = scratchAudioBuf_.getWritePointer (0);
            float* dstR = scratchAudioBuf_.getWritePointer (1);
            for (int i = 0; i < chunk; ++i)
            {
                const int64_t srcPos = warmStartSample_ + w0 + offset + i;
                dstL[i] = (srcPos >= 0 && srcPos < spec_.audio.numSamples) ? srcL[srcPos] : 0.0f;
                dstR[i] = (srcPos >= 0 && srcPos < spec_.audio.numSamples) ? srcR[srcPos] : 0.0f;
            }
            offlineProc_->processBlock (scratchAudioBuf_, emptyMidi_);
            offset += chunk;
        }

        const double wt = static_cast<double> (wf + 1) / static_cast<double> (spec_.fps);
        offlineProc_->getAnalyserHub().dispatchFrameNow (wt);
    }

    warmFramesDone_ = limit;
    if (warmFramesDone_ >= warmTotalFrames_)
    {
        simTimeOffsetSec_ = static_cast<double> (warmTotalFrames_) / static_cast<double> (spec_.fps);
        return true;
    }
    return false;
}

void OfflineVideoExporter::renderSourceCanvasFrameInto (juce::Image& dst)
{
    // Upgrade 3 (P0 Video Quality): Rasterize offlineWorkspace_ DIRECTLY at exact target pixel resolution
    // (canvasDrawRc_ -> up to native 3840x2160 4K!) via AffineTransform::scale — ZERO bilinear upscale blur!
    const int dstW = juce::jmax (64, canvasDrawRc_.getWidth());
    const int dstH = juce::jmax (64, canvasDrawRc_.getHeight());
    dst = juce::Image (juce::Image::ARGB, dstW, dstH, true, juce::SoftwareImageType {});
    juce::Graphics g (dst);
    const float sx = static_cast<float> (dstW) / static_cast<float> (juce::jmax (1, srcW_));
    const float sy = static_cast<float> (dstH) / static_cast<float> (juce::jmax (1, srcH_));
    g.addTransform (juce::AffineTransform::scale (sx, sy));
    offlineWorkspace_->paintEntireComponent (g, true);
}

void OfflineVideoExporter::compositeSourceOntoOutputFrame (const juce::Image& srcCanvas, juce::Image& outFullFrame) const
{
    if (! outFullFrame.isValid() || outFullFrame.getWidth() != outW_ || outFullFrame.getHeight() != outH_)
        outFullFrame = juce::Image (juce::Image::ARGB, outW_, outH_, true, juce::SoftwareImageType {});

    // Pure CPU memcpy of pre-baked static showcase mat (zero JUCE Graphics lock on worker thread!)
    if (staticBackdrop_.isValid() && staticBackdrop_.getWidth() == outW_ && staticBackdrop_.getHeight() == outH_)
    {
        const juce::Image::BitmapData srcBd (staticBackdrop_, juce::Image::BitmapData::readOnly);
        juce::Image::BitmapData dstBd (outFullFrame, juce::Image::BitmapData::writeOnly);
        const size_t rowBytes = (size_t) outW_ * (size_t) dstBd.pixelStride;
        for (int y = 0; y < outH_; ++y)
            std::memcpy (dstBd.getLinePointer (y), srcBd.getLinePointer (y), rowBytes);
    }

    const bool alphaBlend = (spec_.sourceBackdrop == PinkXP::BackdropMode::transparent
                             || spec_.sourceBackdrop == PinkXP::BackdropMode::transparentClickThrough);

    // Exact 1:1 direct pixel fast path when srcCanvas is already rasterized natively at canvasDrawRc_ (zero interpolation blur!)
    if (srcCanvas.isValid()
        && srcCanvas.getWidth()  == canvasDrawRc_.getWidth()
        && srcCanvas.getHeight() == canvasDrawRc_.getHeight()
        && outFullFrame.getBounds().contains (canvasDrawRc_))
    {
        const juce::Image::BitmapData srcBd (srcCanvas, juce::Image::BitmapData::readOnly);
        juce::Image::BitmapData dstBd (outFullFrame, juce::Image::BitmapData::writeOnly);
        const int cw = canvasDrawRc_.getWidth();
        const int ch = canvasDrawRc_.getHeight();
        const int ox = canvasDrawRc_.getX();
        const int oy = canvasDrawRc_.getY();

        if (! alphaBlend && ! isGreenScreenMat_ && srcBd.pixelFormat == dstBd.pixelFormat)
        {
            const size_t rowBytes = static_cast<size_t> (cw) * static_cast<size_t> (dstBd.pixelStride);
            for (int y = 0; y < ch; ++y)
                std::memcpy (dstBd.getPixelPointer (ox, oy + y), srcBd.getLinePointer (y), rowBytes);
        }
        else
        {
            for (int y = 0; y < ch; ++y)
            {
                for (int x = 0; x < cw; ++x)
                {
                    const auto sc = srcBd.getPixelColour (x, y);
                    if (isGreenScreenMat_ && sc.getGreen() >= 245 && sc.getRed() <= 12 && sc.getBlue() <= 12)
                        continue;
                    if (! alphaBlend || sc.getAlpha() == 255)
                    {
                        dstBd.setPixelColour (ox + x, oy + y, sc.withAlpha ((uint8_t) 255));
                    }
                    else if (sc.getAlpha() > 0)
                    {
                        const auto dc = dstBd.getPixelColour (ox + x, oy + y);
                        const uint32_t a   = sc.getAlpha();
                        const uint32_t inv = 255u - a;
                        const uint8_t r = (uint8_t) ((sc.getRed()   * a + dc.getRed()   * inv + 127u) / 255u);
                        const uint8_t g = (uint8_t) ((sc.getGreen() * a + dc.getGreen() * inv + 127u) / 255u);
                        const uint8_t b = (uint8_t) ((sc.getBlue()  * a + dc.getBlue()  * inv + 127u) / 255u);
                        dstBd.setPixelColour (ox + x, oy + y, juce::Colour::fromRGB (r, g, b));
                    }
                }
            }
        }
    }
    else
    {
        y2k::sharecard::blitImageSoftwareCrisp (outFullFrame, canvasDrawRc_, srcCanvas, alphaBlend, isGreenScreenMat_);
    }

    if (drawFrameBezel_)
    {
        const int strokeW = juce::jmax (2, juce::roundToInt (2.0 * (static_cast<double> (juce::jmin (outW_, outH_)) / 1080.0)));
        drawHardRectSoftware (outFullFrame, bezelFrameRc_.reduced (strokeW), strokeW, bezelInnerCol_);
        drawHardRectSoftware (outFullFrame, bezelFrameRc_, strokeW, bezelOuterCol_);
    }
}

void OfflineVideoExporter::prepareFrameDspAndWinamp (int fIdx, PendingFrameContext& ctx)
{
    const int64_t relStart = frameStartSample (fIdx, kExportTargetSampleRate, spec_.fps);
    const int64_t relEnd   = frameStartSample (fIdx + 1, kExportTargetSampleRate, spec_.fps);
    const int frameSamps   = static_cast<int> (juce::jmax<int64_t> (0, relEnd - relStart));

    const float* srcL = spec_.audio.stereoPcm.getReadPointer (0);
    const float* srcR = spec_.audio.stereoPcm.getReadPointer (1);

    ctx.frameIndex       = fIdx;
    ctx.audioStartSample = relStart;
    ctx.frameSamps       = frameSamps;
    ctx.pcm16Stereo.assign ((size_t) frameSamps * 2u, 0);
    ctx.frameL.assign ((size_t) frameSamps, 0.0f);
    ctx.frameR.assign ((size_t) frameSamps, 0.0f);
    ctx.pcmInterleaved.clear();
    if (! offlineMilkdropPanels_.empty())
        ctx.pcmInterleaved.assign ((size_t) frameSamps * 2u, 0.0f);

    int offset = 0;
    while (offset < frameSamps)
    {
        const int chunk = juce::jmin (512, frameSamps - offset);
        scratchAudioBuf_.setSize (2, chunk, false, false, true);
        float* dstL = scratchAudioBuf_.getWritePointer (0);
        float* dstR = scratchAudioBuf_.getWritePointer (1);

        for (int i = 0; i < chunk; ++i)
        {
            const int64_t srcPos = trimStartSample_ + relStart + offset + i;
            const float sl = (srcPos >= 0 && srcPos < trimEndSample_) ? srcL[srcPos] : 0.0f;
            const float sr = (srcPos >= 0 && srcPos < trimEndSample_) ? srcR[srcPos] : 0.0f;
            dstL[i] = sl;
            dstR[i] = sr;
            ctx.frameL[(size_t) (offset + i)] = sl;
            ctx.frameR[(size_t) (offset + i)] = sr;
            const size_t outIdx = static_cast<size_t> (offset + i) * 2u;
            ctx.pcm16Stereo[outIdx + 0] = floatSampleToInt16 (sl);
            ctx.pcm16Stereo[outIdx + 1] = floatSampleToInt16 (sr);
            if (! ctx.pcmInterleaved.empty())
            {
                ctx.pcmInterleaved[outIdx + 0] = sl;
                ctx.pcmInterleaved[outIdx + 1] = sr;
            }
        }

        offlineProc_->processBlock (scratchAudioBuf_, emptyMidi_);
        offset += chunk;
    }

    const double dtSec      = 1.0 / static_cast<double> (spec_.fps);
    const double elapsedSec = static_cast<double> (fIdx) * dtSec;
    simTimeSec_ = simTimeOffsetSec_ + static_cast<double> (fIdx + 1) * dtSec;
    ctx.simTimeSec = simTimeSec_;
    offlineProc_->getAnalyserHub().dispatchFrameNow (simTimeSec_);

    for (auto* wa : offlineWinampPanels_)
        if (wa != nullptr)
            wa->stepOfflineExportFrame (dtSec, ctx.frameL.data(), ctx.frameR.data(), frameSamps, elapsedSec);

    ctx.mdWidth  = 0;
    ctx.mdHeight = 0;
    for (auto* mdBase : offlineMilkdropPanels_)
    {
        if (auto* md = dynamic_cast<OfflineMilkdropPanel*> (mdBase))
        {
            const auto cb = md->getContentBounds();
            const int scaledW = juce::jlimit (64, 3840, juce::roundToInt ((float) juce::jmax (64, cb.getWidth())  * canvasDrawScale_));
            const int scaledH = juce::jlimit (64, 2160, juce::roundToInt ((float) juce::jmax (64, cb.getHeight()) * canvasDrawScale_));
            ctx.mdWidth  = juce::jmax (ctx.mdWidth,  scaledW);
            ctx.mdHeight = juce::jmax (ctx.mdHeight, scaledH);
        }
    }
}

void OfflineVideoExporter::finishAndEnqueueFrame (PendingFrameContext& ctx, const juce::Image& milkdropImg)
{
    for (auto* mdBase : offlineMilkdropPanels_)
    {
        if (auto* md = dynamic_cast<OfflineMilkdropPanel*> (mdBase))
        {
            const auto cb = md->getContentBounds();
            const int mw  = juce::jlimit (64, 1920, juce::roundToInt ((float) juce::jmax (64, cb.getWidth())  * canvasDrawScale_));
            const int mh  = juce::jlimit (64, 1080, juce::roundToInt ((float) juce::jmax (64, cb.getHeight()) * canvasDrawScale_));
            if (milkdropImg.isValid())
                md->setRenderedFrame (milkdropImg);
            else
                md->setRenderedFrame (renderBeatReactiveMilkdropFallback (
                    ctx.frameL.data(), ctx.frameR.data(), ctx.frameSamps, mw, mh, ctx.simTimeSec));
        }
    }

    QueuedFrame qf;
    qf.frameIndex       = ctx.frameIndex;
    qf.audioStartSample = ctx.audioStartSample;
    qf.pcm16Stereo      = std::move (ctx.pcm16Stereo);
    renderSourceCanvasFrameInto (qf.srcCanvasFrame);

    {
        std::unique_lock<std::mutex> lk (queueMutex_);
        queueCv_.wait (lk, [this]()
        {
            return pendingQueue_.size() < kMaxQueuedFrames
                || cancelRequested_.load (std::memory_order_acquire)
                || workerFailed_.load (std::memory_order_acquire);
        });
        if (! cancelRequested_.load (std::memory_order_acquire) && ! workerFailed_.load (std::memory_order_acquire))
            pendingQueue_.push_back (std::move (qf));
    }
    queueCv_.notify_all();
    ++producedFrames_;
}

void OfflineVideoExporter::renderNextFrameAndEnqueue()
{
    // Finish any remaining trim pre-roll warmup before frame 0 (blocking path)
    stepTrimPreRollWarmup (0);

    PendingFrameContext ctx;
    prepareFrameDspAndWinamp (producedFrames_, ctx);

    juce::Image mdImg;
    if (! offlineMilkdropPanels_.empty())
    {
        if (spec_.milkdropAsyncProvider.isValid() && ctx.mdWidth > 0 && ctx.mdHeight > 0)
        {
            MilkdropFrameRequest req;
            req.pcmInterleaved = ctx.pcmInterleaved.data();
            req.numFrames      = ctx.frameSamps;
            req.width          = ctx.mdWidth;
            req.height         = ctx.mdHeight;
            req.exportFps      = spec_.fps;
            req.simTimeSec     = ctx.simTimeSec;
            if (spec_.milkdropAsyncProvider.submit (req))
            {
                const double tStart = juce::Time::getMillisecondCounterHiRes();
                while (! cancelRequested_.load (std::memory_order_acquire))
                {
                    const auto res = spec_.milkdropAsyncProvider.poll (mdImg);
                    if (res == MilkdropPollResult::ready || res == MilkdropPollResult::unavailable)
                        break;
                    if (juce::Time::getMillisecondCounterHiRes() - tStart >= 2000.0)
                    {
                        if (spec_.milkdropAsyncProvider.cancelPending)
                            spec_.milkdropAsyncProvider.cancelPending();
                        break;
                    }
                    juce::Thread::sleep (1);
                }
            }
        }
        else if (spec_.milkdropFrameProvider && ctx.mdWidth > 0 && ctx.mdHeight > 0)
        {
            mdImg = spec_.milkdropFrameProvider (ctx.pcmInterleaved.data(), ctx.frameSamps,
                                                 ctx.mdWidth, ctx.mdHeight, ctx.simTimeSec);
        }
    }

    finishAndEnqueueFrame (ctx, mdImg);
}

bool OfflineVideoExporter::pumpInteractiveSlice (double /*maxWallMs*/)
{
    if (! running_.load (std::memory_order_acquire))
        return false;

    if (cancelRequested_.load (std::memory_order_acquire)
        || workerFailed_.load (std::memory_order_acquire))
    {
        stopAndJoinWorker (true);
        return false;
    }

    // Issue 7 + Round 2 Challenge 1: Input-first yielding on real clicks/keys (HIWORD only, never QS_MOUSEMOVE)
    // with a bounded consecutive yield cap (<= 3) so continuous input can never starve export indefinitely!
    if (hasPendingOsUserInput() && consecutiveInputYields_ < kMaxConsecutiveInputYields)
    {
        ++consecutiveInputYields_;
        lastInteractivePaintMs_ = 0.0;
        return true;
    }
    consecutiveInputYields_ = 0;

    // Step trim pre-roll incrementally (<= 8 DSP frames per slice -> < 2ms, zero UI freeze on start!)
    if (warmFramesDone_ < warmTotalFrames_)
    {
        const double t0 = juce::Time::getMillisecondCounterHiRes();
        stepTrimPreRollWarmup (8);
        lastInteractivePaintMs_ = juce::jmax (0.0, juce::Time::getMillisecondCounterHiRes() - t0);
        return true;
    }

    if (producedFrames_ < totalFrames_)
    {
        // Do not stall UI thread if encoder queue is currently full; yield cleanly
        {
            std::lock_guard<std::mutex> lk (queueMutex_);
            if (pendingQueue_.size() >= kMaxQueuedFrames)
            {
                lastInteractivePaintMs_ = 0.0;
                return true;
            }
        }

        const double t0 = juce::Time::getMillisecondCounterHiRes();

        // Strictly non-blocking async GPU MilkDrop pipeline (ZERO blocking executeOnGLThread on UI thread!)
        if (! offlineMilkdropPanels_.empty() && spec_.milkdropAsyncProvider.isValid())
        {
            if (! mdAsyncPending_)
            {
                prepareFrameDspAndWinamp (producedFrames_, pendingFrameCtx_);
                MilkdropFrameRequest req;
                req.pcmInterleaved = pendingFrameCtx_.pcmInterleaved.data();
                req.numFrames      = pendingFrameCtx_.frameSamps;
                req.width          = pendingFrameCtx_.mdWidth;
                req.height         = pendingFrameCtx_.mdHeight;
                req.exportFps      = spec_.fps;
                req.simTimeSec     = pendingFrameCtx_.simTimeSec;

                if (req.width > 0 && req.height > 0 && spec_.milkdropAsyncProvider.submit (req))
                {
                    mdAsyncPending_   = true;
                    mdPendingSinceMs_ = t0;
                    // Check once non-blockingly in case provider completed immediately, otherwise return immediately
                    juce::Image fastImg;
                    const auto fastRes = spec_.milkdropAsyncProvider.poll (fastImg);
                    if (fastRes == MilkdropPollResult::pending)
                    {
                        lastInteractivePaintMs_ = juce::jmax (0.0, juce::Time::getMillisecondCounterHiRes() - t0);
                        return true;
                    }
                    mdAsyncPending_ = false;
                    finishAndEnqueueFrame (pendingFrameCtx_, fastRes == MilkdropPollResult::ready ? fastImg : juce::Image {});
                    lastInteractivePaintMs_ = juce::jmax (0.0, juce::Time::getMillisecondCounterHiRes() - t0);
                    return true;
                }
                else
                {
                    // Async GPU provider unavailable -> clean software fallback
                    finishAndEnqueueFrame (pendingFrameCtx_, {});
                    lastInteractivePaintMs_ = juce::jmax (0.0, juce::Time::getMillisecondCounterHiRes() - t0);
                    return true;
                }
            }
            else
            {
                juce::Image polledImg;
                const auto res = spec_.milkdropAsyncProvider.poll (polledImg);
                if (res == MilkdropPollResult::pending)
                {
                    if ((t0 - mdPendingSinceMs_) < 2000.0)
                    {
                        lastInteractivePaintMs_ = 0.0;
                        return true;
                    }
                    // Bounded fallback timeout prevents stall if GL context paused/minimised
                    if (spec_.milkdropAsyncProvider.cancelPending)
                        spec_.milkdropAsyncProvider.cancelPending();
                    mdAsyncPending_ = false;
                    finishAndEnqueueFrame (pendingFrameCtx_, {});
                    lastInteractivePaintMs_ = juce::jmax (0.0, juce::Time::getMillisecondCounterHiRes() - t0);
                    return true;
                }
                mdAsyncPending_ = false;
                finishAndEnqueueFrame (pendingFrameCtx_, res == MilkdropPollResult::ready ? polledImg : juce::Image {});
                lastInteractivePaintMs_ = juce::jmax (0.0, juce::Time::getMillisecondCounterHiRes() - t0);
                return true;
            }
        }

        // Paint STRICTLY AT MOST 1 lightweight source-canvas frame per timer tick
        renderNextFrameAndEnqueue();
        lastInteractivePaintMs_ = juce::jmax (0.0, juce::Time::getMillisecondCounterHiRes() - t0);
        return true;
    }

    // All frames produced -> signal EOF to worker once, wait non-blockingly until worker finalizes
    {
        std::lock_guard<std::mutex> lk (queueMutex_);
        if (! producerFinished_)
        {
            producerFinished_ = true;
            queueCv_.notify_all();
        }
    }

    if (completed_.load (std::memory_order_acquire)
        || workerFailed_.load (std::memory_order_acquire)
        || cancelRequested_.load (std::memory_order_acquire))
    {
        stopAndJoinWorker (workerFailed_.load (std::memory_order_acquire)
                           || cancelRequested_.load (std::memory_order_acquire));
        return false;
    }

    lastInteractivePaintMs_ = 0.0;
    return true;
}

void OfflineVideoExporter::encoderWorkerLoop()
{
    encoderWorkerThreadId_ = std::this_thread::get_id();

    if (! encoder_.open (pendingEncCfg_))
    {
        {
            std::lock_guard<std::mutex> lk (errorMutex_);
            lastError_ = encoder_.getLastError();
        }
        {
            std::lock_guard<std::mutex> lk (openMutex_);
            openSucceeded_ = false;
            openReady_     = true;
        }
        openCv_.notify_all();
        return;
    }

    usedHwEncoder_.store (encoder_.usedHardwareEncoder(), std::memory_order_release);
    {
        std::lock_guard<std::mutex> lk (openMutex_);
        openSucceeded_ = true;
        openReady_     = true;
    }
    openCv_.notify_all();

    std::vector<uint8_t> nv12Buf;
    juce::Image fullFrame (juce::Image::ARGB, outW_, outH_, true, juce::SoftwareImageType {});
    double lastPreviewEmitMs = 0.0;
    bool ok = true;

    for (;;)
    {
        QueuedFrame item;
        {
            std::unique_lock<std::mutex> lk (queueMutex_);
            queueCv_.wait (lk, [this]()
            {
                return ! pendingQueue_.empty()
                    || producerFinished_
                    || cancelRequested_.load (std::memory_order_acquire);
            });

            if (cancelRequested_.load (std::memory_order_acquire))
            {
                ok = false;
                break;
            }

            if (pendingQueue_.empty())
            {
                if (producerFinished_)
                    break;
                continue;
            }

            item = std::move (pendingQueue_.front());
            pendingQueue_.pop_front();
        }
        queueCv_.notify_all();

        // Off-UI-thread 1080p scaling, showcase matting & hard bezel compositing
        compositeSourceOntoOutputFrame (item.srcCanvasFrame, fullFrame);

        // Item 2: Stream throttled (~13fps) pure-CPU preview frames to ExportVideoDialog during export
        // (runs on encoder worker thread — zero UI stall, zero encoding slowdown)
        if (spec_.onPreviewFrame)
        {
            const double nowMs = juce::Time::getMillisecondCounterHiRes();
            const bool isBoundaryFrame = (item.frameIndex == 0 || (item.frameIndex + 1) >= totalFrames_);
            if (isBoundaryFrame || (nowMs - lastPreviewEmitMs) >= 75.0)
            {
                lastPreviewEmitMs = nowMs;
                const int maxEdge = juce::jlimit (120, 960, spec_.previewMaxEdge);
                int pw = outW_;
                int ph = outH_;
                if (pw >= ph && pw > maxEdge)
                {
                    ph = juce::jmax (64, juce::roundToInt ((double) maxEdge * (double) outH_ / (double) outW_));
                    pw = maxEdge;
                }
                else if (ph > pw && ph > maxEdge)
                {
                    pw = juce::jmax (64, juce::roundToInt ((double) maxEdge * (double) outW_ / (double) outH_));
                    ph = maxEdge;
                }
                juce::Image prevImg (juce::Image::ARGB, pw, ph, true, juce::SoftwareImageType {});
                y2k::sharecard::blitImageSoftwareCrisp (prevImg, prevImg.getBounds(), fullFrame, false, false);
                const double curSec = static_cast<double> (item.frameIndex + 1) / static_cast<double> (juce::jmax (1, spec_.fps));
                spec_.onPreviewFrame (std::move (prevImg), static_cast<int> (item.frameIndex + 1), totalFrames_, curSec);
            }
        }

        if (! convertSoftwareImageToNv12Bt709 (fullFrame, nv12Buf))
        {
            std::lock_guard<std::mutex> lk (errorMutex_);
            lastError_ = "BT.709 RGB -> NV12 conversion failed.";
            workerFailed_.store (true, std::memory_order_release);
            ok = false;
            break;
        }

        if (! encoder_.writeVideoFrameNv12 (nv12Buf.data(), nv12Buf.size(), item.frameIndex))
        {
            std::lock_guard<std::mutex> lk (errorMutex_);
            lastError_ = encoder_.getLastError();
            workerFailed_.store (true, std::memory_order_release);
            ok = false;
            break;
        }

        const int audioFrames = static_cast<int> (item.pcm16Stereo.size() / 2u);
        if (audioFrames > 0)
        {
            if (! encoder_.writeAudioSamplesInt16 (item.pcm16Stereo.data(), audioFrames, item.audioStartSample))
            {
                std::lock_guard<std::mutex> lk (errorMutex_);
                lastError_ = encoder_.getLastError();
                workerFailed_.store (true, std::memory_order_release);
                ok = false;
                break;
            }
        }

        encodedFrames_.store ((int) (item.frameIndex + 1), std::memory_order_release);
    }

    if (ok && ! cancelRequested_.load (std::memory_order_acquire) && ! workerFailed_.load (std::memory_order_acquire))
    {
        finalizing_.store (true, std::memory_order_release);
        const bool finOk = encoder_.finish();
        finalizing_.store (false, std::memory_order_release);
        if (finOk)
        {
            completed_.store (true, std::memory_order_release);
        }
        else
        {
            std::lock_guard<std::mutex> lk (errorMutex_);
            lastError_ = encoder_.getLastError();
            workerFailed_.store (true, std::memory_order_release);
            encoder_.abort();
        }
    }
    else
    {
        finalizing_.store (false, std::memory_order_release);
        encoder_.abort();
    }
}

void OfflineVideoExporter::stopAndJoinWorker (bool abortEncoder)
{
    if (abortEncoder)
        cancelRequested_.store (true, std::memory_order_release);

    {
        std::lock_guard<std::mutex> lk (queueMutex_);
        producerFinished_ = true;
    }
    queueCv_.notify_all();

    // encoderThread_ owns open/write/finish/abort exclusively on ONE MTA COM apartment.
    if (encoderThread_.joinable())
        encoderThread_.join();

    {
        std::lock_guard<std::mutex> lk (queueMutex_);
        pendingQueue_.clear();
    }

    teardownOfflineWorkspace (true);
    finalizing_.store (false, std::memory_order_release);
    running_.store (false, std::memory_order_release);
}

void OfflineVideoExporter::cancel()
{
    const bool wasRunning = running_.load (std::memory_order_acquire);
    cancelRequested_.store (true, std::memory_order_release);
    stopAndJoinWorker (true);
    if (wasRunning && ! completed_.load (std::memory_order_acquire))
        cancelled_.store (true, std::memory_order_release);
}

OfflineExportProgress OfflineVideoExporter::runBlocking (const OfflineExportSpec& spec,
                                                         std::function<void (const OfflineExportProgress&)> onProgress)
{
    if (! start (spec))
        return getProgress();

    while (producedFrames_ < totalFrames_)
    {
        if (cancelRequested_.load (std::memory_order_acquire) || workerFailed_.load (std::memory_order_acquire))
            break;

        renderNextFrameAndEnqueue();
        if (onProgress)
            onProgress (getProgress());
    }

    {
        std::lock_guard<std::mutex> lk (queueMutex_);
        producerFinished_ = true;
    }
    queueCv_.notify_all();

    stopAndJoinWorker (cancelRequested_.load (std::memory_order_acquire) || workerFailed_.load (std::memory_order_acquire));

    const auto finalProg = getProgress();
    if (onProgress)
        onProgress (finalProg);
    return finalProg;
}

OfflineExportProgress OfflineVideoExporter::getProgress() const
{
    OfflineExportProgress p;
    p.running             = running_.load (std::memory_order_acquire);
    p.finalizing          = finalizing_.load (std::memory_order_acquire);
    p.completed           = completed_.load (std::memory_order_acquire);
    p.cancelled           = cancelled_.load (std::memory_order_acquire);
    p.failed              = workerFailed_.load (std::memory_order_acquire);
    p.totalFrames         = totalFrames_;
    // Honest progress: driven strictly by frames actually encoded (never ahead-of-encoder producedFrames_)
    p.currentFrame        = juce::jmin (totalFrames_, encodedFrames_.load (std::memory_order_acquire));
    if (p.completed)
    {
        p.fraction = 1.0;
    }
    else if (totalFrames_ > 0)
    {
        const double rawFrac = static_cast<double> (p.currentFrame) / static_cast<double> (totalFrames_);
        p.fraction = p.running ? juce::jmin (0.99, juce::jmax (0.0, rawFrac))
                               : juce::jlimit (0.0, 1.0, rawFrac);
    }
    p.outputFile          = spec_.outputFile;
    p.usedHardwareEncoder = usedHwEncoder_.load (std::memory_order_acquire);

    if (p.running && ! p.finalizing && p.currentFrame > 2 && p.currentFrame < totalFrames_)
    {
        const double elapsed = juce::jmax (0.01, juce::Time::getMillisecondCounterHiRes() * 0.001 - startWallSec_);
        const double rate    = (double) p.currentFrame / elapsed;
        p.etaSeconds         = (rate > 0.01) ? ((double) (totalFrames_ - p.currentFrame) / rate) : 0.0;
    }

    {
        std::lock_guard<std::mutex> lk (errorMutex_);
        p.errorMessage = lastError_;
    }
    return p;
}

bool OfflineVideoExporter::isRunning() const noexcept
{
    return running_.load (std::memory_order_acquire);
}

} // namespace y2k::video_export
