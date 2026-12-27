#include <JuceHeader.h>
#include "source/ui/modules/LiquidChromeModule.h"
#include "source/ui/modules/StereoSpeakersModule.h"
#include "source/ui/modules/DynamicsModule.h"
#include "source/ui/toys/ToyKit.h"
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
int changedInside (const juce::Image& before, const juce::Image& after, juce::Rectangle<int> area)
{
    area = before.getBounds().getIntersection (area);
    int count = 0;
    juce::Image::BitmapData a (before, juce::Image::BitmapData::readOnly);
    juce::Image::BitmapData b (after, juce::Image::BitmapData::readOnly);
    for (int y = area.getY(); y < area.getBottom(); ++y)
        for (int x = area.getX(); x < area.getRight(); ++x)
            count += a.getPixelColour (x, y) != b.getPixelColour (x, y);
    return count;
}

void testBandDisplay (ModulePanel& panel, Source& src)
{
    const auto saved = panel.savePersistentState();
    constexpr const char* keys[] = { "bandLowFloor", "bandMidFloor", "bandHighFloor" };
    juce::ValueTree legacy ("state");
    legacy.setProperty ("bandFloor", -54., nullptr);
    panel.restorePersistentState (legacy);
    for (auto id : keys)
        expect (panel.getParamValue (id) == -54., "legacy floor applied to all bands");
    for (int i = 0; i < 3; ++i)
        panel.setParamValue (keys[i], -48.-12*i);
    const auto separate = panel.savePersistentState();
    panel.setParamValue ("bandFloor", -96.);
    panel.restorePersistentState (separate);
    for (int i = 0; i < 3; ++i)
        expect (panel.getParamValue (keys[i]) == -48.-12*i, "per-band floor restored");

    // A 100 Hz steady tone has constant energy in every 50 ms / 20 ms RMS window.
    // Moving it through the display must not move or modulate the column gaps.
    panel.setParamValue ("bandSlow", 0);
    panel.setParamValue ("bandGrid", 0);
    for (int j = 0; j < 280; ++j) src.push (800, 100, .22f, .22f);
    for (const int width : { 431, 1093 })
        for (float scale : { 1.f, 1.25f, 1.5f, 2.f })
        {
            auto frame = [&] {
                panel.setSize (width, 243);
                juce::Image im (juce::Image::ARGB, juce::roundToInt (width*scale),
                                juce::roundToInt (243*scale), true, juce::SoftwareImageType());
                juce::Graphics g (im);
                g.addTransform (juce::AffineTransform::scale (scale));
                panel.paintEntireComponent (g, true);
                return im;
            };
            const auto first = frame();
            const juce::Rectangle<int> stripe ((int) (105*scale), (int) (66*scale),
                                                (int) ((width-210)*scale), (int) (21*scale));
            int transitions = 0;
            for (int x = stripe.getX()+1; x < stripe.getRight(); ++x)
                transitions += first.getPixelAt (x, stripe.getCentreY()) != first.getPixelAt (x-1, stripe.getCentreY());
            expect (transitions > width/10, "steady bass has visible independent bars");
            for (int n : { 817, 919, 1073, 783, 523 })
            {
                src.push (n, 100, .22f, .22f);
                expect (changedInside (first, frame(), stripe) == 0, "moving history keeps stable bar brightness");
            }
        }
    for (int j = 0; j < 275; ++j) src.push (800, 0, 0, 0, true);
    auto base = paint (panel, 1093, 243);
    for (int k = 0; k < 3; ++k)
    {
        const double value = panel.getParamValue (keys[k]);
        panel.setParamValue (keys[k], -96);
        const auto adjusted = paint (panel, 1093, 243);
        for (int i = 0; i < 3; ++i)
        {
            const int diff = changedInside (base, adjusted, { 105, 37+i*69, 873, 48 });
            expect (i == k ? diff > 10 : diff == 0, "floor only changes selected band");
        }
        expect (changedInside (base, adjusted, { 1008, 38, 75, 180 }) == 0, "RMS unaffected by floor");
        panel.setParamValue (keys[k], value);
    }
    panel.restorePersistentState (saved);
}

// Deliver gestures via the public Component callbacks, including a silent
// source. Exercising the idle path catches an animation that never wakes.
struct Gesture
{
    juce::Component& panel;
    juce::Point<float> origin, current;
    juce::Time start;
    juce::MouseEvent event (bool dragged, bool down, int mods = juce::ModifierKeys::leftButtonModifier)
    {
        return { juce::Desktop::getInstance().getMainMouseSource(), current,
                 juce::ModifierKeys (down ? mods : 0),
                 1.f, 0.f, 0.f, 0.f, 0.f, &panel, &panel, juce::Time::getCurrentTime(),
                 origin, start, 1, dragged };
    }
    void press()
    {
        start = juce::Time::getCurrentTime();
        origin = current = panel.getLocalBounds().toFloat().getCentre().translated (0.f, 10.f);
        panel.mouseDown (event (false, true));
    }
    void move (float dx, float dy)
    {
        current = origin.translated (dx, dy);
        panel.mouseDrag (event (true, true));
    }
    void release() { panel.mouseUp (event (current != origin, false)); }
};

void testMouse (ModulePanel& panel, Source& src)
{
    const auto state = panel.savePersistentState();
    const juce::Rectangle<int> centre (24, 42, 410, 198);
    auto draw = [&] { return paint (panel, 460, 258); };
    auto advance = [&] (int frames) {
        for (int i = 0; i < frames; ++i)
            src.hub.dispatchFrameNow (src.time += 1./60.);
    };
    advance (160);
    const auto still = draw();
    Gesture hand { panel, {}, {}, {} };
    hand.press();
    hand.release();
    advance (5);
    const auto ripple = draw();
    expect (changedInside (still, ripple, centre) > 200, "click ripples while idle");
    advance (166);
    const auto rest = draw();
    hand.press();
    hand.move (92.f, -18.f);
    advance (24);
    auto pulled = draw();
    expect (changedInside (rest, pulled, centre) > 1200, "drag stretches metal without audio");
    hand.release();
    advance (15);
    expect (changedInside (pulled, draw(), centre) > 500, "liquid springs back on release");
    advance (145);
    const auto settled = draw();
    advance (15);
    expect (changedInside (settled, draw(), centre) == 0, "metal settles after release");
    panel.setToyInteractionEnabled (false);
    auto disabled = panel.savePersistentState();
    panel.setToyInteractionEnabled (true);
    panel.restorePersistentState (disabled);
    expect (!panel.isToyInteractionEnabled(), "interaction preference restored");
    const auto disabledImage = draw();
    hand.press();
    hand.release();
    advance (6);
    expect (changedInside (disabledImage, draw(), centre) == 0, "disabled liquid ignores touches");
    panel.restorePersistentState (state);
    expect (panel.isToyInteractionEnabled(), "restore touch preference");
    const auto bounds = panel.getBounds();
    int popups = 0;
    panel.onRightClick = [&] (ModulePanel&, juce::Point<int>) { ++popups; };
    hand.panel.mouseDown (hand.event (false, true, juce::ModifierKeys::rightButtonModifier));
    hand.release();
    panel.onRightClick = {};
    expect (popups == 1, "right click opens the panel menu");
    const int altDrag = juce::ModifierKeys::leftButtonModifier | juce::ModifierKeys::altModifier;
    hand.panel.mouseDown (hand.event (false, true, altDrag));
    hand.current.x += 23;
    hand.panel.mouseDrag (hand.event (true, true, altDrag));
    hand.release();
    expect (panel.getX() == bounds.getX()+23, "Alt drag moves panel");
    panel.setBounds (bounds);
    hand.origin = hand.current = { (float) bounds.getWidth()-1.f, 100.f };
    hand.panel.mouseDown (hand.event (false, true));
    hand.move (16, 0);
    hand.release();
    expect (panel.getWidth() == bounds.getWidth()+16, "edge drag resizes panel");
    panel.setBounds (bounds);
}

void testSelector (ModulePanel& panel, const juce::String& key, int n, int first = 0)
{
    const auto saved = panel.savePersistentState();
    std::vector<ParamDef> defs;
    panel.buildParamDefs (defs);
    const auto it = std::find_if (defs.begin(), defs.end(), [&] (const ParamDef& p) { return p.id == key; });
    expect (it != defs.end() && it->kind == ParamDef::Kind::choice && it->choices.size() == n, key+" selector");
    if (it == defs.end()) return;
    std::vector<juce::Image> seen;
    for (int i = first; i < n; ++i)
    {
        panel.setParamValue (key, i);
        const auto selection = panel.savePersistentState();
        panel.setParamValue (key, (i+1)%n);
        panel.restorePersistentState (selection);
        expect (panel.getParamValue (key) == i, key + " selection restores");
        auto result = paint (panel, 440, 251);
        for (const auto& other : seen)
            expect (changedInside (result, other, { 10, 32, 420, 210 }) > 500, key + " visibly distinct choice " + juce::String (i));
        seen.push_back (result);
    }
    panel.restorePersistentState (saved);
}

// Contact sheets use live JUCE panels, with captions underneath from the
// actual localised selector choices. No separate mock rendering path.
juce::Image gallery (ModulePanel& panel, const juce::String& key, int cols, int w, int h, bool pairFinishes)
{
    const auto saved = panel.savePersistentState();
    std::vector<ParamDef> defs;
    panel.buildParamDefs (defs);
    auto options = [&] (const juce::String& name) -> juce::StringArray {
        for (const auto& def : defs) if (def.id == name) return def.choices;
        return {};
    };
    auto names = options (key);
    const bool drivers = key == "speakerDriver";
    if (drivers) names.remove (0);
    const auto finishes = options ("lcMaterial");
    juce::Image page (juce::Image::RGB, cols*w+8, (names.size()+cols-1)/cols*(h+31)+8, true, juce::SoftwareImageType());
    juce::Graphics g (page);
    g.fillAll (juce::Colour (0xff0a0914));
    g.setFont (juce::Font (juce::FontOptions ("Microsoft YaHei UI", 17.f, juce::Font::bold)));
    for (int i = 0; i < names.size(); ++i)
    {
        panel.setParamValue (key, i + (drivers ? 1 : 0));
        if (pairFinishes) panel.setParamValue ("lcMaterial", i);
        const int x = 8+(i%cols)*w, y = 8+(i/cols)*(h+31);
        g.drawImageAt (paint (panel, w-8, h), x, y);
        auto caption = y2k::tr (names[i]);
        if (pairFinishes) caption += "    /    " + y2k::tr (finishes[i]);
        g.setColour (juce::Colour (0xffd8d4ed));
        g.drawText (caption, x+2, y+h, w-14, 29, juce::Justification::centred);
    }
    panel.restorePersistentState (saved);
    return page;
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
            expect (p.group.isNotEmpty(), name + " tab for " + p.id);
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
    expect (y2k::tr (getModuleDisplayName (ModuleType::stereoSpeakers)) == juce::String::fromUTF8 ("音箱"), "speaker title");
    testSelector (*panels[0], "lcShape", 6);
    testSelector (*panels[0], "lcMaterial", 6);
    testSelector (*panels[1], "speakerModel", 8);
    for (int cabinet = 0; cabinet < 8; ++cabinet)
    {
        panels[1]->setParamValue ("speakerModel", cabinet);
        testSelector (*panels[1], "speakerDriver", 9, 1);
        expect (panels[1]->getParamValue ("speakerModel") == cabinet, "driver preserves cabinet");
    }
    auto oldSpeaker = panels[1]->savePersistentState();
    oldSpeaker.removeProperty ("speakerDriver", nullptr);
    oldSpeaker.removeProperty ("paletteId", nullptr);
    oldSpeaker.removeProperty ("colorMap", nullptr);
    panels[1]->setParamValue ("speakerDriver", 8);
    panels[1]->setParamValue ("colorMap", 9);
    panels[1]->restorePersistentState (oldSpeaker);
    expect (panels[1]->getParamValue ("speakerDriver") == 0 &&
            panels[1]->getParamValue ("colorMap") == 0, "old speaker restores original cone and theme");
    panels[1]->setParamValue ("speakerModel", 0);
    testSelector (*panels[0], "colorMap", 11);
    testSelector (*panels[1], "colorMap", 11);
    testMouse (*panels[0], src);
    testBandDisplay (*panels[2], src);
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
            PinkXP::applyMatchingSkinPalette();
            PinkXP::initCustomTypeface (PinkXP::loadActiveTypeface());
            if (argc > 1)
                saveImage (dest.getChildFile (juce::String (styles) + "-theme.png"), atlas());

            // The band-energy view lives on the existing Dynamics panel.
            // Require each lane to keep its own hit region on every finish.
            auto& bands = *panels[2];
            paint (bands, 560, 225);
            std::set<int> hitRows;
            for (int y = 0; y < bands.getHeight(); ++y)
            {
                ToyHit hit;
                const juce::Point<int> pt { bands.getWidth() / 2, y };
                if (!bands.toyHitTest (pt, hit)) continue;
                if (hit.kind == 4 && hit.rect.contains (pt.toFloat())) hitRows.insert (hit.id);
                else hitRows.insert (-1);
            }
            expect (hitRows == std::set<int>{0, 1, 2}, "three band-specific click regions per skin");

            for (size_t k = 0; k <= palettes.size(); ++k)
            {
                const auto key = k == palettes.size() ? PinkXP::ThemeId::custom : palettes[k].id;
                if (key == PinkXP::ThemeId::custom)
                    PinkXP::applyCustomTheme (juce::Colour (0xff342046), juce::Colour (0xffdaff73));
                else
                    PinkXP::applyTheme (key);
                PinkXP::initCustomTypeface (PinkXP::loadActiveTypeface());
                auto checkRender = [&] (ModulePanel& panel, juce::Point<int> size) {
                    auto image = paint (panel, size.x, size.y);
                    std::set<juce::uint32> colours;
                    for (int y = 31; y < size.y - 7; y += 5)
                        for (int x = 8; x < size.x - 8; x += 5)
                            colours.insert (image.getPixelAt (x,y).getARGB());
                    expect (colours.size() > 2, "blank render " + moduleTypeToString (panel.getModuleType()));
                    ++renders;
                };
                for (const auto size : { juce::Point<int>(164, 102), juce::Point<int>(168, 370), juce::Point<int>(468, 252) })
                {
                    for (int m = 0; m < 8; ++m)
                    {
                        panels[1]->setParamValue ("speakerModel", m);
                        panels[1]->setParamValue ("speakerDriver", 1 + (m+(int)k)%8);
                        checkRender (*panels[1], size);
                    }
                    for (int n = 0; n < 6; ++n)
                    {
                        panels[0]->setParamValue ("lcShape", n);
                        // Every finish is paired with every shape within each skin.
                        panels[0]->setParamValue ("lcMaterial", (n+(int)k)%6);
                        checkRender (*panels[0], size);
                    }
                    checkRender (*panels[2], size);
                }
                panels[0]->setParamValue ("lcShape", 0);
                panels[0]->setParamValue ("lcMaterial", 0);
                panels[1]->setParamValue ("speakerModel", 0);
                panels[1]->setParamValue ("speakerDriver", 0);
                if (argc > 1 && (key == PinkXP::ThemeId::bubblegum || key == PinkXP::ThemeId::starlight || key == PinkXP::ThemeId::blackPink))
                    saveImage (dest.getChildFile (juce::String (styles) + (key == PinkXP::ThemeId::bubblegum ? "-pink" : key == PinkXP::ThemeId::starlight ? "-blue" : "-black") + ".png"), atlas());
            }
        }
    }
    expect (renders == styles * 45 * int (palettes.size()+1), "complete matrix");
    PinkXP::applySkinVariant (PinkXP::SkinId::chrome, 0);
    PinkXP::applyTheme (PinkXP::ThemeId::blackPink);
    PinkXP::initCustomTypeface (PinkXP::loadActiveTypeface());
    if (argc > 2)
    {
        saveImage (dest.getChildFile ("speakers.png"), gallery (*panels[1], "speakerModel", 4, 362, 197, false));
        saveImage (dest.getChildFile ("drivers.png"), gallery (*panels[1], "speakerDriver", 4, 362, 197, false));
        saveImage (dest.getChildFile ("palettes.png"), gallery (*panels[0], "colorMap", 4, 362, 197, false));
        saveImage (dest.getChildFile ("metal.png"), gallery (*panels[0], "lcShape", 3, 482, 246, true));
        for (auto& panel : panels) saveImage (dest.getChildFile (moduleTypeToString (panel->getModuleType()) + "-small.png"),
                                             paint (*panel, 176, 127));
        auto frames = dest.getChildFile ("motion");
        frames.createDirectory();
        Gesture hand { *panels[0], {}, {}, {} };
        const int shapes[] = {0,1,2,3,4,5,0,0};
        const int materials[] = {0,1,2,3,4,5,4,0};
        for (int j = 0; j < 432; ++j)
        {
            const int scene = j/54;
            if (j%54 == 0)
            {
                panels[1]->setParamValue ("speakerModel", scene);
                panels[1]->setParamValue ("speakerDriver", 1 + (scene + 3) % 8);
                const int colours[] = { 0, 5, 8, 2, 10, 7, 6, 0 };
                panels[2]->setParamValue ("colorMode", colours[scene]);
                for (int i = 0; i < 2; ++i) panels[i]->setParamValue ("colorMap", colours[scene]);
                panels[0]->setParamValue ("lcShape", shapes[scene]);
                panels[0]->setParamValue ("lcMaterial", materials[scene]);
            }
            // Keep the entire drag within one scene. A shape selection
            // deliberately releases the active pointer before drawing the new body.
            if (j == 347 || j == 380) hand.press();
            if (j == 348 || j == 405) hand.release();
            if (j >= 381 && j < 405)
            {
                const float f = std::min (1.f, (j-380)/19.f);
                hand.move (173.f*f, -96.f*std::sin (f*1.65f));
            }
            for (int i = 0; i < 2; ++i)
            {
                if (j < 334 || j > 411) src.push (800, 0, 0, 0, true);
                else src.push (800, 0, 0, 0);
            }
            auto im = atlas();
            if ((j >= 347 && j < 355) || (j >= 380 && j <= 405))
            {
                juce::Graphics g (im);
                juce::Path cursor;
                const auto pos = hand.current.translated (6.f, 6.f);
                cursor.startNewSubPath (pos);
                cursor.lineTo (pos.translated (2, 20));
                cursor.lineTo (pos.translated (7, 15));
                cursor.lineTo (pos.translated (12, 24));
                cursor.lineTo (pos.translated (16, 22));
                cursor.lineTo (pos.translated (11, 13));
                cursor.lineTo (pos.translated (18, 12));
                cursor.closeSubPath();
                g.setColour (juce::Colours::black);
                g.strokePath (cursor, juce::PathStrokeType (2.5f));
                g.setColour ((j==347 || j>=380) ? juce::Colour (0xff89fdef) : juce::Colours::white);
                g.fillPath (cursor);
            }
            saveImage (frames.getChildFile (juce::String (j).paddedLeft ('0', 3) + ".png"), im);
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
