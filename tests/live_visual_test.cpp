#include <JuceHeader.h>
#include "source/ui/modules/LiquidChromeModule.h"
#include "source/ui/modules/StereoSpeakersModule.h"
#include "source/ui/modules/DynamicsModule.h"
#include "source/i18n/Localisation.h"
#include <array>
#include <chrono>
#include <iostream>
#include <set>
#include <cmath>

namespace
{
int checks = 0, failures = 0;
void expect (bool condition, const juce::String& message)
{
    ++checks;
    if (! condition)
    {
        ++failures;
        std::cerr << "FAIL " << message.toStdString() << std::endl;
    }
}
struct Probe final : LiveVisualModule
{
    explicit Probe (AnalyserHub& hub) : LiveVisualModule (ModuleType::liquidChrome, hub) {}
    using LiveVisualModule::drive;
    int updates = 0;
    void advanceVisual (float) override { ++updates; }
};

struct Source
{
    AnalyserHub& hub;
    int64_t count = 0;
    double rate;
    double time = 0;
    static constexpr double tau = juce::MathConstants<double>::twoPi;
    void push (int n, double hz, float left, float right, bool pulses = false)
    {
        float l[4096], r[4096];
        for (int i = 0; i < n; ++i)
        {
            double t = (count + i) / rate;
            const float tone = (float) std::sin (tau * hz * t);
            l[i] = left * tone;
            r[i] = right * tone;
            if (pulses)
            {
                double low = .43 * std::sin (tau * 60 * t) * std::exp (-8.0 * std::fmod (t, .5));
                double mid = .086 * std::sin (tau * 530 * t) * (.65 + .33 * std::cos (8.7 * t));
                double high = .08 * std::sin (tau * 7270 * t) * std::exp (-33 * std::fmod (t, .125));
                l[i] = (float) (low + mid + high);
                r[i] = (float) (.28 * low + .7 * mid - high);
            }
        }
        count += n;
        hub.pushStereo (l, r, n);
        hub.dispatchFrameNow (time += n / rate);
    }
};
void testDrive (juce::Component& surface)
{
    for (int sr : { 44100, 48000, 96000, 192000 })
    {
        auto hub = std::make_unique<AnalyserHub>();
        hub->prepare (sr, 512);
        {
            Probe probe (*hub);
            probe.setSize (460, 258);
            surface.addAndMakeVisible (probe);
            expect (probe.isShowing(), "probe attached to an offscreen window");
            Source source { *hub, 0, (double) sr };
            auto& v = probe.drive();
            auto run = [&] (double hz, float l, float r)
            {
                for (int j = 0; j < 58; ++j) source.push (sr / 60, hz, l, r);
            };
            run (60, 0, 0);
            expect (v.level == 0 && probe.updates == 0, "silent startup stays still");
            run (68, .24f, 0);
            expect (v.left.low > .55f && v.right.level == 0 && v.balance < -.90f, "left-only bass");
            expect (v.low > 6 * v.high, "bass rejects high band");
            run (7400, 0, .15f);
            expect (v.right.high > .65f && v.balance > .9f && v.left.level < .01f, "right-only treble");
            run (700, .1f, -.1f);
            expect (v.mid > .5f && v.low < .04f && v.high < .12f && std::abs (v.balance) < .01f, "opposite stereo survives");
            run (55, .16f, -.16f);
            expect (v.low > .5 && v.left.wave == -v.right.wave, "opposite bass polarity");
            for (int i = 0; i < 142; ++i) hub->dispatchFrameNow (source.time += 1. / 60.);
            int stopped = probe.updates;
            for (int i = 0; i < 6; ++i) hub->dispatchFrameNow (source.time += 1. / 60.);
            expect (stopped == probe.updates && v.level == 0 && v.hit == 0 && v.left.wave == 0, "pause drains and sleeps");
            source.push (sr / 60, 65, .4f, .4f);
            expect (v.hit > .1f, "kick wakes visuals");
        }
        expect (! hub->isActive (AnalyserHub::Kind::Spectrum), "no subscription after close");
    }
}
juce::Image paint (ModulePanel& panel, int w, int h)
{
    panel.setSize (w, h);
    juce::Image image (juce::Image::ARGB, w, h, true, juce::SoftwareImageType());
    juce::Graphics g (image);
    panel.paintEntireComponent (g, true);
    return image;
}
void saveImage (const juce::File& file, const juce::Image& image)
{
    juce::FileOutputStream stream (file);
    stream.setPosition (0);
    stream.truncate();
    expect (stream.openedOk() && juce::PNGImageFormat().writeImageToStream (image, stream), "save preview");
}
}
int main (int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI init;
    y2k::i18n::setLanguage ("zh-CN");
    PinkXP::setUiScale (1.0f);
    // The production dispatcher only notifies panels with a real, non-minimised peer.
    // Match the offline exporter and keep the test window outside the desktop.
    juce::Component surface;
    surface.setBounds (-24000, -24000, 1280, 960);
    surface.addToDesktop (juce::ComponentPeer::windowIsTemporary | juce::ComponentPeer::windowIgnoresMouseClicks
                          | juce::ComponentPeer::windowIgnoresKeyPresses);
    surface.setVisible (true);
    testDrive (surface);
    auto hub = std::make_unique<AnalyserHub>();
    hub->prepare (48000, 512);
    std::array<std::unique_ptr<ModulePanel>, 3> panels {
        std::make_unique<LiquidChromeModule> (*hub),
        std::make_unique<StereoSpeakersModule> (*hub),
        std::make_unique<DynamicsModule> (*hub)
    };
    expect (panels[2]->getParamValue ("style") != 2, "existing dynamics stays unchanged");
    panels[2]->setParamValue ("style", 2);
    panels[2]->setParamValue ("colorMode", 1);
    expect (panels[2]->getParamValue ("style") == 2, "band style selected");
    for (auto& panel : panels)
    {
        surface.addAndMakeVisible (panel.get());
        panel->setSoftwarePaintTarget (true);
        panel->setSize (460, 258);
        bool found = false;
        const auto name = moduleTypeToString (panel->getModuleType());
        expect (stringToModuleType (name, &found) == panel->getModuleType() && found, name);
        const auto label = getModuleDisplayName (panel->getModuleType());
        expect (y2k::tr (label) != label, label + " translation");
        std::vector<ParamDef> params;
        panel->buildParamDefs (params);
        expect (params.size() >= 5, name + " controls");
        std::set<juce::String> ids;
        for (const auto& p : params)
        {
            expect (ids.insert (p.id).second, name + " duplicate key " + p.id);
            const auto value = panel->getParamValue (p.id);
            expect (std::isfinite (value) && value >= p.minV-.001 && value <= p.maxV+.001, name + " range " + p.id);
            const auto old = panel->savePersistentState();
            panel->setParamValue (p.id, value == p.minV ? p.maxV : p.minV);
            panel->restorePersistentState (old);
            expect (std::abs (panel->getParamValue (p.id) - value) < .001, name + " restore " + p.id);
        }
        std::cout << name << " settings=" << params.size() << std::endl;
    }
    Source src { *hub, 0, 48000 };
    for (int j = 0; j < 275; ++j) src.push (800, 0, 0, 0, true);
    const auto active = paint (*panels[2], 560, 225);
    src.push (800, 70, .24f, .24f);
    const auto next = paint (*panels[2], 560, 225);
    int changed = 0;
    for (int y = 35; y < 210; ++y)
        for (int x = 65; x < 490; ++x)
            changed += active.getPixelAt (x, y) != next.getPixelAt (x, y);
    expect (changed > 100, "three-band history scrolls with live input");
    juce::File dest;
    if (argc > 1)
    {
        dest = juce::File (juce::String (argv[1]));
        dest.createDirectory();
    }
    auto atlas = [&]
    {
        juce::Image im (juce::Image::RGB, 1200, 580, true, juce::SoftwareImageType());
        juce::Graphics g (im);
        g.fillAll (PinkXP::face);
        g.drawImageAt (paint (*panels[0], 591, 320), 6, 6);
        g.drawImageAt (paint (*panels[1], 591, 320), 603, 6);
        g.drawImageAt (paint (*panels[2], 1188, 242), 6, 332);
        return im;
    };
    int styles = 0, renders = 0;
    const auto& palettes = PinkXP::getAllThemes();
    for (const auto& family : PinkXP::getAllSkins())
    {
        const bool dual = family.id == PinkXP::SkinId::pinkXP || family.id == PinkXP::SkinId::chrome;
        for (int variant = 0; variant < (dual ? 2 : 1); ++variant)
        {
            ++styles;
            PinkXP::applySkinVariant (family.id, variant);
            for (size_t k = 0; k <= palettes.size(); ++k)
            {
                const auto key = k == palettes.size() ? PinkXP::ThemeId::custom : palettes[k].id;
                if (key == PinkXP::ThemeId::custom)
                    PinkXP::applyCustomTheme (juce::Colour (0xff342046), juce::Colour (0xffdaff73));
                else
                    PinkXP::applyTheme (key);
                PinkXP::initCustomTypeface (PinkXP::loadActiveTypeface());
                for (auto& panel : panels)
                    for (const auto size : { juce::Point<int>(164, 102), juce::Point<int>(168, 370), juce::Point<int>(468, 252) })
                    {
                        auto image = paint (*panel, size.x, size.y);
                        std::set<juce::uint32> colours;
                        for (int y = 31; y < size.y - 7; y += 5)
                            for (int x = 8; x < size.x - 8; x += 5)
                                colours.insert (image.getPixelAt (x,y).getARGB());
                        expect (colours.size() > 2, "blank render " + moduleTypeToString (panel->getModuleType()));
                        ++renders;
                    }
                if (argc > 1 && (key == PinkXP::ThemeId::bubblegum || key == PinkXP::ThemeId::starlight || key == PinkXP::ThemeId::blackPink))
                    saveImage (dest.getChildFile (juce::String (styles) + (key == PinkXP::ThemeId::bubblegum ? "-pink" : key == PinkXP::ThemeId::starlight ? "-blue" : "-black") + ".png"), atlas());
            }
        }
    }
    expect (renders == styles * 9 * int (palettes.size()+1), "complete matrix");
    PinkXP::applySkinVariant (PinkXP::SkinId::chrome, 0);
    PinkXP::applyTheme (PinkXP::ThemeId::blackPink);
    PinkXP::initCustomTypeface (PinkXP::loadActiveTypeface());
    if (argc > 2)
    {
        auto frames = dest.getChildFile ("motion");
        frames.createDirectory();
        for (int j = 0; j < 144; ++j)
        {
            for (int i = 0; i < 2; ++i)
            {
                if (j < 60 || j > 108) src.push (800, 0, 0, 0, true);
                else if (j < 76) src.push (800, 73, .21f, 0);
                else if (j < 92) src.push (800, 73, 0, .21f);
                else src.push (800, 0, 0, 0);
            }
            saveImage (frames.getChildFile (juce::String (j).paddedLeft ('0', 3) + ".png"), atlas());
        }
    }
    const auto start = std::chrono::steady_clock::now();
    for (int j = 0; j < 90; ++j)
    {
        src.push (800, 0, 0, 0, true);
        atlas();
    }
    std::cout << "1200x580 composite, avg CPU wall ms=" << std::chrono::duration<double, std::milli> (std::chrono::steady_clock::now() - start).count() / 90 << std::endl;
    for (auto& panel : panels) panel.reset();
    expect (!hub->isActive (AnalyserHub::Kind::Spectrum), "all visual listeners released");
    hub.reset();
    PinkXP::releaseChromaHoverTracker();
    std::cout << "finishes=" << styles << " palettes=" << palettes.size()+1 << " renders=" << renders << " checks=" << checks << " failures=" << failures << std::endl;
    return failures ? 1 : 0;
}
