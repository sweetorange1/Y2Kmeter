#include "source/ui/modules/SongLab.h"
#include "source/ui/SkinCraft.h"
#include <atomic>

namespace
{
using namespace y2k::songlab;
using Rect = juce::Rectangle<int>;
using SongPoint = juce::Point<float>;
using Text = juce::String;
using Paint = juce::Graphics;
using Colour = juce::Colour;
namespace Craft = PinkXP::Craft;
using y2k::tr;

constexpr const char* formats = "*.wav;*.aif;*.aiff;*.flac;*.ogg;*.mp3";

struct Palette
{
    Colour paper = PinkXP::content, ink = PinkXP::ink, dim = ink.withMultipliedAlpha (0.73f);
    std::array<Colour, 3> band {};
    Palette()
    {
        auto seed = PinkXP::chartAnchor;
        const bool crt = PinkXP::getSkinTokens().frameStyle == PinkXP::FrameStyle::crtPhosphor;
        if (seed.getSaturation() < 0.1f && ! crt) seed = PinkXP::sel;
        for (size_t i = 0; i < 3; ++i)
        {
            auto c = crt ? seed.interpolatedWith (ink, 0.27f * (float) i)
                         : seed.withRotatedHue (i == 0 ? 0.0f : i == 1 ? -0.41f : 0.19f);
            // Keep chart traces distinct on nearby-white and dark canvas themes.
            if (std::abs (c.getPerceivedBrightness() - paper.getPerceivedBrightness()) < 0.22f)
                c = c.interpolatedWith (ink, 0.36f);
            band[i] = c;
        }
    }
};

void caption (Paint& g, Rect r, const Text& s, Colour col, float h = 12,
              int align = juce::Justification::centredLeft)
{
    if (r.getWidth() < 5 || r.getHeight() < 6 || s.isEmpty()) return;
    g.setColour (col);
    g.setFont (PinkXP::controlLabelFont (s, PinkXP::getAxisFont (std::min (h, r.getHeight() * 0.94f))));
    g.drawFittedText (s, r, juce::Justification (align), 1, 0.72f);
}
void mesh (Paint& g, Rect r, int cols, int rows)
{
    for (int i = 0; i <= cols; ++i)
    {
        const float x = (float) (r.getX() + (r.getWidth()-1)*i/cols);
        Craft::drawGridLine (g, x, (float) r.getY(), x, (float) r.getBottom()-1, (i%4)==0, PinkXP::ink);
    }
    for (int i = 0; i <= rows; ++i)
    {
        const float y = (float) (r.getY() + (r.getHeight()-1)*i/rows);
        Craft::drawGridLine (g, (float) r.getX(), y, (float) r.getRight()-1, y, i*2==rows, PinkXP::ink);
    }
}
void stroke (Paint& g, SongPoint a, SongPoint b, Colour c, float thickness = 1.3f)
{
    if (PinkXP::getSkinTokens().pixelSnapped)
        Craft::drawPixelThickLine (g, a.x, a.y, b.x, b.y, c, std::max (1, juce::roundToInt (thickness)));
    else
    {
        juce::Path p;
        p.startNewSubPath (a); p.lineTo (b);
        Craft::drawStyledStroke (g, p, c, thickness);
    }
}
void dot (Paint& g, SongPoint p, float size, Colour c)
{
    Craft::drawStatusLed (g, juce::Rectangle<float> (size, size).withCentre (p), c, true, size > 5);
}
Text timeText (double t)
{
    int n = std::max (0, juce::roundToInt (t * 10));
    return Text (n/600) + ":" + Text ((n/10)%60).paddedLeft ('0',2) + "." + Text (n%10);
}
Text pct (float x) { return Text (juce::roundToInt (100 * x)) + "%"; }
Text signedNumber (float x) { return (x >= 0.05f ? "+" : "") + Text (x, 1); }
Text eventText (Change c)
{
    switch (c)
    {
        case Change::bassIn: return tr ("Bass returns");
        case Change::bassOut: return tr ("Bass recedes");
        case Change::opens: return tr ("Side energy rises");
        case Change::narrows: return tr ("Side energy falls");
        case Change::breakIn: return tr ("Sound resumes");
        case Change::surge: return tr ("Energy rises");
        case Change::hush: return tr ("Quiet break");
    }
    return {};
}
Text bandName (int i) { return i == 0 ? tr ("Low") : i == 1 ? tr ("Mid") : tr ("High"); }
Text letter (int n) { return Text::charToString ((juce::juce_wchar) ('A'+n%26)) + (n >= 26 ? Text (n/26+1) : Text()); }
}

struct SongLab::Job
{
    std::atomic<bool> cancelled { false };
    std::atomic<int> progress { 0 };
    std::unique_ptr<Analysis> analysis;
    std::vector<Section> parts;
    juce::AudioBuffer<float> preview;
    double sampleRate = 0;
    Text error;
};

SongLab::SongLab (ModuleType type, AnalyserHub& hub) : LabPanel (type, hub)
{
    values = { { "lowHz", 140 }, { "highHz", 3000 }, { "grid", 1 }, { "readouts", 1 },
               { "mapSpan", 0 }, { "changes", 1 }, { "structure", 1 }, { "mapLayer", 0 },
               { "preRoll", 2 }, { "window", 1 }, { "host", 1 }, { "bpm", 120 }, { "meter", 4 },
               { "division", 1 }, { "grooveBars", 0 }, { "swing", 50 }, { "layer", 0 }, { "latency", 0 },
               { "grooveView", 0 }, { "beatUnit", 0 }, { "trail", 4 }, { "tilt", 33 }, { "turn", 23 },
               { "floor", -65 }, { "fieldLayer", 0 }, { "lines", 1 } };
    setControlPanelEnabled (true);
}
SongLab::~SongLab()
{
    if (job) job->cancelled = true;
    if (workers) workers->removeAllJobs (true, -1);
}

void SongLab::buildParamDefs (std::vector<ParamDef>& out) const
{
    using D = ParamDef;
    const auto type = getModuleType();
    if (type == ModuleType::songMap)
    {
        out.push_back (D::choice ("mapSpan", "Map range", { "Whole input", "15 s", "30 s", "60 s", "180 s" },
                                 "Live input uses elapsed time. A local file shows its own timestamps.").in ("Song Map"));
        out.push_back (D::choice ("mapLayer", "Map detail", { "Low activity", "Onset density", "Quiet gaps" },
                           "Low activity and quiet gaps use an adaptive gate 26 dB below recent peaks, with a -60 dBFS floor."));
        out.push_back (D::toggle ("changes", "Change flags", "Hover a flag to read the change. Click the timeline to toggle a marker."));
        out.push_back (D::toggle ("structure", "Similar sections", "Letters group sections with similar sound and duration. They are estimates."));
        out.push_back (D::slider ("preRoll", "Preview lead", 0, 5, 0.5, " s", "Preview a local file from just before the selected mark in standalone mode."));
    }
    else if (type == ModuleType::musicDNA)
    {
        out.push_back (D::choice ("window", "Profile range", { "10 s", "30 s", "60 s", "Whole input" },
                                  "The file profile always covers the entire track. Energy shares are relative to the three filtered bands.").in ("Music DNA"));
    }
    else if (type == ModuleType::groove)
    {
        out.push_back (D::toggle ("host", "Follow DAW", "Use the host tempo and bar grid when available. Otherwise set tempo and tap a downbeat.").in ("Beat grid"));
        out.push_back (D::slider ("bpm", "Manual tempo", 30, 300, .1, " BPM"));
        out.push_back (D::slider ("meter", "Beats per bar", 1, 16, 1));
        out.push_back (D::choice ("beatUnit", "Beat unit", { "1/4", "1/8", "1/2" }));
        out.push_back (D::choice ("division", "Grid division", { "1/2 beat", "1/4 beat", "Triplets", "1/6 beat" }));
        out.push_back (D::slider ("swing", "Swing", 50, 75, 1, "%", "Offset the second division in each pair. Triplet grids use even spacing."));
        out.push_back (D::choice ("grooveBars", "Measure count", { "4", "8" }));
        out.push_back (D::choice ("layer", "Transient layer", { "Full band", "Low", "Mid", "High" },
                                  "The filters introduce frequency-dependent delay. For timing checks use full band on an isolated source.").in ("Onsets"));
        out.push_back (D::choice ("grooveView", "Rows", { "Bar lanes", "Overlay bars", "Low activity" }));
        out.push_back (D::slider ("latency", "Timing offset", -200, 200, .5, " ms", "Subtract a known recording delay from the measured attacks."));
    }
    else
    {
        out.push_back (D::choice ("fieldLayer", "Visible bands", { "All bands", "Low", "Mid", "High" }).in ("Space trails"));
        out.push_back (D::slider ("trail", "Trail length", 0.5, 12, .5, " s"));
        out.push_back (D::slider ("turn", "View angle", -55, 55, 1, " deg", "Horizontal position shows L/R power balance. Depth is elapsed time."));
        out.push_back (D::slider ("tilt", "Elevation", 5, 65, 1, " deg"));
        out.push_back (D::slider ("floor", "Display floor", -96, -24, 1, " dBFS"));
        out.push_back (D::toggle ("lines", "Connect trails"));
    }
    out.push_back (D::slider ("lowHz", "Low crossover", 50, 400, 5, " Hz", "Resets the live view and reanalyses an open file.").in ("Band split"));
    out.push_back (D::slider ("highHz", "High crossover", 1000, 12000, 100, " Hz"));
    out.push_back (D::toggle ("grid", "Show grid").in ("Display"));
    out.push_back (D::toggle ("readouts", "Show readouts"));
}
double SongLab::getParamValue (const Text& id) const
{
    const auto it = values.find (id);
    return it == values.end() ? 0 : it->second;
}
void SongLab::setParamValue (const Text& id, double value)
{
    auto it = values.find (id);
    if (it == values.end() || ! std::isfinite (value)) return;
    std::vector<ParamDef> defs;
    buildParamDefs (defs);
    for (const auto& d : defs)
        if (d.id == id)
        {
            value = std::clamp (value, d.minV, d.maxV);
            if (d.step > 0) value = d.minV + std::round ((value - d.minV) / d.step) * d.step;
            else if (d.kind == ParamDef::Kind::toggle) value = value >= .5;
            if (value == it->second) return;
            it->second = value;
            if (id == "lowHz" || id == "highHz")
            {
                live = fresh (live.rate());
                firstSample = -1;
                liveMarks.clear();
                fixedOrigin = false;
                if (inputFile.existsAsFile()) importFile (inputFile);
            }
            invalidate();
            repaint();
            return;
        }
}
SongLab::Analysis SongLab::fresh (double fs) const
{
    return Analysis (fs, (float) getParamValue ("lowHz"), (float) getParamValue ("highHz"));
}
bool SongLab::reviewing() const { return ! imported && labHub.lab.reviewing(); }
double SongLab::position() const
{
    if (imported) return selected >= 0 ? selected : imported->seconds();
    if (! reviewing()) return live.seconds();
    return std::min (live.seconds(), (labHub.lab.cursor - firstSample) / live.rate());
}
SongLab::Analysis& SongLab::current() { return imported ? *imported : live; }
SongLab::Marks& SongLab::marks() { return imported ? fileMarks : liveMarks; }
void SongLab::invalidate()
{
    sections.clear();
    sectionTime = profileTime = selected = -1;
}
void SongLab::notice (const Text& t)
{
    status = t;
    statusUntil = juce::Time::getMillisecondCounterHiRes() + 3200.0;
    repaint();
}
void SongLab::processLab (const LabBlock& b)
{
    if (b.count <= 0 || ! b.left || !(b.sampleRate >= 4000)) return;
    if (b.reset || b.sampleRate != live.rate() || firstSample < 0)
    {
        live = fresh (b.sampleRate);
        firstSample = b.start;
        liveMarks.clear();
        if (! imported) { invalidate(); fixedOrigin = false; }
    }
    if (b.bpm > 0 && b.bpm <= 500 && std::isfinite (b.ppq))
    {
        hostBpm = b.bpm;
        hostBeats = std::clamp (b.numerator, 1, 32);
        hostDen = std::clamp (b.denominator, 1, 32);
        const double bar = hostBeats * 4.0 / hostDen;
        hostOrigin = live.seconds() - std::fmod (b.ppq, bar) * 60.0 / b.bpm;
    }
    else hostBpm = 0;
    live.push (b.left, b.channels > 1 ? b.right : nullptr, b.count);
    if (! liveMarks.empty() && live.begin() > 0)
        liveMarks.erase (std::remove_if (liveMarks.begin(), liveMarks.end(),
                          [this] (double t) { return t < live.begin(); }), liveMarks.end());
}

bool SongLab::isInterestedInFileDrag (const juce::StringArray& files)
{
    return files.size() == 1 && juce::File (files[0]).hasFileExtension ("wav;aif;aiff;flac;ogg;mp3");
}
void SongLab::filesDropped (const juce::StringArray& files, int, int)
{
    if (isInterestedInFileDrag (files)) importFile (juce::File (files[0]));
}

void SongLab::importFile (const juce::File& source)
{
    if (! source.existsAsFile()) { notice (tr ("Cannot read this audio file")); return; }
    if (job) job->cancelled = true;
    if (! workers) workers = std::make_unique<juce::ThreadPool> (1);
    auto task = job = std::make_shared<Job>();
    const float low = (float) getParamValue ("lowHz"), high = (float) getParamValue ("highHz");
    const auto bytes = source.getSize(), stamp = source.getLastModificationTime().toMilliseconds();
    juce::Component::SafePointer<SongLab> safe (this);
    workers->addJob ([safe, task, source, low, high, bytes, stamp]
    {
        if (task->cancelled) return;
        juce::AudioFormatManager fm;
        fm.registerBasicFormats();
        std::unique_ptr<juce::AudioFormatReader> reader (fm.createReaderFor (source));
        if (! reader || ! std::isfinite (reader->sampleRate) || reader->sampleRate < 4000
            || reader->sampleRate > 768000 || reader->lengthInSamples <= 0)
            task->error = "Cannot read this audio file";
        else if (reader->numChannels < 1 || reader->numChannels > 2)
            task->error = "Choose a mono or stereo file";
        else if (reader->lengthInSamples > Analysis::maxDuration * reader->sampleRate)
            task->error = "Choose a file up to 60 minutes";
        else
        {
            task->analysis = std::make_unique<Analysis> (reader->sampleRate, low, high);
            juce::AudioBuffer<float> block (2, 8192);
            const auto total = reader->lengthInSamples;
            for (int64_t pos = 0; pos < total; pos += block.getNumSamples())
            {
                if (task->cancelled) return;
                const int n = (int) std::min<int64_t> (total - pos, block.getNumSamples());
                if (! reader->read (&block, 0, n, pos, true, true)) { task->error = "Cannot read this audio file"; break; }
                task->analysis->push (block.getReadPointer (0), block.getReadPointer (reader->numChannels == 1 ? 0 : 1), n);
                task->progress = (int) ((pos+n)*100 / total);
            }
            if (task->cancelled) return;
            task->analysis->finish();
            task->parts = task->analysis->structure();
        }
        juce::MessageManager::callAsync ([safe, task, source, bytes, stamp]
        {
            if (task->cancelled || safe == nullptr || safe->job != task) return;
            safe->job.reset();
            if (task->error.isNotEmpty()) { safe->notice (tr (task->error)); return; }
            safe->invalidate();
            safe->inputFile = source;
            safe->fileSize = bytes;
            safe->modifiedMs = stamp;
            safe->imported = std::move (task->analysis);
            safe->sections = std::move (task->parts);
            safe->sectionTime = safe->imported->seconds();
            safe->fixedOrigin = false;
            safe->storeMarks (true);
            safe->repaint();
        });
    });
    repaint();
}

void SongLab::listen()
{
    if (labPlaying()) { labStop(); return; }
    if (! imported || job || ! workers) return;
    const auto source = inputFile;
    const double start = std::max (0.0, (selected >= 0 ? selected : 0.0) - getParamValue ("preRoll"));
    if (source.getSize() != fileSize || source.getLastModificationTime().toMilliseconds() != modifiedMs)
    {
        notice (tr ("File changed. Open it again."));
        return;
    }
    juce::Component::SafePointer<SongLab> safe (this);
    auto task = job = std::make_shared<Job>();
    workers->addJob ([safe, task, source, start]
    {
        juce::AudioFormatManager fm;
        fm.registerBasicFormats();
        std::unique_ptr<juce::AudioFormatReader> reader (fm.createReaderFor (source));
        if (reader && std::isfinite (reader->sampleRate) && reader->sampleRate >= 4000 && reader->sampleRate <= 768000)
        {
            const auto pos = (int64_t) std::llround (start * reader->sampleRate);
            const auto frames = (int) std::min<int64_t> (reader->lengthInSamples - pos, (int64_t) (reader->sampleRate * 8));
            if (frames > 0)
            {
                task->preview.setSize (2, frames);
                if (reader->read (&task->preview, 0, frames, pos, true, true))
                    task->sampleRate = reader->sampleRate;
            }
        }
        juce::MessageManager::callAsync ([safe, task]
        {
            if (task->cancelled || safe == nullptr || safe->job != task) return;
            safe->job.reset();
            if (task->sampleRate <= 0) safe->notice (tr ("Cannot read this audio file"));
            else if (! safe->labPlay (task->preview, task->sampleRate))
                safe->notice (tr ("Preview unavailable. Use standalone mode."));
        });
    });
}

void SongLab::storeMarks (bool read)
{
    if (getModuleType() != ModuleType::songMap || ! imported) return;
    const auto dir = juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory)
                             .getChildFile ("Y2Kmeter").getChildFile ("SongMap");
    const auto key = inputFile.getFullPathName() + "|" + Text (fileSize) + "|" + Text (modifiedMs);
    const auto f = dir.getChildFile (Text::toHexString (key.hashCode64()) + ".marks");
    juce::StringArray lines;
    if (read)
    {
        fileMarks.clear();
        if (! f.existsAsFile() || f.getSize() > 32768) return;
        f.readLines (lines);
        for (const auto& text : lines)
        {
            const auto t = text.getDoubleValue();
            if (std::isfinite (t) && t >= 0 && t <= imported->seconds() && fileMarks.size() < 512)
                fileMarks.push_back (t);
        }
    }
    else
    {
        for (const double t : fileMarks) lines.add (Text (t, 5));
        if (dir.createDirectory().failed() || ! f.replaceWithText (lines.joinIntoString ("\n")))
            notice (tr ("Marker kept in memory only"));
    }
}
void SongLab::changeMark (double t)
{
    if (reviewing() || current().frames().empty()) return;
    auto& list = marks();
    const double tolerance = std::max (0.06, 4 * (shownTo - shownFrom) / std::max (1, plot.getWidth()));
    auto nearby = std::min_element (list.begin(), list.end(), [t] (double a, double b) { return std::abs (a-t) < std::abs (b-t); });
    if (nearby != list.end() && std::abs (*nearby-t) <= tolerance)
    {
        selected = *nearby;
        list.erase (nearby);
        notice (tr ("Marker removed"));
    }
    else
    {
        if (list.size() >= 512) { notice (tr ("Marker limit reached")); return; }
        list.push_back (selected = t);
        notice (tr ("Marked") + "  " + timeText (t));
    }
    if (imported) storeMarks (false);
}

void SongLab::perform (Action a)
{
    switch (a)
    {
        case Action::file:
        {
            chooser = std::make_unique<juce::FileChooser> (tr ("Open a local track"), juce::File(), formats);
            juce::Component::SafePointer<SongLab> safe (this);
            chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                                  [safe] (const juce::FileChooser& c)
            {
                if (safe && c.getResult().existsAsFile()) safe->importFile (c.getResult());
            });
            break;
        }
        case Action::live:
            if (job) { job->cancelled = true; job.reset(); }
            imported.reset(); inputFile = {}; fileMarks.clear(); fixedOrigin = false;
            invalidate(); repaint(); break;
        case Action::reset:
            if (! reviewing())
            {
                live = fresh (live.rate()); liveMarks.clear(); fixedOrigin = false; firstSample = -1;
                invalidate(); repaint();
            }
            break;
        case Action::png: exportImage(); break;
        case Action::listen: listen(); break;
        case Action::mark:
            changeMark (selected >= 0 && imported ? selected : current().seconds()); break;
        case Action::downbeat:
            tapped = imported ? std::max (0.0, selected) : position();
            fixedOrigin = true;
            notice (tr ("Downbeat") + "  " + timeText (tapped)); break;
        case Action::clearOrigin: fixedOrigin = false; repaint(); break;
    }
}
void SongLab::mouseMove (const juce::MouseEvent& e)
{
    ModulePanel::mouseMove (e);
    pointer = e.getPosition();
    repaint();
}
void SongLab::mouseExit (const juce::MouseEvent& e)
{
    ModulePanel::mouseExit (e);
    pointer = { -1, -1 };
    repaint();
}
void SongLab::mouseDown (const juce::MouseEvent& e)
{
    ModulePanel::mouseDown (e);
    if (isPanelChromePointerActive() || e.mods.isAltDown() || ! e.mods.isLeftButtonDown()) return;
    pointer = e.getPosition();
    for (const auto& b : buttons)
        if (b.rect.contains (pointer)) { perform (b.action); return; }
    if (! plot.contains (pointer) || reviewing() || current().frames().empty()) return;
    const double t = shownFrom + unit ((pointer.x-plot.getX()) / (double) std::max (1, plot.getWidth()-1)) * (shownTo-shownFrom);
    if (getModuleType() == ModuleType::songMap)
    {
        auto& list = marks();
        auto nearest = std::min_element (list.begin(), list.end(), [t] (double a, double b) { return std::abs (a-t) < std::abs (b-t); });
        if (nearest != list.end() && std::abs (*nearest-t) < 5.0 * (shownTo - shownFrom) / std::max (1, plot.getWidth())
            && ! e.mods.isShiftDown() && selected != *nearest)
        {
            selected = *nearest;
            notice (tr ("Marked") + "  " + timeText (selected));
        }
        else if (e.mods.isShiftDown()) { selected = t; repaint(); }
        else changeMark (t);
    }
    else if (imported)
    {
        selected = t;
        repaint();
    }
}

void SongLab::paintContent (Paint& g, Rect area)
{
    juce::Graphics::ScopedSaveState saved (g);
    if (! g.reduceClipRegion (area)) return;
    const auto skin = PinkXP::getSkinTokens();
    const Palette p;
    auto& s = current();
    const bool keyed = skin.isChromaKey && ! PinkXP::getBackdropVisibility().moduleBackplate;
    const bool chrome = ! isMeterOnlyMode() && (! skin.isChromaKey || PinkXP::getBackdropVisibility().moduleChrome);
    if (! keyed) Craft::drawPanelWell (g, area, p.paper);
    auto r = area.reduced (area.getWidth() < 200 ? 4 : 7, 4);
    plot = {};
    buttons.clear();
    if (r.isEmpty()) return;
    const auto type = getModuleType();
    const bool map = type == ModuleType::songMap;
    const bool dna = type == ModuleType::musicDNA;
    const bool groove = type == ModuleType::groove;
    if (chrome && r.getHeight() >= 50 && r.getWidth() >= 82)
    {
        auto bar = r.removeFromTop (r.getHeight() >= 155 ? 23 : 18);
        auto button = [&] (Text name, Action action, int width)
        {
            if (bar.getWidth() < width) return;
            auto box = bar.removeFromLeft (width).reduced (1, 0);
            buttons.push_back ({ box, action });
            Craft::drawControlChrome (g, box, PinkXP::btnFace, box.contains (pointer)
                                      ? PinkXP::ControlState::hover : PinkXP::ControlState::normal);
            caption (g, box.reduced (2, 0), name, p.ink, 11, juce::Justification::centred);
        };
        if (job) button (tr ("Cancel"), Action::live, 54);
        else if (imported) button (tr ("Live input"), Action::live, 43);
        else button (tr ("File"), Action::file, 40);
        if (dna) button ("PNG", Action::png, 38);
        if (map && ! reviewing())
        {
            if (imported) button (labPlaying() ? tr ("Stop") : tr ("Listen"), Action::listen, 54);
            else button (tr ("Mark"), Action::mark, 43);
        }
        if (groove) button (fixedOrigin ? tr ("Unlock") : tr ("Beat 1"), fixedOrigin ? Action::clearOrigin : Action::downbeat, 58);
        if (! imported && ! reviewing() && ! job && bar.getWidth() > 100) button (tr ("Reset"), Action::reset, 50);
        if (imported && bar.getWidth() > 105) button (tr ("File"), Action::file, 40);
        Text hint;
        if (job) hint = tr ("Reading") + "  " + Text (job->progress.load()) + "%";
        else if (statusUntil > juce::Time::getMillisecondCounterHiRes()) hint = status;
        else if (imported) hint = inputFile.getFileNameWithoutExtension() + "   " + timeText (s.seconds());
        else if (reviewing()) hint = tr ("Review") + "   -" + timeText (s.seconds()-position());
        else hint = (bar.getWidth() > 130 ? tr ("Live input") + "   " : Text()) + timeText (s.seconds());
        caption (g, bar.reduced (3, 0), hint, p.ink, 12, juce::Justification::centredRight);
        r.removeFromTop (4);
    }
    if (r.getHeight() < 6 || r.getWidth() < 8) return;
    if (reviewing() && position() < live.begin())
    {
        caption (g, r, tr ("Before capture"), p.dim, 12, juce::Justification::centred);
        return;
    }
    if (imported && ! map && ! dna && r.getHeight() > 68)
    {
        shownFrom = 0; shownTo = s.seconds();
        plot = r.removeFromBottom (13);
        const double where = selected >= 0 ? selected : s.seconds();
        Craft::drawContinuousBar (g, plot.reduced (0, 3), plot.reduced (0, 3).withWidth (
                                      juce::roundToInt (plot.getWidth() * unit (where / std::max (.001, s.seconds())))), p.band[0], false);
        r.removeFromBottom (3);
    }
    if (map) drawMap (g, r);
    else if (dna) { refreshProfile(); drawDna (g, r, profile, false); }
    else if (groove) drawGroove (g, r);
    else drawField (g, r);
    if (s.frames().empty() && ! keyed)
    {
        auto label = r.withSizeKeepingCentre (std::min (r.getWidth(), 206), std::min (r.getHeight(), 22));
        Craft::drawBadgePill (g, label, p.paper, PinkXP::shdw);
        caption (g, label.reduced (3, 0), job ? tr ("Reading") : tr ("Play audio or drop a file"), p.ink, 12, juce::Justification::centred);
    }
}

void SongLab::drawMap (Paint& g, Rect r)
{
    const auto& s = current();
    const auto& frames = s.frames();
    const Palette p;
    const bool guides = getParamValue ("grid") > .5;
    const bool text = getParamValue ("readouts") > .5 && r.getHeight() > 46;
    const int layer = (int) getParamValue ("mapLayer");
    const int spans[] { 0, 15, 30, 60, 180 };
    const int span = spans[(int) getParamValue ("mapSpan")];
    shownTo = reviewing() && span > 0 ? position() : s.seconds();
    shownFrom = span == 0 ? s.begin() : std::max (s.begin(), shownTo-span);
    auto summary = text ? r.removeFromBottom (r.getHeight() > 160 ? 21 : 16) : Rect();
    const bool group = getParamValue ("structure") > .5 && r.getHeight() > 58 && shownTo > 4.8;
    auto parts = group ? r.removeFromTop (17) : Rect();
    if (group) r.removeFromTop (3);
    plot = r;
    auto layerRow = r.getHeight() >= 40 ? r.removeFromBottom (std::clamp (r.getHeight()/5, 9, 32)) : Rect();
    auto main = r.reduced (0, 2);
    if (guides) mesh (g, main, std::clamp (r.getWidth()/38, 4, 32), 4);
    if (frames.empty() || shownTo <= shownFrom) return;
    const auto width = plot.getWidth();
    const auto xt = [=] (double t) { return plot.getX() + juce::roundToInt ((width-1) * unit ((t-shownFrom)/(shownTo-shownFrom))); };
    const bool hover = plot.contains (pointer);
    const double t = hover ? shownFrom + unit ((pointer.x - plot.getX()) / (double) std::max (1, width-1)) * (shownTo-shownFrom)
                           : reviewing() ? position() : selected >= shownFrom ? selected : shownTo;
    const size_t first = s.at (shownFrom);
    const size_t count = s.at (shownTo) + 1 - first;
    const int columns = std::max (1, std::min ((int) count, std::min (640, width / (width > 320 ? 3 : 2))));
    const int baseline = main.getY() + main.getHeight()*2/3;
    for (int i = 0; i < columns; ++i)
    {
        const int x = plot.getX() + i*width/columns;
        const int w = std::max (1, (i+1)*width/columns - i*width/columns - 1);
        const auto start = first + i*count/columns, end = first + (i+1)*count/columns;
        float level = -120, low = -120, side = 0, q = 0;
        for (size_t j = start; j < end; ++j)
        {
            const auto& f = frames[j];
            level = std::max (level, f.full.level);
            low = std::max (low, f.bands[0].level);
            side += f.full.side;
            if (layer == 1) q += (float) f.attacks;
            else q += layer == 2 ? f.gap : f.bassDuty;
        }
        side /= (float) (end-start);
        q = unit (q / (float) (end-start) * (layer == 1 ? 3.0f : 1.0f));
        const int height = juce::roundToInt ((baseline-main.getY()) * unit ((level+60)/60));
        const int floorHeight = juce::roundToInt ((main.getBottom()-baseline) * unit ((low+60)/60));
        if (height > 0)
        {
            const int sy = baseline-height;
            Craft::drawMeterCell (g, Rect (x, sy, w, height), p.band[0], true);
            if (side > .002f)
                Craft::drawMeterCell (g, Rect (x, sy, w, std::max (1, juce::roundToInt (std::sqrt (side)*height))), p.band[1], true);
        }
        if (floorHeight > 0) Craft::drawMeterCell (g, Rect (x,baseline,w,floorHeight), p.band[2], true);
        if (! layerRow.isEmpty())
        {
            const int h = juce::roundToInt (q * (layerRow.getHeight()-2));
            if (h > 0) Craft::drawMeterCell (g, Rect (x,layerRow.getBottom()-h-1,w,h), p.band[(size_t) ((layer+2)%3)], true);
        }
    }
    if (group)
    {
        if (sectionTime < 0 || (! imported && s.seconds()-sectionTime >= 2))
        {
            sections = s.structure();
            sectionTime = s.seconds();
        }
        for (size_t n = 0; n < sections.size(); ++n)
        {
            const auto& seg = sections[n];
            if (seg.end < shownFrom) continue;
            const auto x = xt (seg.start);
            const auto right = n+1 == sections.size() ? parts.getRight() : xt (seg.end);
            const auto zone = Rect (x, parts.getY(), right-x-1, parts.getHeight());
            if (zone.getWidth() <= 0) continue;
            const auto c = p.band[(size_t) seg.label%3];
            Craft::drawBadgePill (g, zone, p.paper.interpolatedWith (c, .25f), c);
            if (zone.getWidth() > 14) caption (g, zone, letter (seg.label) + (seg.previous >= 0 && zone.getWidth() > 44 ? "  x2+" : ""), p.ink, 11, juce::Justification::centred);
        }
    }
    Text change;
    if (getParamValue ("changes") > .5)
    {
        int lastX = -200;
        for (const auto& e : s.events())
        {
            if (e.time < shownFrom || e.time > shownTo) continue;
            const int x = xt (e.time);
            if (x - lastX < 12) continue;
            lastX = x;
            const bool nearby = hover && std::abs (x-pointer.x) < 7;
            g.setColour (nearby ? p.ink : p.ink.withAlpha (.74f));
            g.fillRect (x, main.getY(), 1, nearby ? main.getHeight() : 10);
            g.fillRect (x, main.getY(), 5, 4);
            if (nearby || (! hover && selected < 0 && shownTo-e.time < 3.0)) change = eventText (e.type);
        }
    }
    for (double mark : marks())
            if (mark >= shownFrom && mark <= shownTo)
            {
                const int x = xt (mark);
                g.setColour (p.ink);
                g.fillRect (x, baseline-6, 1, plot.getBottom()-baseline+6);
                dot (g, { (float) x, (float) baseline }, 8, p.band[1]);
            }
    if (hover || selected >= shownFrom || reviewing())
    {
        const int x = xt (t);
        g.setColour (p.ink);
        g.fillRect (x, plot.getY(), 1, plot.getHeight());
    }
    if (text)
    {
        const auto& f = frames[s.at (t)];
        const Text when = imported ? timeText (t) : "-" + timeText (std::max (0.0, s.seconds()-t));
        const Text more = layer == 1 ? tr ("Onsets") + " " + Text (f.attacks) + "/50ms"
                        : layer == 2 ? tr ("Gap") + " " + pct (f.gap) : tr ("Low") + " " + pct (f.bassDuty);
        Text result = when + "   " + (change.isNotEmpty() ? change : more);
        if (summary.getWidth() > 225) result += "    " + Text (f.full.level, 1) + " dBFS";
        if (summary.getWidth() > 330) result += "    " + tr ("Side") + " " + pct (f.full.side);
        if (summary.getWidth() > 445) result += "    " + tr ("Marks") + " " + Text ((int) marks().size());
        caption (g, summary, result, p.ink, 12);
    }
}

void SongLab::refreshProfile()
{
    auto& s = current();
    const auto seconds = reviewing() ? position() : s.seconds();
    if (profileTime >= 0 && (imported || (seconds >= profileTime && seconds-profileTime < (reviewing() ? 0.001 : 0.19)))) return;
    const double spans[] { 10, 30, 60, Analysis::maxDuration };
    const double start = imported ? 0 : std::max (s.begin(), seconds - spans[(int) getParamValue ("window")]);
    profile = s.describe (start, seconds);
    profileTime = seconds;
}

void SongLab::drawDna (Paint& g, Rect r, const Profile& fp, bool exporting)
{
    const Palette p;
    const bool guides = exporting || getParamValue ("grid") > .5;
    const bool labels = exporting || getParamValue ("readouts") > .5;
    const bool wide = r.getWidth() >= 246 && r.getHeight() >= 94;
    const bool tall = ! wide && r.getHeight() > 235;
    const bool showCard = labels && (wide || tall);
    const float scale = exporting ? 2.0f : std::clamp (std::min (r.getHeight()/198.f, r.getWidth()/416.f), 0.86f, 1.38f);
    const int line = juce::roundToInt (18*scale);
    if (labels && r.getHeight() >= 90)
    {
        auto footer = r.removeFromBottom (std::min (line, r.getHeight()/5));
        Text read = fp.valid ? Text (fp.rms, 1) + " dBFS  RMS" : tr ("Waiting for signal");
        if (fp.valid && footer.getWidth() > 198) read += "    " + tr ("Crest") + " " + Text (fp.crest,1) + " dB";
        if (fp.valid && footer.getWidth() > 345) read += "    " + tr ("Onsets") + " " + Text (fp.perSecond,1) + "/s";
        if (fp.valid && footer.getWidth() > 460) read += "    " + timeText (fp.length);
        caption (g, footer, read, p.ink, scale*12);
    }
    auto card = showCard ? (wide ? r.removeFromRight (r.getWidth()*43/100) : r.removeFromBottom (r.getHeight()*39/100)) : Rect();
    const std::array<float, 6> v { fp.share[0], fp.share[1], fp.share[2], fp.side, fp.occupied, fp.spaces };
    const std::array<Text, 6> names { bandName (0), bandName (1), bandName (2),
                                      tr ("Side"), tr ("Low active"), tr ("Gap") };
    const bool keys = labels && r.getWidth() > 156 && r.getHeight() > 97;
    const float radius = std::max (3.f, std::min (r.getHeight()*.5f-(keys ? line : 3),
                                                  r.getWidth()*.5f-(keys ? 39*scale : 4)));
    const SongPoint centre = r.toFloat().getCentre();
    auto radial = [=] (int i, float fraction)
    {
        const auto angle = i*juce::MathConstants<float>::pi/3.0f;
        return centre + SongPoint (std::sin (angle), -std::cos (angle)) * (radius * fraction);
    };
    if (guides && (! PinkXP::isChromaKeySkin() || exporting))
    {
        for (int level = 1; level <= 4; ++level)
            for (int i = 0; i < 6; ++i)
            {
                auto a = radial (i, .25f*level), b = radial (i+1, .25f*level);
                Craft::drawGridLine (g,a.x,a.y,b.x,b.y,level==4,p.ink);
                if (level == 4) Craft::drawGridLine (g,centre.x,centre.y,a.x,a.y,false,p.ink);
            }
    }
    if (fp.valid)
    {
        juce::Path trace;
        for (int i = 0; i < 6; ++i)
        {
            auto pos = radial (i, v[(size_t) i]);
            if (i == 0) trace.startNewSubPath (pos); else trace.lineTo (pos);
        }
        trace.closeSubPath();
        g.setColour (p.band[0].withAlpha (.23f)); g.fillPath (trace);
        for (int i = 0; i < 6; ++i)
        {
            auto here = radial (i, v[(size_t) i]);
            auto next = radial ((i+1)%6, v[(size_t) (i+1)%6]);
            stroke (g, here, next, p.band[(size_t) i%3], scale*1.85f);
            dot (g, here, std::max (4.f,scale*5.5f), p.band[(size_t) i%3]);
        }
    }
    if (keys)
        for (int i = 0; i < 6; ++i)
        {
            const auto pos = radial (i, 1.0f + scale*11.0f/radius).roundToInt();
            auto box = Rect (juce::roundToInt (56*scale), line).withCentre (pos);
            box = box.constrainedWithin (r);
            caption (g, box, names[(size_t) i], p.ink, 10.5f*scale, juce::Justification::centred);
        }
    if (! card.isEmpty())
    {
        Craft::drawReadoutCard (g, card, p.paper.interpolatedWith (PinkXP::face,.28f));
        auto box = card.reduced (std::max (3, card.getWidth()/26), 3);
        for (int i = 0; i < 6; ++i)
        {
            const float val = v[(size_t) i];
            auto row = box.removeFromTop (box.getHeight()/(6-i));
            const auto valueZone = row.removeFromRight (std::min (row.getWidth()/3, juce::roundToInt (42*scale)));
            const auto labelZone = row.removeFromLeft (std::min (row.getWidth()*53/100, juce::roundToInt (76*scale)));
            caption (g, labelZone, names[(size_t) i], p.dim, 11*scale);
            caption (g, valueZone, fp.valid ? pct (val) : "--", p.ink, 13*scale, juce::Justification::centredRight);
            auto bar = row.reduced (2,std::max (1, row.getHeight()/3));
            if (bar.getWidth() < 4 || bar.getHeight() < 1) continue;
            Craft::drawContinuousBar (g, bar, bar.withWidth (juce::roundToInt (bar.getWidth()*val)), p.band[(size_t) i%3], false);
        }
    }
}
void SongLab::exportImage()
{
    refreshProfile();
    if (! profile.valid) { notice (tr ("Waiting for signal")); return; }
    // Capture the measured range at click time, independent of dialog duration.
    const Palette p;
    juce::Image image (juce::Image::RGB, 1200, 630, true, juce::SoftwareImageType());
    {
        Paint g (image);
        g.fillAll (p.paper);
        auto body = image.getBounds().reduced (28);
        auto heading = body.removeFromTop (68);
        auto branding = heading.removeFromLeft (630);
        caption (g, branding, "Y2K METER   /   " + tr ("Music DNA"), p.ink, 37);
        const auto title = imported ? inputFile.getFileNameWithoutExtension() : tr ("Live input");
        caption (g, heading, title, p.ink, 25, juce::Justification::centredRight);
        auto rule = body.removeFromTop (5);
        for (int i = 0; i < 3; ++i) { g.setColour (p.band[(size_t) i]); g.fillRect (rule.removeFromLeft (rule.getWidth()/(3-i))); }
        auto bottom = body.removeFromBottom (38);
        caption (g, bottom, tr ("Band split") + "   " + Text (current().low(),0) + " / " + Text (current().high(),0)
                 + " Hz      " + tr ("Peak") + "   " + Text (profile.peak,1) + " dBFS", p.dim, 22);
        drawDna (g, body.reduced (3, 11), profile, true);
    }
    chooser = std::make_unique<juce::FileChooser> (tr ("Export Music DNA"),
               juce::File::getSpecialLocation (juce::File::userPicturesDirectory).getChildFile ("Music DNA.png"), "*.png");
    juce::Component::SafePointer<SongLab> safe (this);
    chooser->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles |
                          juce::FileBrowserComponent::warnAboutOverwriting, [safe, image] (const juce::FileChooser& c)
    {
        const auto dest = c.getResult();
        if (safe == nullptr || dest == juce::File()) return;
        auto out = dest.withFileExtension (".png");
        if (out != dest && out.existsAsFile()) { safe->notice (tr ("Choose another PNG name")); return; }
        juce::TemporaryFile tmp (out);
        bool ok = false;
        {
            auto stream = tmp.getFile().createOutputStream();
            if (stream && stream->openedOk())
            {
                ok = juce::PNGImageFormat().writeImageToStream (image, *stream);
                stream->flush(); ok = ok && stream->getStatus().wasOk();
            }
        }
        safe->notice (ok && tmp.overwriteTargetFileWithTemporary() ? tr ("PNG saved") : tr ("Cannot export PNG"));
    });
}

void SongLab::drawGroove (Paint& g, Rect r)
{
    const auto& data = current();
    const Palette p;
    y2k::songlab::Grid grid;
    const bool host = ! imported && getParamValue ("host") > .5 && hostBpm >= 10;
    grid.bpm = host ? hostBpm : getParamValue ("bpm");
    grid.beats = host ? hostBeats : (int) getParamValue ("meter");
    const int units[] { 4,8,2 }, divisions[] { 2,4,3,6 };
    grid.denominator = host ? hostDen : units[(int) getParamValue ("beatUnit")];
    grid.origin = fixedOrigin ? tapped : host ? hostOrigin : 0;
    grid.divisions = divisions[(int) getParamValue ("division")];
    grid.swing = grid.divisions%3 == 0 ? .5 : .01*getParamValue ("swing");
    grid.bars = getParamValue ("grooveBars") > .5 ? 8 : 4;
    grid.latencyMs = getParamValue ("latency");
    grid.layer = (int) getParamValue ("layer");
    const int mode = (int) getParamValue ("grooveView");
    const bool overlay = mode == 1;
    const bool duty = mode == 2;
    const auto end = position();
    const auto chart = data.measure (grid, end);
    const bool guides = getParamValue ("grid") > .5;
    const bool text = getParamValue ("readouts") > .5 && r.getHeight() > 41;
    if (text)
    {
        auto stats = r.removeFromBottom (r.getHeight() > 128 ? 20 : 15);
        Text metric = chart.count > 0 ? signedNumber (chart.meanMs) + " ms" : "-- ms";
        if (stats.getWidth() > 145) metric += "   " + tr ("Spread") + " " + (chart.count > 1 ? Text (chart.spreadMs,1) : "--") + " ms";
        if (stats.getWidth() > 264) metric += "    n=" + Text (chart.count);
        if (stats.getWidth() > 395) metric += "    " + (grid.latencyMs == 0 ? tr ("Uncalibrated") : tr ("Offset") + " " + Text (grid.latencyMs,1) + " ms");
        if (duty) metric = tr ("Low active") + "   /   " + tr ("Tail gap") + "    " + Text (data.low(), 0) + " Hz";
        caption (g, stats, metric, p.ink, 12);
        if (r.getHeight() >= 58)
        {
            auto title = r.removeFromTop (17);
            Text timing = fixedOrigin ? tr ("Beat 1") : host ? "DAW" : tr ("Manual");
            timing += "   " + Text (grid.bpm,1) + "   " + Text (grid.beats) + "/" + Text (grid.denominator);
            if (title.getWidth() > 195) timing += "    " + (grid.divisions%3 == 0 ? tr ("Triplets") : tr ("Swing") + " " + pct ((float) grid.swing));
            if (title.getWidth() > 320) timing += "    " + (grid.layer == 0 ? tr ("Full band") : bandName (grid.layer-1));
            if (title.getWidth() > 420 && imported) timing += "    " + timeText (end);
            caption (g, title, timing, p.dim, 11.5f);
        }
    }
    const int rows = overlay ? 1 : grid.bars;
    const bool numbers = text && ! overlay && r.getWidth() > 150 && r.getHeight() / rows >= 13;
    const auto tags = numbers ? r.removeFromLeft (18) : Rect();
    const auto scale = text && r.getHeight() > 84 && r.getWidth() >= grid.beats*19 ? r.removeFromTop (14) : Rect();
    r = r.reduced (2,2);
    if (r.getWidth() < 8 || r.getHeight() < 6) return;
    const float step = r.getWidth()/(float) grid.beats;
    const float rowHeight = r.getHeight()/(float) rows;
    const int n = grid.beats*grid.divisions;
    // A small margin around beat one shows early hits without wrapping them.
    const float margin = overlay || ! duty ? std::max (2.f, step * .5f/grid.divisions) : 0.f;
    const float span = std::max (1.0f, r.getWidth()-margin);
    const auto xpos = [&] (double beats) { return r.getX() + margin + (float) (beats/grid.beats) * span; };
    for (int j = 0; j <= n; ++j)
    {
        const auto x = xpos (grid.step (j));
        const bool main = j%grid.divisions == 0;
        if (guides && (main || (! duty && step/grid.divisions >= 4)))
            Craft::drawGridLine (g, x, (float) r.getY(), x, (float) r.getBottom(), main, p.ink);
        if (main && j < n && ! scale.isEmpty())
            caption (g, Rect (juce::roundToInt (x),scale.getY(),(int) step,scale.getHeight()), Text (1+j/grid.divisions), p.dim, 10);
    }
    const float height = r.getHeight()/(float) rows;
    for (int j = 0; j < rows; ++j)
    {
        const float y = r.getY() + height * (j+.5f);
        if (guides) Craft::drawGridLine (g, (float) r.getX(), y, (float) r.getRight(), y, true, p.ink);
        if (numbers) caption (g, Rect (tags.getX(), juce::roundToInt (y)-7,16,14), Text (j+1), p.dim, 10);
    }
    if (duty)
    {
        for (size_t i = 0; i < chart.cells.size(); ++i)
        {
            const auto& cell = chart.cells[i];
            if (cell.observed < .01f) continue;
            const auto row = (int) i / grid.beats, col = (int) i % grid.beats;
            const int width = std::max (1, (int) std::floor (step-2));
            const int x = juce::roundToInt (xpos (col)) + 1;
            const int y = r.getY() + juce::roundToInt (row * height);
            const auto zone = Rect (x,y+1,width,std::max (1,(int) std::floor (height)-2));
            const int gap = juce::roundToInt (cell.tailGap*width);
            const int active = juce::roundToInt (cell.active*width);
            if (active > 0) Craft::drawMeterCell (g, zone.withWidth (active), p.band[0], true);
            if (gap > 0) Craft::drawMeterCell (g, zone.withX (x+juce::roundToInt (width*cell.observed)-gap).withWidth (gap), p.band[1], true);
            if (text && zone.getWidth() > 57 && zone.getHeight() >= 14 && zone.contains (pointer))
            {
                Craft::drawBadgePill (g, zone, p.paper, p.ink);
                caption (g, zone, Text (cell.tailGap*grid.beatSec()*1000,0) + " ms", p.ink, 11, juce::Justification::centred);
            }
        }
        return;
    }
    float strongest = -120;
    for (const auto& hit : chart.hits) strongest = std::max (strongest, hit.level);
    float nearest = 10;
    SongPoint cursorPoint;
    Text tip;
    for (const auto& hit : chart.hits)
    {
        const float frac = unit ((hit.level-strongest+36.0f)/36.0f);
        const float gridX = xpos (grid.step (hit.slot));
        const float x = gridX + (float) (hit.offsetMs * .001 / grid.beatSec() / grid.beats) * span;
        const float centre = overlay ? (float) r.getCentreY() : r.getY() + height * (hit.row+.5f);
        const float y = overlay ? centre - (float) (hit.offsetMs * .001 / grid.beatSec() * grid.divisions) * height*.72f
                                : centre - (frac-.5f)*height*.57f;
        const Colour col = std::abs (hit.offsetMs) < 3 ? p.band[2] : p.band[hit.offsetMs > 0 ? 0 : 1];
        const SongPoint here (x, std::clamp (y,(float) r.getY(),(float) r.getBottom()));
        stroke (g, { gridX, centre }, here, col.withAlpha (.80f), 1.25f);
        dot (g, here, std::clamp ((3 + frac*4) * std::min (1.f, rowHeight/9), 2.f, 8.f), col);
        const auto dist = here.getDistanceFrom (pointer.toFloat());
        if (dist < nearest)
        {
            nearest = dist;
            cursorPoint = here;
            tip = signedNumber (hit.offsetMs) + " ms    " + Text (hit.level,1) + " dBFS";
        }
    }
    if (tip.isNotEmpty() && r.getWidth() >= 105 && r.getHeight() >= 28)
    {
        const auto bubble = Rect (std::min (r.getWidth(),146),18)
                              .withCentre (cursorPoint.roundToInt().translated (0, cursorPoint.y > r.getCentreY() ? -16 : 16))
                              .constrainedWithin (r);
        Craft::drawBadgePill (g, bubble, p.paper, p.ink);
        caption (g, bubble.reduced (3,0), tip, p.ink, 11, juce::Justification::centred);
    }
}

void SongLab::drawField (Paint& g, Rect r)
{
    const Palette p;
    const auto& data = current();
    const auto& frames = data.frames();
    const int bandFilter = (int) getParamValue ("fieldLayer");
    const auto floor = (float) getParamValue ("floor");
    const double end = position();
    const double length = getParamValue ("trail");
    const bool labels = getParamValue ("readouts") > .5 && r.getHeight() >= 62;
    const bool grid = getParamValue ("grid") > .5;
    const auto text = labels ? r.removeFromBottom (18) : Rect();
    const auto header = labels && r.getHeight() >= 109 ? r.removeFromTop (16) : Rect();
    const float angle = juce::degreesToRadians ((float) getParamValue ("turn"));
    const float tilt = juce::degreesToRadians ((float) getParamValue ("tilt"));
    const float c = std::cos (angle), s = std::sin (angle), u = std::cos (tilt), v = std::sin (tilt);
    const auto centre = r.toFloat().getCentre();
    const float sx = std::max (1.f, (r.getWidth()-.0f) * .43f / (std::abs (c) + .76f * std::abs (s)));
    const float sy = std::max (1.f, r.getHeight() * .41f / (.72f*u + v*(std::abs (s)+.76f*std::abs (c))));
    // A rigid 3-D rotation. X = stereo power balance, Y = RMS level, Z = time.
    // No inferred front/back positions or source separation.
    auto project = [&] (float x, float y, float age)
    {
        const float z = (1.0f - 2*age)*.76f;
        const float depth = z*c - x*s;
        return SongPoint (centre.x + (x*c + z*s)*sx, centre.y - ((2*y-1)*.72f*u - depth*v)*sy);
    };
    if (grid)
    {
        auto guide = [&] (SongPoint a, SongPoint b, bool major)
        { Craft::drawGridLine (g, a.x,a.y,b.x,b.y,major,p.ink); };
        for (int i = 0; i <= 8; ++i)
        {
            const auto a = i/8.f;
            guide (project (-1,0,a),project (1,0,a),i%4==0);
            guide (project (2*a-1,0,0),project (2*a-1,0,1),i%4==0);
            if (i%2==0) guide (project (-1,a,1),project (1,a,1),i==8);
        }
        for (float x : { -1.f, 0.f, 1.f }) guide (project (x,0,1),project (x,1,1),true);
        if (labels)
            for (int i = -1; i <= 1; ++i)
            {
                auto box = Rect (15,13).withCentre (project ((float)i,0,0).roundToInt().translated (0,5)).constrainedWithin (r);
                caption (g, box, i == -1 ? "L" : i == 0 ? "C" : "R", p.dim,10, juce::Justification::centred);
            }
    }
    if (frames.empty()) return;
    if (! header.isEmpty())
    {
        auto top = header;
        caption (g, top.removeFromRight (std::min (top.getWidth()/2,92)), "-" + Text (length,1) + " s", p.dim,11,juce::Justification::centredRight);
        caption (g, top, Text (floor,0) + " ... 0 dBFS", p.dim,11);
    }
    const size_t first = data.at (end-length), last = data.at (end);
    const bool lines = getParamValue ("lines") > .5;
    auto key = text;
    for (int k = 0; k < 3; ++k)
    {
        if (bandFilter != 0 && bandFilter != k+1) continue;
        const auto colour = p.band[(size_t) k];
        SongPoint previous;
        bool connect = false;
        juce::Path trace;
        for (size_t j = first; j <= last; ++j)
        {
            const auto& f = frames[j];
            const auto& band = f.bands[(size_t) k];
            const auto age = unit ((end - (f.time+f.duration)) / length);
            if (band.level < floor || age > .999f) { connect = false; continue; }
            const auto h = unit ((band.level - floor) / -floor);
            const auto at = project (band.pan,h,age);
            if (lines)
            {
                if (! connect) trace.startNewSubPath (at);
                else if (PinkXP::getSkinTokens().pixelSnapped)
                    stroke (g,previous,at,colour.withAlpha (.87f-.62f*age),1.5f);
                else trace.lineTo (at);
            }
            if (j == last)
            {
                stroke (g, project (band.pan,0,age), at, colour.withAlpha (.46f), 1.0f);
                dot (g, at, 5.5f+h*4, colour);
            }
            else if (! lines || (last-j)%4==0)
                dot (g, at, 2.2f+2*h, colour.withAlpha (.93f-.68f*age));
            previous = at; connect = true;
        }
        if (lines && ! PinkXP::getSkinTokens().pixelSnapped && ! trace.isEmpty())
            Craft::drawStyledStroke (g, trace, colour.withAlpha (.8f), 1.55f);
        if (labels)
        {
            auto zone = bandFilter == 0 ? key.removeFromLeft (key.getWidth()/(3-k)) : key;
            if (zone.getWidth() > 12) dot (g,zone.removeFromLeft (10).toFloat().getCentre(),6,colour);
            const auto& b = frames[last].bands[(size_t) k];
            Text label = bandName (k);
            if (zone.getWidth() > 65) label += "  " + (b.level > floor ? Text (b.level,1) : Text ("--"));
            if (zone.getWidth() > 130 && b.level > floor) label += "  " + (std::abs (b.pan) < .01f ? Text ("C") : (b.pan > 0 ? "R" : "L") + pct (std::abs (b.pan)));
            caption (g,zone.reduced (2,0),label,p.ink,11.5f);
        }
    }
}
