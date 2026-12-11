#include "source/export/OfflineVideoExporter.h"

#include "PluginProcessor.h"
#include "source/analysis/AnalyserHub.h"
#include "source/ui/GlDirectModule.h"
#include "source/ui/ModuleWorkspace.h"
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

std::unique_ptr<ModulePanel> createOfflineModuleForExport (Y2KmeterAudioProcessor& proc,
                                                           ModuleType type,
                                                           bool isPluginHost)
{
    if (isRetiredModuleType (type))
    {
        juce::ValueTree seed;
        const auto survivor = resolveRetiredModuleType (type, seed);
        auto panel = createOfflineModuleForExport (proc, survivor, isPluginHost);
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
            // ScopedPreviewMode guarantees zero live audio device opening or interference with live Winamp
            WinampModule::ScopedPreviewMode previewGuard;
            return configureSoftwareOffline (std::make_unique<WinampModule>());
        }
        case ModuleType::trackCard:
        {
            auto mod = std::make_unique<TrackCardModule> (hub, isPluginHost);
            return configureSoftwareOffline (std::move (mod));
        }
        case ModuleType::milkdrop:
            // libprojectM is global single-instance on live GL context; never disrupt live MilkDrop
            return nullptr;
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
    teardownOfflineWorkspace();

    offlineProc_ = std::make_unique<Y2KmeterAudioProcessor>();
    offlineProc_->prepareToPlay ((double) kExportTargetSampleRate, 512);
    offlineProc_->getAnalyserHub().setExternalFrameClock (true);

    offlineWorkspace_ = std::make_unique<ModuleWorkspace>();
    offlineWorkspace_->setChromeVisible (false);
    Y2KmeterAudioProcessor* procPtr = offlineProc_.get();
    const bool pluginHost = spec.isPluginHost;
    offlineWorkspace_->setModuleFactory ([procPtr, pluginHost] (ModuleType t) -> std::unique_ptr<ModulePanel>
    {
        return createOfflineModuleForExport (*procPtr, t, pluginHost);
    });

    const int srcW = juce::jlimit (320, 2560, spec.sourceCanvasSize.x > 0 ? spec.sourceCanvasSize.x : 1108);
    const int srcH = juce::jlimit (240, 2560, spec.sourceCanvasSize.y > 0 ? spec.sourceCanvasSize.y : 610);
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

    // Ensure every cloned module paints cleanly on pure SoftwareImageType
    for (int i = 0; i < offlineWorkspace_->getNumModules(); ++i)
    {
        if (auto* m = offlineWorkspace_->getModule (i))
        {
            m->setSoftwarePaintTarget (true);
            if (auto* gmod = dynamic_cast<GlDirectModuleBase*> (m))
                gmod->setGlHostAvailable (false);
        }
    }

    // Compute exact aspect-preserving framing onto target resolution (NEVER stretches or squishes!)
    const double srcAspect = (double) srcW / (double) juce::jmax (1, srcH);
    const double dstAspect = (double) outW_ / (double) juce::jmax (1, outH_);
    const double aspectDiff = std::abs (srcAspect - dstAspect) / juce::jmax (0.01, dstAspect);

    const bool isGreenScreen = (spec.sourceBackdrop == PinkXP::BackdropMode::greenScreen);
    const bool isLightTheme  = (PinkXP::face.getPerceivedBrightness() >= 0.45f);
    usedLightMat_            = isLightTheme;

    const bool fullBleedFit  = (aspectDiff <= 0.14);
    drawFrameBezel_          = (! fullBleedFit && ! isGreenScreen);

    const int marginX = fullBleedFit ? 0 : (outW_ >= 1400 ? 44 : 28);
    const int marginY = fullBleedFit ? 0 : (outH_ >= 1400 ? 48 : 36);
    const int availW  = juce::jmax (64, outW_ - marginX * 2 - (drawFrameBezel_ ? 8 : 0));
    const int availH  = juce::jmax (64, outH_ - marginY * 2 - (drawFrameBezel_ ? 8 : 0));

    const float scaleX = (float) availW / (float) srcW;
    const float scaleY = (float) availH / (float) srcH;
    canvasDrawScale_   = juce::jmin (scaleX, scaleY);

    const int drawW = juce::jmax (64, juce::roundToInt ((float) srcW * canvasDrawScale_));
    const int drawH = juce::jmax (64, juce::roundToInt ((float) srcH * canvasDrawScale_));
    canvasDrawRc_   = juce::Rectangle<int> (0, 0, outW_, outH_).withSizeKeepingCentre (drawW, drawH);
    bezelFrameRc_   = canvasDrawRc_.expanded (4);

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
            const juce::Colour matBg = isLightTheme
                                           ? PinkXP::content.interpolatedWith (juce::Colour (0xfff6f4f8), 0.40f)
                                           : PinkXP::desktop.interpolatedWith (juce::Colour (0xff0b0810), 0.78f);
            const juce::Colour matGrid = isLightTheme
                                             ? PinkXP::dark.withAlpha (0.10f)
                                             : PinkXP::sel.withAlpha (0.13f);
            drawHardPixelGridMat (bg, { 0, 0, outW_, outH_ }, matBg, matGrid, 32);

            if (drawFrameBezel_)
            {
                // Crisp outer 2px Y2K frame around the showcase mat (hard edges, 0px corner radius)
                bg.setColour (isLightTheme ? PinkXP::dark.withAlpha (0.35f) : PinkXP::sel.withAlpha (0.40f));
                bg.drawRect (juce::Rectangle<int> (0, 0, outW_, outH_).reduced (10), 2);

                const juce::Colour crossCol = isLightTheme ? PinkXP::dark.withAlpha (0.50f) : PinkXP::sel.withAlpha (0.55f);
                drawCornerTick (bg, 22, 22, 6, crossCol);
                drawCornerTick (bg, outW_ - 22, 22, 6, crossCol);
                drawCornerTick (bg, 22, outH_ - 22, 6, crossCol);
                drawCornerTick (bg, outW_ - 22, outH_ - 22, 6, crossCol);

                // Hard pixel offset shadow behind the framed live workspace (0px blur!)
                bg.setColour (isLightTheme ? PinkXP::dark.withAlpha (0.85f) : juce::Colour (0xff050308));
                bg.fillRect (bezelFrameRc_.translated (8, 8));

                // Clean opaque well behind workspace (handles Transparent mode with zero black-alpha corruption!)
                const juce::Colour wellBg   = isLightTheme ? PinkXP::content : juce::Colour (0xff0f0a14);
                const juce::Colour wellGrid = isLightTheme ? PinkXP::dark.withAlpha (0.08f) : PinkXP::sel.withAlpha (0.14f);
                drawHardPixelGridMat (bg, canvasDrawRc_, wellBg, wellGrid, 24);
            }
            else
            {
                // Full-bleed opaque backing inside canvas area (handles Transparent backdrop cleanly)
                const juce::Colour wellBg   = isLightTheme ? PinkXP::content : juce::Colour (0xff0f0a14);
                const juce::Colour wellGrid = isLightTheme ? PinkXP::dark.withAlpha (0.08f) : PinkXP::sel.withAlpha (0.12f);
                drawHardPixelGridMat (bg, canvasDrawRc_, wellBg, wellGrid, 24);
            }
        }
    }

    scratchAudioBuf_.setSize (2, 512, false, true, false);
    errorOut.clear();
    return true;
}

void OfflineVideoExporter::teardownOfflineWorkspace()
{
    if (offlineWorkspace_ != nullptr)
    {
        offlineWorkspace_->setVisible (false);
        offlineWorkspace_->removeFromDesktop();
    }
    offlineWorkspace_.reset();
    offlineProc_.reset();
    staticBackdrop_ = {};
}

bool OfflineVideoExporter::start (const OfflineExportSpec& spec)
{
    cancel();

    spec_ = spec;
    const auto res = getFormatResolution (spec_.format);
    outW_ = res.x;
    outH_ = res.y;
    spec_.fps = (spec_.fps == 30) ? 30 : 60;

    if (! spec_.audio.isValid())
    {
        std::lock_guard<std::mutex> lk (errorMutex_);
        lastError_ = "No valid audio loaded for export.";
        workerFailed_.store (true, std::memory_order_release);
        return false;
    }

    clampTrimRange (spec_.audio.durationSeconds, spec_.trimStartSec, spec_.trimEndSec);
    trimStartSample_ = juce::jlimit<int64_t> (0, spec_.audio.numSamples,
                                              static_cast<int64_t> (std::llround (spec_.trimStartSec * (double) kExportTargetSampleRate)));
    trimEndSample_   = juce::jlimit<int64_t> (trimStartSample_, spec_.audio.numSamples,
                                              static_cast<int64_t> (std::llround (spec_.trimEndSec * (double) kExportTargetSampleRate)));

    const double clipDurSec = static_cast<double> (trimEndSample_ - trimStartSample_) / (double) kExportTargetSampleRate;
    totalFrames_      = juce::jmax (1, static_cast<int> (std::llround (clipDurSec * (double) spec_.fps)));
    producedFrames_   = 0;
    simTimeSec_       = 0.0;
    simTimeOffsetSec_ = 0.0;
    startWallSec_     = juce::Time::getMillisecondCounterHiRes() * 0.001;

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
        return false;
    }

    // Deterministic DSP pre-roll warmup when starting mid-track (trimStart > 0) so Frame 0
    // already reflects live spectrum / loudness / oscilloscope energy instead of a cold start.
    runTrimPreRollWarmup();

    pendingEncCfg_ = {};
    pendingEncCfg_.outputFile      = spec_.outputFile;
    pendingEncCfg_.width           = outW_;
    pendingEncCfg_.height          = outH_;
    pendingEncCfg_.fps             = spec_.fps;
    pendingEncCfg_.sampleRate      = kExportTargetSampleRate;
    pendingEncCfg_.numChannels     = 2;
    pendingEncCfg_.videoBitrateBps = (spec_.fps >= 60) ? 14000000u : 9000000u;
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
        teardownOfflineWorkspace();
        workerFailed_.store (true, std::memory_order_release);
        return false;
    }

    running_.store (true, std::memory_order_release);
    return true;
}

void OfflineVideoExporter::runTrimPreRollWarmup()
{
    simTimeOffsetSec_ = 0.0;
    if (trimStartSample_ <= 0 || offlineProc_ == nullptr || ! spec_.audio.isValid())
        return;

    const int64_t warmStart   = juce::jmax<int64_t> (0, trimStartSample_ - (int64_t) kExportTargetSampleRate);
    const int64_t warmSamples = trimStartSample_ - warmStart;
    if (warmSamples <= 0)
        return;

    const int warmFrames = juce::jmax (1, static_cast<int> (std::llround (
        ((double) warmSamples / (double) kExportTargetSampleRate) * (double) spec_.fps)));

    const float* srcL = spec_.audio.stereoPcm.getReadPointer (0);
    const float* srcR = spec_.audio.stereoPcm.getReadPointer (1);

    for (int wf = 0; wf < warmFrames; ++wf)
    {
        const int64_t w0 = (static_cast<int64_t> (wf) * warmSamples) / warmFrames;
        const int64_t w1 = (static_cast<int64_t> (wf + 1) * warmSamples) / warmFrames;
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
                const int64_t srcPos = warmStart + w0 + offset + i;
                dstL[i] = (srcPos >= 0 && srcPos < spec_.audio.numSamples) ? srcL[srcPos] : 0.0f;
                dstR[i] = (srcPos >= 0 && srcPos < spec_.audio.numSamples) ? srcR[srcPos] : 0.0f;
            }
            offlineProc_->processBlock (scratchAudioBuf_, emptyMidi_);
            offset += chunk;
        }

        const double wt = static_cast<double> (wf + 1) / static_cast<double> (spec_.fps);
        offlineProc_->getAnalyserHub().dispatchFrameNow (wt);
    }

    simTimeOffsetSec_ = static_cast<double> (warmFrames) / static_cast<double> (spec_.fps);
}

void OfflineVideoExporter::renderSingleFrameInto (juce::Image& dst)
{
    dst = juce::Image (juce::Image::ARGB, outW_, outH_, true, juce::SoftwareImageType {});
    juce::Graphics g (dst);
    g.drawImageAt (staticBackdrop_, 0, 0);
    {
        juce::Graphics::ScopedSaveState ss (g);
        g.reduceClipRegion (canvasDrawRc_);
        g.addTransform (juce::AffineTransform::scale (canvasDrawScale_)
                            .translated ((float) canvasDrawRc_.getX(), (float) canvasDrawRc_.getY()));
        offlineWorkspace_->paintEntireComponent (g, true);
    }

    if (drawFrameBezel_)
    {
        g.setColour (PinkXP::sel);
        g.drawRect (bezelFrameRc_.reduced (2), 2);
        g.setColour (PinkXP::dark);
        g.drawRect (bezelFrameRc_, 2);
    }
}

void OfflineVideoExporter::renderNextFrameAndEnqueue()
{
    const int fIdx = producedFrames_;
    const int64_t relStart = frameStartSample (fIdx, kExportTargetSampleRate, spec_.fps);
    const int64_t relEnd   = frameStartSample (fIdx + 1, kExportTargetSampleRate, spec_.fps);
    const int frameSamps   = static_cast<int> (juce::jmax<int64_t> (0, relEnd - relStart));

    const float* srcL = spec_.audio.stereoPcm.getReadPointer (0);
    const float* srcR = spec_.audio.stereoPcm.getReadPointer (1);

    // 1) Feed exact PCM slice for this frame into offline Y2KmeterAudioProcessor in <= 512-sample chunks
    std::vector<int16_t> pcm16 ((size_t) frameSamps * 2u, 0);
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
            const size_t outIdx = static_cast<size_t> (offset + i) * 2u;
            pcm16[outIdx + 0] = floatSampleToInt16 (sl);
            pcm16[outIdx + 1] = floatSampleToInt16 (sr);
        }

        offlineProc_->processBlock (scratchAudioBuf_, emptyMidi_);
        offset += chunk;
    }

    // 2) Deterministic visual clock advance (exact dt = 1.0 / fps, continuous after any pre-roll)
    simTimeSec_ = simTimeOffsetSec_ + static_cast<double> (fIdx + 1) / static_cast<double> (spec_.fps);
    offlineProc_->getAnalyserHub().dispatchFrameNow (simTimeSec_);

    // 3) Render crisp 1080p frame into pure SoftwareImageType
    QueuedFrame qf;
    qf.frameIndex       = fIdx;
    qf.audioStartSample = relStart;
    qf.pcm16Stereo      = std::move (pcm16);
    renderSingleFrameInto (qf.rgbFrame);

    // 4) Enqueue to bounded encoder worker (respecting cancelRequested_ immediately)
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

bool OfflineVideoExporter::pumpInteractiveSlice (double maxWallMs)
{
    if (! running_.load (std::memory_order_acquire))
        return false;

    if (cancelRequested_.load (std::memory_order_acquire))
    {
        stopAndJoinWorker (true);
        return false;
    }

    if (workerFailed_.load (std::memory_order_acquire))
    {
        stopAndJoinWorker (true);
        return false;
    }

    const double sliceStart = juce::Time::getMillisecondCounterHiRes();

    while (producedFrames_ < totalFrames_)
    {
        if (cancelRequested_.load (std::memory_order_acquire) || workerFailed_.load (std::memory_order_acquire))
        {
            stopAndJoinWorker (true);
            return false;
        }

        // Do not stall UI thread if encoder queue is currently full; yield back to UI loop cleanly
        {
            std::lock_guard<std::mutex> lk (queueMutex_);
            if (pendingQueue_.size() >= kMaxQueuedFrames)
                return true;
        }

        renderNextFrameAndEnqueue();

        if ((juce::Time::getMillisecondCounterHiRes() - sliceStart) >= maxWallMs)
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

        if (! convertSoftwareImageToNv12Bt709 (item.rgbFrame, nv12Buf))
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

    teardownOfflineWorkspace();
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
