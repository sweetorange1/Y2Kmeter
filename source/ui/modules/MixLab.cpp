#include "source/ui/modules/MixLab.h"
#include "source/analysis/MixLabAnalysis.h"
#include "source/ui/SkinCraft.h"
#include <atomic>
#include <mutex>
#include <optional>

namespace
{
using namespace y2k::mix;
using Rect = juce::Rectangle<int>;
using Text = juce::String;
using Colour = juce::Colour;
using Buffer = juce::AudioBuffer<float>;
using Type = ModuleType;
using y2k::tr;
namespace Craft = PinkXP::Craft;

struct Clip
{
    Buffer pcm;
    double rate = 0.;
    Text name;
    View view() const
    {
        if (pcm.getNumChannels() == 0 || pcm.getNumSamples() == 0) return {};
        return { pcm.getReadPointer (0), pcm.getNumChannels() > 1 ? pcm.getReadPointer (1) : nullptr, pcm.getNumSamples(), rate };
    }
};
using Audio = std::shared_ptr<const Clip>;
struct Source
{
    juce::File file;
    Audio captured;
    bool empty() const { return file == juce::File() && !captured; }
};

struct Config
{
    Options opts;
    double duration = 8., start[2] {};
    int listen = 0, style = 0, rangeDb = 72;
    float q = 8.f;
    bool match = true, grid = true;
};

struct Track
{
    Audio clip;
    View view;
    Spectrum spectrum;
    Dynamics envelope;
    float integrated = floorDb, maxTp = floorDb;
};

struct Analysis
{
    Track tracks[2];
    Overlap overlap;
    std::vector<LowRelation> relations;
    double duration = 0.;
    Text error;
    bool live = false;
};

struct Input
{
    Source sources[2];
    Type type {};
    Config config;
    int version {};
    bool live = false;
};

struct Output
{
    Buffer pcm;
    double rate = 0.;
    Text error;
};

struct Audition
{
    int index = 0, version = 0;
    Listen mode = Listen::full;
    float hz = 0.f, gainDb = 0.f, q = 8.f;
    double cueS = 0.;
    std::shared_ptr<const Analysis> result;
    Options opts;
};

// Read only the selected phrase. Restrict to mono/stereo, and never silently discard extra channels.
Audio decode (const Source& src, double start, double duration, Text& error, const Stop& stop)
{
    if (src.captured) return src.captured;
    if (src.empty()) return {};
    juce::AudioFormatManager formats;
    formats.registerBasicFormats();
    std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (src.file));
    if (!reader || reader->numChannels < 1 || reader->numChannels > 2
        || !(reader->sampleRate >= 8000. && reader->sampleRate <= 384000.))
    {
        error = "Open a mono or stereo audio file";
        return {};
    }
    const auto first = (juce::int64) std::llround (start * reader->sampleRate);
    if (first >= reader->lengthInSamples)
    {
        error = "File start is past the end";
        return {};
    }
    const int n = (int) std::min<juce::int64> (reader->lengthInSamples - first,
                                               (juce::int64) std::llround (duration * reader->sampleRate));
    auto out = std::make_shared<Clip>();
    out->rate = reader->sampleRate;
    out->name = src.file.getFileNameWithoutExtension();
    out->pcm.setSize ((int) reader->numChannels, n);
    for (int i = 0; i < n; i += 16384)
    {
        if (stop()) return {};
        const int count = std::min (n-i,16384);
        if (!reader->read (&out->pcm,i,count,first+i,true,true))
        {
            error = "Audio read failed";
            return {};
        }
        for (int ch = 0; ch < out->pcm.getNumChannels(); ++ch)
        {
            auto* ptr = out->pcm.getWritePointer (ch,i);
            for (int j = 0; j < count; ++j)
                if (!std::isfinite (ptr[j]) || std::abs (ptr[j]) > 64.f)
                {
                    error = "Invalid audio samples";
                    return {};
                }
        }
    }
    return out;
}

void analyse (const Input& job, Analysis& out, const Stop& stop)
{
    const auto& cfg = job.config;
    out.live = job.live;
    out.duration = cfg.duration;
    for (int i = 0; i < 2; ++i)
    {
        auto& track = out.tracks[i];
        track.clip = decode (job.sources[i],cfg.start[i],cfg.duration,out.error,stop);
        if (stop() || out.error.isNotEmpty()) return;
        if (track.clip) out.duration = std::min (out.duration,track.clip->view().duration());
    }
    if (out.duration < .08) { out.error = "Need at least 80 ms"; return; }
    for (auto& track : out.tracks)
    {
        if (!track.clip) continue;
        // Captures follow the cursor, files start at their explicit independent cue points.
        auto raw = track.clip->view();
        track.view = raw.slice (track.clip->name.isEmpty() ? raw.duration()-out.duration : 0.,out.duration);
        const auto v = track.view;
        if (job.type != Type::kickBass)
            track.spectrum = spectrum (v,cfg.opts,job.type == Type::resonance,stop);
        if (stop()) return;
        if (job.type == Type::referenceAB || job.type == Type::kickBass || job.type == Type::transientScope)
            track.envelope = dynamics (v,cfg.opts,stop);
        if (stop()) return;
        if (job.type == Type::referenceAB)
        {
            LoudnessMeter meter;
            meter.prepare (v.rate,2048);
            meter.setAutoReset (false);
            for (int i = 0; i < v.count; i += 2048)
            {
                if (stop()) return;
                meter.pushStereo (v.l+i,(v.r ? v.r : v.l)+i,std::min (2048,v.count-i),v.r ? 2 : 1);
            }
            meter.flushSnapshot();
            const auto loudness = meter.getSnapshot();
            if (loudness.integrated && v.count >= std::round (.4*v.rate))
                track.integrated = loudness.lufsI;
            // Flush the 12-tap peak interpolator, without padding the LUFS integration interval.
            const float tail[12] {};
            meter.pushStereo (tail,tail,12,v.r ? 2 : 1);
            meter.flushSnapshot();
            track.maxTp = meter.getSnapshot().maxTruePeak;
        }
    }
    if (job.type == Type::masking)
        out.overlap = compare (out.tracks[0].spectrum,out.tracks[1].spectrum,cfg.opts);
    if (job.type == Type::kickBass)
        out.relations = lowRelations (out.tracks[0].envelope,out.tracks[1].envelope,cfg.opts);
}

void renderAudition (const Audition& job, Output& out, const Stop& stop)
{
    const auto v = job.result->tracks[job.index].view;
    if (!v.valid()) return;
    out.rate = v.rate;
    const int first = std::clamp ((int) std::round (job.cueS*v.rate),0,v.count-1);
    const int count = v.count-first;
    const int fade = std::max (1,(int) (.004*v.rate));
    out.pcm.setSize (v.r ? 2 : 1,count);
    for (int ch = 0; ch < out.pcm.getNumChannels(); ++ch)
    {
        Monitor filter (v.rate,job.opts,job.mode,job.hz,job.q);
        float* dest = out.pcm.getWritePointer (ch);
        for (int i = std::max (0,first-(int) (v.rate*.2)); i < v.count; ++i)
        {
            if (i % 8192 == 0 && stop()) return;
            const float y = filter.step (v.get (ch,i));
            if (i < first) continue;
            dest[i-first] = y * ((float) std::min ({i-first,v.count-1-i,fade}) / fade);
        }
    }
    // Use common headroom on a matched pair. Never adjust or route the input signal itself.
    out.pcm.applyGain (std::min (gain (job.gainDb), .98f / std::max (.98f,out.pcm.getMagnitude (0,count))));
}

struct History
{
    Buffer buffer;
    int write = 0, filled = 0;
    double rate = 0.;
    void append (const LabBlock& b, double seconds)
    {
        const int size = (int) std::ceil (seconds * b.sampleRate), channels = b.channels == 1 ? 1 : 2;
        if (b.reset || rate != b.sampleRate || size != buffer.getNumSamples() || channels != buffer.getNumChannels())
        {
            write = filled = 0;
            rate = b.sampleRate;
            buffer.setSize (channels,size,false,false,true);
        }
        for (int i = 0; i < b.count;)
        {
            int count = std::min (b.count-i,size-write);
            buffer.copyFrom (0,write,b.left+i,count);
            if (channels == 2) buffer.copyFrom (1,write,(b.right ? b.right : b.left)+i,count);
            i += count;
            filled = std::min (size,filled+count);
            write = (write+count)%size;
        }
    }
    Audio capture (double seconds) const
    {
        const int count = std::min (filled,(int) std::round (seconds*rate));
        if (count <= 0 || count < .08*rate) return {};
        const int size = buffer.getNumSamples(), first = (write-count+size)%size, n = std::min (count,size-first);
        auto clip = std::make_shared<Clip>();
        clip->pcm.setSize (buffer.getNumChannels(),count);
        clip->rate = rate;
        for (int ch = 0; ch < buffer.getNumChannels(); ++ch)
        {
            clip->pcm.copyFrom (ch,0,buffer,ch,first,n);
            if (count > n) clip->pcm.copyFrom (ch,n,buffer,ch,0,count-n);
        }
        return clip;
    }
};

enum class Action { none, captureA, fileA, playA, captureB, fileB, playB, reset, toggle, listen, plot };
struct Zone { Rect box; Action action; };
} // namespace


struct MixLab::Impl final : private juce::Thread, private juce::AsyncUpdater
{
    MixLab& panel;
    Type type;
    Config config;
    Input selection;
    History history;
    std::shared_ptr<const Analysis> result;
    std::unique_ptr<juce::FileChooser> chooser;
    juce::Image heatImage;
    std::weak_ptr<const Analysis> heatKey;
    Colour heatColour, heatSecond;
    std::vector<Zone> zones;
    Rect plot;
    juce::Point<int> mouse { -1,-1 };
    Text message;
    int selectedBand = 16, peakIndex = 0, auditionIndex = -1;
    double cueS = 0., liveElapsed = 0.;
    bool scanning = false, dragging = false;
    bool pair() const { return type == Type::referenceAB || type == Type::kickBass || type == Type::masking; }
    bool live() const { return !pair() && selection.sources[0].empty(); }
    bool standalone() const { return juce::JUCEApplicationBase::isStandaloneApp(); }

    explicit Impl (MixLab& p, Type t) : Thread ("Y2K Mix analysis"), panel (p), type (t)
    {
        selection.type = type;
        if (!pair()) config.duration = 4.;
    }

    ~Impl() override
    {
        signalThreadShouldExit();
        notify();
        stopThread (-1);
        cancelPendingUpdate();
        if (auditionIndex >= 0) panel.labStop();
    }

    std::atomic<int> version {0};
    std::mutex gate;
    std::optional<Input> pending;
    std::optional<Audition> playback;
    std::shared_ptr<Analysis> ready;
    std::shared_ptr<Output> sound;
    int completed = 0;

    void run() override
    {
        while (!threadShouldExit())
        {
            std::optional<Input> request;
            std::optional<Audition> preview;
            {
                const std::lock_guard<std::mutex> lock (gate);
                request.swap (pending);
                preview.swap (playback);
            }
            if (!request && !preview) { wait (-1); continue; }
            const int serial = request ? request->version : preview->version;
            Stop abort = [&] { return threadShouldExit() || version.load() != serial; };
            if (abort()) continue;
            auto a = request ? std::make_shared<Analysis>() : nullptr;
            auto b = preview ? std::make_shared<Output>() : nullptr;
            try
            {
                juce::ScopedNoDenormals denormals;
                if (request) analyse (*request,*a,abort);
                else renderAudition (*preview,*b,abort);
            }
            catch (const std::exception&)
            {
                if (a) a->error = "Analysis could not finish";
                if (b) b->error = "Playback could not start";
            }
            if (abort()) continue;
            {
                const std::lock_guard<std::mutex> lock (gate);
                ready = std::move (a);
                sound = std::move (b);
                completed = serial;
            }
            triggerAsyncUpdate();
        }
    }

    void handleAsyncUpdate() override
    {
        std::shared_ptr<Analysis> a;
        std::shared_ptr<Output> b;
        {
            const std::lock_guard<std::mutex> lock (gate);
            a.swap (ready);
            b.swap (sound);
            if (completed != version.load()) return;
        }
        scanning = false;
        if (a)
        {
            message = a->error;
            if (message.isNotEmpty()) { result.reset(); panel.repaint(); return; }
            if (a->overlap.strongestBand >= 0) selectedBand = a->overlap.strongestBand;
            peakIndex = 0;
            result = std::move (a);
        }
        else if (b)
        {
            message = b->error;
            if (message.isEmpty() && !panel.labPlay (b->pcm,b->rate)) message = "Playback could not start";
            if (message.isNotEmpty()) auditionIndex = -1;
        }
        panel.repaint();
    }

    void cancel()
    {
        ++version;
        if (auditionIndex >= 0) panel.labStop();
        auditionIndex = -1;
        scanning = false;
        message.clear();
    }

    void submit (Input request)
    {
        request.config = config;
        request.version = ++version;
        {
            const std::lock_guard<std::mutex> lock (gate);
            pending = std::move (request);
            playback.reset();
        }
        scanning = true;
        if (!isThreadRunning()) startThread (juce::Thread::Priority::low);
        notify();
    }
    void refresh()
    {
        cancel();
        result.reset();
        cueS = 0.;
        peakIndex = 0;
        if (!selection.sources[0].empty() || !selection.sources[1].empty()) submit (selection);
        else liveElapsed = 1.;
        panel.repaint();
    }
    Audio recent (double seconds) const
    {
        const auto& tape = panel.labHub.lab;
        if (!tape.reviewing()) return history.capture (seconds);
        // LabPanel intentionally replays only a small cursor neighbourhood to processLab.
        // A manual grab needs the complete phrase ending at that exact cursor sample.
        const auto n = (int) std::min<int64_t> (tape.endSample() - tape.oldest(),
                                               (int64_t) std::round (seconds*tape.rate));
        if (n <= 0 || n < .08*tape.rate) return {};
        auto clip = std::make_shared<Clip>();
        clip->rate = tape.rate;
        clip->pcm.setSize (tape.channels == 1 ? 1 : 2,n);
        tape.copy (clip->pcm.getWritePointer(0),tape.channels == 1 ? nullptr : clip->pcm.getWritePointer(1),tape.endSample(),n);
        return clip;
    }

    void push (const LabBlock& b)
    {
        if (!b.left || b.count <= 0 || !(b.sampleRate >= 8000. && b.sampleRate <= 384000.)) return;
        history.append (b,config.duration);
        if (!live()) return;
        if (b.reset)
        {
            cancel();
            result.reset();
            liveElapsed = panel.labInspecting() ? 1. : 0.;
        }
        if (auditionIndex >= 0 && panel.labPlaying()) return;
        liveElapsed += b.count / b.sampleRate;
        if (scanning || liveElapsed < .36) return;
        auto audio = recent (std::min (config.duration,4.));
        if (!audio) return;
        liveElapsed = 0.;
        auto request = selection;
        request.live = true;
        request.sources[0].captured = audio;
        submit (std::move (request));
    }

    void capture (int side)
    {
        const auto audio = recent (config.duration);
        if (!audio) { message = "Waiting for audio"; panel.repaint(); return; }
        selection.sources[side] = { {},audio };
        refresh();
    }
    void load (int side)
    {
        chooser = std::make_unique<juce::FileChooser> (tr ("Open a mono or stereo audio file"),juce::File(),
                                                       "*.wav;*.aif;*.aiff;*.flac;*.mp3;*.ogg");
        auto safe = juce::Component::SafePointer<MixLab> (&panel);
        chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
            [safe,side] (const juce::FileChooser& fc)
            {
                if (!safe || fc.getResult() == juce::File()) return;
                auto& impl = *safe->impl;
                impl.selection.sources[side] = { fc.getResult(),{} };
                impl.refresh();
            });
    }

    std::array<float,2> trim() const
    {
        if (!result || type != Type::referenceAB || !config.match) return {};
        const auto& a = result->tracks[0];
        const auto& b = result->tracks[1];
        return matchDb (a.integrated,b.integrated,!a.view.r,!b.view.r);
    }

    const NarrowPeak* selected() const
    {
        if (!result) return nullptr;
        const auto& peaks = result->tracks[0].spectrum.peaks;
        return peakIndex >= 0 && peakIndex < (int) peaks.size() ? &peaks[(size_t)peakIndex] : nullptr;
    }

    Listen listenMode() const
    {
        if (type == Type::resonance) return config.listen == 0 ? Listen::full : (Listen) (config.listen+3);
        if (type == Type::masking) return config.listen ? Listen::solo : Listen::full;
        return (Listen) config.listen;
    }

    void listen (int index)
    {
        if (auditionIndex == index && (panel.labPlaying() || scanning)) { cancel(); panel.repaint(); return; }
        if (!result || !result->tracks[index].view.valid()) { message = "Load or capture audio first"; return; }
        if (type == Type::resonance && config.listen && !selected()) { message = "No persistent peaks"; return; }
        const float hz = selected() ? selected()->hz : centreHz (selectedBand);
        if (listenMode() >= Listen::solo && hz >= result->tracks[index].view.rate * .499)
        {
            message = "Band outside sample rate";
            return;
        }
        cancel();
        auto gains = trim();
        float headroom = 0.f;
        for (int i = 0; i < 2; ++i)
            headroom = std::max (headroom, result->tracks[i].maxTp + gains[(size_t)i] + .5f);
        Audition p;
        p.version = ++version;
        p.result = result;
        p.index = index;
        p.mode = listenMode();
        p.hz = hz;
        p.gainDb = gains[(size_t) index] - headroom;
        p.q = type == Type::masking ? 4.318f : config.q;
        p.opts = config.opts;
        p.cueS = std::max (0.,std::min (cueS,result->duration-.05));
        {
            const std::lock_guard<std::mutex> lock (gate);
            playback = std::move (p);
            pending.reset();
        }
        scanning = true;
        auditionIndex = index;
        notify();
    }

    void choose (juce::Point<int> pos)
    {
        if (!result || plot.isEmpty()) return;
        const float x = std::clamp ((pos.x-plot.getX())/(float) plot.getWidth(),0.f,.999999f);
        const float y = std::clamp ((plot.getBottom()-pos.y)/(float) plot.getHeight(),0.f,.999999f);
        if (type == Type::referenceAB || (type == Type::transientScope && config.style))
            selectedBand = (int) (x*bandCount);
        else if (type == Type::resonance)
        {
            const auto& peaks = result->tracks[0].spectrum.peaks;
            const float hz = (float) hzForX (x);
            float closest = 100.f;
            for (int i = 0; i < (int) peaks.size(); ++i)
            {
                const float distance = std::abs (std::log (peaks[(size_t)i].hz / hz));
                if (distance < closest) { peakIndex = i; closest = distance; }
            }
            cueS = selected() ? std::max (0.,selected()->timeS-.2) : 0.;
        }
        else
        {
            cueS = x * result->duration;
            if (type == Type::masking) selectedBand = (int) (y*bandCount);
        }
        panel.repaint();
    }

    int styleCount() const { return type == Type::referenceAB ? 3 : 2; }
    void click (juce::Point<int> pos)
    {
        for (const auto& z : zones)
        {
            if (!z.box.contains (pos)) continue;
            switch (z.action)
            {
                case Action::captureA: capture (0); break;
                case Action::captureB: capture (1); break;
                case Action::fileA: load (0); break;
                case Action::fileB: load (1); break;
                case Action::playA: listen (0); break;
                case Action::playB: listen (1); break;
                case Action::reset: selection.sources[0] = {}; selection.sources[1] = {}; refresh(); break;
                case Action::toggle:
                    if (type == Type::referenceAB) config.match = !config.match;
                    else config.style = (config.style+1) % styleCount();
                    panel.refreshControlPanel();
                    break;
                case Action::listen:
                    config.listen = (config.listen+1) % (type == Type::masking ? 2 : 4);
                    panel.refreshControlPanel();
                    break;
                case Action::plot:
                    dragging = true;
                    choose (pos);
                    break;
                default: break;
            }
            panel.repaint();
            return;
        }
    }

    void draw (juce::Graphics&, Rect);
    void drawSpectrum (juce::Graphics&, Rect, Rect);
    void drawTime (juce::Graphics&, Rect, Rect);
    void drawHeat (juce::Graphics&, Rect, Rect);
    void drawPeaks (juce::Graphics&, Rect, Rect);
};


namespace
{
struct Ink
{
    Colour canvas = PinkXP::content;
    Colour ink = Craft::readableAccentOn (PinkXP::ink,canvas,5.f);
    Colour a = Craft::readableAccentOn (PinkXP::chartAnchor,canvas,4.5f);
    Colour b = Craft::secondaryAccentOn (canvas,ink,4.5f);
    Colour line = ink.withAlpha (.89f);
};

void label (juce::Graphics& g, Rect box, const Text& text, Colour col, int align = juce::Justification::centred, float h = 12.f)
{
    if (box.getWidth() < 5 || box.getHeight() < 4) return;
    g.setColour (col);
    const float target = std::min (h+2.f,(float)box.getHeight()-1.f);
    g.setFont (PinkXP::fitFontToHeight (PinkXP::captionFont (text,target),target));
    g.drawFittedText (text,box,juce::Justification (align),1,.7f);
}

Text readDb (float x, int digits = 1)
{
    return !std::isfinite (x) || x <= -143.f ? Text ("--") : Text (x,digits);
}
Text frequency (float x) { return (x < 1000.f ? Text (x,1) : Text (juce::roundToInt (x))) + " Hz"; }
Text bandTick (int index)
{
    // Nominal one-third octave labels. Cursor readouts retain the measured frequency.
    static constexpr const char* labels[bandCount] = {
        "25","31.5","40","50","63","80","100","125","160","200",
        "250","315","400","500","630","800","1k","1.25k","1.6k","2k",
        "2.5k","3.15k","4k","5k","6.3k","8k","10k","12.5k","16k","20k"
    };
    return labels[std::clamp (index,0,bandCount-1)];
}
Text signedDb (float x) { return (x > 0.f ? "+" : "") + Text (x,1) + " dB"; }
Text span (double sec) { return Text (sec,2) + " s"; }

float xp (Rect r, double x) { return r.getX() + (float) std::clamp (x,0.,1.) * (r.getWidth()-1); }
float yp (Rect r, double x) { return r.getBottom()-1 - (float) std::clamp (x,0.,1.) * (r.getHeight()-1); }

void grid (juce::Graphics& g, Rect r, bool visible, bool frequencyAxis, double duration, double minY, double maxY, bool pitch = false)
{
    Ink c;
    const int steps = r.getWidth() > 540 ? 10 : (r.getWidth() > 260 ? 5 : 3);
    const int rows = r.getHeight() > 145 ? 4 : 2;
    for (int i = 0; i <= steps; ++i)
    {
        const int idx = juce::roundToInt ((bandCount-1)*i/(double)steps);
        float frac = i/(float)steps, x = xp (r,frequencyAxis ? (idx+.5)/bandCount : frac);
        if (visible) Craft::drawGridLine (g,x,(float)r.getY(),x,(float)r.getBottom(),i%2==0,c.line);
        if (i == 0 || i == steps || r.getWidth() / steps >= 45 || i%2==0)
        {
            Rect box (std::clamp ((int) x-24,r.getX(),std::max (r.getX(),r.getRight()-48)),r.getBottom()+1,48,15);
            auto text = frequencyAxis ? bandTick (idx) : Text (duration*frac,1)+"s";
            label (g,box,text,c.line,i==0?juce::Justification::centredLeft:(i==steps?juce::Justification::centredRight:juce::Justification::centred),11.f);
        }
    }
    for (int i = 0; i <= rows; ++i)
    {
        const int idx = juce::roundToInt ((bandCount-1)*i/(double)rows);
        const float frac = i/(float)rows, y = yp (r,pitch ? (idx+.5)/bandCount : frac);
        if (visible) Craft::drawGridLine (g,(float)r.getX(),y,(float)r.getRight(),y,i%2==0,c.line);
        const auto text = pitch ? bandTick (idx) : Text (juce::roundToInt (minY+(maxY-minY)*frac));
        label (g,{r.getX()-29,(int)y-7,26,14},text,c.line,juce::Justification::centredRight,11.f);
    }
}

void marker (juce::Graphics& g, Rect r, float x, Colour colour)
{
    auto i = std::clamp (juce::roundToInt (x),r.getX(),r.getRight()-1);
    g.setColour (colour.withAlpha (.68f));
    g.fillRect (i,r.getY(),1,r.getHeight());
    g.setColour (colour);
    g.fillRect (i-2,r.getY(),5,3);
    g.fillRect (i-2,r.getBottom()-3,5,3);
}

void trace (juce::Graphics& g, Rect r, const std::vector<float>& values, float low, float high, Colour colour,
            bool fill = false, bool dots = false)
{
    if (values.empty()) return;
    const auto x = [&] (int i) { return xp (r, (i+.5)/values.size()); };
    const auto y = [&] (int i) { return yp (r, (values[(size_t)i]-low)/(high-low)); };
    const int n = (int) values.size();
    juce::Path path;
    path.startNewSubPath (x(0),y(0));
    for (int i=1;i<n;++i) path.lineTo (x(i),y(i));
    if (fill)
    {
        auto closed = path;
        closed.lineTo (x(n-1),(float)r.getBottom());
        closed.lineTo (x(0),(float)r.getBottom());
        closed.closeSubPath();
        g.setColour (colour.withAlpha (.13f));
        g.fillPath (closed);
    }
    Craft::drawStyledStroke (g,path,colour,dots ? 1.3f : 1.9f);
    if (dots)
        for (int i=0;i<n;++i)
            if (values[(size_t)i] > low)
                Craft::drawMeterCell (g,Rect (juce::roundToInt(x(i))-2,juce::roundToInt(y(i))-2,4,4),colour,true);
}

Text summary (const Track& t)
{
    return readDb (t.integrated)+" LUFS   "+readDb (t.maxTp)+" dBTP";
}

Text listenText (Listen s)
{
    switch (s)
    {
        case Listen::low: return tr ("Low");
        case Listen::mid: return tr ("Mid");
        case Listen::high: return tr ("High");
        case Listen::solo: return tr ("Solo band");
        case Listen::reject: return tr ("Notch");
        case Listen::harmonics: return tr ("Harmonics");
        default: return tr ("Full");
    }
}
} // namespace

void MixLab::Impl::draw (juce::Graphics& g, Rect bounds)
{
    using namespace juce;
    const Ink c;
    zones.clear();
    plot = {};
    Graphics::ScopedSaveState clip (g);
    g.reduceClipRegion (bounds);
    Craft::fillPanelSurface (g,bounds);
    if (bounds.getWidth() < 110 || bounds.getHeight() < 65) return;
    Rect area = bounds.reduced (3);
    const bool compact = area.getWidth() < 410, shortPanel = area.getHeight() < 180;
    auto button = [&] (Rect row, Action action, const Text& title, bool active, Colour colour)
    {
        auto box = row.reduced (1,1);
        if (box.getWidth() < 6) return;
        zones.push_back ({box,action});
        const auto state = active ? PinkXP::ControlState::active
                          : (box.contains (mouse) ? PinkXP::ControlState::hover : PinkXP::ControlState::normal);
        auto fill = active ? colour : PinkXP::btnFace;
        Craft::drawControlChrome (g,box,fill,state);
        label (g,box.reduced (2,0),title,Craft::readableAccentOn (PinkXP::ink,fill),Justification::centred,12.f);
    };
    auto tools = area.removeFromTop (shortPanel ? 20 : 24);
    const int perSource = standalone() ? 3 : 2;
    const int groups = pair() ? 2 : 1;
    const int count = groups*perSource + (standalone()?1:0) + 1 + (type == Type::referenceAB ? 1 : 0);
    const int w = std::max (1,tools.getWidth()/count);
    for (int side = 0; side < groups; ++side)
    {
        auto name = Text (side ? "B" : "A");
        auto& src = selection.sources[side];
        Colour accent = side ? c.b : c.a;
        button (tools.removeFromLeft (w),side ? Action::captureB : Action::captureA,
                compact ? (side ? "B+" : "A+") : tr ("Grab")+" "+name,src.captured != nullptr,accent);
        button (tools.removeFromLeft (w),side ? Action::fileB : Action::fileA,
                compact ? (side ? "B..." : "A...") : tr ("File")+" "+name,src.file != File(),accent);
        if (standalone())
        {
            bool playing = auditionIndex == side && (scanning || panel.labPlaying());
            button (tools.removeFromLeft (w),side ? Action::playB : Action::playA,
                    playing ? tr ("Stop") : (side ? "> B" : "> A"),playing,accent);
        }
    }
    if (type == Type::referenceAB)
        button (tools.removeFromLeft (w),Action::toggle,tr ("Match"),config.match,c.a);
    if (standalone()) button (tools.removeFromLeft (w),Action::listen,listenText (listenMode()),config.listen!=0,c.a);
    button (tools,Action::reset,pair() ? tr ("Clear") : tr ("Live input"),live(),c.a);

    Craft::drawPanelWell (g,area,c.canvas);
    auto inside = area.reduced (5,3);
    const bool tall = inside.getHeight() > 180;
    const bool wide = inside.getWidth() > 510;
    const int row = shortPanel ? 15 : 19;
    if (tall)
    {
        auto bar = inside.removeFromTop (row);
        auto tail = bar.removeFromRight (compact ? 65 : 104);
        const auto current = panel.labInspecting() ? tr ("Review") : tr ("Input");
        const auto detail = live() ? tr ("Live input") : tr ("Grab");
        const double seconds = live() ? std::min (4.,config.duration) : config.duration;
        const auto& tape = panel.labHub.lab;
        const auto available = tape.reviewing() ? (tape.endSample()-tape.oldest())/tape.rate
                                               : (history.rate>0. ? history.filled/history.rate : 0.);
        const auto progress = std::min (1.,available/seconds);
        for (int i=0;i<10;++i)
        {
            const auto px = tail.getWidth()/10;
            Craft::drawMeterCell (g,Rect (tail.getX()+i*px,tail.getCentreY()-3,px-1,6),c.a,i<progress*10.);
        }
        auto stamp = bar.removeFromRight (compact ? 85 : 118);
        label (g,stamp,detail+" "+Text (seconds,1)+" s",c.line);
        int width = bar.getWidth()/groups;
        for (int i=0; i<groups; ++i)
        {
            auto& src = selection.sources[i];
            Text title = src.file != File() ? src.file.getFileNameWithoutExtension()+" @"+Text(config.start[i],2)
                        : src.captured ? span (src.captured->view().duration()) : current;
            label (g,bar.removeFromLeft(width).reduced(2,0),(i ? "B  " : "A  ")+title,i?c.b:c.a,Justification::centredLeft);
        }
    }

    auto status = inside.removeFromTop (row);
    auto foot = inside.removeFromBottom (row);
    plot = inside.withTrimmedLeft (30).withTrimmedRight (6).withTrimmedTop (7).withTrimmedBottom (17);
    if (message.isNotEmpty()) label (g,status,message,Craft::readableAccentOn(PinkXP::danger,c.canvas));
    else if (result && type == Type::referenceAB)
    {
        const auto& a = result->tracks[0];
        const auto& b = result->tracks[1];
        auto right = wide ? status.removeFromRight (138) : Rect();
        const int w2 = status.getWidth()/2;
        for (int i=0;i<2;++i)
        {
            const auto& t = i ? b : a;
            label (g,status.removeFromLeft (w2),(i ? "B  " : "A  ")+(compact ? readDb (t.integrated)+" LUFS" : summary(t)),i?c.b:c.a);
        }
        auto trims = trim();
        Text text = !config.match ? tr ("Original")
                   : !a.view.valid() || !b.view.valid() || a.integrated <= -70.f || b.integrated <= -70.f ? tr ("Match unavailable")
                   : tr ("Match")+" "+(trims[0]<0.f?"A ":"B ")+signedDb (std::min(trims[0],trims[1]));
        label (g,right,text,c.ink);
    }
    else
    {
        Text state;
        if (type == Type::kickBass) state = tr ("A Kick / B Bass")+"    < "+Text (config.opts.lowHz,0)+" Hz";
        if (type == Type::masking) state = tr ("Overlap only")+"    "+Text (config.opts.gateDb,0)+" dBFS    +/-"+Text(config.opts.overlapToleranceDb,0)+" dB";
        if (type == Type::transientScope) state = config.style ? tr ("Active range P90 - P10") : tr ("Attack / body")+"   "+Text(config.opts.attackMs)+" / "+Text(config.opts.bodyMs)+" ms";
        if (type == Type::resonance) state = tr ("Persistent peaks")+"    > "+Text(config.opts.prominenceDb,0)+" dB    "+Text(config.opts.persistence*100.f,0)+"%";
        if (result) state += "    "+span (result->duration);
        label (g,status,scanning && !result ? tr ("Analysing...") : state,c.ink);
    }

    if (plot.getWidth()<30 || plot.getHeight()<14) return;
    if (!result || (pair() && type != Type::referenceAB && (!result->tracks[0].clip || !result->tracks[1].clip)))
    {
        grid (g,plot,config.grid,type == Type::referenceAB || type == Type::resonance,config.duration,-config.rangeDb,0.);
        const Text hint = type == Type::referenceAB ? tr ("Grab two takes or open two files")
                        : type == Type::kickBass ? tr ("Load aligned kick and bass stems")
                        : type == Type::masking ? tr ("Open two stems with the same start")
                        : tr ("Waiting for audio");
        label (g,plot.reduced (3,0),hint,c.ink,Justification::centred,14.f);
        label (g,foot,pair() ? tr ("Use settings to set file starts and duration") : tr ("Grab locks the recent input"),c.line);
    }
    else
    {
        zones.push_back ({plot,Action::plot});
        if (type == Type::resonance) drawPeaks (g,plot,foot);
        else if (type == Type::masking) drawHeat (g,plot,foot);
        else if (type == Type::referenceAB || (type == Type::transientScope && config.style)) drawSpectrum (g,plot,foot);
        else drawTime (g,plot,foot);
    }
    Craft::drawCanvasFinishOverlay (g,area);
}


void MixLab::Impl::drawSpectrum (juce::Graphics& g, Rect r, Rect foot)
{
    const Ink c;
    const bool range = type == Type::transientScope;
    const int style = config.style;
    const float low = range || style != 0 ? 0.f : -(float)config.rangeDb;
    const float high = range ? 36.f : (style == 1 ? 100.f : style == 2 ? 36.f : 0.f);
    grid (g,r,config.grid,true,0.,low,high);
    const auto trims = trim();
    const int cursor = r.contains (mouse) ? std::clamp ((mouse.x-r.getX())*bandCount/r.getWidth(),0,bandCount-1) : selectedBand;
    Text readout = frequency (centreHz (cursor));
    const Text unit = style == 1 && !range ? "%" : " dB";
    if (range || style != 0 || r.getWidth() > 300)
        readout += "   " + (range ? Text ("P90-P10") : style == 1 ? tr ("Side") : style == 2 ? tr ("Mono loss") : tr ("Level"));
    for (int side = 0; side < 2; ++side)
    {
        const auto& track = result->tracks[side];
        if (!track.clip) continue;
        const auto& s = track.spectrum;
        auto colour = side ? c.b : c.a;
        std::vector<float> v;
        for (size_t i = 0; i < bandCount; ++i)
        {
            const bool missing = s.db[i] < -120.f || centreHz ((int)i) > track.view.rate * .5;
            float y = missing ? floorDb : range ? s.range[i] : style == 1 ? s.width[i] : style == 2 ? s.loss[i] : s.db[i] + trims[(size_t)side];
            v.push_back (y);
        }
        if (!range) trace (g,r,v,low,high,colour,!side,side != 0);
        else
            for (int i = 0; i < bandCount; ++i)
            {
                auto x = (int)xp (r,i/(double)bandCount);
                auto y = (int)yp (r,v[(size_t)i]/high);
                if (v[(size_t)i] > 0.f)
                    Craft::drawMeterCell (g,Rect(x,y,std::max (1,r.getWidth()/bandCount-1),r.getBottom()-y),i==cursor?c.b:colour,true);
            }
        readout += (range ? " " : (side ? "   B " : "   A ")) + readDb (v[(size_t)cursor]) + unit;
        if (!range && r.getWidth() >= 530 && track.envelope.contrast[0] > floorDb)
            readout += "  "+tr ("Atk")+" "+signedDb (track.envelope.contrast[0]);
    }
    marker (g,r,xp (r,(cursor+.5)/bandCount),c.ink);
    label (g,foot,readout,c.ink);
}

void MixLab::Impl::drawTime (juce::Graphics& g, Rect r, Rect foot)
{
    const Ink c;
    const auto& a = result->tracks[0].envelope;
    const auto& b = result->tracks[1].envelope;
    const bool kick = type == Type::kickBass;
    const int band = kick ? 1 : config.listen;
    const size_t k = (size_t)band;
    const auto& hits = a.hits[k];
    const int n = kick ? std::min (a.size(),b.size()) : a.size();
    if (!n) return;
    const int cols = std::min (n,r.getWidth());
    const int cursor = std::clamp (r.contains (mouse) ? (mouse.x-r.getX())*n/r.getWidth() :
                                  (int) std::round (cueS/Dynamics::stepS),0,n-1);
    const float low = -(float) config.rangeDb;
    grid (g,r,config.grid,false,result->duration,low,0.);
    std::vector<float> first,second;
    first.reserve ((size_t)cols);
    second.reserve ((size_t)cols);
    for (int i=0;i<cols;++i)
    {
        const int start = n*i/cols, end = n*(i+1)/cols;
        float peak = 0.f;
        for (int j=start;j<end;++j) peak = std::max (peak,a.ticks[(size_t)j].peak[k]);
        first.push_back (kick ? powerDb (a.mean (band,start-2,end+2)) : ampDb (peak));
        second.push_back (powerDb ((kick ? b : a).mean (band,start-2,end+2)));
    }
    const auto xTick = [=] (int t) { return xp (r,t/(double)n); };
    auto stripe = [&] (int from, int to, Colour colour, int y)
    {
        g.setColour (colour);
        g.fillRect ((int)xTick (from),y,std::max (1,(int)xTick (to)-(int)xTick (from)),3);
    };
    for (const auto& event : result->relations)
    {
        stripe (event.tick,event.tick + event.kickTailMs/5,c.a,r.getY());
        if (event.recoveryMs > 0) stripe (event.tick,event.tick + event.recoveryMs/5,c.b,r.getY()+4);
    }
    trace (g,r,first,low,0.f,c.a,true);
    trace (g,r,second,low,0.f,c.b);
    const Hit* nearest = nullptr;
    int distance = n+1;
    for (const auto& hit : hits)
    {
        if (hit.tick >= n) break;
        int d = std::abs (cursor-hit.tick);
        if (d < distance) { distance = d; nearest = &hit; }
        int x = (int)xTick (hit.tick);
        g.setColour (c.a.withAlpha (.45f));
        g.fillRect (x,r.getY(),1,r.getHeight());
        g.setColour (c.a);
        g.fillRect (x-2,r.getBottom()-5,5,5);
    }
    marker (g,r,xTick(cursor),c.ink);
    Text detail;
    if (kick)
    {
        const auto& events = result->relations;
        if (events.empty()) detail = tr ("No kick onsets above gate");
        else
        {
            const auto& e = *std::min_element (events.begin(),events.end(),[&] (const auto& x,const auto& y)
            { return std::abs (cursor-x.tick)<std::abs (cursor-y.tick); });
            if (r.getWidth() > 350)
                detail = span (e.tick*Dynamics::stepS)+"    "+tr ("Tail")+" "+Text(e.kickTailMs)+" ms    ";
            detail += tr ("Overlap")+" "+Text(e.overlapMs)+" ms    "
                   + (e.hasDip ? tr ("Recovery")+" "+(e.recoveryMs<0 ? Text("--") : Text (e.recoveryMs)+" ms") : tr ("No clear dip"));
        }
    }
    else
    {
        detail = listenText ((Listen)band)+"   "+tr ("Crest")+" "+(a.rms[k]<=floorDb ? Text("--") : readDb(a.crest[k]))+" dB";
        if (nearest)
        {
            if (r.getWidth() < 350) detail.clear();
            detail += "    "+span (nearest->tick*Dynamics::stepS)+"    "+tr ("Atk")+" "+readDb (nearest->attackDb)
                    +"    "+tr ("Body")+" "+(nearest->bodyPresent ? readDb (nearest->bodyDb) : Text("--"))+" dBFS";
        }
        else detail += "    "+tr ("No detected onsets");
    }
    label (g,foot,detail,c.ink);
}

void MixLab::Impl::drawHeat (juce::Graphics& g, Rect r, Rect foot)
{
    const Ink c;
    const auto& heat = result->overlap;
    const int n = (int)heat.map.size();
    if (!n) return;
    // Draw one pixel tile per frame/band. Cache only the compact CPU image and recolour on theme changes.
    if (heatImage.isNull() || heatKey.lock() != result || heatColour != c.a || heatSecond != c.b)
    {
        heatKey = result;
        heatColour = c.a; heatSecond = c.b;
        heatImage = juce::Image (juce::Image::ARGB,n,bandCount,true,juce::SoftwareImageType());
        juce::Image::BitmapData pixels (heatImage,juce::Image::BitmapData::writeOnly);
        for (int i = 0; i < n; ++i)
            for (int k = 0; k < bandCount; ++k)
            {
                const float v = heat.map[(size_t)i][(size_t)k];
                if (v > 0.f)
                {
                    auto col = v < .5f ? c.a.withAlpha (.22f + v*1.55f) : c.b.withAlpha (std::min (1.f,v+.15f));
                    pixels.setPixelColour (i,bandCount-1-k,col);
                }
            }
    }
    {
        juce::Graphics::ScopedSaveState clip (g);
        g.setImageResamplingQuality (juce::Graphics::lowResamplingQuality);
        g.drawImage (heatImage,r.toFloat(),juce::RectanglePlacement::stretchToFit);
    }
    grid (g,r,config.grid,false,result->duration,0.,1.,true);
    if (heat.strongestFrame < 0)
    {
        label (g,r,tr ("No overlap above gate"),c.ink);
        return;
    }
    const bool hover = r.contains (mouse);
    const int frame = std::clamp (hover ? (mouse.x-r.getX())*n/r.getWidth() :
                                  (cueS > 0. ? (int) (cueS/Spectrum::hopS) : heat.strongestFrame),0,n-1);
    const int b = std::clamp (hover ? (r.getBottom()-1-mouse.y)*bandCount/r.getHeight() : selectedBand,0,bandCount-1);
    marker (g,r,xp (r,(frame+.5)/n),c.ink);
    g.setColour (c.line);
    g.fillRect (r.getX(),(int)yp (r,(b+.5)/bandCount),r.getWidth(),1);
    auto db = [&] (int i) { return readDb (result->tracks[i].spectrum.frames[(size_t)frame][(size_t)b]); };
    Text detail = frequency (centreHz(b))+"    "+span (frame*Spectrum::hopS)+"    A "+db(0)+"   B "+db(1)+" dBFS";
    if (r.getWidth() >= 335) detail += "    "+tr ("Total")+" "+span (heat.seconds[(size_t)b]);
    label (g,foot,detail,c.ink);
}

void MixLab::Impl::drawPeaks (juce::Graphics& g, Rect r, Rect foot)
{
    const Ink c;
    const auto& s = result->tracks[0].spectrum;
    const float low = -(float) config.rangeDb;
    grid (g,r,config.grid,true,0.,low,0.);
    trace (g,r,{s.db.begin(),s.db.end()},low,0.f,c.line,true);
    const auto* peak = selected();
    if (!peak)
    {
        label (g,foot,tr ("No persistent peaks"),c.ink);
        return;
    }
    auto x = [r] (float hz) { return (int)xp (r,xForHz(hz)); };
    for (int h=2; h<=16 && h*peak->hz<=20000.f; ++h)
    {
        int xx = x(h*peak->hz);
        g.setColour (c.b.withAlpha (.5f));
        g.fillRect (xx,r.getY(),1,6);
        g.fillRect (xx,r.getBottom()-6,1,6);
    }
    for (const auto& p : s.peaks)
    {
        int xx = x (p.hz);
        int top = (int)yp (r,(p.levelDb-low)/-low);
        Colour col = &p == peak ? c.ink : (p.harmonic > 0 ? c.b : c.a);
        g.setColour (col.withAlpha (.82f));
        g.fillRect (xx-1,top,3,r.getBottom()-top);
        Craft::drawMeterCell (g,Rect(xx-3,top-2,7,5),col,true);
    }
    auto tag = frequency(peak->hz);
    if (peak->harmonic) tag += "   "+Text(peak->harmonic)+"x "+frequency (peak->rootHz);
    auto badge = Rect (x(peak->hz)-75,r.getY(),150,18).constrainedWithin (r);
    Craft::drawReadoutCard (g,badge,c.canvas);
    label (g,badge,tag,c.ink);
    if (r.getWidth() > 380 && r.getHeight() > 85)
    {
        // Discrete harmonic levels relative to the strongest measured partial.
        const auto levels = partials (s,peak->hz);
        const float max = *std::max_element (levels.begin(),levels.end());
        Rect strip (badge.getCentreX() > r.getCentreX() ? r.getX() : r.getRight()-152,r.getY(),152,44);
        Craft::drawReadoutCard (g,strip,c.canvas);
        for (int i=0;i<8;++i)
        {
            const float p = levels[(size_t)i];
            const auto col = i ? c.b : c.a;
            auto slot = strip.removeFromLeft (19).reduced(1,2);
            label (g,slot.removeFromBottom(14),"H"+Text(i+1),p>floorDb ? col : c.line,juce::Justification::centred,10.f);
            if (p>floorDb)
            {
                const int h = juce::roundToInt (slot.getHeight()*std::clamp (1.f+(p-max)/48.f,.05f,1.f));
                Craft::drawMeterCell (g,slot.removeFromBottom(h).reduced (2,0),col,true);
            }
        }
    }
    Text detail = readDb (peak->levelDb)+" dBFS    "+tr ("Local")+" "+signedDb (peak->prominence)
                  +"    "+Text(peak->proportion*100.f,0)+"%";
    if (r.getWidth() > 320) detail += "    "+span(peak->timeS)+"    Q "+Text(config.q,1);
    label (g,foot,detail,c.ink);
}


MixLab::MixLab (ModuleType type, AnalyserHub& hub) : LabPanel (type,hub), impl (std::make_unique<Impl> (*this,type))
{
    setMinSize (244,140);
    setDefaultSize (540,306);
}
MixLab::~MixLab() = default;
void MixLab::processLab (const LabBlock& b) { impl->push (b); }
void MixLab::paintContent (juce::Graphics& g, Rect r) { impl->draw (g,r); }
void MixLab::mouseDown (const juce::MouseEvent& e)
{
    ModulePanel::mouseDown (e);
    impl->dragging = false;
    if (e.mods.isLeftButtonDown() && !isPanelChromePointerActive() && !isResizeEdgePoint (e.getPosition()))
        impl->click (e.getPosition());
}
void MixLab::mouseDrag (const juce::MouseEvent& e)
{
    if (impl->dragging) { impl->mouse = e.getPosition(); impl->choose (impl->mouse); }
    else ModulePanel::mouseDrag (e);
}
void MixLab::mouseMove (const juce::MouseEvent& e)
{
    ModulePanel::mouseMove (e);
    impl->mouse = e.getPosition();
    repaint (getContentBounds());
}
void MixLab::mouseExit (const juce::MouseEvent& e)
{
    ModulePanel::mouseExit (e);
    impl->mouse = {-1,-1};
    repaint (getContentBounds());
}

void MixLab::buildParamDefs (std::vector<ParamDef>& out) const
{
    const auto type = getModuleType();
    const bool pair = type == Type::kickBass || type == Type::referenceAB || type == Type::masking;
    const bool envelope = type == Type::transientScope || type == Type::kickBass || type == Type::referenceAB;
    out.push_back (ParamDef::slider ("duration","Phrase length",.5,30.,.5," s",
        "Grab captures recent input. Files use this length from the chosen start. The shorter take sets the comparison length.").in ("Source"));
    out.push_back (ParamDef::slider ("startA","File A start",0.,3600.,.01," s",
        "Set the file cue independently. Captured input ends at the cursor.",60.).in ("Source"));
    if (pair)
        out.push_back (ParamDef::slider ("startB","File B start",0.,3600.,.01," s",
            "Use aligned stems for overlap and bass recovery.",60.).in ("Source"));
    if (type == Type::referenceAB)
    {
        out.push_back (ParamDef::toggle ("match","Match loudness",
            "Attenuate the louder copy. Original LUFS and peak stay visible. Mono playback uses both speakers.").in ("Comparison"));
        out.push_back (ParamDef::choice ("view","Compare",
            {"Band RMS","Side power","Mono loss"},
            "Stereo RMS, side energy share or level lost when folding to mono.").in ("Comparison"));
    }
    if (type == Type::transientScope)
        out.push_back (ParamDef::choice ("view","Display style",{"Envelope","Active range P90 - P10"},
            "Compare band levels between the loudest and quietest active deciles.").in ("Analysis"));
    if (type == Type::masking || type == Type::kickBass)
        out.push_back (ParamDef::slider ("tolerance","Level difference",1.,36.,1.," dB",
            "Mark only when both sources clear the gate and their levels differ by at most this amount.").in ("Analysis"));
    if (type == Type::resonance)
    {
        out.push_back (ParamDef::slider ("prominence","Peak prominence",3.,36.,1.," dB",
            "Minimum level above neighbouring bins. A tonal note can also produce a peak.").in ("Analysis"));
        out.push_back (ParamDef::slider ("persistence","Peak occupancy",5.,100.,1.,"%",
            "Minimum fraction of the phrase containing a peak at this frequency.").in ("Analysis"));
    }
    out.push_back (ParamDef::slider ("gate","Analysis gate",-96.,-18.,1.," dBFS",
        "Exclude quiet details from event detection and active ranges.").in ("Analysis"));
    if (envelope)
    {
        out.push_back (ParamDef::slider ("attack","Attack window",5.,80.,5.," ms").in ("Onsets"));
        out.push_back (ParamDef::slider ("body","Body window",15.,300.,5.," ms").in ("Onsets"));
        out.push_back (ParamDef::slider ("rise","Minimum rise",2.,18.,.5," dB").in ("Onsets"));
        out.push_back (ParamDef::slider ("gap","Minimum spacing",25.,300.,5.," ms").in ("Onsets"));
        out.push_back (ParamDef::slider ("lowHz","Low crossover",60.,320.,5.," Hz").in ("Bands"));
        out.push_back (ParamDef::slider ("highHz","High crossover",600.,3600.,50.," Hz").in ("Bands"));
    }
    if (type == Type::resonance || type == Type::masking)
    {
        auto modes = type == Type::masking ? juce::StringArray {"Full","Solo band"}
                                           : juce::StringArray {"Full","Solo band","Notch","Harmonics"};
        out.push_back (ParamDef::choice ("listen","Audition",modes,
            "Select a peak or band on the plot before playing. Playback is available in Standalone.").in ("Monitor"));
        if (type == Type::resonance)
            out.push_back (ParamDef::slider ("filterQ","Filter Q",.5,48.,.5).in ("Monitor"));
    }
    else
        out.push_back (ParamDef::choice ("listen","Monitor band",{"Full","Low","Mid","High"},
            "Band solo affects Standalone playback only. In Envelope view it also selects the measured band.").in ("Bands"));
    if (type != Type::masking)
        out.push_back (ParamDef::slider ("scale","Graph range",36.,108.,6.," dB").in ("Scale"));
    out.push_back (ParamDef::toggle ("grid","Show grid").in ("Scale"));
}

double MixLab::getParamValue (const juce::String& id) const
{
    const auto& c = impl->config;
    const auto& o = c.opts;
    if (id=="duration") return c.duration;
    if (id=="startA") return c.start[0];
    if (id=="startB") return c.start[1];
    if (id=="match") return c.match;
    if (id=="view") return c.style;
    if (id=="tolerance") return o.overlapToleranceDb;
    if (id=="prominence") return o.prominenceDb;
    if (id=="persistence") return o.persistence*100.;
    if (id=="gate") return o.gateDb;
    if (id=="attack") return o.attackMs;
    if (id=="body") return o.bodyMs;
    if (id=="rise") return o.riseDb;
    if (id=="gap") return o.minGapMs;
    if (id=="lowHz") return o.lowHz;
    if (id=="highHz") return o.highHz;
    if (id=="listen") return c.listen;
    if (id=="filterQ") return c.q;
    if (id=="scale") return c.rangeDb;
    if (id=="grid") return c.grid;
    return 0.;
}

void MixLab::setParamValue (const juce::String& id, double value)
{
    if (!std::isfinite(value)) return;
    std::vector<ParamDef> defs;
    buildParamDefs (defs);
    const auto d = std::find_if (defs.begin(),defs.end(),[&](const auto& def){ return def.id==id; });
    if (d == defs.end()) return;
    const double v = std::clamp (value,d->minV,d->maxV);
    if (std::abs (getParamValue(id)-v)<.00001) return;
    auto& c = impl->config;
    auto& o = c.opts;
    if (id=="match") c.match = v>=.5;
    else if (id=="view") c.style = juce::roundToInt (v);
    else if (id=="listen") c.listen = juce::roundToInt (v);
    else if (id=="filterQ") c.q = (float)v;
    else if (id=="scale") c.rangeDb = juce::roundToInt(v);
    else if (id=="grid") c.grid = v>=.5;
    else
    {
        if (id=="duration") c.duration = v;
        if (id=="startA") c.start[0] = v;
        if (id=="startB") c.start[1] = v;
        if (id=="tolerance") o.overlapToleranceDb = (float)v;
        if (id=="prominence") o.prominenceDb = (float)v;
        if (id=="persistence") o.persistence = (float)(v*.01);
        if (id=="gate") o.gateDb = (float)v;
        if (id=="attack") o.attackMs = juce::roundToInt(v);
        if (id=="body") o.bodyMs = juce::roundToInt(v);
        if (id=="rise") o.riseDb = (float)v;
        if (id=="gap") o.minGapMs = (float)v;
        if (id=="lowHz") o.lowHz = (float)v;
        if (id=="highHz") o.highHz = (float)v;
        impl->refresh();
    }
    repaint();
}
