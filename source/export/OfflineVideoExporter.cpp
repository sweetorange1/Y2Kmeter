#include "source/ui/CanvasGrid.h"
#include "source/export/OfflineVideoExporter.h"
#include "source/ui/ModuleStickyBackup.h"

#include "PluginProcessor.h"
#include "source/Y2KLogging.h"
#include "source/analysis/AnalyserHub.h"
#include "source/ui/GlDirectModule.h"
#include "source/ui/ModuleWorkspace.h"
#include "source/ui/ShareCardRenderer.h"
#include "source/ui/modules/DynamicsModule.h"
#include "source/ui/modules/FineSplitModules.h"
#include "source/ui/modules/HarmonicRollModule.h"
#include "source/ui/modules/LoudnessModule.h"
#include "source/ui/modules/MilkdropExclusive.h"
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
#include "source/ui/modules/LiquidChromeModule.h"
#include "source/ui/modules/StereoSpeakersModule.h"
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
 #include <objbase.h>
 #include <propvarutil.h>
 #include <dwmapi.h>
 #include <mfapi.h>
 #include <mfidl.h>
 #include <mfreadwrite.h>
 #include <mferror.h>
 #pragma comment(lib, "dwmapi.lib")
 #pragma comment(lib, "mfplat.lib")
 #pragma comment(lib, "mfreadwrite.lib")
 #pragma comment(lib, "mfuuid.lib")
 #pragma comment(lib, "mf.lib")
#endif

namespace y2k::video_export
{
namespace
{

constexpr int    kWaveformBins    = kExportWaveformBins;
constexpr size_t kMaxQueuedFrames = 4;

void normalizeWaveformPeakBins (std::vector<float>& peaks)
{
    float maxPeak = 1e-4f;
    for (float v : peaks)
        maxPeak = juce::jmax (maxPeak, v);
    const float inv = 1.0f / maxPeak;
    for (auto& v : peaks)
        v = juce::jlimit (0.0f, 1.0f, v * inv);
}

void computeWaveformPeaks (const juce::AudioBuffer<float>& stereo, std::vector<float>& outPeaks)
{
    outPeaks.assign ((size_t) kWaveformBins, 0.0f);
    const int n = stereo.getNumSamples();
    if (n <= 0 || stereo.getNumChannels() <= 0)
        return;

    const float* ch0 = stereo.getReadPointer (0);
    const float* ch1 = stereo.getNumChannels() > 1 ? stereo.getReadPointer (1) : ch0;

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
    }

    normalizeWaveformPeakBins (outPeaks);
}

bool preferJuceAudioDecoderFirst (const juce::File& file)
{
    const auto ext = file.getFileExtension().toLowerCase();
    return ext == ".wav"  || ext == ".wave"
        || ext == ".flac" || ext == ".ogg"  || ext == ".oga"
        || ext == ".aif"  || ext == ".aiff";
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
    void restoreModuleSpecificState (const juce::ValueTree& state) override
    {
        wave_ = y2k::exclusive::waveKnobs (state.getChildWithName ("wave"));
    }
    void feedWave (const float* l, const float* r, int count, float dt)
    {
        if (isThemeExclusive()) stage_.read (l, r, count, 1, dt);
    }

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
        if (isThemeExclusive())
            stage_.paint (g, contentBounds, moduleAccent(PinkXP::chartAnchor,.76f),
                          moduleAccent(PinkXP::accent2,.4f), wave_);
    }

private:
    y2k::exclusive::StageWave stage_;
    MilkdropWaveState wave_;
    juce::Image frameImg_;
};

// Beat-reactive software MilkDrop fallback for headless/CLI/CTest runs when no GPU GL context is active.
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
        case ModuleType::liquidChrome:   return configureSoftwareOffline (std::make_unique<LiquidChromeModule> (hub));
        case ModuleType::stereoSpeakers: return configureSoftwareOffline (std::make_unique<StereoSpeakersModule> (hub));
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
            WinampModule::ScopedPreviewMode previewGuard;
            auto mod = std::make_unique<WinampModule>();
            if (spec.hasWinampSnapshot)
                mod->applyOfflineExportState (spec.winampSnapshot);
            return configureSoftwareOffline (std::move (mod));
        }
        case ModuleType::milkdrop:
            return std::make_unique<OfflineMilkdropPanel>();
        case ModuleType::trackCard:
        {
            auto mod = std::make_unique<TrackCardModule> (hub, isPluginHost);
            mod->setSoftwarePaintTarget (true);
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

// 1:1 复现实时界面模块显示区底纹（Editor 桌面底图 + ModuleWorkspace 凹槽底板 + 点阵 + 可选 Grid 线），
// 用于离线视频导出与预览中未被模块覆盖的空白区域，消除纯黑空洞。
juce::Image renderModuleDisplayAreaBackdrop (int w,
                                             int h,
                                             bool includeSunkenAndDots,
                                             bool includeGridOverlay,
                                             bool drawSunkenOuterBorder = true)
{
    if (w <= 0 || h <= 0)
        return {};

    juce::Image img (juce::Image::ARGB, w, h, true, juce::SoftwareImageType {});
    {
        juce::Graphics g (img);
        // 1) 与 Editor::paint 一致的主题/皮肤桌面底纹（忽略绿幕/透明早退，纯只读不改全局）
        PinkXP::drawNormalDesktop (g, { 0, 0, w, h });

        // 2) 非纯仪表隐藏态下叠加与 ModuleWorkspace::rebuildCanvasBgCacheIfNeeded 一致的画布底色/凹槽底板
        if (includeSunkenAndDots)
        {
            if (drawSunkenOuterBorder)
            {
                PinkXP::drawSunken (g, { 0, 0, w, h }, PinkXP::content.withAlpha (0.70f));
            }
            else
            {
                g.setColour (PinkXP::content.withAlpha (0.70f));
                g.fillRect (0, 0, w, h);
            }
        }
    }

    // 3) 网格点阵（与 ModuleWorkspace::rebuildCanvasBgCacheIfNeeded 逐像素一致）
    const int gridSize = ModuleWorkspace::getGridSize();
    if (includeSunkenAndDots && gridSize > 0)
        PinkXP::drawGridDots (img, img.getBounds(), gridSize);

    // 4) 用户若开启了 Grid 叠加网格线，一并忠实还原
    if (includeSunkenAndDots && includeGridOverlay && gridSize > 0)
    {
        juce::Graphics g (img);
        const int major = gridSize * 8;

        g.setColour (PinkXP::pink300.withAlpha (0.22f));
        for (int x = 0; x < w; x += gridSize)
            g.fillRect (x, 0, 1, h);
        for (int y = 0; y < h; y += gridSize)
            g.fillRect (0, y, w, 1);

        g.setColour (PinkXP::pink500.withAlpha (0.30f));
        for (int x = 0; x < w; x += major)
            g.fillRect (x, 0, 1, h);
        for (int y = 0; y < h; y += major)
            g.fillRect (0, y, w, 1);
    }

    return img;
}

inline int16_t floatSampleToInt16 (float s) noexcept
{
    if (! std::isfinite (s))
        return 0;
    const float clamped = juce::jlimit (-1.0f, 1.0f, s);
    return static_cast<int16_t> (juce::jlimit (-32768, 32767, juce::roundToInt (clamped * 32767.0f)));
}

void collectVirtuPetPanelsRecursive (juce::Component* root, std::vector<VirtuPetModule*>& outPets)
{
    if (root == nullptr)
        return;
    if (auto* pet = dynamic_cast<VirtuPetModule*> (root))
    {
        if (std::find (outPets.begin(), outPets.end(), pet) == outPets.end())
        {
            pet->setOfflineDeterministicClock (true);
            outPets.push_back (pet);
        }
    }
    for (int i = 0; i < root->getNumChildComponents(); ++i)
        collectVirtuPetPanelsRecursive (root->getChildComponent (i), outPets);
}

} // namespace

// ============================================================================
// Audio Prober, Background Peak Scanner & Windowed 48000 Hz Stereo Decoder
// ============================================================================
namespace
{

void resampleRawStereoIntoBuffer (const juce::AudioBuffer<float>& rawStereo,
                                  int rawFrames,
                                  double srcRate,
                                  juce::AudioBuffer<float>& dstBuffer48k)
{
    if (rawFrames <= 0 || rawStereo.getNumChannels() < 2)
    {
        dstBuffer48k.setSize (2, 0);
        return;
    }

    const bool needResample  = (std::abs (srcRate - (double) kExportTargetSampleRate) >= 0.5);
    const bool needAntiAlias = (srcRate > 48500.0);

    if (! needResample)
    {
        dstBuffer48k.setSize (2, rawFrames, false, true, false);
        dstBuffer48k.copyFrom (0, 0, rawStereo, 0, 0, rawFrames);
        dstBuffer48k.copyFrom (1, 0, rawStereo, 1, 0, rawFrames);
        return;
    }

    const double speedRatio = srcRate / (double) kExportTargetSampleRate;
    const int dstSamples = juce::jmax (1, static_cast<int> (std::llround ((double) rawFrames / speedRatio)));
    dstBuffer48k.setSize (2, dstSamples, false, true, false);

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

    constexpr int kReadChunk = 16384;
    std::vector<float> inRing[2];
    inRing[0].reserve ((size_t) kReadChunk * 2u);
    inRing[1].reserve ((size_t) kReadChunk * 2u);

    int srcPos = 0;
    int dstPos = 0;
    int avail  = 0;

    while (dstPos < dstSamples)
    {
        if (srcPos < rawFrames && avail < kReadChunk)
        {
            const int toRead = juce::jmin (kReadChunk, rawFrames - srcPos);
            const float* src0 = rawStereo.getReadPointer (0) + srcPos;
            const float* src1 = rawStereo.getReadPointer (1) + srcPos;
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

        const bool atEof = (srcPos >= rawFrames);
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
                                             dstBuffer48k.getWritePointer (0) + dstPos,
                                             outCount, avail, 0);
        const int usedR = interp[1].process (speedRatio, inRing[1].data(),
                                             dstBuffer48k.getWritePointer (1) + dstPos,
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

bool probeViaJuceFormatManager (const juce::File& file,
                                double& outDurationSec,
                                int& outSampleRate,
                                int& outChannels,
                                juce::String& errorOut)
{
    juce::AudioFormatManager fm;
    fm.registerBasicFormats();

    std::unique_ptr<juce::AudioFormatReader> reader (fm.createReaderFor (file));
    if (reader == nullptr)
    {
        errorOut = "Unsupported or unreadable audio file.";
        return false;
    }

    const double  srcRate = reader->sampleRate;
    const int64_t srcLen  = reader->lengthInSamples;
    const int     srcCh   = (int) reader->numChannels;
    if (srcRate < 8000.0 || srcRate > 384000.0 || srcLen <= 0 || srcCh <= 0)
    {
        errorOut = "Audio file has invalid sample rate, channel count, or zero duration.";
        return false;
    }

    outDurationSec = static_cast<double> (srcLen) / srcRate;
    outSampleRate  = juce::roundToInt (srcRate);
    outChannels    = srcCh;
    return outDurationSec > 0.0;
}

bool decodeWindowViaJuceFormatManager (const juce::File& file,
                                       double windowStartSec,
                                       double windowEndSec,
                                       LoadedExportAudio& ioAudio,
                                       bool updateTotalDurationFromDecoded,
                                       const std::atomic<bool>* cancelFlag,
                                       juce::String& errorOut)
{
    juce::AudioFormatManager fm;
    fm.registerBasicFormats();

    std::unique_ptr<juce::AudioFormatReader> reader (fm.createReaderFor (file));
    if (reader == nullptr)
    {
        errorOut = "Unsupported or unreadable audio file.";
        return false;
    }

    const double  srcRate = reader->sampleRate;
    const int64_t srcLen  = reader->lengthInSamples;
    const int     srcCh   = (int) reader->numChannels;
    if (srcRate < 8000.0 || srcRate > 384000.0 || srcLen <= 0 || srcCh <= 0)
    {
        errorOut = "Audio file has invalid sample rate, channel count, or zero duration.";
        return false;
    }

    const int64_t maxSrcSamples = static_cast<int64_t> (std::llround (srcRate * kMaxExportTrackDurationSec));
    const bool    truncated     = (srcLen > maxSrcSamples);
    const int64_t cappedTotal   = juce::jmin (srcLen, maxSrcSamples);

    const double safeStartSec = juce::jlimit (0.0, kMaxExportTrackDurationSec, windowStartSec);
    const double safeEndSec   = juce::jlimit (safeStartSec, kMaxExportTrackDurationSec, windowEndSec);
    const int64_t startSrc    = juce::jlimit<int64_t> (0, cappedTotal,
                                                       static_cast<int64_t> (std::llround (safeStartSec * srcRate)));
    const int64_t endSrc      = juce::jlimit<int64_t> (startSrc, cappedTotal,
                                                       static_cast<int64_t> (std::llround (safeEndSec * srcRate)));
    const int64_t wantSamples = endSrc - startSrc;
    if (wantSamples <= 0)
    {
        errorOut = "Selected audio trim window has zero duration.";
        return false;
    }

    constexpr int kReadChunk = 16384;
    juce::AudioBuffer<float> chunkBuf (juce::jmax (2, srcCh), kReadChunk);
    juce::AudioBuffer<float> rawStereo (2, (int) wantSamples);
    rawStereo.clear();

    int64_t relPos = 0;
    int64_t actualSamples = 0;
    while (relPos < wantSamples)
    {
        if (cancelFlag != nullptr && cancelFlag->load (std::memory_order_acquire))
        {
            errorOut = "Audio decode cancelled.";
            return false;
        }

        const int todo = (int) juce::jmin<int64_t> (kReadChunk, wantSamples - relPos);
        chunkBuf.clear (0, todo);
        if (reader->read (&chunkBuf, 0, todo, startSrc + relPos, true, true))
        {
            rawStereo.copyFrom (0, (int) relPos, chunkBuf, 0, 0, todo);
            rawStereo.copyFrom (1, (int) relPos, chunkBuf, srcCh > 1 ? 1 : 0, 0, todo);
            relPos        += todo;
            actualSamples = relPos;
        }
        else
        {
            constexpr int kFineStep = 256;
            while (relPos < wantSamples)
            {
                if (cancelFlag != nullptr && cancelFlag->load (std::memory_order_acquire))
                    return false;
                const int fineTodo = (int) juce::jmin<int64_t> (kFineStep, wantSamples - relPos);
                chunkBuf.clear (0, fineTodo);
                if (! reader->read (&chunkBuf, 0, fineTodo, startSrc + relPos, true, true))
                    break;
                rawStereo.copyFrom (0, (int) relPos, chunkBuf, 0, 0, fineTodo);
                rawStereo.copyFrom (1, (int) relPos, chunkBuf, srcCh > 1 ? 1 : 0, 0, fineTodo);
                relPos        += fineTodo;
                actualSamples = relPos;
            }
            break;
        }
    }

    if (actualSamples <= 0)
    {
        errorOut = "Failed to decode PCM samples from audio file.";
        return false;
    }

    resampleRawStereoIntoBuffer (rawStereo, (int) actualSamples, srcRate, ioAudio.stereoPcm);
    if (ioAudio.stereoPcm.getNumSamples() <= 0)
    {
        errorOut = "Failed to resample audio window to 48kHz.";
        return false;
    }

    ioAudio.displayName               = file.getFileName();
    ioAudio.sourceFile                = file;
    ioAudio.isBuiltInDemo             = false;
    ioAudio.wasTruncatedToMaxDuration = truncated;
    ioAudio.sampleRate                = kExportTargetSampleRate;
    ioAudio.originalRate              = juce::roundToInt (srcRate);
    ioAudio.originalChannels          = srcCh;
    ioAudio.pcmWindowOffsetSamples    = static_cast<int64_t> (std::llround (safeStartSec * (double) kExportTargetSampleRate));
    if (updateTotalDurationFromDecoded)
    {
        ioAudio.pcmWindowOffsetSamples = 0;
        ioAudio.numSamples             = ioAudio.stereoPcm.getNumSamples();
        ioAudio.durationSeconds        = (double) ioAudio.numSamples / (double) kExportTargetSampleRate;
    }
    else if (ioAudio.numSamples <= 0 || ioAudio.durationSeconds <= 0.0)
    {
        const double totalSec   = static_cast<double> (cappedTotal) / srcRate;
        ioAudio.durationSeconds = totalSec;
        ioAudio.numSamples      = juce::jmax<int64_t> (1, static_cast<int64_t> (std::llround (totalSec * (double) kExportTargetSampleRate)));
    }
    return ioAudio.hasDecodedPcm();
}

bool scanPeaksViaJuceFormatManager (const juce::File& file,
                                    double maxDurationSec,
                                    std::vector<float>& outPeaks,
                                    const std::atomic<bool>& cancelFlag,
                                    const std::function<void (float)>& onProgress)
{
    juce::AudioFormatManager fm;
    fm.registerBasicFormats();

    std::unique_ptr<juce::AudioFormatReader> reader (fm.createReaderFor (file));
    if (reader == nullptr || reader->sampleRate < 8000.0 || reader->lengthInSamples <= 0 || reader->numChannels == 0)
        return false;

    const double  srcRate     = reader->sampleRate;
    const int     srcCh       = (int) reader->numChannels;
    const int64_t maxSamples  = static_cast<int64_t> (std::llround (srcRate * juce::jmin (maxDurationSec, kMaxExportTrackDurationSec)));
    const int64_t totalSamps  = juce::jmin (reader->lengthInSamples, maxSamples);
    if (totalSamps <= 0)
        return false;

    outPeaks.assign ((size_t) kWaveformBins, 0.0f);
    const bool isMp3 = file.getFileExtension().equalsIgnoreCase (".mp3");

    // For non-MP3 seekable formats (WAV/FLAC/OGG/AIFF), sample up to 8192 frames per bin so even 2-hour tracks finish in <30ms
    if (! isMp3 && totalSamps > static_cast<int64_t> (srcRate * 45.0))
    {
        constexpr int kTapFrames = 2048;
        constexpr int kTapsPerBin = 4;
        juce::AudioBuffer<float> tapBuf (juce::jmax (2, srcCh), kTapFrames);

        for (int b = 0; b < kWaveformBins; ++b)
        {
            if (cancelFlag.load (std::memory_order_acquire))
                return false;

            const int64_t bStart = (static_cast<int64_t> (b) * totalSamps) / kWaveformBins;
            const int64_t bEnd   = (static_cast<int64_t> (b + 1) * totalSamps) / kWaveformBins;
            const int64_t bSpan  = juce::jmax<int64_t> (1, bEnd - bStart);

            float binPeak = 0.0f;
            for (int t = 0; t < kTapsPerBin; ++t)
            {
                const int64_t tapStart = bStart + (bSpan * t) / kTapsPerBin;
                const int todo = (int) juce::jmin<int64_t> (kTapFrames, bEnd - tapStart);
                if (todo <= 0)
                    continue;
                tapBuf.clear (0, todo);
                if (reader->read (&tapBuf, 0, todo, tapStart, true, true))
                {
                    const float* p0 = tapBuf.getReadPointer (0);
                    const float* p1 = (srcCh > 1) ? tapBuf.getReadPointer (1) : p0;
                    for (int i = 0; i < todo; ++i)
                        binPeak = juce::jmax (binPeak, juce::jmax (std::abs (p0[i]), std::abs (p1[i])));
                }
            }
            outPeaks[(size_t) b] = binPeak;
            if (onProgress && ((b & 7) == 7 || b + 1 == kWaveformBins))
                onProgress (static_cast<float> (b + 1) / static_cast<float> (kWaveformBins));
        }

        normalizeWaveformPeakBins (outPeaks);
        return true;
    }

    // Sequential chunked scan for short files or sequential JUCE readers
    constexpr int kChunk = 16384;
    juce::AudioBuffer<float> chunkBuf (juce::jmax (2, srcCh), kChunk);
    int64_t pos = 0;
    int lastPct = -1;

    while (pos < totalSamps)
    {
        if (cancelFlag.load (std::memory_order_acquire))
            return false;

        const int todo = (int) juce::jmin<int64_t> (kChunk, totalSamps - pos);
        chunkBuf.clear (0, todo);
        if (! reader->read (&chunkBuf, 0, todo, pos, true, true))
            break;

        const float* p0 = chunkBuf.getReadPointer (0);
        const float* p1 = (srcCh > 1) ? chunkBuf.getReadPointer (1) : p0;
        const int step = juce::jmax (1, todo / 1024);
        for (int i = 0; i < todo; i += step)
        {
            const int bin = juce::jlimit (0, kWaveformBins - 1,
                                          static_cast<int> (((pos + i) * kWaveformBins) / totalSamps));
            const float pk = juce::jmax (std::abs (p0[i]), std::abs (p1[i]));
            if (pk > outPeaks[(size_t) bin])
                outPeaks[(size_t) bin] = pk;
        }

        pos += todo;
        if (onProgress)
        {
            const int pct = juce::jlimit (0, 100, static_cast<int> ((pos * 100) / totalSamps));
            if (pct >= lastPct + 4 || pos >= totalSamps)
            {
                lastPct = pct;
                onProgress (static_cast<float> (pct) * 0.01f);
            }
        }
    }

    if (pos <= 0)
        return false;
    normalizeWaveformPeakBins (outPeaks);
    return true;
}

#if JUCE_WINDOWS
struct ScopedComMfSession
{
    bool uninitCom  = false;
    bool shutdownMf = false;

    bool init (juce::String& errorOut)
    {
        const HRESULT hrCo = ::CoInitializeEx (nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
        uninitCom = (hrCo == S_OK || hrCo == S_FALSE);
        if (FAILED (::MFStartup (MF_VERSION, MFSTARTUP_LITE)))
        {
            errorOut = "Media Foundation startup failed.";
            return false;
        }
        shutdownMf = true;
        return true;
    }

    ~ScopedComMfSession()
    {
        if (shutdownMf) ::MFShutdown();
        if (uninitCom)  ::CoUninitialize();
    }
};

struct MfAudioReaderHandle
{
    IMFSourceReader* reader       = nullptr;
    UINT32           channels     = 0;
    UINT32           sampleRate   = 0;
    UINT32           bits         = 32;
    bool             useFloat32   = true;
    double           containerDur = 0.0;

    ~MfAudioReaderHandle()
    {
        if (reader != nullptr)
        {
            reader->Release();
            reader = nullptr;
        }
    }
};

bool openMediaFoundationAudioReader (const juce::File& file,
                                     MfAudioReaderHandle& outH,
                                     juce::String& errorOut)
{
    auto releaseCom = [] (auto*& p) noexcept { if (p != nullptr) { p->Release(); p = nullptr; } };

    HRESULT hr = ::MFCreateSourceReaderFromURL (file.getFullPathName().toWideCharPointer(), nullptr, &outH.reader);
    if (FAILED (hr) || outH.reader == nullptr)
    {
        errorOut = "Media Foundation could not open audio file.";
        return false;
    }

    (void) outH.reader->SetStreamSelection ((DWORD) MF_SOURCE_READER_ALL_STREAMS, FALSE);
    hr = outH.reader->SetStreamSelection ((DWORD) MF_SOURCE_READER_FIRST_AUDIO_STREAM, TRUE);
    if (FAILED (hr))
    {
        errorOut = "No audio stream found in media file.";
        return false;
    }

    outH.useFloat32 = true;
    IMFMediaType* reqType = nullptr;
    hr = ::MFCreateMediaType (&reqType);
    if (SUCCEEDED (hr) && reqType != nullptr)
    {
        (void) reqType->SetGUID (MF_MT_MAJOR_TYPE, MFMediaType_Audio);
        (void) reqType->SetGUID (MF_MT_SUBTYPE, MFAudioFormat_Float);
        hr = outH.reader->SetCurrentMediaType ((DWORD) MF_SOURCE_READER_FIRST_AUDIO_STREAM, nullptr, reqType);
        if (FAILED (hr))
        {
            outH.useFloat32 = false;
            (void) reqType->SetGUID (MF_MT_SUBTYPE, MFAudioFormat_PCM);
            (void) reqType->SetUINT32 (MF_MT_AUDIO_BITS_PER_SAMPLE, 16);
            hr = outH.reader->SetCurrentMediaType ((DWORD) MF_SOURCE_READER_FIRST_AUDIO_STREAM, nullptr, reqType);
        }
    }
    releaseCom (reqType);

    if (FAILED (hr))
    {
        errorOut = "Unsupported audio codec for Media Foundation.";
        return false;
    }

    IMFMediaType* actualType = nullptr;
    hr = outH.reader->GetCurrentMediaType ((DWORD) MF_SOURCE_READER_FIRST_AUDIO_STREAM, &actualType);
    if (FAILED (hr) || actualType == nullptr)
    {
        releaseCom (actualType);
        errorOut = "Could not query decoded audio stream format.";
        return false;
    }

    GUID mfSubtype = GUID_NULL;
    outH.bits = outH.useFloat32 ? 32u : 16u;
    (void) actualType->GetUINT32 (MF_MT_AUDIO_NUM_CHANNELS, &outH.channels);
    (void) actualType->GetUINT32 (MF_MT_AUDIO_SAMPLES_PER_SECOND, &outH.sampleRate);
    (void) actualType->GetUINT32 (MF_MT_AUDIO_BITS_PER_SAMPLE, &outH.bits);
    (void) actualType->GetGUID (MF_MT_SUBTYPE, &mfSubtype);
    releaseCom (actualType);

    if (mfSubtype == MFAudioFormat_Float)
        outH.useFloat32 = true;
    else if (mfSubtype == MFAudioFormat_PCM)
        outH.useFloat32 = false;

    if (outH.channels == 0 || outH.sampleRate < 8000 || outH.sampleRate > 384000
        || (! outH.useFloat32 && outH.bits != 16 && outH.bits != 24 && outH.bits != 32))
    {
        errorOut = "Decoded audio stream returned unsupported channel or sample rate.";
        return false;
    }

    PROPVARIANT varDur;
    ::PropVariantInit (&varDur);
    if (SUCCEEDED (outH.reader->GetPresentationAttribute ((DWORD) MF_SOURCE_READER_MEDIASOURCE, MF_PD_DURATION, &varDur)))
    {
        if (varDur.vt == VT_UI8)
            outH.containerDur = static_cast<double> (varDur.uhVal.QuadPart) * 1.0e-7;
        else if (varDur.vt == VT_I8 && varDur.hVal.QuadPart > 0)
            outH.containerDur = static_cast<double> (varDur.hVal.QuadPart) * 1.0e-7;
    }
    ::PropVariantClear (&varDur);

    return true;
}

inline void readMfStereoSamplePair (const BYTE* rawPtr,
                                    int frameIdx,
                                    UINT32 channels,
                                    bool useFloat32,
                                    UINT32 bits,
                                    float& outL,
                                    float& outR) noexcept
{
    if (useFloat32)
    {
        const float* fp = reinterpret_cast<const float*> (rawPtr);
        const int stride = (int) channels;
        const float s0 = fp[frameIdx * stride];
        const float s1 = (stride > 1) ? fp[frameIdx * stride + 1] : s0;
        outL = std::isfinite (s0) ? s0 : 0.0f;
        outR = std::isfinite (s1) ? s1 : 0.0f;
    }
    else if (bits == 16)
    {
        const int16_t* ip = reinterpret_cast<const int16_t*> (rawPtr);
        const int stride = (int) channels;
        constexpr float kInv16 = 1.0f / 32768.0f;
        outL = (float) ip[frameIdx * stride] * kInv16;
        outR = (stride > 1) ? ((float) ip[frameIdx * stride + 1] * kInv16) : outL;
    }
    else if (bits == 24)
    {
        const int strideBytes = 3 * (int) channels;
        auto readS24 = [] (const BYTE* p) noexcept -> float
        {
            const int32_t v = ((int32_t) p[0]) | (((int32_t) p[1]) << 8) | (((int32_t) (int8_t) p[2]) << 16);
            return (float) v * (1.0f / 8388608.0f);
        };
        const BYTE* base = rawPtr + frameIdx * strideBytes;
        outL = readS24 (base);
        outR = (channels > 1) ? readS24 (base + 3) : outL;
    }
    else
    {
        const int32_t* ip = reinterpret_cast<const int32_t*> (rawPtr);
        const int stride = (int) channels;
        constexpr float kInv32 = 1.0f / 2147483648.0f;
        outL = (float) ip[frameIdx * stride] * kInv32;
        outR = (stride > 1) ? ((float) ip[frameIdx * stride + 1] * kInv32) : outL;
    }
}

bool probeViaMediaFoundation (const juce::File& file,
                              double& outDurationSec,
                              int& outSampleRate,
                              int& outChannels,
                              juce::String& errorOut)
{
    ScopedComMfSession session;
    if (! session.init (errorOut))
        return false;

    MfAudioReaderHandle h;
    if (! openMediaFoundationAudioReader (file, h, errorOut))
        return false;

    // Verify at least 1 packet or valid container duration exists so corrupt non-audio files fail cleanly
    if (h.containerDur <= 0.0)
    {
        DWORD flags = 0;
        LONGLONG ts = 0;
        IMFSample* sample = nullptr;
        int64_t totalFrames = 0;
        const int bytesPerSample = h.useFloat32 ? 4 : (int) (h.bits / 8u);
        const int frameBytes     = bytesPerSample * (int) h.channels;
        for (;;)
        {
            const HRESULT hr = h.reader->ReadSample ((DWORD) MF_SOURCE_READER_FIRST_AUDIO_STREAM,
                                                     0, nullptr, &flags, &ts, &sample);
            if (FAILED (hr))
            {
                if (sample != nullptr) sample->Release();
                break;
            }
            if (sample != nullptr)
            {
                DWORD totalLen = 0;
                if (SUCCEEDED (sample->GetTotalLength (&totalLen)) && frameBytes > 0)
                    totalFrames += (int64_t) (totalLen / (DWORD) frameBytes);
                sample->Release();
            }
            if ((flags & MF_SOURCE_READERF_ENDOFSTREAM) != 0
                || totalFrames >= (int64_t) h.sampleRate * (int64_t) kMaxExportTrackDurationSec)
                break;
        }
        if (totalFrames <= 0)
        {
            errorOut = "Media Foundation decoded zero audio samples.";
            return false;
        }
        h.containerDur = static_cast<double> (totalFrames) / static_cast<double> (h.sampleRate);
    }

    outDurationSec = h.containerDur;
    outSampleRate  = (int) h.sampleRate;
    outChannels    = (int) h.channels;
    return outDurationSec > 0.0;
}

bool decodeWindowViaMediaFoundation (const juce::File& file,
                                     double windowStartSec,
                                     double windowEndSec,
                                     LoadedExportAudio& ioAudio,
                                     bool updateTotalDurationFromDecoded,
                                     const std::atomic<bool>* cancelFlag,
                                     juce::String& errorOut)
{
    ScopedComMfSession session;
    if (! session.init (errorOut))
        return false;

    MfAudioReaderHandle h;
    if (! openMediaFoundationAudioReader (file, h, errorOut))
        return false;

    auto releaseCom = [] (auto*& p) noexcept { if (p != nullptr) { p->Release(); p = nullptr; } };

    const double safeStartSec = juce::jlimit (0.0, kMaxExportTrackDurationSec, windowStartSec);
    const double safeEndSec   = juce::jlimit (safeStartSec, kMaxExportTrackDurationSec, windowEndSec);
    if (safeEndSec <= safeStartSec)
    {
        errorOut = "Selected audio trim window has zero duration.";
        return false;
    }

    const int64_t targetStartFrame = static_cast<int64_t> (std::llround (safeStartSec * (double) h.sampleRate));
    const int64_t targetEndFrame   = static_cast<int64_t> (std::llround (safeEndSec   * (double) h.sampleRate));
    const int64_t maxWindowFrames  = juce::jmax<int64_t> (1, targetEndFrame - targetStartFrame);
    const int64_t maxTrackFrames   = static_cast<int64_t> (h.sampleRate) * static_cast<int64_t> (kMaxExportTrackDurationSec);

    int64_t currentStreamFrame = 0;
    bool haveStreamCursor = (safeStartSec <= 0.001);
    if (safeStartSec > 0.25)
    {
        const double seekSec = juce::jmax (0.0, safeStartSec - 0.15);
        PROPVARIANT posVar;
        ::PropVariantInit (&posVar);
        posVar.vt            = VT_I8;
        posVar.hVal.QuadPart = static_cast<LONGLONG> (std::llround (seekSec * 1.0e7));
        if (SUCCEEDED (h.reader->SetCurrentPosition (GUID_NULL, posVar)))
        {
            haveStreamCursor = false; // synchronize exact frame cursor from first packet timestamp
        }
        ::PropVariantClear (&posVar);
    }

    std::vector<float> chL;
    std::vector<float> chR;
    const size_t reserveFrames = (size_t) juce::jmin<int64_t> (maxWindowFrames, (int64_t) h.sampleRate * 180LL);
    chL.reserve (reserveFrames);
    chR.reserve (reserveFrames);
    bool truncated = (h.containerDur > kMaxExportTrackDurationSec);

    for (;;)
    {
        if (cancelFlag != nullptr && cancelFlag->load (std::memory_order_acquire))
        {
            errorOut = "Audio decode cancelled.";
            return false;
        }

        DWORD streamFlags = 0;
        LONGLONG llTimestamp = 0;
        IMFSample* sample = nullptr;
        const HRESULT hr = h.reader->ReadSample ((DWORD) MF_SOURCE_READER_FIRST_AUDIO_STREAM,
                                                 0, nullptr, &streamFlags, &llTimestamp, &sample);
        if (FAILED (hr))
        {
            releaseCom (sample);
            break;
        }

        if ((streamFlags & MF_SOURCE_READERF_CURRENTMEDIATYPECHANGED) != 0)
        {
            IMFMediaType* changedType = nullptr;
            if (SUCCEEDED (h.reader->GetCurrentMediaType ((DWORD) MF_SOURCE_READER_FIRST_AUDIO_STREAM, &changedType))
                && changedType != nullptr)
            {
                UINT32 newCh = h.channels;
                (void) changedType->GetUINT32 (MF_MT_AUDIO_NUM_CHANNELS, &newCh);
                if (newCh > 0) h.channels = newCh;
            }
            releaseCom (changedType);
        }

        if (sample != nullptr)
        {
            if (! haveStreamCursor)
            {
                currentStreamFrame = juce::jmax<int64_t> (0,
                    static_cast<int64_t> (std::llround ((double) llTimestamp * 1.0e-7 * (double) h.sampleRate)));
                haveStreamCursor = true;
            }

            const int bytesPerSample = h.useFloat32 ? 4 : (int) (h.bits / 8u);
            const int frameBytes     = bytesPerSample * (int) h.channels;

            IMFMediaBuffer* buf = nullptr;
            if (SUCCEEDED (sample->ConvertToContiguousBuffer (&buf)) && buf != nullptr)
            {
                BYTE* rawPtr = nullptr;
                DWORD rawLen = 0;
                if (SUCCEEDED (buf->Lock (&rawPtr, nullptr, &rawLen)) && rawPtr != nullptr && frameBytes > 0)
                {
                    const int framesInPacket = (int) (rawLen / (DWORD) frameBytes);
                    const int64_t pktStart   = currentStreamFrame;
                    const int64_t pktEnd     = pktStart + framesInPacket;

                    const int64_t copyStart = juce::jmax<int64_t> (pktStart, targetStartFrame);
                    const int64_t copyEnd   = juce::jmin<int64_t> (pktEnd,   juce::jmin<int64_t> (targetEndFrame, maxTrackFrames));

                    if (pktEnd > maxTrackFrames)
                        truncated = true;

                    if (copyEnd > copyStart)
                    {
                        const int firstInPkt = static_cast<int> (copyStart - pktStart);
                        const int countInPkt = static_cast<int> (copyEnd   - copyStart);
                        for (int f = 0; f < countInPkt; ++f)
                        {
                            float sL = 0.0f, sR = 0.0f;
                            readMfStereoSamplePair (rawPtr, firstInPkt + f, h.channels, h.useFloat32, h.bits, sL, sR);
                            chL.push_back (sL);
                            chR.push_back (sR);
                        }
                    }

                    currentStreamFrame = pktEnd;
                    (void) buf->Unlock();
                }
            }
            releaseCom (buf);
        }
        releaseCom (sample);

        if ((streamFlags & MF_SOURCE_READERF_ENDOFSTREAM) != 0
            || currentStreamFrame >= targetEndFrame
            || currentStreamFrame >= maxTrackFrames)
            break;
    }

    if (chL.empty())
    {
        errorOut = "Media Foundation decoded zero audio samples.";
        return false;
    }

    const int nFrames = (int) chL.size();
    juce::AudioBuffer<float> rawStereo (2, nFrames);
    std::memcpy (rawStereo.getWritePointer (0), chL.data(), (size_t) nFrames * sizeof (float));
    std::memcpy (rawStereo.getWritePointer (1), chR.data(), (size_t) nFrames * sizeof (float));
    chL.clear(); chL.shrink_to_fit();
    chR.clear(); chR.shrink_to_fit();

    resampleRawStereoIntoBuffer (rawStereo, nFrames, (double) h.sampleRate, ioAudio.stereoPcm);
    if (ioAudio.stereoPcm.getNumSamples() <= 0)
    {
        errorOut = "Failed to resample Media Foundation audio window to 48kHz.";
        return false;
    }

    ioAudio.displayName               = file.getFileName();
    ioAudio.sourceFile                = file;
    ioAudio.isBuiltInDemo             = false;
    ioAudio.wasTruncatedToMaxDuration = truncated;
    ioAudio.sampleRate                = kExportTargetSampleRate;
    ioAudio.originalRate              = (int) h.sampleRate;
    ioAudio.originalChannels          = (int) h.channels;
    ioAudio.pcmWindowOffsetSamples    = static_cast<int64_t> (std::llround (safeStartSec * (double) kExportTargetSampleRate));
    if (updateTotalDurationFromDecoded)
    {
        ioAudio.pcmWindowOffsetSamples = 0;
        ioAudio.numSamples             = ioAudio.stereoPcm.getNumSamples();
        ioAudio.durationSeconds        = (double) ioAudio.numSamples / (double) kExportTargetSampleRate;
    }
    else if (ioAudio.numSamples <= 0 || ioAudio.durationSeconds <= 0.0)
    {
        const double totalSec   = juce::jmin (kMaxExportTrackDurationSec,
                                              h.containerDur > 0.0 ? h.containerDur
                                                                   : ((double) ioAudio.stereoPcm.getNumSamples() / (double) kExportTargetSampleRate));
        ioAudio.durationSeconds = totalSec;
        ioAudio.numSamples      = juce::jmax<int64_t> (1, static_cast<int64_t> (std::llround (totalSec * (double) kExportTargetSampleRate)));
    }
    return ioAudio.hasDecodedPcm();
}

bool scanPeaksViaMediaFoundation (const juce::File& file,
                                  double maxDurationSec,
                                  std::vector<float>& outPeaks,
                                  const std::atomic<bool>& cancelFlag,
                                  const std::function<void (float)>& onProgress)
{
    juce::String err;
    ScopedComMfSession session;
    if (! session.init (err))
        return false;

    MfAudioReaderHandle h;
    if (! openMediaFoundationAudioReader (file, h, err))
        return false;

    auto releaseCom = [] (auto*& p) noexcept { if (p != nullptr) { p->Release(); p = nullptr; } };

    const double cappedDur = juce::jmin ((h.containerDur > 0.0 ? h.containerDur : maxDurationSec),
                                         juce::jmin (maxDurationSec, kMaxExportTrackDurationSec));
    const double effectiveDur = (cappedDur > 0.01) ? cappedDur : juce::jmin (maxDurationSec, kMaxExportTrackDurationSec);
    outPeaks.assign ((size_t) kWaveformBins, 0.0f);

    const int bytesPerSample = h.useFloat32 ? 4 : (int) (h.bits / 8u);
    const int frameBytes     = bytesPerSample * (int) h.channels;
    if (frameBytes <= 0)
        return false;

    // For long compressed tracks (> 120s up to 2 hours), seek across 160 bins so peak scan finishes in ~100ms
    if (h.containerDur > 120.0)
    {
        bool seekSupported = true;
        for (int b = 0; b < kWaveformBins; ++b)
        {
            if (cancelFlag.load (std::memory_order_acquire))
                return false;

            const double binSec = ((double) b + 0.15) * effectiveDur / (double) kWaveformBins;
            PROPVARIANT posVar;
            ::PropVariantInit (&posVar);
            posVar.vt            = VT_I8;
            posVar.hVal.QuadPart = static_cast<LONGLONG> (std::llround (binSec * 1.0e7));
            const HRESULT hrSeek = h.reader->SetCurrentPosition (GUID_NULL, posVar);
            ::PropVariantClear (&posVar);
            if (FAILED (hrSeek))
            {
                seekSupported = false;
                break;
            }

            float binPeak = 0.0f;
            for (int pkt = 0; pkt < 2; ++pkt)
            {
                DWORD flags = 0;
                IMFSample* sample = nullptr;
                if (FAILED (h.reader->ReadSample ((DWORD) MF_SOURCE_READER_FIRST_AUDIO_STREAM, 0, nullptr, &flags, nullptr, &sample)))
                {
                    releaseCom (sample);
                    break;
                }
                if (sample != nullptr)
                {
                    IMFMediaBuffer* buf = nullptr;
                    if (SUCCEEDED (sample->ConvertToContiguousBuffer (&buf)) && buf != nullptr)
                    {
                        BYTE* rawPtr = nullptr;
                        DWORD rawLen = 0;
                        if (SUCCEEDED (buf->Lock (&rawPtr, nullptr, &rawLen)) && rawPtr != nullptr)
                        {
                            const int nFrames = (int) (rawLen / (DWORD) frameBytes);
                            const int step = juce::jmax (1, nFrames / 256);
                            for (int f = 0; f < nFrames; f += step)
                            {
                                float sL = 0.0f, sR = 0.0f;
                                readMfStereoSamplePair (rawPtr, f, h.channels, h.useFloat32, h.bits, sL, sR);
                                binPeak = juce::jmax (binPeak, juce::jmax (std::abs (sL), std::abs (sR)));
                            }
                            (void) buf->Unlock();
                        }
                    }
                    releaseCom (buf);
                }
                releaseCom (sample);
                if ((flags & MF_SOURCE_READERF_ENDOFSTREAM) != 0)
                    break;
            }
            outPeaks[(size_t) b] = binPeak;
            if (onProgress && ((b & 7) == 7 || b + 1 == kWaveformBins))
                onProgress (static_cast<float> (b + 1) / static_cast<float> (kWaveformBins));
        }

        if (seekSupported)
        {
            normalizeWaveformPeakBins (outPeaks);
            return true;
        }

        // Reset to 0 if seek failed mid-way
        outPeaks.assign ((size_t) kWaveformBins, 0.0f);
        PROPVARIANT zeroVar;
        ::PropVariantInit (&zeroVar);
        zeroVar.vt            = VT_I8;
        zeroVar.hVal.QuadPart = 0;
        (void) h.reader->SetCurrentPosition (GUID_NULL, zeroVar);
        ::PropVariantClear (&zeroVar);
    }

    // Sequential packet scan
    const int64_t expectedFrames = juce::jmax<int64_t> (1, static_cast<int64_t> (std::llround (effectiveDur * (double) h.sampleRate)));
    int64_t curFrame = 0;
    int lastPct = -1;

    for (;;)
    {
        if (cancelFlag.load (std::memory_order_acquire))
            return false;

        DWORD flags = 0;
        IMFSample* sample = nullptr;
        if (FAILED (h.reader->ReadSample ((DWORD) MF_SOURCE_READER_FIRST_AUDIO_STREAM, 0, nullptr, &flags, nullptr, &sample)))
        {
            releaseCom (sample);
            break;
        }
        if (sample != nullptr)
        {
            IMFMediaBuffer* buf = nullptr;
            if (SUCCEEDED (sample->ConvertToContiguousBuffer (&buf)) && buf != nullptr)
            {
                BYTE* rawPtr = nullptr;
                DWORD rawLen = 0;
                if (SUCCEEDED (buf->Lock (&rawPtr, nullptr, &rawLen)) && rawPtr != nullptr)
                {
                    const int nFrames = (int) (rawLen / (DWORD) frameBytes);
                    const int step = juce::jmax (1, nFrames / 512);
                    for (int f = 0; f < nFrames; f += step)
                    {
                        float sL = 0.0f, sR = 0.0f;
                        readMfStereoSamplePair (rawPtr, f, h.channels, h.useFloat32, h.bits, sL, sR);
                        const int bin = juce::jlimit (0, kWaveformBins - 1,
                                                      static_cast<int> (((curFrame + f) * kWaveformBins) / expectedFrames));
                        const float pk = juce::jmax (std::abs (sL), std::abs (sR));
                        if (pk > outPeaks[(size_t) bin])
                            outPeaks[(size_t) bin] = pk;
                    }
                    curFrame += nFrames;
                    (void) buf->Unlock();
                }
            }
            releaseCom (buf);
        }
        releaseCom (sample);

        if (onProgress)
        {
            const int pct = juce::jlimit (0, 100, static_cast<int> ((curFrame * 100) / expectedFrames));
            if (pct >= lastPct + 4)
            {
                lastPct = pct;
                onProgress (static_cast<float> (pct) * 0.01f);
            }
        }

        if ((flags & MF_SOURCE_READERF_ENDOFSTREAM) != 0 || curFrame >= expectedFrames)
            break;
    }

    if (curFrame <= 0)
        return false;
    if (onProgress)
        onProgress (1.0f);
    normalizeWaveformPeakBins (outPeaks);
    return true;
}
#endif

} // namespace

bool probeAudioFileMetadataForExport (const juce::File& file,
                                      LoadedExportAudio& outMeta,
                                      juce::String& errorOut)
{
    outMeta = {};
    errorOut.clear();

    if (! file.existsAsFile())
    {
        errorOut = "Audio file does not exist.";
        return false;
    }

    double rawDurSec = 0.0;
    int    srcRate   = kExportTargetSampleRate;
    int    srcCh     = 2;
    bool   ok        = false;

   #if JUCE_WINDOWS
    if (preferJuceAudioDecoderFirst (file))
    {
        ok = probeViaJuceFormatManager (file, rawDurSec, srcRate, srcCh, errorOut)
          || probeViaMediaFoundation   (file, rawDurSec, srcRate, srcCh, errorOut);
    }
    else
    {
        ok = probeViaMediaFoundation   (file, rawDurSec, srcRate, srcCh, errorOut)
          || probeViaJuceFormatManager (file, rawDurSec, srcRate, srcCh, errorOut);
    }
   #else
    ok = probeViaJuceFormatManager (file, rawDurSec, srcRate, srcCh, errorOut);
   #endif

    if (! ok || rawDurSec <= 0.0)
    {
        if (errorOut.isEmpty())
            errorOut = "Unsupported or unreadable audio file (supported: MP3, WAV, FLAC, M4A, AAC, OGG, WMA, AIFF, OPUS, MP4).";
        return false;
    }

    errorOut.clear();
    outMeta.displayName               = file.getFileName();
    outMeta.sourceFile                = file;
    outMeta.isBuiltInDemo             = false;
    outMeta.hasDeferredFileSource     = true;
    outMeta.wasTruncatedToMaxDuration = (rawDurSec > kMaxExportTrackDurationSec);
    outMeta.durationSeconds           = juce::jmin (rawDurSec, kMaxExportTrackDurationSec);
    outMeta.sampleRate                = kExportTargetSampleRate;
    outMeta.originalRate              = srcRate;
    outMeta.originalChannels          = srcCh;
    outMeta.numSamples                = juce::jmax<int64_t> (1, static_cast<int64_t> (
                                            std::llround (outMeta.durationSeconds * (double) kExportTargetSampleRate)));
    return true;
}

bool scanAudioWaveformPeaks (const juce::File& file,
                             double maxDurationSec,
                             std::vector<float>& outPeaks,
                             const std::atomic<bool>& cancelFlag,
                             std::function<void (float progress01)> onProgress)
{
    outPeaks.clear();
    if (! file.existsAsFile() || cancelFlag.load (std::memory_order_acquire))
        return false;

   #if JUCE_WINDOWS
    if (preferJuceAudioDecoderFirst (file))
    {
        return scanPeaksViaJuceFormatManager (file, maxDurationSec, outPeaks, cancelFlag, onProgress)
            || scanPeaksViaMediaFoundation   (file, maxDurationSec, outPeaks, cancelFlag, onProgress);
    }
    return scanPeaksViaMediaFoundation   (file, maxDurationSec, outPeaks, cancelFlag, onProgress)
        || scanPeaksViaJuceFormatManager (file, maxDurationSec, outPeaks, cancelFlag, onProgress);
   #else
    return scanPeaksViaJuceFormatManager (file, maxDurationSec, outPeaks, cancelFlag, onProgress);
   #endif
}

bool decodeAudioWindowForExport (const juce::File& file,
                                 double windowStartSec,
                                 double windowEndSec,
                                 LoadedExportAudio& ioAudio,
                                 const std::atomic<bool>* cancelFlag,
                                 juce::String& errorOut)
{
    errorOut.clear();
    if (! file.existsAsFile())
    {
        errorOut = "Audio file does not exist.";
        return false;
    }

    bool ok = false;
   #if JUCE_WINDOWS
    if (preferJuceAudioDecoderFirst (file))
    {
        ok = decodeWindowViaJuceFormatManager (file, windowStartSec, windowEndSec, ioAudio, false, cancelFlag, errorOut)
          || decodeWindowViaMediaFoundation   (file, windowStartSec, windowEndSec, ioAudio, false, cancelFlag, errorOut);
    }
    else
    {
        ok = decodeWindowViaMediaFoundation   (file, windowStartSec, windowEndSec, ioAudio, false, cancelFlag, errorOut)
          || decodeWindowViaJuceFormatManager (file, windowStartSec, windowEndSec, ioAudio, false, cancelFlag, errorOut);
    }
   #else
    ok = decodeWindowViaJuceFormatManager (file, windowStartSec, windowEndSec, ioAudio, false, cancelFlag, errorOut);
   #endif

    if (ok)
        errorOut.clear();
    else if (errorOut.isEmpty())
        errorOut = "Unsupported or unreadable audio file.";
    return ok;
}

LoadedExportAudio loadAudioFileForExport (const juce::File& file, juce::String& errorOut)
{
    LoadedExportAudio out;
    errorOut.clear();

    if (! file.existsAsFile())
    {
        errorOut = "Audio file does not exist.";
        return out;
    }

    bool ok = false;
   #if JUCE_WINDOWS
    if (preferJuceAudioDecoderFirst (file))
    {
        ok = decodeWindowViaJuceFormatManager (file, 0.0, kMaxExportTrackDurationSec, out, true, nullptr, errorOut)
          || decodeWindowViaMediaFoundation   (file, 0.0, kMaxExportTrackDurationSec, out, true, nullptr, errorOut);
    }
    else
    {
        ok = decodeWindowViaMediaFoundation   (file, 0.0, kMaxExportTrackDurationSec, out, true, nullptr, errorOut)
          || decodeWindowViaJuceFormatManager (file, 0.0, kMaxExportTrackDurationSec, out, true, nullptr, errorOut);
    }
   #else
    ok = decodeWindowViaJuceFormatManager (file, 0.0, kMaxExportTrackDurationSec, out, true, nullptr, errorOut);
   #endif

    if (ok && out.hasDecodedPcm())
    {
        out.hasDeferredFileSource = false;
        computeWaveformPeaks (out.stereoPcm, out.waveformPeaks);
        errorOut.clear();
        return out;
    }

    if (errorOut.isEmpty())
        errorOut = "Unsupported or unreadable audio file (supported: WAV, MP3, FLAC, OGG, M4A, AAC, WMA, AIFF, OPUS, MP4).";
    return {};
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
        const double t         = (double) i / (double) sr;
        const int    stepIdx   = static_cast<int> (std::floor (t / step16));
        const double stepT     = t - (double) stepIdx * step16;
        const int    stepInBar = stepIdx & 15;
        const int    barIdx    = (stepIdx / 16) & 3;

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

        const double hatDecay = ((stepInBar & 1) == 1) ? 45.0 : 80.0;
        const float hatAmp = static_cast<float> (std::exp (-stepT * hatDecay) * (((stepInBar & 1) == 1) ? 0.14 : 0.08));
        const float hat = (nextNoise() - 0.5f * nextNoise()) * hatAmp;
        const float hatPan = ((stepInBar & 1) == 1) ? 0.72f : 0.28f;

        const double bassHz = kBassHz[barIdx];
        bassPhase += bassHz / (double) sr;
        if (bassPhase >= 1.0) bassPhase -= 1.0;
        const double bassEnv = 0.55 + 0.45 * std::exp (-stepT * 9.0);
        const float bassSaw = static_cast<float> ((2.0 * bassPhase - 1.0) * 0.16 + std::sin (twoPi * bassPhase) * 0.22);
        const float bass = bassSaw * static_cast<float> (bassEnv);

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

        const double arpHz = kArpHz[stepIdx & 7];
        arpPhase += twoPi * arpHz / (double) sr;
        const double arpEnv = std::exp (-stepT * 16.0);
        const float arpSig = static_cast<float> ((std::sin (arpPhase) + 0.4 * std::sin (2.0 * arpPhase) + 0.2 * std::sin (3.0 * arpPhase)) * arpEnv * 0.14);
        const float arpPan = 0.5f + 0.42f * std::sin ((float) (t * 2.1));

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

juce::String makeDefaultExportVideoFilenameForTrack (const juce::String& rawTrackName,
                                                     VideoExportFormat fmt,
                                                     VideoExportResolution res,
                                                     int fps)
{
    juce::String stem = rawTrackName.trim();
    const int lastSlash = juce::jmax (stem.lastIndexOfChar ('/'), stem.lastIndexOfChar ('\\'));
    if (lastSlash >= 0)
        stem = stem.substring (lastSlash + 1);
    const int lastDot = stem.lastIndexOfChar ('.');
    if (lastDot > 0)
        stem = stem.substring (0, lastDot);

    juce::String sanitized;
    bool prevUnderscore = false;
    for (auto ptr = stem.getCharPointer(); ! ptr.isEmpty(); ++ptr)
    {
        const juce::juce_wchar cp = *ptr;
        const bool invalidFsChar = (cp < 32u)
                                || cp == '<' || cp == '>' || cp == ':' || cp == '"'
                                || cp == '/' || cp == '\\' || cp == '|' || cp == '?' || cp == '*';
        const bool isSep = invalidFsChar || juce::CharacterFunctions::isWhitespace (cp)
                        || cp == '(' || cp == ')' || cp == '[' || cp == ']';
        if (isSep)
        {
            if (! prevUnderscore && sanitized.isNotEmpty())
            {
                sanitized += "_";
                prevUnderscore = true;
            }
        }
        else if (cp == '_')
        {
            if (! prevUnderscore && sanitized.isNotEmpty())
            {
                sanitized += "_";
                prevUnderscore = true;
            }
        }
        else
        {
            sanitized += juce::String::charToString (cp);
            prevUnderscore = false;
        }

        if (sanitized.length() >= 48)
            break;
    }

    while (sanitized.endsWithChar ('_') || sanitized.endsWithChar ('.'))
        sanitized = sanitized.dropLastCharacters (1);
    while (sanitized.startsWithChar ('_') || sanitized.startsWithChar ('.'))
        sanitized = sanitized.substring (1);

    if (sanitized.isEmpty())
        sanitized = "Y2Kmeter_BeatMV";

    const char* ratioTag = (fmt == VideoExportFormat::portrait9x16) ? "9x16"
                         : (fmt == VideoExportFormat::square1x1)    ? "1x1"
                                                                    : "16x9";
    const char* resTag   = (res == VideoExportResolution::p4k) ? "4K"
                         : (res == VideoExportResolution::p2k) ? "2K"
                                                               : "1080p";
    const int safeFps    = sanitizeExportFpsForResolution (fps, res);

    return sanitized + "_Y2K_" + ratioTag + "_" + resTag + juce::String (safeFps) + ".mp4";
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
    y2k::ui::ModuleStickyBackup::ScopedSuppress stickySuppress;

    teardownOfflineWorkspace (false);

    offlineProc_ = std::make_unique<Y2KmeterAudioProcessor>();
    offlineProc_->setAnalysisInputGainDb (spec.inputGainDb);
    if (spec.fftSize >= 512)
        offlineProc_->getAnalyserHub().setMainFftSize (spec.fftSize);
    offlineProc_->prepareToPlay ((double) kExportTargetSampleRate, 512);
    offlineProc_->getAnalyserHub().setExternalFrameClock (true);

    offlineWorkspace_ = std::make_unique<ModuleWorkspace>();
    offlineWorkspace_->setLookAndFeel (&getPinkXPLookAndFeel());
    offlineWorkspace_->setChromeVisible (false, /*syncPureMeterMode=*/ spec.pureMeterMode);
    Y2KmeterAudioProcessor* procPtr = offlineProc_.get();
    const bool pluginHost = spec.isPluginHost;
    OfflineExportSpec factorySpecCopy;
    factorySpecCopy.hasWinampSnapshot = spec.hasWinampSnapshot;
    factorySpecCopy.winampSnapshot    = spec.winampSnapshot;
    offlineWorkspace_->setModuleFactory ([procPtr, pluginHost, factorySpecCopy] (ModuleType t) -> std::unique_ptr<ModulePanel>
    {
        return createOfflineModuleForExport (*procPtr, t, pluginHost, factorySpecCopy);
    });

    const int srcW = juce::jlimit (320, 2560, spec.sourceCanvasSize.x > 0 ? spec.sourceCanvasSize.x : 1108);
    const int srcH = juce::jlimit (240, 2560, spec.sourceCanvasSize.y > 0 ? spec.sourceCanvasSize.y : 610);
    srcW_ = srcW;
    srcH_ = srcH;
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

    for (const auto& fm : spec.floatingModules)
    {
        auto panel = createOfflineModuleForExport (*offlineProc_, fm.type, spec.isPluginHost, spec);
        if (panel == nullptr)
            continue;
        if (fm.type != ModuleType::winampPlayer && fm.moduleState.isValid())
            panel->restorePersistentState (fm.moduleState);
        else if (fm.type == ModuleType::winampPlayer && ! spec.hasWinampSnapshot && fm.moduleState.isValid())
        {
            WinampModule::ScopedPreviewMode previewGuard;
            panel->restorePersistentState (fm.moduleState);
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

    // Attach PinkXPLookAndFeel, software paint mode, and index Winamp / MilkDrop / VirtuPet panels (#06-exporter)
    offlineWinampPanels_.clear();
    offlineMilkdropPanels_.clear();
    offlineVirtuPetPanels_.clear();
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
            if (auto* pet = dynamic_cast<VirtuPetModule*> (m))
            {
                pet->setOfflineDeterministicClock (true);
                offlineVirtuPetPanels_.push_back (pet);
            }
        }
    }
    collectVirtuPetPanelsRecursive (offlineWorkspace_.get(), offlineVirtuPetPanels_);
    if (! offlineVirtuPetPanels_.empty() && offlineProc_ != nullptr)
    {
        offlineProc_->getAnalyserHub().retain (AnalyserHub::Kind::Loudness);
        offlineProc_->getAnalyserHub().retain (AnalyserHub::Kind::Spectrum);
        offlineProc_->getAnalyserHub().retain (AnalyserHub::Kind::Phase);
    }
    offlineWorkspace_->sendLookAndFeelChange();

    const double srcAspect = (double) srcW / (double) juce::jmax (1, srcH);
    const double dstAspect = (double) outW_ / (double) juce::jmax (1, outH_);
    const double aspectDiff = std::abs (srcAspect - dstAspect) / juce::jmax (0.01, dstAspect);

    const bool isGreenScreen = (spec.sourceBackdrop == PinkXP::BackdropMode::greenScreen);
    const bool isTransparent = (spec.sourceBackdrop == PinkXP::BackdropMode::transparent
                                || spec.sourceBackdrop == PinkXP::BackdropMode::transparentClickThrough);
    const bool isLightTheme  = (PinkXP::face.getPerceivedBrightness() >= 0.45f);
    usedLightMat_            = isLightTheme;
    isGreenScreenMat_        = isGreenScreen;
    bezelInnerCol_           = PinkXP::sel;
    bezelOuterCol_           = PinkXP::dark;

    const bool fullBleedFit  = (aspectDiff <= 0.14);
    drawFrameBezel_          = (! fullBleedFit && ! isGreenScreen);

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

    // 预烘焙模块显示区底纹（单次构造，逐帧 memcpy 零开销）：
    //   · Normal 模式：完整绘制桌面底图 + 画布底板 + 点阵（+ 可选 Grid），消除未被模块覆盖处的纯黑；
    //   · Full-bleed 同比例导出时直接从整帧底纹精确裁剪出 canvasDrawRc_，像素 100% 对齐无接缝；
    //   · GreenScreen 模式：铺满 #00FF00 抠像绿；
    //   · Transparent 模式：保持空图，让透明背景透出 staticBackdrop_ 展示垫板。
    cachedCanvasBackdrop_ = {};
    const bool includeCanvasSunkenAndDots = ! spec.pureMeterMode;
    const bool includeCanvasGrid          = offlineWorkspace_->isGridOverlayVisible();

    staticBackdrop_ = juce::Image (juce::Image::ARGB, outW_, outH_, true, juce::SoftwareImageType {});
    {
        juce::Graphics bg (staticBackdrop_);
        if (isGreenScreen)
        {
            bg.fillAll (juce::Colour (0xff00ff00));
            cachedCanvasBackdrop_ = juce::Image (juce::Image::ARGB, drawW, drawH, false, juce::SoftwareImageType {});
            juce::Graphics cg (cachedCanvasBackdrop_);
            cg.fillAll (PinkXP::chromaKeyGreen());
        }
        else if (! drawFrameBezel_ && ! isTransparent)
        {
            // Full-bleed 同比例导出：整帧按统一逻辑比例烘焙真实模块显示区底纹，再裁出 canvasDrawRc_ 实现 0 接缝
            const int fullBgW = juce::jmax (srcW, juce::roundToInt ((double) outW_ / juce::jmax (0.25, (double) canvasDrawScale_)));
            const int fullBgH = juce::jmax (srcH, juce::roundToInt ((double) outH_ / juce::jmax (0.25, (double) canvasDrawScale_)));
            const auto fullLogicalBg = renderModuleDisplayAreaBackdrop (
                fullBgW, fullBgH, includeCanvasSunkenAndDots, includeCanvasGrid, /*drawSunkenOuterBorder=*/ false);
            if (fullLogicalBg.isValid())
            {
                y2k::sharecard::blitImageSoftwareCrisp (staticBackdrop_,
                                                        staticBackdrop_.getBounds(),
                                                        fullLogicalBg,
                                                        false,
                                                        false);
                if (staticBackdrop_.getBounds().contains (canvasDrawRc_))
                {
                    cachedCanvasBackdrop_ = juce::Image (juce::Image::ARGB, drawW, drawH, false, juce::SoftwareImageType {});
                    const juce::Image::BitmapData srcBd (staticBackdrop_, juce::Image::BitmapData::readOnly);
                    juce::Image::BitmapData dstBd (cachedCanvasBackdrop_, juce::Image::BitmapData::writeOnly);
                    const size_t rowBytes = static_cast<size_t> (drawW) * static_cast<size_t> (dstBd.pixelStride);
                    for (int y = 0; y < drawH; ++y)
                        std::memcpy (dstBd.getLinePointer (y),
                                     srcBd.getPixelPointer (canvasDrawRc_.getX(), canvasDrawRc_.getY() + y),
                                     rowBytes);
                }
            }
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
                const int outerPad    = juce::jmax (10, juce::roundToInt (10.0 * resScale));
                const int outerStroke = juce::jmax (2,  juce::roundToInt (2.0  * resScale));
                const int tickOff     = juce::jmax (22, juce::roundToInt (22.0 * resScale));
                const int tickArm     = juce::jmax (6,  juce::roundToInt (6.0  * resScale));
                const int shadOff     = juce::jmax (8,  juce::roundToInt (8.0  * resScale));

                bg.setColour (isLightTheme ? PinkXP::dark.withAlpha (0.35f) : PinkXP::sel.withAlpha (0.40f));
                bg.drawRect (juce::Rectangle<int> (0, 0, outW_, outH_).reduced (outerPad), outerStroke);

                const juce::Colour crossCol = isLightTheme ? PinkXP::dark.withAlpha (0.50f) : PinkXP::sel.withAlpha (0.55f);
                drawCornerTick (bg, tickOff, tickOff, tickArm, crossCol);
                drawCornerTick (bg, outW_ - tickOff, tickOff, tickArm, crossCol);
                drawCornerTick (bg, tickOff, outH_ - tickOff, tickArm, crossCol);
                drawCornerTick (bg, outW_ - tickOff, outH_ - tickOff, tickArm, crossCol);

                bg.setColour (isLightTheme ? PinkXP::dark.withAlpha (0.85f) : juce::Colour (0xff050308));
                bg.fillRect (bezelFrameRc_.translated (shadOff, shadOff));

                const juce::Colour wellBg   = isLightTheme ? PinkXP::content : juce::Colour (0xff0f0a14);
                const juce::Colour wellGrid = isLightTheme ? PinkXP::dark.withAlpha (0.08f) : PinkXP::sel.withAlpha (0.14f);
                drawHardPixelGridMat (bg, canvasDrawRc_, wellBg, wellGrid, wellGridStep);
            }
            else
            {
                const juce::Colour wellBg   = isLightTheme ? PinkXP::content : juce::Colour (0xff0f0a14);
                const juce::Colour wellGrid = isLightTheme ? PinkXP::dark.withAlpha (0.08f) : PinkXP::sel.withAlpha (0.12f);
                drawHardPixelGridMat (bg, canvasDrawRc_, wellBg, wellGrid, wellGridStep);
            }

            if (! isTransparent)
            {
                const auto logicalCanvasBg = renderModuleDisplayAreaBackdrop (
                    srcW, srcH, includeCanvasSunkenAndDots, includeCanvasGrid, /*drawSunkenOuterBorder=*/ true);
                if (logicalCanvasBg.isValid())
                {
                    cachedCanvasBackdrop_ = juce::Image (juce::Image::ARGB, drawW, drawH, true, juce::SoftwareImageType {});
                    y2k::sharecard::blitImageSoftwareCrisp (cachedCanvasBackdrop_,
                                                            cachedCanvasBackdrop_.getBounds(),
                                                            logicalCanvasBg,
                                                            false,
                                                            false);
                }
            }
        }
    }

    if (spec.backgroundImageFile.existsAsFile() && ! spec.backgroundVideoFile.existsAsFile())
    {
        juce::String bgImgErr;
        const auto loadedBgImg = loadBackgroundImageFile (spec.backgroundImageFile, bgImgErr);
        if (! loadedBgImg.isValid())
        {
            errorOut = bgImgErr.isNotEmpty() ? bgImgErr : "Failed to load background image.";
            return false;
        }
        renderBackgroundOntoFrame (loadedBgImg, staticBackdrop_, outW_, outH_,
                                   spec.backgroundFit, spec.backgroundDim);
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
    offlineVirtuPetPanels_.clear();
    if (offlineWorkspace_ != nullptr)
    {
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
    cachedCanvasBackdrop_ = {};
    pendingFrameCtx_ = {};
    {
        std::lock_guard<std::mutex> lk (queueMutex_);
        freeCanvasPool_.clear();
        freePcmPool_.clear();
    }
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
    previewSpec.milkdropAsyncProvider    = {};
    previewSpec.milkdropFrameProvider    = {};
    previewSpec.onMilkdropExportStarted  = nullptr;
    previewSpec.onMilkdropExportFinished = nullptr;
    previewSpec.onPreviewFrame           = nullptr;

    y2k::ui::ModuleStickyBackup::ScopedSuppress stickySuppress;
    OfflineVideoExporter probe;
    probe.spec_ = previewSpec;
    const auto res = getFormatResolution (previewSpec.format, VideoExportResolution::p1080);
    probe.outW_ = res.x;
    probe.outH_ = res.y;

    juce::String err;
    if (! probe.initializeOfflineWorkspace (previewSpec, err) || probe.offlineWorkspace_ == nullptr)
    {
        probe.teardownOfflineWorkspace (false);
        return {};
    }

    static const LoadedExportAudio kCachedPreviewDemo = generateBuiltInDemoTrack (0.6);
    LoadedExportAudio tinySlice;
    const LoadedExportAudio* audioSrc = &kCachedPreviewDemo;

    const double requestedPreviewSec = (previewSpec.previewTimeSec >= 0.0)
                                           ? previewSpec.previewTimeSec
                                           : juce::jmax (0.0, previewSpec.trimStartSec);
    const double warmupSpanSec = (previewSpec.previewTimeSec >= 0.0) ? 0.55 : 0.18;

    if (previewSpec.audio.hasDecodedPcm())
    {
        audioSrc = &previewSpec.audio;
    }
    else if (previewSpec.audio.hasDeferredFileSource && previewSpec.audio.sourceFile.existsAsFile())
    {
        const double clampedT = juce::jlimit (0.0, juce::jmax (0.0, previewSpec.audio.durationSeconds - 0.02), requestedPreviewSec);
        const double s0 = juce::jmax (0.0, clampedT - warmupSpanSec);
        const double s1 = juce::jmin (previewSpec.audio.durationSeconds, juce::jmax (s0 + 0.18, clampedT + 0.05));
        juce::String sliceErr;
        tinySlice = previewSpec.audio;
        if (s1 > s0 && decodeAudioWindowForExport (previewSpec.audio.sourceFile, s0, s1, tinySlice, nullptr, sliceErr)
            && tinySlice.hasDecodedPcm())
        {
            audioSrc = &tinySlice;
        }
    }

    const int warmBlocks = (previewSpec.previewTimeSec >= 0.0) ? 48 : 14;
    const int64_t totalWarmSamps = (int64_t) warmBlocks * 512;
    const int64_t targetAbsSample = static_cast<int64_t> (std::llround (requestedPreviewSec * (double) kExportTargetSampleRate));
    const int64_t rawStartSample  = (previewSpec.previewTimeSec >= 0.0)
                                        ? juce::jmax<int64_t> (audioSrc->pcmWindowOffsetSamples, targetAbsSample - totalWarmSamps)
                                        : targetAbsSample;
    const int64_t startSample = (audioSrc != &kCachedPreviewDemo)
        ? juce::jlimit<int64_t> (0, juce::jmax<int64_t> (0, audioSrc->stereoPcm.getNumSamples() - 512),
                                 rawStartSample - audioSrc->pcmWindowOffsetSamples)
        : 0;

    std::vector<float> lastL (512, 0.0f), lastR (512, 0.0f);
    if (probe.offlineProc_ != nullptr && audioSrc->hasDecodedPcm())
    {
        const float* srcL = audioSrc->stereoPcm.getReadPointer (0);
        const float* srcR = audioSrc->stereoPcm.getReadPointer (1);
        const int bufN    = audioSrc->stereoPcm.getNumSamples();
        for (int b = 0; b < warmBlocks; ++b)
        {
            probe.scratchAudioBuf_.setSize (2, 512, false, false, true);
            float* dstL = probe.scratchAudioBuf_.getWritePointer (0);
            float* dstR = probe.scratchAudioBuf_.getWritePointer (1);
            for (int i = 0; i < 512; ++i)
            {
                const int64_t idx = startSample + (int64_t) b * 512 + i;
                const float sl = (idx >= 0 && idx < bufN) ? srcL[idx] : 0.0f;
                const float sr = (idx >= 0 && idx < bufN) ? srcR[idx] : 0.0f;
                dstL[i] = sl;
                dstR[i] = sr;
                if (b + 1 == warmBlocks)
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

    for (auto* pet : probe.offlineVirtuPetPanels_)
    {
        if (pet != nullptr)
        {
            pet->setSignalLevel01 (0.45f);
            pet->advanceOfflineTimeTo (0.0);
        }
    }

    for (auto* mdBase : probe.offlineMilkdropPanels_)
    {
        if (auto* md = dynamic_cast<OfflineMilkdropPanel*> (mdBase))
        {
            const auto cb = md->getContentBounds();
            const int mw  = juce::jmax (64, cb.getWidth());
            const int mh  = juce::jmax (64, cb.getHeight());
            md->feedWave (lastL.data(), lastR.data(), 512, 1.f/60.f);
            if (previewSpec.liveMilkdropSnapshot.isValid())
                md->setRenderedFrame (previewSpec.liveMilkdropSnapshot);
            else
                md->setRenderedFrame (renderBeatReactiveMilkdropFallback (lastL.data(), lastR.data(), 512, mw, mh,
                                                                          requestedPreviewSec > 0.0 ? requestedPreviewSec : 0.42));
        }
    }

    juce::Image dynamicBg;
    if (previewSpec.backgroundVideoFile.existsAsFile())
    {
        BackgroundVideoReader bgReader;
        juce::String bgErr;
        if (bgReader.open (previewSpec.backgroundVideoFile, bgErr))
        {
            juce::Image rawBg;
            if (bgReader.readFrameAtSeconds (requestedPreviewSec, previewSpec.backgroundLoop, rawBg) && rawBg.isValid())
                renderBackgroundOntoFrame (rawBg, dynamicBg, probe.outW_, probe.outH_,
                                           previewSpec.backgroundFit, previewSpec.backgroundDim);
        }
    }

    juce::Image srcCanvas;
    probe.renderSourceCanvasFrameInto (srcCanvas);

    juce::Image fullFrame (juce::Image::ARGB, probe.outW_, probe.outH_, true, juce::SoftwareImageType {});
    probe.compositeSourceOntoOutputFrame (srcCanvas, fullFrame, dynamicBg.isValid() ? &dynamicBg : nullptr);

    const int maxEdge = juce::jlimit (120, 3840, maxPreviewEdge);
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
    const DWORD qs = ::GetQueueStatus (QS_MOUSEBUTTON | QS_KEY | QS_SENDMESSAGE);
    return (HIWORD (qs) & (QS_MOUSEBUTTON | QS_KEY)) != 0
        || (LOWORD (qs) & QS_SENDMESSAGE) != 0;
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
        teardownOfflineWorkspace (false);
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
    mdExportDownscale_      = 1;
    mdFrameMsEma_           = 0.0;
    mdLastFrameMs_          = 0.0;
    mdDownscaleCooldown_    = 0;
    mdSlowStreak_           = 0;
    mdFastStreak_           = 0;
    mdTimeoutStreak_        = 0;
    mdAsyncDisabled_        = false;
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
    freeCanvasPool_.clear();
    freePcmPool_.clear();
    freeCanvasPool_.reserve (kMaxQueuedFrames + 2);
    freePcmPool_.reserve (kMaxQueuedFrames + 2);
    workerDecodedAudio_    = {};
    {
        std::lock_guard<std::mutex> lk (errorMutex_);
        lastError_.clear();
    }

    const bool needWorkerAudioDecode = (! spec_.audio.hasDecodedPcm()
                                        && spec_.audio.hasDeferredFileSource
                                        && spec_.audio.sourceFile.existsAsFile());
    if (needWorkerAudioDecode)
    {
        pendingDecodeStartSec_ = juce::jmax (0.0, spec_.trimStartSec - 1.0);
        pendingDecodeEndSec_   = juce::jmin (kMaxExportTrackDurationSec,
                                             juce::jmax (pendingDecodeStartSec_ + 0.1, spec_.trimEndSec + 0.05));
        workerDecodedAudio_    = spec_.audio;
        audioDecodeReady_.store (false, std::memory_order_release);
        warmupPrepared_        = false;
        warmTotalFrames_       = 0;
        warmFramesDone_        = 0;
    }
    else
    {
        audioDecodeReady_.store (true, std::memory_order_release);
        warmupPrepared_ = false;
    }

    juce::String initErr;
    if (! initializeOfflineWorkspace (spec_, initErr))
    {
        std::lock_guard<std::mutex> lk (errorMutex_);
        lastError_ = initErr.isNotEmpty() ? initErr : "Failed to initialize offline render workspace.";
        workerFailed_.store (true, std::memory_order_release);
        teardownOfflineWorkspace (false);
        return false;
    }

    if (! needWorkerAudioDecode)
    {
        prepareTrimPreRollWarmup();
        warmupPrepared_ = true;
    }

    pendingEncCfg_ = {};
    pendingEncCfg_.outputFile      = spec_.outputFile;
    pendingEncCfg_.width           = outW_;
    pendingEncCfg_.height          = outH_;
    pendingEncCfg_.fps             = spec_.fps;
    pendingEncCfg_.sampleRate      = kExportTargetSampleRate;
    pendingEncCfg_.numChannels     = 2;
    pendingEncCfg_.videoBitrateBps = (spec_.videoBitrateBpsOverride >= 1000000u)
                                         ? spec_.videoBitrateBpsOverride
                                         : recommendedVideoBitrateBps (spec_.resolution, spec_.fps);
    pendingEncCfg_.audioBitrateBps = 192000u;

    {
        std::lock_guard<std::mutex> lk (openMutex_);
        openReady_     = false;
        openSucceeded_ = false;
    }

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
        teardownOfflineWorkspace (false);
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
    if (trimStartSample_ <= 0 || offlineProc_ == nullptr || ! spec_.audio.hasDecodedPcm())
        return;

    const int64_t earliestAvail = spec_.audio.pcmWindowOffsetSamples;
    warmStartSample_  = juce::jmax<int64_t> (earliestAvail, trimStartSample_ - (int64_t) kExportTargetSampleRate);
    warmTotalSamples_ = trimStartSample_ - warmStartSample_;
    if (warmTotalSamples_ <= 0)
        return;

    warmTotalFrames_ = juce::jmax (1, static_cast<int> (std::llround (
        ((double) warmTotalSamples_ / (double) kExportTargetSampleRate) * (double) spec_.fps)));
}

bool OfflineVideoExporter::stepTrimPreRollWarmup (int maxSteps)
{
    if (warmFramesDone_ >= warmTotalFrames_ || offlineProc_ == nullptr || ! spec_.audio.hasDecodedPcm())
        return true;

    const float*  srcL      = spec_.audio.stereoPcm.getReadPointer (0);
    const float*  srcR      = spec_.audio.stereoPcm.getReadPointer (1);
    const int64_t winOffset = spec_.audio.pcmWindowOffsetSamples;
    const int64_t bufCount  = spec_.audio.stereoPcm.getNumSamples();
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
                const int64_t localIdx = (warmStartSample_ + w0 + offset + i) - winOffset;
                dstL[i] = (localIdx >= 0 && localIdx < bufCount) ? srcL[localIdx] : 0.0f;
                dstR[i] = (localIdx >= 0 && localIdx < bufCount) ? srcR[localIdx] : 0.0f;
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
    const int dstW = juce::jmax (64, canvasDrawRc_.getWidth());
    const int dstH = juce::jmax (64, canvasDrawRc_.getHeight());
    const bool hasBackdrop = cachedCanvasBackdrop_.isValid()
                          && cachedCanvasBackdrop_.getWidth()  == dstW
                          && cachedCanvasBackdrop_.getHeight() == dstH;
    if (! dst.isValid()
        || dst.getWidth()  != dstW
        || dst.getHeight() != dstH
        || dst.getFormat() != juce::Image::ARGB
        || dst.getReferenceCount() > 1)
    {
        dst = juce::Image (juce::Image::ARGB, dstW, dstH, ! hasBackdrop, juce::SoftwareImageType {});
    }
    else if (! hasBackdrop)
    {
        dst.clear ({ 0, 0, dstW, dstH });
    }
    if (hasBackdrop)
    {
        const juce::Image::BitmapData srcBd (cachedCanvasBackdrop_, juce::Image::BitmapData::readOnly);
        juce::Image::BitmapData dstBd (dst, juce::Image::BitmapData::writeOnly);
        const size_t rowBytes = static_cast<size_t> (dstW) * static_cast<size_t> (dstBd.pixelStride);
        for (int y = 0; y < dstH; ++y)
            std::memcpy (dstBd.getLinePointer (y), srcBd.getLinePointer (y), rowBytes);
    }
    juce::Graphics g (dst);
    const float sx = static_cast<float> (dstW) / static_cast<float> (juce::jmax (1, srcW_));
    const float sy = static_cast<float> (dstH) / static_cast<float> (juce::jmax (1, srcH_));
    g.addTransform (juce::AffineTransform::scale (sx, sy));
    offlineWorkspace_->paintEntireComponent (g, true);
}

void OfflineVideoExporter::compositeSourceOntoOutputFrame (const juce::Image& srcCanvas,
                                                           juce::Image& outFullFrame,
                                                           const juce::Image* dynamicBackdrop) const
{
    if (! outFullFrame.isValid() || outFullFrame.getWidth() != outW_ || outFullFrame.getHeight() != outH_)
        outFullFrame = juce::Image (juce::Image::ARGB, outW_, outH_, true, juce::SoftwareImageType {});

    const juce::Image& activeBackdrop = (dynamicBackdrop != nullptr && dynamicBackdrop->isValid()
                                         && dynamicBackdrop->getWidth() == outW_ && dynamicBackdrop->getHeight() == outH_)
                                            ? *dynamicBackdrop
                                            : staticBackdrop_;

    if (activeBackdrop.isValid() && activeBackdrop.getWidth() == outW_ && activeBackdrop.getHeight() == outH_)
    {
        const juce::Image::BitmapData srcBd (activeBackdrop, juce::Image::BitmapData::readOnly);
        juce::Image::BitmapData dstBd (outFullFrame, juce::Image::BitmapData::writeOnly);
        const size_t rowBytes = (size_t) outW_ * (size_t) dstBd.pixelStride;
        for (int y = 0; y < outH_; ++y)
            std::memcpy (dstBd.getLinePointer (y), srcBd.getLinePointer (y), rowBytes);
    }

    const bool alphaBlend = (spec_.sourceBackdrop == PinkXP::BackdropMode::transparent
                             || spec_.sourceBackdrop == PinkXP::BackdropMode::transparentClickThrough);
    const uint32_t overlayOp255 = alphaBlend
                                      ? static_cast<uint32_t> (juce::jlimit (12, 255, juce::roundToInt (spec_.overlayOpacity * 255.0f)))
                                      : 255u;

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
        else if (srcBd.pixelFormat == juce::Image::ARGB && srcBd.pixelStride == 4
                 && dstBd.pixelFormat == juce::Image::ARGB && dstBd.pixelStride == 4)
        {
            const bool greenKey = isGreenScreenMat_;
            for (int y = 0; y < ch; ++y)
            {
                const auto* srcRow = reinterpret_cast<const juce::PixelARGB*> (srcBd.getLinePointer (y));
                auto* dstRow = reinterpret_cast<juce::PixelARGB*> (dstBd.getLinePointer (oy + y)) + ox;

                for (int x = 0; x < cw; ++x)
                {
                    const juce::PixelARGB sp = srcRow[x];
                    const uint32_t rawA = sp.getAlpha();
                    if (rawA == 0u)
                    {
                        if (! alphaBlend)
                            dstRow[x].setARGB (255u, 0u, 0u, 0u);
                        continue;
                    }

                    const uint32_t a = (overlayOp255 == 255u) ? rawA : ((rawA * overlayOp255 + 127u) / 255u);
                    if (a == 255u)
                    {
                        if (greenKey && sp.getGreen() >= 245u && sp.getRed() <= 12u && sp.getBlue() <= 12u)
                            continue;
                        dstRow[x] = sp;
                    }
                    else if (a == 0u)
                    {
                        if (! alphaBlend)
                            dstRow[x].setARGB (255u, 0u, 0u, 0u);
                    }
                    else
                    {
                        juce::PixelARGB su (sp);
                        if (rawA < 255u)
                            su.unpremultiply();
                        const uint32_t sr = su.getRed();
                        const uint32_t sg = su.getGreen();
                        const uint32_t sb = su.getBlue();
                        if (greenKey && sg >= 245u && sr <= 12u && sb <= 12u)
                            continue;
                        if (! alphaBlend)
                        {
                            dstRow[x].setARGB (255u, (uint8_t) sr, (uint8_t) sg, (uint8_t) sb);
                        }
                        else
                        {
                            juce::PixelARGB du (dstRow[x]);
                            if (du.getAlpha() < 255u)
                                du.unpremultiply();
                            const uint32_t inv = 255u - a;
                            const uint8_t r = (uint8_t) ((sr * a + (uint32_t) du.getRed()   * inv + 127u) / 255u);
                            const uint8_t g = (uint8_t) ((sg * a + (uint32_t) du.getGreen() * inv + 127u) / 255u);
                            const uint8_t b = (uint8_t) ((sb * a + (uint32_t) du.getBlue()  * inv + 127u) / 255u);
                            dstRow[x].setARGB (255u, r, g, b);
                        }
                    }
                }
            }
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

    const float*  srcL      = spec_.audio.stereoPcm.getReadPointer (0);
    const float*  srcR      = spec_.audio.stereoPcm.getReadPointer (1);
    const int64_t winOffset = spec_.audio.pcmWindowOffsetSamples;
    const int64_t bufCount  = spec_.audio.stereoPcm.getNumSamples();

    ctx.frameIndex       = fIdx;
    ctx.audioStartSample = relStart;
    ctx.frameSamps       = frameSamps;
    if (ctx.pcm16Stereo.capacity() == 0)
    {
        std::lock_guard<std::mutex> lk (queueMutex_);
        if (! freePcmPool_.empty())
        {
            ctx.pcm16Stereo = std::move (freePcmPool_.back());
            freePcmPool_.pop_back();
        }
    }
    ctx.pcm16Stereo.assign ((size_t) frameSamps * 2u, 0);
    ctx.frameL.assign ((size_t) frameSamps, 0.0f);
    ctx.frameR.assign ((size_t) frameSamps, 0.0f);
    ctx.pcmInterleaved.clear();
    if (! offlineMilkdropPanels_.empty())
        ctx.pcmInterleaved.assign ((size_t) frameSamps * 2u, 0.0f);

    float rmsAcc = 0.0f;
    int offset = 0;
    while (offset < frameSamps)
    {
        const int chunk = juce::jmin (512, frameSamps - offset);
        scratchAudioBuf_.setSize (2, chunk, false, false, true);
        float* dstL = scratchAudioBuf_.getWritePointer (0);
        float* dstR = scratchAudioBuf_.getWritePointer (1);

        for (int i = 0; i < chunk; ++i)
        {
            const int64_t srcPos   = trimStartSample_ + relStart + offset + i;
            const int64_t localIdx = srcPos - winOffset;
            const bool    inRange  = (srcPos >= 0 && srcPos < trimEndSample_ && localIdx >= 0 && localIdx < bufCount);
            const float sl = inRange ? srcL[localIdx] : 0.0f;
            const float sr = inRange ? srcR[localIdx] : 0.0f;
            dstL[i] = sl;
            dstR[i] = sr;
            const float mono = 0.5f * (sl + sr);
            rmsAcc += mono * mono;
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

    const double dtSec          = 1.0 / static_cast<double> (spec_.fps);
    const double elapsedSec     = static_cast<double> (fIdx) * dtSec;
    simTimeSec_                 = simTimeOffsetSec_ + static_cast<double> (fIdx + 1) * dtSec;
    ctx.simTimeSec              = simTimeSec_;
    offlineProc_->getAnalyserHub().dispatchFrameNow (simTimeSec_);

    for (auto* wa : offlineWinampPanels_)
        if (wa != nullptr)
            wa->stepOfflineExportFrame (dtSec, ctx.frameL.data(), ctx.frameR.data(), frameSamps, elapsedSec);

    // #06-exporter + Audio-Reactive VirtuPet: Deterministic per-frame offline clock & full 3-band + TruePeak telemetry
    if (! offlineVirtuPetPanels_.empty())
    {
        const float rms   = (frameSamps > 0) ? std::sqrt (rmsAcc / static_cast<float> (frameSamps)) : 0.0f;
        const float sig01 = juce::jlimit (0.0f, 1.0f, rms * 3.0f);
        VirtuPetModule::AudioTelemetry petTelem;
        petTelem.rmsLevel01 = sig01;
        if (auto hubFrame = offlineProc_->getAnalyserHub().getLatestFrame())
        {
            if (hubFrame->has (AnalyserHub::Kind::Loudness))
            {
                const float rL = juce::Decibels::decibelsToGain (hubFrame->loudness.rmsL, -144.0f);
                const float rR = juce::Decibels::decibelsToGain (hubFrame->loudness.rmsR, -144.0f);
                petTelem.rmsLevel01 = juce::jlimit (0.0f, 1.0f, juce::jmax (sig01, juce::jmax (rL, rR)));
                petTelem.truePeakDb = juce::jmax (hubFrame->loudness.truePeakL, hubFrame->loudness.truePeakR);
                const float sumLR = rL + rR;
                if (sumLR > 1.0e-5f)
                    petTelem.stereoBalance = juce::jlimit (-1.0f, 1.0f, (rR - rL) / sumLR);
            }
            if (hubFrame->has (AnalyserHub::Kind::Spectrum))
            {
                auto bandEnergy = [&] (int i0, int i1) -> float
                {
                    float sum = 0.0f, pk = 0.0f;
                    const int lo = juce::jlimit (0, AnalyserHub::spectrumBins - 1, i0);
                    const int hi = juce::jlimit (lo, AnalyserHub::spectrumBins - 1, i1);
                    for (int bi = lo; bi <= hi; ++bi)
                    {
                        const float v = juce::jlimit (0.0f, 1.0f, hubFrame->spectrumData[(size_t) bi]);
                        sum += v;
                        if (v > pk) pk = v;
                    }
                    const float avg = sum / (float) juce::jmax (1, hi - lo + 1);
                    return juce::jlimit (0.0f, 1.0f, pk * 0.55f + avg * 0.45f);
                };
                // Match live PluginEditor VirtuPet spectrum bands (10..15 / 20..64 / 75..118)
                // to reject speech fundamentals while reacting crisply to kick/snare/hats.
                petTelem.bassEnergy01 = bandEnergy (10, 15);
                petTelem.midEnergy01  = bandEnergy (20, 64);
                petTelem.highEnergy01 = bandEnergy (75, 118);
                petTelem.hasSpectrum  = true;
            }
        }
        const double petSimTimeSeconds = static_cast<double> (fIdx) / static_cast<double> (juce::jmax (1, spec_.fps));
        for (auto* pet : offlineVirtuPetPanels_)
        {
            if (pet != nullptr)
            {
                pet->setAudioTelemetry (petTelem);
                pet->advanceOfflineTimeTo (petSimTimeSeconds);
            }
        }
    }

    ctx.mdWidth  = 0;
    ctx.mdHeight = 0;
    for (auto* mdBase : offlineMilkdropPanels_)
    {
        if (auto* md = dynamic_cast<OfflineMilkdropPanel*> (mdBase))
        {
            const auto cb = md->getContentBounds();
            md->feedWave (ctx.frameL.data(), ctx.frameR.data(), frameSamps, (float) dtSec);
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
    {
        std::lock_guard<std::mutex> lk (queueMutex_);
        if (! freeCanvasPool_.empty())
        {
            qf.srcCanvasFrame = std::move (freeCanvasPool_.back());
            freeCanvasPool_.pop_back();
        }
    }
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

int OfflineVideoExporter::milkdropExportRequestWidth (int reqW) const noexcept
{
    const int s = juce::jmax (1, mdExportDownscale_);
    // 降采样后必须仍 ≥64（projectM 与 FBO 校验的下限），否则宁可保持原尺寸，
    //   避免宽高被各自夹紧后长宽比失真。
    return (reqW <= 0 || reqW / s < 64) ? reqW : reqW / s;
}

int OfflineVideoExporter::milkdropExportRequestHeight (int reqH) const noexcept
{
    const int s = juce::jmax (1, mdExportDownscale_);
    return (reqH <= 0 || reqH / s < 64) ? reqH : reqH / s;
}

double OfflineVideoExporter::milkdropWaitTimeoutMs() const noexcept
{
    // 单帧实测耗时 × 3 + 500ms 余量，夹在 2s~4s。
    //   原来死写 2000ms：4K + 重预设一帧 >2s 时每帧都被判超时 → 丢弃成 fallback 帧，
    //   进度条一直在爬却永远到不了终点，正是"导出一段时间就卡住"的现场。
    return juce::jlimit (2000.0, 4000.0, mdLastFrameMs_ * 3.0 + 500.0);
}

void OfflineVideoExporter::noteMilkdropExportFrameMs (double frameMs, bool timedOut)
{
    if (frameMs > 0.0)
    {
        mdLastFrameMs_ = frameMs;
        mdFrameMsEma_  = (mdFrameMsEma_ <= 0.0) ? frameMs : mdFrameMsEma_ * 0.7 + frameMs * 0.3;
    }

    if (timedOut)
    {
        // 连续超时说明 GL 侧根本来不及出帧（或上下文不在出帧）。降档没用就直接停用
        //   GPU 取帧，退回 CPU fallback，保证导出一定能走完，而不是整晚卡住。
        if (++mdTimeoutStreak_ >= 8 && ! mdAsyncDisabled_)
        {
            mdAsyncDisabled_ = true;
            Y2K_LOG ("[Export] MilkDrop GPU frames disabled after " + juce::String (mdTimeoutStreak_)
                     + " consecutive timeouts (" + juce::String (mdLastFrameMs_, 0) + "ms/frame)");
        }
    }
    else
    {
        mdTimeoutStreak_ = 0;
    }

    if (mdFrameMsEma_ <= 0.0)
        return;

    if (mdDownscaleCooldown_ > 0)
    {
        --mdDownscaleCooldown_;
        return;
    }

    // 预算：只有"慢到明显不正常"才降渲染尺寸（≥120ms/帧）。CPU 侧的 per_pixel
    //   解释执行已由 GL 线程的网格阶梯处理，这里只兜底 GPU/回读侧，避免双重降质。
    const double budget = juce::jmax (120.0, 2000.0 / (double) juce::jmax (1, spec_.fps));

    if (mdFrameMsEma_ > budget && mdExportDownscale_ < 4)
    {
        mdFastStreak_ = 0;
        if (++mdSlowStreak_ >= 3)
        {
            const int next = (mdExportDownscale_ == 1) ? 2 : 4;
            Y2K_LOG ("[Export] MilkDrop render 1/" + juce::String (mdExportDownscale_)
                     + " -> 1/" + juce::String (next) + " (" + juce::String (mdFrameMsEma_, 0)
                     + "ms/frame, budget " + juce::String (budget, 0) + "ms)");
            mdExportDownscale_   = next;
            mdSlowStreak_        = 0;
            mdFrameMsEma_        = 0.0;
            mdDownscaleCooldown_ = 3;
        }
    }
    else if (mdExportDownscale_ > 1 && mdFrameMsEma_ < budget * 0.25)
    {
        mdSlowStreak_ = 0;
        if (++mdFastStreak_ >= 600)   // 约 10s 大幅富余才升回清晰度，避免来回抖
        {
            const int next = (mdExportDownscale_ == 4) ? 2 : 1;
            Y2K_LOG ("[Export] MilkDrop render 1/" + juce::String (mdExportDownscale_)
                     + " -> 1/" + juce::String (next) + " (" + juce::String (mdFrameMsEma_, 0)
                     + "ms/frame)");
            mdExportDownscale_   = next;
            mdFastStreak_        = 0;
            mdFrameMsEma_        = 0.0;
            mdDownscaleCooldown_ = 3;
        }
    }
    else
    {
        mdSlowStreak_ = 0;
        mdFastStreak_ = 0;
    }
}

void OfflineVideoExporter::renderNextFrameAndEnqueue()
{
    if (! warmupPrepared_)
    {
        spec_.audio.stereoPcm              = std::move (workerDecodedAudio_.stereoPcm);
        spec_.audio.pcmWindowOffsetSamples = workerDecodedAudio_.pcmWindowOffsetSamples;
        prepareTrimPreRollWarmup();
        warmupPrepared_ = true;
    }

    stepTrimPreRollWarmup (0);

    auto& ctx = pendingFrameCtx_;
    prepareFrameDspAndWinamp (producedFrames_, ctx);

    juce::Image mdImg;
    if (! offlineMilkdropPanels_.empty())
    {
        if (spec_.milkdropAsyncProvider.isValid() && ctx.mdWidth > 0 && ctx.mdHeight > 0
            && ! mdAsyncDisabled_)
        {
            MilkdropFrameRequest req;
            req.pcmInterleaved = ctx.pcmInterleaved.data();
            req.numFrames      = ctx.frameSamps;
            req.width          = milkdropExportRequestWidth (ctx.mdWidth);
            req.height         = milkdropExportRequestHeight (ctx.mdHeight);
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
                    if (juce::Time::getMillisecondCounterHiRes() - tStart >= milkdropWaitTimeoutMs())
                    {
                        if (spec_.milkdropAsyncProvider.cancelPending)
                            spec_.milkdropAsyncProvider.cancelPending();
                        mdImg = juce::Image {};
                        noteMilkdropExportFrameMs (juce::Time::getMillisecondCounterHiRes() - tStart, true);
                        break;
                    }
                    juce::Thread::sleep (1);
                }
                if (mdImg.isValid())
                    noteMilkdropExportFrameMs (juce::Time::getMillisecondCounterHiRes() - tStart, false);
            }
        }
        else if (spec_.milkdropFrameProvider && ctx.mdWidth > 0 && ctx.mdHeight > 0)
        {
            mdImg = spec_.milkdropFrameProvider (ctx.pcmInterleaved.data(), ctx.frameSamps,
                                                 milkdropExportRequestWidth (ctx.mdWidth),
                                                 milkdropExportRequestHeight (ctx.mdHeight),
                                                 ctx.simTimeSec);
        }
    }

    finishAndEnqueueFrame (ctx, mdImg);
}

bool OfflineVideoExporter::pumpInteractiveSlice (double maxWallMs)
{
    if (! running_.load (std::memory_order_acquire))
        return false;

    if (cancelRequested_.load (std::memory_order_acquire)
        || workerFailed_.load (std::memory_order_acquire))
    {
        stopAndJoinWorker (true);
        return false;
    }

    // Wait non-blockingly while encoderThread_ finishes decoding the selected [trimStart, trimEnd] audio window
    if (! audioDecodeReady_.load (std::memory_order_acquire))
    {
        lastInteractivePaintMs_ = 0.0;
        return true;
    }

    if (! warmupPrepared_)
    {
        spec_.audio.stereoPcm              = std::move (workerDecodedAudio_.stereoPcm);
        spec_.audio.pcmWindowOffsetSamples = workerDecodedAudio_.pcmWindowOffsetSamples;
        prepareTrimPreRollWarmup();
        warmupPrepared_ = true;
    }

    if (hasPendingOsUserInput() && consecutiveInputYields_ < kMaxConsecutiveInputYields)
    {
        ++consecutiveInputYields_;
        lastInteractivePaintMs_ = 0.0;
        return true;
    }
    consecutiveInputYields_ = 0;

    if (warmFramesDone_ < warmTotalFrames_)
    {
        const double t0 = juce::Time::getMillisecondCounterHiRes();
        const double sliceBudgetMs = juce::jmax (4.0, maxWallMs);
        int steps = 0;
        while (warmFramesDone_ < warmTotalFrames_ && steps < 8)
        {
            stepTrimPreRollWarmup (1);
            ++steps;
            if ((juce::Time::getMillisecondCounterHiRes() - t0) >= sliceBudgetMs)
                break;
            if (steps >= 1
                && (cancelRequested_.load (std::memory_order_acquire)
                    || ((juce::Time::getMillisecondCounterHiRes() - t0) >= 4.0 && hasPendingOsUserInput())))
                break;
        }
        lastInteractivePaintMs_ = juce::jmax (0.0, juce::Time::getMillisecondCounterHiRes() - t0);
        return true;
    }

    if (producedFrames_ < totalFrames_)
    {
        {
            std::lock_guard<std::mutex> lk (queueMutex_);
            if (pendingQueue_.size() >= kMaxQueuedFrames)
            {
                lastInteractivePaintMs_ = 0.0;
                return true;
            }
        }

        const double t0 = juce::Time::getMillisecondCounterHiRes();

        if (! offlineMilkdropPanels_.empty() && spec_.milkdropAsyncProvider.isValid()
            && ! mdAsyncDisabled_)
        {
            if (! mdAsyncPending_)
            {
                prepareFrameDspAndWinamp (producedFrames_, pendingFrameCtx_);
                MilkdropFrameRequest req;
                req.pcmInterleaved = pendingFrameCtx_.pcmInterleaved.data();
                req.numFrames      = pendingFrameCtx_.frameSamps;
                req.width          = milkdropExportRequestWidth (pendingFrameCtx_.mdWidth);
                req.height         = milkdropExportRequestHeight (pendingFrameCtx_.mdHeight);
                req.exportFps      = spec_.fps;
                req.simTimeSec     = pendingFrameCtx_.simTimeSec;

                if (req.width > 0 && req.height > 0 && spec_.milkdropAsyncProvider.submit (req))
                {
                    mdAsyncPending_   = true;
                    mdPendingSinceMs_ = t0;
                    juce::Image fastImg;
                    const auto fastRes = spec_.milkdropAsyncProvider.poll (fastImg);
                    if (fastRes == MilkdropPollResult::pending)
                    {
                        lastInteractivePaintMs_ = juce::jmax (0.0, juce::Time::getMillisecondCounterHiRes() - t0);
                        return true;
                    }
                    mdAsyncPending_ = false;
                    noteMilkdropExportFrameMs (juce::Time::getMillisecondCounterHiRes() - mdPendingSinceMs_, false);
                    finishAndEnqueueFrame (pendingFrameCtx_, fastRes == MilkdropPollResult::ready ? fastImg : juce::Image {});
                    lastInteractivePaintMs_ = juce::jmax (0.0, juce::Time::getMillisecondCounterHiRes() - t0);
                    return true;
                }
                else
                {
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
                    if ((t0 - mdPendingSinceMs_) < milkdropWaitTimeoutMs())
                    {
                        lastInteractivePaintMs_ = 0.0;
                        return true;
                    }
                    if (spec_.milkdropAsyncProvider.cancelPending)
                        spec_.milkdropAsyncProvider.cancelPending();
                    mdAsyncPending_ = false;
                    noteMilkdropExportFrameMs (t0 - mdPendingSinceMs_, true);
                    finishAndEnqueueFrame (pendingFrameCtx_, {});
                    lastInteractivePaintMs_ = juce::jmax (0.0, juce::Time::getMillisecondCounterHiRes() - t0);
                    return true;
                }
                mdAsyncPending_ = false;
                noteMilkdropExportFrameMs (t0 - mdPendingSinceMs_, false);
                finishAndEnqueueFrame (pendingFrameCtx_, res == MilkdropPollResult::ready ? polledImg : juce::Image {});
                lastInteractivePaintMs_ = juce::jmax (0.0, juce::Time::getMillisecondCounterHiRes() - t0);
                return true;
            }
        }

        renderNextFrameAndEnqueue();
        lastInteractivePaintMs_ = juce::jmax (0.0, juce::Time::getMillisecondCounterHiRes() - t0);
        return true;
    }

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
    bool signaledOpen = false;

    auto signalOpenResult = [this, &signaledOpen] (bool succeeded)
    {
        if (signaledOpen)
            return;
        {
            std::lock_guard<std::mutex> lk (openMutex_);
            openSucceeded_ = succeeded;
            openReady_     = true;
        }
        signaledOpen = true;
        openCv_.notify_all();
    };

    try
    {
        if (! encoder_.open (pendingEncCfg_))
        {
            {
                std::lock_guard<std::mutex> lk (errorMutex_);
                lastError_ = encoder_.getLastError();
            }
            signalOpenResult (false);
            return;
        }

        BackgroundVideoReader bgVideoReader;
        if (spec_.backgroundVideoFile.existsAsFile())
        {
            juce::String bgErr;
            if (! bgVideoReader.open (spec_.backgroundVideoFile, bgErr))
            {
                {
                    std::lock_guard<std::mutex> lk (errorMutex_);
                    lastError_ = bgErr.isNotEmpty() ? bgErr : "Failed to open background video.";
                }
                encoder_.abort();
                signalOpenResult (false);
                return;
            }
        }

        usedHwEncoder_.store (encoder_.usedHardwareEncoder(), std::memory_order_release);
        signalOpenResult (true);

        // #08: Decode ONLY the selected [trimStartSec, trimEndSec] (+1s DSP pre-roll) window directly on worker thread!
        if (! audioDecodeReady_.load (std::memory_order_acquire))
        {
            juce::String decErr;
            const bool decOk = decodeAudioWindowForExport (workerDecodedAudio_.sourceFile,
                                                           pendingDecodeStartSec_,
                                                           pendingDecodeEndSec_,
                                                           workerDecodedAudio_,
                                                           &cancelRequested_,
                                                           decErr);
            if (! decOk)
            {
                {
                    std::lock_guard<std::mutex> qlk (queueMutex_);
                    if (! cancelRequested_.load (std::memory_order_acquire))
                    {
                        std::lock_guard<std::mutex> lk (errorMutex_);
                        lastError_ = decErr.isNotEmpty() ? decErr : "Failed to decode selected audio trim window.";
                        workerFailed_.store (true, std::memory_order_release);
                    }
                }
                encoder_.abort();
                queueCv_.notify_all();
                return;
            }

            {
                std::lock_guard<std::mutex> qlk (queueMutex_);
                audioDecodeReady_.store (true, std::memory_order_release);
            }
            queueCv_.notify_all();
        }

        std::vector<uint8_t> nv12Buf;
        juce::Image fullFrame (juce::Image::ARGB, outW_, outH_, true, juce::SoftwareImageType {});
        juce::Image bgRawFrame;
        juce::Image bgScaledFrame;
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

            const juce::Image* dynamicBgPtr = nullptr;
            if (bgVideoReader.isOpen())
            {
                const double bgSec = spec_.trimStartSec
                                   + static_cast<double> (item.frameIndex) / static_cast<double> (juce::jmax (1, spec_.fps));
                if (bgVideoReader.readFrameAtSeconds (bgSec, spec_.backgroundLoop, bgRawFrame) && bgRawFrame.isValid())
                {
                    renderBackgroundOntoFrame (bgRawFrame, bgScaledFrame, outW_, outH_,
                                               spec_.backgroundFit, spec_.backgroundDim);
                    dynamicBgPtr = &bgScaledFrame;
                }
            }

            compositeSourceOntoOutputFrame (item.srcCanvasFrame, fullFrame, dynamicBgPtr);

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

            {
                std::lock_guard<std::mutex> lk (queueMutex_);
                if (item.srcCanvasFrame.isValid()
                    && item.srcCanvasFrame.getReferenceCount() == 1
                    && freeCanvasPool_.size() < kMaxQueuedFrames + 2)
                {
                    freeCanvasPool_.push_back (std::move (item.srcCanvasFrame));
                }
                if (item.pcm16Stereo.capacity() > 0
                    && freePcmPool_.size() < kMaxQueuedFrames + 2)
                {
                    item.pcm16Stereo.clear();
                    freePcmPool_.push_back (std::move (item.pcm16Stereo));
                }
            }
        }

        // 无论因何退出循环都唤醒生产者：worker 失败时若不通知，主线程会永久停在
        //   finishAndEnqueueFrame 的"队列已满"等待里 —— 导出进度条卡在同一处永不结束。
        queueCv_.notify_all();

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
    catch (const std::exception& ex)
    {
        {
            std::lock_guard<std::mutex> lk (errorMutex_);
            lastError_ = juce::String ("Video encoder error: ") + juce::String (ex.what());
        }
        workerFailed_.store (true, std::memory_order_release);
        finalizing_.store (false, std::memory_order_release);
        encoder_.abort();
        signalOpenResult (false);
        queueCv_.notify_all();
    }
    catch (...)
    {
        {
            std::lock_guard<std::mutex> lk (errorMutex_);
            lastError_ = "Unexpected video encoder error.";
        }
        workerFailed_.store (true, std::memory_order_release);
        finalizing_.store (false, std::memory_order_release);
        encoder_.abort();
        signalOpenResult (false);
        queueCv_.notify_all();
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

    if (encoderThread_.joinable())
        encoderThread_.join();

    {
        std::lock_guard<std::mutex> lk (queueMutex_);
        pendingQueue_.clear();
        freeCanvasPool_.clear();
        freePcmPool_.clear();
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

    // Wait for worker-thread windowed audio decode if deferred
    {
        std::unique_lock<std::mutex> lk (queueMutex_);
        queueCv_.wait (lk, [this]()
        {
            return audioDecodeReady_.load (std::memory_order_acquire)
                || cancelRequested_.load (std::memory_order_acquire)
                || workerFailed_.load (std::memory_order_acquire);
        });
    }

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
