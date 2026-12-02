#include <cmath>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

#include "source/analysis/HarmonicPitchEngine.h"

namespace
{

struct WavData
{
    int sampleRate = 0;
    std::vector<float> mono;
};

bool loadWav16Or24 (const std::string& path, WavData& out)
{
    std::ifstream f (path, std::ios::binary);
    if (! f)
        return false;

    char riff[4] {};
    f.read (riff, 4);
    if (std::memcmp (riff, "RIFF", 4) != 0)
        return false;
    uint32_t fileSize = 0;
    f.read (reinterpret_cast<char*> (&fileSize), 4);
    char wave[4] {};
    f.read (wave, 4);
    if (std::memcmp (wave, "WAVE", 4) != 0)
        return false;

    uint16_t audioFmt = 0, numCh = 0, bitsPerSample = 0;
    uint32_t sr = 0;
    std::vector<uint8_t> pcm;

    while (f)
    {
        char id[4] {};
        uint32_t sz = 0;
        f.read (id, 4);
        f.read (reinterpret_cast<char*> (&sz), 4);
        if (! f) break;

        if (std::memcmp (id, "fmt ", 4) == 0 && sz >= 16)
        {
            f.read (reinterpret_cast<char*> (&audioFmt), 2);
            f.read (reinterpret_cast<char*> (&numCh), 2);
            f.read (reinterpret_cast<char*> (&sr), 4);
            f.seekg (6, std::ios::cur);
            f.read (reinterpret_cast<char*> (&bitsPerSample), 2);
            if (sz > 16) f.seekg ((std::streamoff) (sz - 16), std::ios::cur);
        }
        else if (std::memcmp (id, "data", 4) == 0)
        {
            pcm.resize (sz);
            f.read (reinterpret_cast<char*> (pcm.data()), (std::streamsize) sz);
        }
        else
        {
            f.seekg ((std::streamoff) sz, std::ios::cur);
        }
        if (sz & 1u) f.seekg (1, std::ios::cur);
    }

    if (audioFmt != 1 || numCh == 0 || sr == 0 || pcm.empty())
        return false;

    const int bytesPerSample = bitsPerSample / 8;
    const size_t numFrames = pcm.size() / (size_t) (numCh * bytesPerSample);
    out.sampleRate = (int) sr;
    out.mono.resize (numFrames);

    for (size_t i = 0; i < numFrames; ++i)
    {
        double sum = 0.0;
        for (int c = 0; c < (int) numCh; ++c)
        {
            const size_t off = (i * numCh + (size_t) c) * (size_t) bytesPerSample;
            if (bitsPerSample == 16)
            {
                int16_t v = 0;
                std::memcpy (&v, pcm.data() + off, 2);
                sum += (double) v / 32768.0;
            }
            else if (bitsPerSample == 24)
            {
                int32_t v = (int32_t) pcm[off] | ((int32_t) pcm[off + 1] << 8) | ((int32_t) pcm[off + 2] << 16);
                if (v & 0x800000) v -= 0x1000000;
                sum += (double) v / 8388608.0;
            }
        }
        out.mono[i] = (float) (sum / (double) numCh);
    }
    return true;
}

std::vector<float> synthRichNote (double sr, double durSec, float midi, float amp, bool brightSaw = false)
{
    const int n = (int) (sr * durSec);
    std::vector<float> buf ((size_t) n, 0.0f);
    const double f0 = (double) y2k::harmonic::midiToFreq (midi);
    constexpr double twoPi = 6.28318530717958647692;

    const int maxH = brightSaw ? 8 : 6;
    for (int h = 1; h <= maxH; ++h)
    {
        if (f0 * h >= sr * 0.45) break;
        const double hAmp = amp * (brightSaw ? (0.75 / std::pow ((double) h, 0.9))
                                             : (1.0 / std::pow ((double) h, 1.35)));
        for (int i = 0; i < n; ++i)
            buf[(size_t) i] += (float) (hAmp * std::sin (twoPi * f0 * (double) h * ((double) i / sr)));
    }
    return buf;
}

int gFailures = 0;
#define CHECK(cond, msg) do { \
    if (!(cond)) { \
        std::cerr << "[FAIL] " << msg << "\n"; \
        ++gFailures; \
    } else { \
        std::cout << "[PASS] " << msg << "\n"; \
    } \
} while (0)

} // namespace

int main()
{
    using namespace y2k::harmonic;

    // ------------------------------------------------------------------
    // 1. Real WAV test: piano.wav (single C4 piano note with 7 harmonics)
    // ------------------------------------------------------------------
    {
        WavData wav;
        const std::string path = "I:/Y2KMeter/soundtest/piano.wav";
        if (loadWav16Or24 (path, wav))
        {
            HarmonicPitchEngine eng;
            eng.prepare (wav.sampleRate);
            AnalysisConfig cfg;
            cfg.polyphonic     = true;
            cfg.harmonicReject = true;

            // Feed in 735-sample UI-frame chunks (~60Hz) and inspect steady sustain window (0.18s..0.38s)
            int c4Hits = 0;
            int ghostNotes = 0;
            int checkedFrames = 0;
            float lastCents = 0.0f;

            constexpr int hop = 735;
            for (size_t pos = 0; pos + hop <= wav.mono.size(); pos += hop)
            {
                eng.pushMono (wav.mono.data() + pos, hop);
                const double tSec = (double) (pos + hop) / (double) wav.sampleRate;
                if (tSec >= 0.18 && tSec <= 0.38)
                {
                    auto res = eng.analyse (cfg);
                    ++checkedFrames;
                    if (res.pitchValid && res.dominantMidi == 60 && std::abs (res.dominantCents) < 12.0f)
                        ++c4Hits;
                    lastCents = res.dominantCents;

                    // Check NO harmonic ghosts (C5=72, G5=79, C6=84, E6=88, A#6=94) leaked
                    for (const auto& n : res.activeNotes)
                        if (n.midi != 60 && n.velocity01 > 0.20f)
                            ++ghostNotes;
                }
            }

            std::cout << "  piano.wav: c4Hits=" << c4Hits << "/" << checkedFrames
                      << " ghostNotes=" << ghostNotes << " lastCents=" << lastCents << "\n";
            CHECK (checkedFrames > 5 && c4Hits == checkedFrames, "piano.wav locks 100% on C4 across sustain window");
            CHECK (ghostNotes == 0, "piano.wav emits ZERO harmonic ghost notes (no C5/G5/E6/A#6 leak)");
        }
        else
        {
            std::cout << "[SKIP] piano.wav not found at " << path << "\n";
        }
    }

    // ------------------------------------------------------------------
    // 2. Real WAV test: 808.wav (saturated sub-bass C1 with pitch-drop attack)
    // ------------------------------------------------------------------
    {
        WavData wav;
        const std::string path = "I:/Y2KMeter/soundtest/808.wav";
        if (loadWav16Or24 (path, wav))
        {
            HarmonicPitchEngine eng;
            eng.prepare (wav.sampleRate);
            AnalysisConfig cfg;
            cfg.polyphonic     = true;
            cfg.harmonicReject = true;

            int c1Hits = 0;
            int ghostNotes = 0;
            int checkedFrames = 0;
            float settleFreq = 0.0f;
            float settleCents = 0.0f;

            constexpr int hop = 735;
            for (size_t pos = 0; pos + hop <= wav.mono.size(); pos += hop)
            {
                eng.pushMono (wav.mono.data() + pos, hop);
                const double tSec = (double) (pos + hop) / (double) wav.sampleRate;
                // 808 glides C#1 -> C1 and settles cleanly onto C1 from ~0.60s..1.05s
                if (tSec >= 0.62 && tSec <= 1.05)
                {
                    auto res = eng.analyse (cfg);
                    ++checkedFrames;
                    if (res.pitchValid && res.dominantMidi == 24 && std::abs (res.dominantCents) < 25.0f)
                        ++c1Hits;
                    else
                        std::cout << "    [808 t=" << tSec << "] midi=" << res.dominantMidi
                                  << " hz=" << res.dominantFreqHz << " c=" << res.dominantCents << "\n";
                    settleFreq  = res.dominantFreqHz;
                    settleCents = res.dominantCents;

                    for (const auto& n : res.activeNotes)
                        if (n.midi != 24 && n.velocity01 > 0.20f)
                            ++ghostNotes;
                }
            }

            std::cout << "  808.wav: c1Hits=" << c1Hits << "/" << checkedFrames
                      << " ghostNotes=" << ghostNotes
                      << " settle=" << settleFreq << "Hz (" << settleCents << "c)\n";
            CHECK (checkedFrames > 10 && c1Hits >= checkedFrames - 1, "808.wav locks cleanly on C1 (32.7 Hz) after pitch drop");
            CHECK (ghostNotes == 0, "808.wav emits ZERO 3rd-harmonic G2 / octave C2 ghost notes");
        }
        else
        {
            std::cout << "[SKIP] 808.wav not found at " << path << "\n";
        }
    }

    // ------------------------------------------------------------------
    // 3. Synthetic single rich piano C3 (130.8 Hz) -> strictly C3 only
    // ------------------------------------------------------------------
    {
        HarmonicPitchEngine eng;
        eng.prepare (48000.0);
        auto buf = synthRichNote (48000.0, 0.35, 48.0f, 0.25f, true);
        eng.pushMono (buf.data(), (int) buf.size());
        auto res = eng.analyse ({});
        CHECK (res.pitchValid && res.dominantMidi == 48 && std::abs (res.dominantCents) < 5.0f,
               "Rich bright C3 detects C3 within +-5 cents");
        CHECK (res.activeNotes.size() == 1 && res.isSingleNote,
               "Rich bright C3 produces 1 note only (no false chord)");
    }

    // ------------------------------------------------------------------
    // 4. Polyphonic C Major Triad (C4 + E4 + G4) -> all 3 notes + chord "C"
    // ------------------------------------------------------------------
    {
        HarmonicPitchEngine eng;
        eng.prepare (48000.0);
        auto c4 = synthRichNote (48000.0, 0.35, 60.0f, 0.22f);
        auto e4 = synthRichNote (48000.0, 0.35, 64.0f, 0.20f);
        auto g4 = synthRichNote (48000.0, 0.35, 67.0f, 0.20f);
        std::vector<float> mix (c4.size(), 0.0f);
        for (size_t i = 0; i < mix.size(); ++i) mix[i] = c4[i] + e4[i] + g4[i];
        eng.pushMono (mix.data(), (int) mix.size());
        auto res = eng.analyse ({});

        const bool hasC = res.noteEnergy[60 - kMinMidi] > 0.25f;
        const bool hasE = res.noteEnergy[64 - kMinMidi] > 0.25f;
        const bool hasG = res.noteEnergy[67 - kMinMidi] > 0.25f;
        std::cout << "  C major triad: chord=" << res.chordName << " notes=" << res.activeNotes.size() << "\n";
        CHECK (hasC && hasE && hasG, "C major triad detects C4, E4, and G4");
        CHECK (res.chordName == "C", "C major triad identifies chord 'C'");
    }

    // ------------------------------------------------------------------
    // 5. Polyphonic D minor 7 (D3 + F3 + A3 + C4) -> chord "Dm7"
    // ------------------------------------------------------------------
    {
        HarmonicPitchEngine eng;
        eng.prepare (48000.0);
        auto d3 = synthRichNote (48000.0, 0.35, 50.0f, 0.22f);
        auto f3 = synthRichNote (48000.0, 0.35, 53.0f, 0.19f);
        auto a3 = synthRichNote (48000.0, 0.35, 57.0f, 0.19f);
        auto c4 = synthRichNote (48000.0, 0.35, 60.0f, 0.19f);
        std::vector<float> mix (d3.size(), 0.0f);
        for (size_t i = 0; i < mix.size(); ++i) mix[i] = d3[i] + f3[i] + a3[i] + c4[i];
        eng.pushMono (mix.data(), (int) mix.size());
        auto res = eng.analyse ({});

        std::cout << "  Dm7 chord: chord=" << res.chordName << " notes=" << res.activeNotes.size() << "\n";
        CHECK (res.chordName == "Dm7", "D3+F3+A3+C4 identifies chord 'Dm7'");
    }

    // ------------------------------------------------------------------
    // 5b. Intentional octave C4 + C5 played together -> detects BOTH C4 & C5
    // ------------------------------------------------------------------
    {
        HarmonicPitchEngine eng;
        eng.prepare (48000.0);
        auto c4 = synthRichNote (48000.0, 0.35, 60.0f, 0.22f);
        auto c5 = synthRichNote (48000.0, 0.35, 72.0f, 0.22f);
        std::vector<float> mix (c4.size(), 0.0f);
        for (size_t i = 0; i < mix.size(); ++i) mix[i] = c4[i] + c5[i];
        eng.pushMono (mix.data(), (int) mix.size());
        auto res = eng.analyse ({});
        CHECK (res.noteEnergy[60 - kMinMidi] > 0.25f && res.noteEnergy[72 - kMinMidi] > 0.20f,
               "Intentional octave C4 + C5 detects BOTH C4 and C5");
    }

    // ------------------------------------------------------------------
    // 5c. Missing-fundamental bass C2 (65.4 Hz) with only 2f..6f present
    // ------------------------------------------------------------------
    {
        HarmonicPitchEngine eng;
        eng.prepare (48000.0);
        const int n = 16384;
        std::vector<float> buf ((size_t) n, 0.0f);
        const double f0 = (double) midiToFreq (36.0f); // C2 = 65.41 Hz
        for (int h = 2; h <= 6; ++h)
            for (int i = 0; i < n; ++i)
                buf[(size_t) i] += (float) ((0.22 / (double) (h - 1)) * std::sin (6.283185307179586 * f0 * h * ((double) i / 48000.0)));
        eng.pushMono (buf.data(), n);
        auto res = eng.analyse ({});
        std::cout << "  Missing-fundamental C2: dominant=" << midiToName (res.dominantMidi)
                  << " (" << res.dominantFreqHz << " Hz)\n";
        CHECK (res.pitchValid && res.dominantMidi == 36, "Missing-fundamental C2 (2f..6f only) still resolves C2");
    }

    // ------------------------------------------------------------------
    // 6. White noise -> zero false notes
    // ------------------------------------------------------------------
    {
        HarmonicPitchEngine eng;
        eng.prepare (48000.0);
        std::vector<float> noise (16384, 0.0f);
        uint32_t rng = 0x12345678u;
        for (float& s : noise)
        {
            rng = rng * 1664525u + 1013904223u;
            s = ((float) (int32_t) rng / 2147483648.0f) * 0.25f;
        }
        eng.pushMono (noise.data(), (int) noise.size());
        auto res = eng.analyse ({});
        CHECK (res.activeNotes.empty(), "White noise triggers ZERO false notes");
    }

    std::cout << (gFailures == 0 ? "ALL HARMONIC PITCH TESTS PASSED\n" : "SOME TESTS FAILED\n");
    return gFailures == 0 ? 0 : 1;
}
