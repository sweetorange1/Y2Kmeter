#pragma once
#include "source/analysis/HarmonicPitchEngine.h"
#include "source/analysis/VoiceLabDsp.h"
#include <string>

namespace y2k::voice
{
struct HarmonyPoint
{
    double time = 0, beat = 0;
    int root = -1;
    float bass = 0, confidence = 0;
    std::string chord;
};

struct Span
{
    double start = 0, end = 0, beat = 0, endBeat = 0;
    int root = -1, detectedRoot = -1;
    std::string name, detectedName;
    bool edited = false;

    void correct (int newRoot, const std::string& suffix)
    {
        root = newRoot;
        name = root < 0 ? std::string {} : std::string (harmonic::pitchClassName (root)) + suffix;
        edited = true;
    }
    void restore() { root = detectedRoot; name = detectedName; edited = false; }

    // No number until the user chooses a tonic. Lower case and suffix describe
    // the sounding chord, including borrowed chords and secondary dominants.
    std::string degree (int key) const
    {
        if (key < 0 || root < 0 || name.empty()) return {};
        constexpr const char* major[] = { "I","bII","II","bIII","III","IV","#IV","V","bVI","VI","bVII","VII" };
        constexpr const char* minor[] = { "I","bII","II","III","#III","IV","#IV","V","VI","#VI","VII","#VII" };
        std::string text ((key >= 12 ? minor : major)[(root - key % 12 + 12) % 12]);
        auto suffix = name.substr (std::string (harmonic::pitchClassName (root)).size());
        if (suffix == "m" || suffix == "m7" || suffix == "dim")
        {
            for (auto& c : text) if (c >= 'A' && c <= 'Z') c = (char) (c + 32);
            if (suffix[0] == 'm') suffix = suffix.substr (1);
        }
        return text + suffix;
    }
};
struct KeyMark { double time = 0, beat = 0; int key = -1; };

class HarmonyTimeline
{
public:
    std::deque<HarmonyPoint> points;
    std::deque<Span> spans;
    std::deque<KeyMark> keys;
    void reset()
    {
        points.clear();
        spans.clear();
        keys.clear();
        current = pending = {};
        persistence = 0;
        keyCandidate = -1;
        keyHold = 0;
    }
    void add (const HarmonyPoint& point)
    {
        if (! points.empty() && point.time < points.back().time) reset();
        points.push_back (point);
        if (point.chord != current.chord || spans.empty())
        {
            if (pending.chord != point.chord || persistence == 0) { pending = point; persistence = 1; }
            else ++persistence;
            if (persistence >= 2)
            {
                if (! spans.empty()) { spans.back().end = pending.time; spans.back().endBeat = pending.beat; }
                current = pending;
                spans.push_back ({ pending.time, point.time, pending.beat, point.beat, pending.root, pending.root,
                                   pending.chord, pending.chord, false });
                persistence = 0;
            }
        }
        else persistence = 0;
        if (! spans.empty()) { spans.back().end = point.time; spans.back().endBeat = point.beat; }
        while (! points.empty() && points.front().time < point.time - 180.) points.pop_front();
        while (! spans.empty() && spans.front().end < point.time - 180.) spans.pop_front();
        while (keys.size() > 1 && keys[1].time < point.time - 180.) keys.pop_front();
    }
    // Key changes require a persistent estimate. Keep the actual observation
    // time, avoiding an invented precise modulation point in a mixed recording.
    void observeKey (int key, double time, double beat)
    {
        if (key < 0 || (! keys.empty() && keys.back().key == key))
        {
            keyCandidate = -1;
            return;
        }
        if (keyCandidate != key) { keyCandidate = key; keyHold = time; return; }
        if (time - keyHold >= 1.5)
        {
            keys.push_back ({ time, beat, key });
            keyCandidate = -1;
        }
    }
private:
    HarmonyPoint current, pending;
    int persistence = 0, keyCandidate = -1;
    double keyHold = 0;
};

class HarmonyEngine
{
public:
    void prepare (double sr)
    {
        sampleRate = std::isfinite (sr) ? std::clamp (sr, 8000., 384000.) : 48000.;
        engine.prepare (sampleRate);
        engine.reset();
        hop = 0;
        samples = 0;
        hopSize = (int) std::round (sampleRate * 0.075);
        // Account for the existing detector's 8192-sample Hann-like window.
        const int divisor = sampleRate > 256000 ? 8 : sampleRate > 128000 ? 4 : sampleRate > 64000 ? 2 : 1;
        delay = (double) divisor * 4096 / sampleRate;
        history.resize ((size_t) (divisor * 8192));
        write = 0;
        hann.resize (history.size());
        for (size_t i = 0; i < hann.size(); ++i)
            hann[i] = (float) (0.5 - 0.5 * std::cos (2 * pi * i / hann.size()));
    }
    template <class Callback>
    void push (const float* mono, int n, float sensitivity, float confidenceGate, Callback&& emit)
    {
        while (n > 0)
        {
            const int m = std::min (n, hopSize - hop);
            engine.pushMono (mono, m);
            for (int i = 0; i < m; ++i)
            {
                history[write] = mono[i];
                write = (write + 1) & (history.size() - 1);
            }
            samples += m;
            hop += m;
            n -= m;
            mono += m;
            if (hop < hopSize) continue;
            hop = 0;
            if ((double) samples / sampleRate < 2 * delay) continue;
            harmonic::AnalysisConfig cfg;
            cfg.sensitivity = sensitivity;
            const auto result = engine.analyse (cfg);
            HarmonyPoint point;
            point.time = (double) samples / sampleRate - delay;
            if (result.pitchValid && result.rmsDb > -66)
            {
                if (! result.isSingleNote && result.chordConfidence >= confidenceGate)
                {
                    point.root = result.chordRootPc;
                    point.chord = result.chordName;
                    point.confidence = result.chordConfidence;
                    if (point.chord == std::string (harmonic::pitchClassName (point.root)) + "5")
                        recoverThird (point, result);
                }
                // Use the lowest sufficiently strong measured pitch. Never
                // synthesise a bass line from the theoretical chord root.
                for (const auto& v : result.activeNotes)
                {
                    const float pitch = v.midi + v.cents / 100.f;
                    if (v.velocity01 >= 0.20f && pitch < 61.f && (point.bass <= 0 || pitch < point.bass))
                        point.bass = pitch;
                }
            }
            emit (point);
        }
    }
private:
    // The harmonic cancellation stage can suppress a sine-like third in a
    // close triad. Check *only* the two possible thirds between the actual
    // root and fifth, never the root's fifth harmonic two octaves above.
    void recoverThird (HarmonyPoint& point, const harmonic::AnalysisOutput& result) const
    {
        auto energy = [this] (double hz)
        {
            const double a = 2 * std::cos (2 * pi * hz / sampleRate);
            double y1 = 0, y2 = 0;
            for (size_t i = 0; i < history.size(); ++i)
            {
                const double y = history[(write + i) & (history.size() - 1)] * hann[i] + a * y1 - y2;
                y2 = y1; y1 = y;
            }
            return y1 * y1 + y2 * y2 - a * y1 * y2;
        };
        for (const auto& root : result.activeNotes)
        {
            if (root.midi % 12 != point.root || root.freqHz * delay < 9) continue;
            const auto fifth = std::find_if (result.activeNotes.begin(), result.activeNotes.end(),
                [&] (const auto& v) { return v.midi == root.midi + 7; });
            if (fifth == result.activeNotes.end()) continue;
            const double reference = energy (root.freqHz);
            const double minor = energy (root.freqHz * std::exp2 (3. / 12));
            const double major = energy (root.freqHz * std::exp2 (4. / 12));
            if (std::max (minor, major) > 0.12 * reference &&
                std::max (minor, major) > 4. * std::min (minor, major))
            {
                point.chord = harmonic::pitchClassName (point.root);
                if (minor > major) point.chord += "m";
            }
            break;
        }
    }
    std::vector<float> history, hann;
    size_t write = 0;
    harmonic::HarmonicPitchEngine engine;
    double sampleRate = 48000, delay = 0;
    int hopSize = 3600, hop = 0;
    int64_t samples = 0;
};

// Keep real timing differences between performances. Only shift the window
// to its closest corresponding downbeat, never snap the first sung note.
inline double alignmentShift (double beatA, double beatB, double beatsInBar, double bpm)
{
    if (bpm <= 0 || beatsInBar <= 0) return 0;
    return std::remainder (beatB - beatA, beatsInBar) * 60. / bpm;
}
} // namespace y2k::voice
