#pragma once

#include "source/ui/ModuleWorkspace.h"
#include "source/ui/modules/SpectrumModule.h"
#include "source/ui/modules/Spectrogram3DModule.h"
#include "source/ui/modules/LoudnessModule.h"
#include "source/ui/modules/PhaseModule.h"
#include "source/ui/modules/OscilloscopeModule.h"
#include "source/ui/modules/WaveformModule.h"
#include "source/ui/modules/WovenScopeModule.h"
#include "source/ui/modules/StereoFieldModule.h"
#include "source/ui/modules/StereoMapModule.h"
#include "source/ui/modules/DynamicsModule.h"
#include "source/ui/modules/HarmonicRollModule.h"
#include <cmath>
#include <memory>

inline std::unique_ptr<ModulePanel> makeInstrumentRoom (ModuleType type, AnalyserHub& hub)
{
    switch (type)
    {
        case ModuleType::spectrum:        return std::make_unique<SpectrumModule> (hub);
        case ModuleType::spectrogram3d:   return std::make_unique<Spectrogram3DModule> (hub);
        case ModuleType::loudness:        return std::make_unique<LoudnessModule> (hub);
        case ModuleType::phase:           return std::make_unique<PhaseModule> (hub);
        case ModuleType::oscilloscope:    return std::make_unique<OscilloscopeModule> (hub);
        case ModuleType::waveform:        return std::make_unique<WaveformModule> (hub);
        case ModuleType::wovenScope:      return std::make_unique<WovenScopeModule> (hub);
        case ModuleType::stereoField:     return std::make_unique<StereoFieldModule> (hub);
        case ModuleType::stereoMap:       return std::make_unique<StereoMapModule> (hub);
        case ModuleType::dynamics:        return std::make_unique<DynamicsModule> (hub);
        case ModuleType::harmonicRoll:    return std::make_unique<HarmonicRollModule> (hub);
        default: return {};
    }
}

// Supplement the test's oscilloscope samples and FFT input with the meter
// readings for a moving stereo signal. No device, OS peer or pointer needed.
inline void fillInstrumentFrame (AnalyserHub::FrameSnapshot& snapshot, double time)
{
    using Kind = AnalyserHub::Kind;
    for (auto kind : { Kind::Loudness, Kind::Phase, Kind::Dynamics })
        snapshot.activeMask |= 1u << (unsigned) kind;

    const float t = (float) time;
    const float pan = .56f * std::sin (1.7f * t);
    const float pulse = .5f + .5f * std::cos (4.3f * t);
    auto& l = snapshot.loudness;
    l.integrated = true;
    l.lufsI = -19.f;
    l.lufsS = -19.f + 2.f * std::cos (1.3f * t);
    l.lufsM = -25.f + 12.f * pulse;
    l.rmsL = l.lufsM - 6.f * pan;
    l.rmsR = l.lufsM + 6.f * pan;
    auto& d = snapshot.dynamics;
    d.crest = 6.f + 5.f * (1.f - pulse);
    d.shortDR = 10.f + 4.f * std::sin (.85f * t);
    d.integratedDR = 12.f;
    d.rmsL = l.rmsL;
    d.rmsR = l.rmsR;
    l.truePeakL = d.peakL = l.rmsL + d.crest;
    l.truePeakR = d.peakR = l.rmsR + d.crest;
    snapshot.phase = { .35f + .6f * std::sin (2.1f * t), .25f + .5f * pulse, pan };
    snapshot.pitch = { true, .75f, 69.f, 440.f, .93f };
}
