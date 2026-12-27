#include "LiveVisualModule.h"
#include "source/ui/palette/ModulePalette.h"
#include "source/analysis/BandSplit.h"
#include "source/ui/modules/LabRenderUtils.h"
#include <cmath>

namespace
{
using Channel = LiveVisualModule::Channel;

float rms (const float* signal, int count)
{
    double sum = 0;
    for (int i = 0; i < count; ++i)
        sum += (double) signal[i] * signal[i];
    return std::isfinite (sum) ? (float) std::sqrt (sum / count) : 0.0f;
}

// Soft compression keeps both quiet passages and loud kicks moving. No
// cross-channel gain normalisation, so a pan stays visible at every level.
float energy (float value, float knee)
{
    value = std::max (0.0f, value - 0.0001f);
    return value / (knee + value);
}

float follow (float previous, float target, float dt, float attack, float release)
{
    const float tau = target > previous ? attack : release;
    const float v = target + (previous - target) * std::exp (-dt / tau);
    return std::abs (v) < 0.0001f ? 0.0f : v;
}

void update (Channel& c, const Channel& input, float dt)
{
    const float impulse = std::clamp (3.4f * (input.low - c.low) - 0.075f, 0.0f, 1.0f);
    c.hit   = std::max (impulse, follow (c.hit, 0, dt, .01f, .085f));
    c.low   = follow (c.low,   input.low,   dt, .016f, .150f);
    c.mid   = follow (c.mid,   input.mid,   dt, .021f, .113f);
    c.high  = follow (c.high,  input.high,  dt, .007f, .065f);
    c.level = follow (c.level, input.level, dt, .014f, .115f);
    c.wave  = input.wave;
}
}

struct LiveVisualModule::Analysis
{
    // 54 ms at up to 192 kHz. The first 12 ms prime the crossover filters
    // on every independent window, avoiding state shared between sources.
    static constexpr int capacity = 10400;
    std::array<float, capacity> l {}, r {}, ll {}, lr {}, ml {}, mr {}, hl {}, hr {};
    y2k::bands::BandSplitter split;
    double rate = 0;
    juce::uint64 position = 0;
    float stale = 0, idle = 3;
    Channel left, right;
    float pan = 0;

    bool measure (AnalyserHub& hub, float dt)
    {
        const auto sr = hub.getSampleRate();
        if (! std::isfinite (sr) || sr < 8000) return false;
        if (sr != rate)
        {
            split.prepare (sr);
            rate = sr;
            position = 0;
        }
        const auto head = hub.getStereoHistorySnapshot (nullptr, nullptr, 0);
        if (head == position)
        {
            stale += dt;
            return stale <= .055f && head != 0;
        }
        stale = 0;
        const int count = juce::jlimit (256, capacity, juce::roundToInt (sr * .054));
        position = hub.getStereoHistorySnapshot (l.data(), r.data(), count);
        if (position == 0) return false;
        const int window = count * 7 / 9;
        auto level = [count] (const auto& s, int n) { return rms (s.data() + count - n, n); };
        const float a = level (l, window), b = level (r, window);
        // Loopback and some hosts keep pushing silence. The windowed splitter
        // has no history to flush, so leave it asleep during silent gestures.
        if (energy (std::max (a, b), .065f) <= .0001f)
        {
            left = right = {};
            pan = 0;
            return false;
        }
        split.split (l.data(), r.data(), count, ll.data(), lr.data(), ml.data(), mr.data(), hl.data(), hr.data());
        auto band = [&] (const auto& lo, const auto& mid, const auto& hi, float amplitude)
        {
            Channel e;
            e.level = energy (amplitude, .065f);
            e.low   = energy (level (lo, window), .060f);
            e.mid   = energy (level (mid, window / 2), .050f);
            e.high  = energy (level (hi, window / 3), .024f);
            const float v = lo[(size_t) count - 1];
            e.wave = std::isfinite (v) ? std::tanh (4.0f * v) : 0.0f;
            return e;
        };
        left = band (ll, ml, hl, a);
        right = band (lr, mr, hr, b);
        pan = (b - a) / (a + b + .001f);
        return true;
    }
};

LiveVisualModule::LiveVisualModule (ModuleType type, AnalyserHub& hub)
    : ModulePanel (type), analysis (std::make_unique<Analysis>()), source (hub)
{
    setDefaultSize (460, 258);
    setControlPanelEnabled (true);
    source.retain (AnalyserHub::Kind::Spectrum);
    source.addFrameListener (this);
    themeToken = PinkXP::subscribeThemeChanged ([this] { repaint(); });
}

LiveVisualModule::~LiveVisualModule()
{
    PinkXP::unsubscribeThemeChanged (themeToken);
    source.removeFrameListener (this);
    source.release (AnalyserHub::Kind::Spectrum);
}

void LiveVisualModule::onFrame (const AnalyserHub::FrameSnapshot& frame)
{
    if (y2k::lab::shouldSkipLiveFrameWhenHidden (*this)) return;
    auto& a = *analysis;
    const float dt = std::isfinite (frame.dtSec) ? std::clamp (frame.dtSec, .001f, .10f) : 1.0f / 60;
    const bool fresh = frame.has (AnalyserHub::Kind::Spectrum) && a.measure (source, dt);
    const bool audible = fresh && std::max (a.left.level, a.right.level) > .0001f;
    if (! audible && a.idle >= 2.0f)
    {
        if (wantsIdleFrames())
        {
            advanceVisual (dt);
            repaintFrameContent();
        }
        return;
    }
    a.idle = audible ? 0.0f : a.idle + dt;
    update (current.left, audible ? a.left : Channel {}, dt);
    update (current.right, audible ? a.right : Channel {}, dt);
    auto combine = [] (float x, float y) { return std::sqrt (.5f * (x*x + y*y)); };
    current.low   = combine (current.left.low,   current.right.low);
    current.mid   = combine (current.left.mid,   current.right.mid);
    current.high  = combine (current.left.high,  current.right.high);
    current.level = combine (current.left.level, current.right.level);
    current.hit   = std::max (current.left.hit, current.right.hit);
    current.balance = follow (current.balance, audible ? a.pan : 0, dt, .070f, .070f);
    if (a.idle >= 2.0f) current = {};
    advanceVisual (dt);
    repaintFrameContent();
}

juce::ValueTree LiveVisualModule::saveModuleSpecificState() const
{
    juce::ValueTree state ("state");
    std::vector<ParamDef> params;
    buildParamDefs (params);
    for (const auto& def : params)
        state.setProperty (def.id, getParamValue (def.id), nullptr);
    if (state.hasProperty ("colorMap"))
        y2k::palette::savePaletteId (state, "paletteId", y2k::palette::paletteAtRoster (
            y2k::palette::standardVizRoster().data(), y2k::palette::kStandardVizCount,
            juce::roundToInt ((double) state.getProperty ("colorMap"))));
    return state;
}

void LiveVisualModule::restoreModuleSpecificState (const juce::ValueTree& state)
{
    std::vector<ParamDef> params;
    buildParamDefs (params);
    for (const auto& def : params)
    {
        if (def.id == "colorMap")
        {
            y2k::palette::PaletteId pid {};
            if (y2k::palette::loadPaletteId (state, "paletteId", pid))
            {
                setParamValue (def.id, y2k::palette::indexInRoster (y2k::palette::standardVizRoster().data(),
                                                                    y2k::palette::kStandardVizCount, pid, 0));
                continue;
            }
            setParamValue (def.id, 0.0);
        }
        if (state.hasProperty (def.id))
        {
            const double value = state[def.id];
            if (std::isfinite (value))
                setParamValue (def.id, juce::jlimit (def.minV, def.maxV, value));
        }
    }
    repaint();
}
