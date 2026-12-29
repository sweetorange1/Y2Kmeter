// ==========================================================
// module_palette_test.cpp -- Unified ModulePalette & Multi-Module Color Verification
//
// Pure ASCII JUCE headless unit test verifying:
//   1. PaletteId serialization roundtrip
//   2. Semantic Chart x Accent2 non-collapse on ALL 5 dual-accent presets (Bug B1)
//   3. Chromatic Mono auto-paired OKLCH Dual Accent vs achromatic Grey purity (Option A)
//   4. Dark & Light monotonic ramp polarity (Bugs B2 & B3)
//   5. All upgraded modules: ParamDefs, save/restore roundtrip, legacy state migration,
//      Spectrum Fill/Outline/Glow unrestricted colorMap, Phase Trace scatterColor (Bug B5)
// ==========================================================

#include <JuceHeader.h>
#include "scoped_test_gui.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <initializer_list>
#include <utility>
#include <vector>

#include "source/analysis/AnalyserHub.h"
#include "source/i18n/Localisation.h"
#include "source/ui/ModuleControlDrawer.h"
#include "source/ui/PinkXPStyle.h"
#include "source/ui/SkinCraft.h"
#include "source/ui/palette/ModulePalette.h"
#include "source/ui/palette/SkinPalettes.h"
#include "source/ui/modules/LabRenderUtils.h"
#include "source/ui/modules/WovenScopeModule.h"
#include "source/ui/modules/WaveformModule.h"
#include "source/ui/modules/SpectrumModule.h"
#include "source/ui/modules/SpectrogramModule.h"
#include "source/ui/modules/Spectrogram3DModule.h"
#include "source/ui/modules/HarmonicRollModule.h"
#include "source/ui/modules/VisualStageModule.h"
#include "source/ui/modules/OscilloscopeModule.h"
#include "source/ui/modules/StereoFieldModule.h"
#include "source/ui/modules/PhaseModule.h"
#include "source/ui/modules/StereoMapModule.h"
#include "source/ui/modules/FineSplitModules.h"
#include "source/ui/modules/LoudnessModule.h"
#include "source/ui/modules/DynamicsModule.h"

namespace
{
    int gFailures = 0;

    void check (bool cond, const char* msg)
    {
        if (! cond)
        {
            std::fprintf (stderr, "FAIL: %s\n", msg);
            ++gFailures;
        }
    }

    void checkDrawerGesture (ModulePanel& panel, const juce::String& sliderId)
    {
        int began = 0, commits = 0, ended = 0;
        juce::String hint;
        panel.onWillChangeParamByUser = [&] (ModulePanel&) { ++began; };
        panel.onParamChangedByUser = [&] (ModulePanel& p)
        {
            ++commits;
            hint = p.getLastChangedParamFocusHint();
        };
        panel.onParamGestureEnded = [&] (ModulePanel&) { ++ended; };

        ModuleControlDrawer drawer (panel);
        drawer.setSize (drawer.getPreferredOuterWidth(), 360);
        drawer.revealParam (sliderId);
        int tested = 0;
        const auto visit = [&] (auto&& self, juce::Component& parent) -> void
        {
            for (auto* child : parent.getChildren())
            {
                if (! child->isVisible()) continue;
                if (auto* slider = dynamic_cast<juce::Slider*> (child))
                {
                    if (! slider->onDragStart || ! slider->onDragEnd) continue;
                    began = commits = ended = 0;
                    slider->onDragStart();
                    slider->setValue (slider->getMinimum(), juce::sendNotificationSync);
                    slider->setValue (slider->getMaximum(), juce::sendNotificationSync);
                    check (began == 1 && commits == 0 && ended == 0,
                           "Live slider preview must not consume the undo snapshot");
                    slider->onDragEnd();
                    check (commits == 1 && ended == 1 && hint.startsWith ("drawer:"),
                           "A complete drawer drag emits exactly one targeted undo step");
                    if (hint == "drawer:" + sliderId) ++tested;
                }
                else self (self, *child);
            }
        };
        visit (visit, drawer);
        check (tested == 1, "Requested slider was exercised");
        panel.onWillChangeParamByUser = nullptr;
        panel.onParamChangedByUser = nullptr;
        panel.onParamGestureEnded = nullptr;
    }

    void testDevicePalettes()
    {
        int count = 0;
        for (const auto& family : PinkXP::getAllSkins())
        {
            if (! PinkXP::isMillenniumSkin (family.id)) continue;
            ++count;
            const auto spec = PinkXP::skinPaletteSpec (family.id, 0);
            check (spec.has_value(), "every device has an editable palette");
            if (! spec) continue;
            check (PinkXP::skinPaletteName (family.id, 0) == family.displayName, "device name matches palette");
            y2kpal::ThemeSpec restored;
            check (y2kpal::ThemeSpec::fromShareCode (spec->shareCode(), restored)
                   && restored.canonicalEquals (*spec), "device colours round-trip through a share code");
            const auto p = y2kpal::generate (*spec);
            check (y2kpal::wcagContrast (p.ink, p.content) >= 4.5f
                && y2kpal::wcagContrast (p.ink, p.face) >= 4.5f
                && y2kpal::wcagContrast (p.selInk, p.sel) >= 4.5f, "device text and selection contrast");
            check (y2kpal::wcagContrast (p.chartAnchor, p.content) >= 3.f, "device chart contrast");
        }
        check (count == 9, "all nine device styles covered");
    }

    void testPeakEnvelopeCoverage()
    {
        using Point = juce::Point<float>;
        const Point steep[] { { 0.25f, 5.5f }, { 9.0f, 164.0f } };
        const Point corners[] { steep[0], steep[1], steep[1], { 10.0f, 1.0f }, { 68.5f, 27.0f } };

        // Integrate linearly interpolated alpha over each triangle. A feather
        // should smooth the edge without thickening or dimming the envelope.
        auto coverage = [] (const std::vector<float>& v)
        {
            double result = 0.0;
            for (size_t i = 0; i + 17 < v.size(); i += 18)
            {
                const auto* t = v.data() + i;
                const float area2 = std::abs ((t[6] - t[0]) * (t[13] - t[1])
                                             - (t[7] - t[1]) * (t[12] - t[0]));
                result += area2 * (t[5] + t[11] + t[17]) / 6.0;
            }
            return result;
        };

        for (const float alpha : { 0.55f, 0.62f })
        {
            const auto ink = PinkXP::ink.withAlpha (alpha);
            std::vector<float> solid;
            GlDirectModuleBase::appendStyledPolyline (solid, steep, 2, ink, 1.1f);
            const auto ref = coverage (solid);
            for (const float scale : { 1.0f, 1.25f, 1.5f, 2.0f })
            {
                std::vector<float> v;
                GlDirectModuleBase::appendStyledPolyline (v, steep, 2, ink, 1.1f, 1.0f / scale);
                check (ref > 0.0 && std::abs (coverage (v) - ref) < ref * 0.001,
                       "StereoMap steep peak preserves integrated opacity at all DPI settings");
                const auto delta = steep[1] - steep[0];
                const Point normal = Point (-delta.y, delta.x) / delta.getDistanceFromOrigin();
                bool left = false, right = false;
                for (size_t i = 0; i + 5 < v.size(); i += 6)
                {
                    const auto d = Point (v[i], v[i + 1]) - steep[0];
                    const float side = d.x * normal.x + d.y * normal.y;
                    left  |= (v[i + 5] == 0.0f && side < 0.0f);
                    right |= (v[i + 5] == 0.0f && side > 0.0f);
                }
                check (left && right, "StereoMap steep peak fades to transparent along both normals");
                v.clear();
                GlDirectModuleBase::appendStyledPolyline (v, corners, 5, ink, 1.1f, 1.0f / scale);
                check (! v.empty() && v.size() % 18 == 0 && std::isfinite (coverage (v)),
                       "StereoMap sharp turns and repeated points emit complete finite triangles");
            }
        }
    }

    float hueDistance (juce::Colour a, juce::Colour b) noexcept
    {
        float d = std::abs (a.getHue() - b.getHue());
        return d > 0.5f ? (1.0f - d) : d;
    }

    float srgbLum (juce::Colour c) noexcept
    {
        auto lin = [] (float v) noexcept -> float
        {
            return (v <= 0.04045f) ? (v / 12.92f) : std::pow ((v + 0.055f) / 1.055f, 2.4f);
        };
        return 0.2126f * lin (c.getFloatRed())
             + 0.7152f * lin (c.getFloatGreen())
             + 0.0722f * lin (c.getFloatBlue());
    }

    float wcagContrast (juce::Colour a, juce::Colour b) noexcept
    {
        const float la = srgbLum (a);
        const float lb = srgbLum (b);
        return (juce::jmax (la, lb) + 0.05f) / (juce::jmin (la, lb) + 0.05f);
    }

    const ParamDef* findParam (const std::vector<ParamDef>& defs, const char* id)
    {
        for (const auto& d : defs)
            if (d.id == id)
                return &d;
        return nullptr;
    }

    void testSerialization()
    {
        for (int i = 0; i < (int) y2k::palette::PaletteId::COUNT; ++i)
        {
            const auto id = (y2k::palette::PaletteId) i;
            const char* s = y2k::palette::paletteIdToString (id);
            y2k::palette::PaletteId parsed = y2k::palette::PaletteId::theme;
            check (y2k::palette::paletteIdFromString (s, parsed) && parsed == id,
                   "PaletteId string roundtrip must succeed for every enum value");
        }
        y2k::palette::PaletteId bad = y2k::palette::PaletteId::theme;
        check (! y2k::palette::paletteIdFromString ("unknown_xyz", bad),
               "Unknown palette string must return false");
    }

    void testThemeAnchorsAndDualAccent()
    {
        // 1. All 5 Dual-Accent presets must separate Primary (Role::Chart) vs Secondary (Role::Accent2) -- Bug B1!
        const PinkXP::ThemeId dualThemes[] = {
            PinkXP::ThemeId::starlight,
            PinkXP::ThemeId::cyberLilac,
            PinkXP::ThemeId::tangerinePop,
            PinkXP::ThemeId::aquaPearl,
            PinkXP::ThemeId::matchaSoda
        };
        for (auto tid : dualThemes)
        {
            PinkXP::applyTheme (tid);
            check (PinkXP::Craft::hasDistinctAccent2(), "Dual preset must report hasDistinctAccent2()==true");

            const auto pri = y2k::palette::meterPrimaryOn (PinkXP::content, 2.5f);
            const auto sec = y2k::palette::synthDualSecondaryOn (PinkXP::content, 2.5f);
            check (hueDistance (pri, sec) >= 0.08f,
                   "Dual preset Primary vs Secondary must not collapse (Starlight / Matcha Soda B1 guard)");

            const auto labPri = y2k::lab::primaryAccent();
            const auto labSec = y2k::lab::secondaryAccent (true);
            check (hueDistance (labPri, labSec) >= 0.08f,
                   "LabRenderUtils primaryAccent vs secondaryAccent must not collapse on dual presets");
        }

        // 2. Chromatic Mono themes: Theme stays pure single-hue; Dual Accent auto-pairs a vivid contrast partner!
        const PinkXP::ThemeId chromaticMonoThemes[] = {
            PinkXP::ThemeId::blackPink,
            PinkXP::ThemeId::jungle,
            PinkXP::ThemeId::bubblegum,
            PinkXP::ThemeId::winXP,
            PinkXP::ThemeId::crimsonNoir
        };
        for (auto tid : chromaticMonoThemes)
        {
            PinkXP::applyTheme (tid);
            check (! PinkXP::Craft::hasDistinctAccent2(), "Mono preset must report hasDistinctAccent2()==false");

            const auto pri = y2k::palette::meterPrimaryOn (PinkXP::content, 2.5f);
            const auto themeSec = y2k::palette::meterSecondaryOn (PinkXP::content, false, pri, 2.5f);
            check (hueDistance (pri, themeSec) < 0.05f,
                   "Theme mode on chromatic Mono theme must remain pure single-hue");

            const auto dualSec = y2k::palette::synthDualSecondaryOn (PinkXP::content, 2.5f);
            check (hueDistance (pri, dualSec) >= 0.25f,
                   "Explicit Dual Accent on chromatic Mono theme must synthesize split-complementary partner");
            check (wcagContrast (dualSec, PinkXP::content) >= 2.2f,
                   "Synthesized Dual Accent partner must have readable contrast against canvas");
        }

        // 3. Neutral Greyscale themes: Dual Accent stays pure achromatic monochrome!
        const PinkXP::ThemeId greyThemes[] = {
            PinkXP::ThemeId::voidGrey,
            PinkXP::ThemeId::paperGrey
        };
        for (auto tid : greyThemes)
        {
            PinkXP::applyTheme (tid);
            const auto dualSec = y2k::palette::synthDualSecondaryOn (PinkXP::content, 2.5f);
            check (dualSec.getSaturation() < 0.08f,
                   "Neutral greyscale theme Dual Accent must stay achromatic without color tint");
            check (wcagContrast (dualSec, PinkXP::content) >= 2.5f,
                   "Neutral greyscale theme Dual Accent must maintain high contrast");
        }
    }

    void testDarkAndLightPolarityMonotonicity()
    {
        // Dark canvas (Black Pink): high t must be brighter than low t (Bug B2!)
        PinkXP::applyTheme (PinkXP::ThemeId::blackPink);
        const y2k::palette::PaletteId vizIds[] = {
            y2k::palette::PaletteId::theme,
            y2k::palette::PaletteId::dualAccent,
            y2k::palette::PaletteId::miniMeter,
            y2k::palette::PaletteId::heat,
            y2k::palette::PaletteId::magma,
            y2k::palette::PaletteId::inferno,
            y2k::palette::PaletteId::plasma,
            y2k::palette::PaletteId::ice,
            y2k::palette::PaletteId::viridis,
            y2k::palette::PaletteId::mono,
            y2k::palette::PaletteId::phosphor
        };
        for (auto pid : vizIds)
        {
            const auto lo = y2k::palette::samplePalette (pid, 0.05f, false);
            const auto hi = y2k::palette::samplePalette (pid, 0.95f, false);
            check (hi.getPerceivedBrightness() > lo.getPerceivedBrightness(),
                   "Dark canvas palette must increase brightness from low to high energy (B2)");
        }

        // Light canvas (Bubblegum): high t must have MORE contrast against white canvas than low t (Bug B3!)
        PinkXP::applyTheme (PinkXP::ThemeId::bubblegum);
        const auto lightLo = y2k::palette::samplePalette (y2k::palette::PaletteId::theme, 0.08f, true);
        const auto lightHi = y2k::palette::samplePalette (y2k::palette::PaletteId::theme, 0.92f, true);
        check (wcagContrast (lightHi, PinkXP::content) > wcagContrast (lightLo, PinkXP::content),
               "Light canvas Theme ramp must increase prominence from low to high energy (B3)");

        const auto labLo = y2k::lab::sampleStudioColour (0, 0.10f);
        const auto labHi = y2k::lab::sampleStudioColour (0, 0.90f);
        check (wcagContrast (labHi, PinkXP::content) > wcagContrast (labLo, PinkXP::content),
               "LabRenderUtils Theme mode on light canvas must not invert luminance (B3)");
    }

    void checkPlotDrawerControls (ModulePanel& panel)
    {
        ModuleControlDrawer drawer (panel);
        const int width = drawer.getPreferredOuterWidth();
        drawer.setSize (width, drawer.getPreferredTotalHeight (width));
        drawer.ensureLayoutCurrent();
        const auto verify = [&] (bool ok, const juce::String& what)
        {
            check (ok, (panel.getTitleText() + ": " + what).toRawUTF8());
        };
        verify (drawer.getActiveTabIndex() == 0 && drawer.getTabName (0) == "View",
                "plot controls open on View");

        // Follow the layout, including wrapped button rows, independently of the
        // creation order and the old numeric values stored in presets.
        std::vector<juce::Component*> controls;
        for (auto* child : drawer.getChildren())
            if (auto* viewport = dynamic_cast<juce::Viewport*> (child))
                if (auto* inner = viewport->getViewedComponent())
                    for (auto* control : inner->getChildren())
                        if (control->isVisible() && ! control->getBounds().isEmpty())
                            controls.push_back (control);
        std::sort (controls.begin(), controls.end(), [] (const auto* a, const auto* b)
        {
            return a->getY() == b->getY() ? a->getX() < b->getX() : a->getY() < b->getY();
        });

        size_t cursor = 0;
        auto checkRow = [&] (const char* id, std::initializer_list<std::pair<const char*, int>> choices)
        {
            const auto original = panel.getFullParamValue (id);
            std::vector<juce::TextButton*> buttons;
            for (auto [label, value] : choices)
            {
                auto* button = cursor < controls.size() ? dynamic_cast<juce::TextButton*> (controls[cursor]) : nullptr;
                ++cursor;
                if (! button || ! button->onClick || button->getButtonText() != label)
                {
                    verify (false, juce::String ("expected View button ") + label);
                    return;
                }
                verify (button->getToggleState() == (original == value), juce::String (id) + " initial selection");
                buttons.push_back (button);
            }
            size_t index = 0;
            for (auto [label, value] : choices)
            {
                auto* selected = buttons[index++];
                selected->onClick();
                verify (panel.getFullParamValue (id) == value
                        && (int) panel.saveModuleSpecificState().getProperty (id, -1) == value,
                        juce::String (label) + " retains the original preset value");
                for (auto* button : buttons)
                    verify (button->getToggleState() == (button == selected), juce::String (label) + " feedback");
            }
            panel.setFullParamValue (id, original);
            drawer.syncFromModule();
            index = 0;
            for (const auto& choice : choices)
                verify (buttons[index++]->getToggleState() == (original == choice.second),
                        juce::String (id) + " restores the selection after external updates");
        };
        const auto type = panel.getModuleType();
        if (type == ModuleType::waveform || type == ModuleType::spectrogram)
            checkRow ("direction", { { "Upwards", 2 }, { "Downwards", 3 }, { "Leftwards", 0 }, { "Rightwards", 1 } });
        else if (type != ModuleType::spectrogram3d)
            checkRow ("direction", { { "Upwards", 0 }, { "Downwards", 1 }, { "Leftwards", 2 }, { "Rightwards", 3 } });
        if (type != ModuleType::waveform)
            checkRow ("freqOrder", { { "Low to high", 0 }, { "High to low", 1 } });
    }

    void testSpectrumDirections()
    {
        PinkXP::applyTheme (PinkXP::ThemeId::blackPink);
        AnalyserHub hub;
        hub.prepare (48000.0, 512);
        SpectrumModule spectrum (hub), restored (hub);
        checkPlotDrawerControls (spectrum);
        spectrum.setVisible (true);
        spectrum.setSize (379, 239);
        spectrum.setGlHostAvailable (true);
        std::vector<ParamDef> defs;
        spectrum.buildFullParamDefs (defs);
        const auto* direction = findParam (defs, "direction");
        const auto* order = findParam (defs, "freqOrder");
        check (direction && direction->choices.size() == 4 && order && order->choices.size() == 2,
               "Spectrum offers independent direction and frequency order controls");
        {
            spectrum.captureFactoryParamDefaultsIfNeeded();
            ModuleControlDrawer drawer (spectrum);
            drawer.setLookAndFeel (&getPinkXPLookAndFeel());
            drawer.setSize (drawer.getPreferredOuterWidth(), 320);
            drawer.revealParam ("direction");
            juce::StringArray changes;
            spectrum.onParamChangedByUser = [&] (ModulePanel& p) { changes.add (p.getLastChangedParamFocusHint()); };
            const auto click = [&] (auto&& self, juce::Component& parent, const char* text) -> bool
            {
                for (auto* child : parent.getChildren())
                {
                    if (! child->isVisible()) continue;
                    if (auto* b = dynamic_cast<juce::TextButton*> (child))
                        if (b->getButtonText() == text && b->onClick) { b->onClick(); return true; }
                    if (self (self, *child, text)) return true;
                }
                return false;
            };
            check (click (click, drawer, "Leftwards") && click (click, drawer, "High to low")
                   && spectrum.getFullParamValue ("direction") == 2 && spectrum.getFullParamValue ("freqOrder") == 1
                   && changes.joinIntoString (",") == "drawer:direction,drawer:freqOrder",
                   "Direction and order buttons commit two distinct history changes");
            spectrum.onParamChangedByUser = nullptr;
            spectrum.resetToDefaultSettings();
            check (spectrum.getFullParamValue ("direction") == 0 && spectrum.getFullParamValue ("freqOrder") == 0,
                   "Spectrum resets both axes to their original settings");
            drawer.setLookAndFeel (nullptr);
        }

        const auto canvas = spectrum.getToyCanvasBounds();
        const auto bounds = canvas.toFloat();
        const auto render = [&]
        {
            juce::Image img (juce::Image::ARGB, spectrum.getWidth(), spectrum.getHeight(), true, juce::SoftwareImageType());
            juce::Graphics g (img);
            spectrum.paintEntireComponent (g, false);
            return img;
        };
        const auto feed = [&] (bool full)
        {
            float block[512];
            for (int offset = 0; offset < 32768; offset += 512)
            {
                for (int i = 0; i < 512; ++i)
                {
                    const double t = juce::MathConstants<double>::twoPi * (offset + i) / 48000.0;
                    block[i] = .013f * (float) std::sin (120 * t);
                    if (full)
                        block[i] += (float) (.36 * std::sin (65 * t) + .12 * std::sin (255 * t)
                                           + .06 * std::sin (630 * t) + .03 * std::sin (1800 * t)
                                           + .009 * std::sin (4350 * t) + .004 * std::sin (10200 * t));
                }
                hub.pushStereo (block, block, 512);
            }
            AnalyserHub::FrameSnapshot frame {};
            frame.activeMask = 1u << (int) AnalyserHub::Kind::Spectrum;
            frame.dtSec = 1.0f / 60;
            for (int i = 0; i < 5; ++i) spectrum.onFrame (frame);
        };

        spectrum.setParamValue ("curve", 0);
        spectrum.setParamValue ("peakHold", 0);
        spectrum.setParamValue ("sharp", 0);
        spectrum.setParamValue ("slope", 0);
        spectrum.setParamValue ("showGrid", 0);
        spectrum.setParamValue ("showLabels", 0);
        spectrum.setParamValue ("fillStyle", 0);
        const auto empty = render();
        feed (false);
        for (int d = 0; d < 4; ++d)
        for (int rev = 0; rev < 2; ++rev)
        {
            spectrum.setFullParamValue ("direction", d);
            spectrum.setFullParamValue ("freqOrder", rev);
            restored.restorePersistentState (spectrum.savePersistentState());
            check (restored.getFullParamValue ("direction") == d && restored.getFullParamValue ("freqOrder") == rev,
                   "Spectrum orientation survives state round-trip");

            // Independent of the transform implementation: sample opposing physical edges.
            auto a = d < 2 ? bounds.getTopLeft() : bounds.getBottomLeft();
            auto b = d < 2 ? bounds.getTopRight() : bounds.getTopLeft();
            if (rev) std::swap (a, b);
            const auto tone = a + (b - a) * (float) (std::log (120.0 / 20.0) / std::log (1000.0));
            check (std::abs (spectrum.toyFrequencyAt (a) - 20.0f) < .01f
                   && std::abs (spectrum.toyFrequencyAt (b) - 20000.0f) < 1.0f
                   && std::abs (spectrum.toyFrequencyAt (tone) - 120.0f) < .01f
                   && spectrum.toyReadDbAt (tone) > -50.0f, "Spectrum physical frequency axis and peak lookup");

            // A quiet low tone must stay in the quadrant next to the selected
            // baseline and bass end, including on non-square canvases.
            const auto img = render();
            int count = 0;
            double cx = 0, cy = 0;
            for (int y = canvas.getY() + 9; y < canvas.getBottom() - 9; ++y)
            for (int x = canvas.getX() + 9; x < canvas.getRight() - 9; ++x)
                if (img.getPixelAt (x, y) != empty.getPixelAt (x, y))
                {
                    ++count;
                    cx += x;
                    cy += y;
                }
            const bool expectRight = d < 2 ? rev != 0 : d == 2;
            const bool expectBottom = d < 2 ? d == 0 : rev == 0;
            check (count > 40 && ((cx / count > bounds.getCentreX()) == expectRight)
                              && ((cy / count > bounds.getCentreY()) == expectBottom),
                   "Spectrum software rendering points toward the chosen edge");
        }
        restored.restorePersistentState (juce::ValueTree ("state"));
        check (restored.getFullParamValue ("direction") == 0 && restored.getFullParamValue ("freqOrder") == 0,
               "Legacy spectrum resets to upwards, bass on the left even when reusing a module");

        feed (true);
        spectrum.setParamValue ("peakHold", 1);
        spectrum.setParamValue ("showGrid", 1);
        spectrum.setParamValue ("showLabels", 1);
        const auto dump = juce::SystemStats::getEnvironmentVariable ("Y2KM_PLOT_DUMP", {});
        juce::Image sheet;
        if (dump.isNotEmpty())
            sheet = juce::Image (juce::Image::ARGB, 4 * spectrum.getWidth(), 2 * spectrum.getHeight(),
                                 true, juce::SoftwareImageType());
        for (int style = 0; style < 8; ++style)
        {
            spectrum.setFullParamValue ("fillStyle", style);
            for (int d = 0; d < 4; ++d)
            {
                spectrum.setFullParamValue ("direction", d);
                spectrum.setFullParamValue ("freqOrder", 0);
                const auto normal = spectrum.getGlSnapshot();
                if (sheet.isValid() && style == 2)
                    juce::Graphics (sheet).drawImageAt (render(), d * spectrum.getWidth(), 0);
                spectrum.setFullParamValue ("freqOrder", 1);
                const auto flipped = spectrum.getGlSnapshot();
                if (sheet.isValid() && style == 2)
                    juce::Graphics (sheet).drawImageAt (render(), d * spectrum.getWidth(), spectrum.getHeight());
                bool matches = normal && flipped && normal->canvasLocal == canvas && flipped->canvasLocal == canvas
                            && normal->vertices.size() == flipped->vertices.size();
                int mirrored = 0;
                if (matches)
                {
                    const auto& v = normal->vertices;
                    const auto& w = flipped->vertices;
                    const int axis = d < 2 ? 0 : 1;
                    const float centre = d < 2 ? bounds.getCentreX() : bounds.getCentreY();
                    for (size_t i = 0; i + 5 < v.size(); i += 6)
                    {
                        if (v[i + axis] == w[i + axis]) continue; // untransformed well frame
                        matches &= std::abs (v[i + axis] + w[i + axis] - 2 * centre) < .01f
                                && std::abs (v[i + 1 - axis] - w[i + 1 - axis]) < .01f;
                        ++mirrored;
                    }
                }
                check (matches && mirrored > 40, "All spectrum styles mirror the GL frequency axis only");
            }
        }
        if (sheet.isValid())
        {
            const juce::File dir (dump);
            dir.createDirectory();
            const auto save = [&] (const juce::Image& img, const juce::String& name)
            {
                juce::FileOutputStream out (dir.getChildFile (name + ".png"));
                out.setPosition (0);
                out.truncate();
                check (out.openedOk() && juce::PNGImageFormat().writeImageToStream (img, out), "Save spectrum preview");
            };
            save (sheet, "spectrum-directions");
            const auto previous = y2k::i18n::getCurrentLanguageCode();
            for (const auto* lang : { "zh-CN", "en" })
            {
                y2k::i18n::setLanguage (lang);
                PinkXP::applySkinVariant (juce::String (lang) == "en" ? PinkXP::SkinId::chrome
                                                                      : PinkXP::SkinId::pixelClassic, 0);
                spectrum.setFullParamValue ("fillStyle", 4);
                ModuleControlDrawer drawer (spectrum);
                drawer.setLookAndFeel (&getPinkXPLookAndFeel());
                drawer.setSize (drawer.getPreferredOuterWidth(), 336);
                drawer.revealParam ("direction");
                juce::Image img (juce::Image::ARGB, drawer.getWidth(), drawer.getHeight(), true, juce::SoftwareImageType());
                juce::Graphics g (img);
                drawer.paintEntireComponent (g, false);
                save (img, juce::String ("spectrum-drawer-") + lang);
                drawer.setLookAndFeel (nullptr);
            }
            y2k::i18n::setLanguage (previous);
        }
    }

    void testWaveformDirections (AnalyserHub& hub)
    {
        WaveformModule wave (hub), restored (hub);
        checkPlotDrawerControls (wave);
        wave.setVisible (true);
        wave.setSize (257, 173);
        wave.setGlHostAvailable (true);
        wave.setFullParamValue ("showGuides", 0);
        std::vector<ParamDef> defs;
        wave.buildFullParamDefs (defs);
        const auto* dir = findParam (defs, "direction");
        const auto* swap = findParam (defs, "swapChannels");
        check (dir && dir->choices.size() == 4 && wave.getFullParamValue ("direction") == 0,
               "Waveform defaults to leftward scrolling with four choices");
        check (swap && swap->visibleIf && ! swap->visibleIf(), "Waveform hides channel order in mono");
        wave.setFullParamValue ("dual", 1);
        check (swap && swap->visibleIf && swap->visibleIf(), "Waveform exposes channel order in stereo");
        const auto inner = wave.getToyCanvasBounds().reduced (4);
        auto render = [&]
        {
            juce::Image img (juce::Image::ARGB, wave.getWidth(), wave.getHeight(), true, juce::SoftwareImageType());
            juce::Graphics g (img);
            wave.paintEntireComponent (g, false);
            return img;
        };
        const auto empty = render();

        // Just 24 columns at 120 px/s. A signal only on the left identifies
        // the time origin and channel independently, even after transposition.
        AnalyserHub::FrameSnapshot frame {};
        frame.activeMask = 1u << (int) AnalyserHub::Kind::Oscilloscope;
        for (size_t i = 0; i < frame.oscL.size(); ++i)
            frame.oscL[i] = (i & 1) ? 0.8f : -0.8f;
        for (int i = 0; i <= 12; ++i)
        {
            frame.oscTotalSamples += 800;
            wave.onFrame (frame);
        }

        for (int d = 0; d < 4; ++d)
        for (int reversed = 0; reversed < 2; ++reversed)
        {
            wave.setFullParamValue ("direction", d);
            wave.setFullParamValue ("swapChannels", reversed);
            const bool vertical = d >= 2, recentFirst = d == 1 || d == 3;
            const int length = vertical ? inner.getHeight() : inner.getWidth();
            const int width = vertical ? inner.getWidth() : inner.getHeight();
            check (std::abs (wave.getDisplaySeconds() * wave.getPixelsPerSecond() - (float) length) < .01f,
                   "Waveform visible duration follows the time axis");
            restored.restorePersistentState (wave.savePersistentState());
            check (restored.getFullParamValue ("direction") == d
                   && restored.getFullParamValue ("swapChannels") == reversed,
                   "Waveform direction and channel order round-trip independently");

            const auto img = render();
            const auto snap = wave.getGlSnapshot();
            if (! snap || snap->texTargetRect != inner || snap->texW != width || snap->texH != length
                || snap->texPixels.size() != (size_t) width * (size_t) length)
            {
                check (false, "Waveform keeps a column-major texture with correct screen bounds");
                continue;
            }
            check (snap->texTransposed && snap->texSwapXY == vertical && snap->texWrapRepeatT
                   && (snap->texWinW < 0) == recentFirst, "Waveform GL scroll axis and sign");
            for (int t : { 10, length - 11 })
            for (int lane = 0; lane < 2; ++lane)
            {
                const int a = width * (1 + 2 * lane) / 4;
                const auto p = inner.getPosition().translated (vertical ? a : t, vertical ? t : a);
                const bool active = (t == 10) == recentFirst && lane == reversed;
                const float v = snap->texScrollU + ((float) t + 0.5f) * snap->texWinW / (float) length;
                const int slot = (int) std::floor (v * (float) length) % length;
                check ((img.getPixelAt (p.x, p.y) != empty.getPixelAt (p.x, p.y)) == active,
                       "Waveform CPU pixels follow the signal lane and newest edge");
                check ((snap->texPixels[(size_t) (slot * width + a)] != 0) == active,
                       "Waveform GL samples follow the signal lane and newest edge");
                check ((wave.toyReadColumnPeak (p.toFloat()) > .7f) == active,
                       "Waveform readout follows the displayed column and channel");
            }
        }
        juce::ValueTree legacy ("state");
        legacy.setProperty ("direction", 1, nullptr);
        restored.restorePersistentState (legacy);
        check (restored.getFullParamValue ("direction") == 1 && restored.getFullParamValue ("swapChannels") == 0,
               "Legacy rightward waveform keeps the original channel order");
        restored.restorePersistentState (juce::ValueTree ("state"));
        check (restored.getFullParamValue ("direction") == 0, "Legacy waveform without direction scrolls left");
    }

    void testAllModulesParamsAndPersistence()
    {
        PinkXP::applyTheme (PinkXP::ThemeId::blackPink);
        AnalyserHub hub;
        hub.prepare (48000.0, 512);

        testWaveformDirections (hub);
        // 1. WaveformModule: orthogonal colorSource + 11-choice colorMap hidden in Sibilance mode
        {
            WaveformModule mod (hub);
            std::vector<ParamDef> defs;
            mod.buildParamDefs (defs);
            const auto* cs = findParam (defs, "colorSource");
            const auto* cm = findParam (defs, "colorMap");
            const auto* st = findParam (defs, "sibThreshold");
            check (cs != nullptr && cs->choices.size() == 3, "Waveform exposes 3 colorSource choices");
            check (cm != nullptr && cm->choices.size() == 12, "Waveform exposes 12 colorMap choices");
            check (cm != nullptr && (! cm->visibleIf || cm->visibleIf()), "Waveform colorMap visible in Pitch mode");
            mod.setParamValue ("colorSource", 2.0); // Sibilance
            check (cm != nullptr && cm->visibleIf && ! cm->visibleIf(),
                   "Waveform colorMap must be hidden/locked when Colour by == Sibilance");
            check (st != nullptr && st->visibleIf && st->visibleIf(),
                   "Waveform sibThreshold must be visible when Colour by == Sibilance");
            mod.setParamValue ("colorSource", 1.0); // Loudness
            check (cm != nullptr && (! cm->visibleIf || cm->visibleIf()),
                   "Waveform colorMap visible again in Loudness mode");
            mod.setParamValue ("colorMap", 1.0);    // Dual Accent
            const auto saved = mod.saveModuleSpecificState();
            WaveformModule restored (hub);
            restored.restoreModuleSpecificState (saved);
            check (juce::roundToInt (restored.getParamValue ("colorSource")) == 1, "Waveform roundtrip colorSource");
            check (juce::roundToInt (restored.getParamValue ("colorMap")) == 1, "Waveform roundtrip Dual Accent");
        }

        // 2. SpectrumModule: colorMap visible in Fill / Outline / Glow too (unrestricted!) + 11 choices
        {
            SpectrumModule mod (hub);
            for (int fs = 0; fs < 3; ++fs)
            {
                mod.setParamValue ("fillStyle", (double) fs);
                std::vector<ParamDef> defs;
                mod.buildParamDefs (defs);
                const auto* cm = findParam (defs, "colorMap");
                check (cm != nullptr && cm->choices.size() == 11, "Spectrum exposes 11 colorMap choices");
                check (cm != nullptr && (! cm->visibleIf || cm->visibleIf()),
                       "Spectrum colorMap must be visible for Fill/Outline/Glow styles");
            }
            mod.setParamValue ("colorMap", 1.0); // Dual Accent
            const auto saved = mod.saveModuleSpecificState();
            SpectrumModule restored (hub);
            restored.restoreModuleSpecificState (saved);
            check (juce::roundToInt (restored.getParamValue ("colorMap")) == 1, "Spectrum roundtrip Dual Accent");

            // Legacy migration (int colorMap=5 -> Ice, without paletteId)
            juce::ValueTree legacy ("state");
            legacy.setProperty ("colorMap", 5, nullptr);
            SpectrumModule mig (hub);
            mig.restoreModuleSpecificState (legacy);
            check (mig.getColorMap() == SpectrumModule::ColorMap::ice, "Spectrum legacy colorMap=5 migrates to Ice");
        }

        // 3. Spectrogram & Spectrogram3D: 11 canonical choices + roundtrip + legacy migration
        {
            SpectrogramModule sg (hub);
            std::vector<ParamDef> defs;
            sg.buildParamDefs (defs);
            const auto* c = findParam (defs, "colour");
            check (c != nullptr && c->choices.size() == 11, "Spectrogram exposes 11 canonical choices");
            sg.setParamValue ("colour", 1.0); // Dual Accent
            const auto saved = sg.saveModuleSpecificState();
            SpectrogramModule sg2 (hub);
            sg2.restoreModuleSpecificState (saved);
            check (juce::roundToInt (sg2.getParamValue ("colour")) == 1, "Spectrogram roundtrip Dual Accent");

            Spectrogram3DModule sg3 (hub);
            defs.clear();
            sg3.buildParamDefs (defs);
            const auto* c3 = findParam (defs, "colourMode");
            check (c3 != nullptr && c3->choices.size() == 11, "Spectrogram3D exposes 11 canonical choices");
            sg3.setParamValue ("colourMode", 1.0); // Dual Accent
            const auto saved3 = sg3.saveModuleSpecificState();
            Spectrogram3DModule sg3b (hub);
            sg3b.restoreModuleSpecificState (saved3);
            auto badCamera = saved3.createCopy();
            badCamera.setProperty ("camYaw", 1.0e30, nullptr);
            badCamera.setProperty ("camPitch", std::numeric_limits<double>::quiet_NaN(), nullptr);
            badCamera.setProperty ("camZoom", std::numeric_limits<double>::infinity(), nullptr);
            sg3b.restoreModuleSpecificState (badCamera);
            check (std::abs (sg3b.getCameraYawDeg()) <= 180.0f && sg3b.getCameraPitchDeg() == 32.0f
                   && sg3b.getCameraZoom() == 1.0f, "Spectrogram3D restores extreme legacy camera data safely");
            sg3b.setCameraAngles (-540.0f, 45.0f, 1.2f);
            check (sg3b.getCameraYawDeg() == -180.0f && sg3b.getCameraPitchDeg() == 45.0f
                   && sg3b.getCameraZoom() == 1.2f, "Spectrogram3D preserves signed half-turns and valid camera controls");
            check (juce::roundToInt (sg3b.getParamValue ("colourMode")) == 1, "Spectrogram3D roundtrip Dual Accent");
        }

        // 4. HarmonicRoll & VisualStage: 11 choices + legacy migration
        {
            HarmonicRollModule hr (hub);
            std::vector<ParamDef> defs;
            hr.buildParamDefs (defs);
            const auto* cm = findParam (defs, "colorMode");
            check (cm != nullptr && cm->choices.size() == 12, "HarmonicRoll exposes 12 colorMode choices");
            hr.setParamValue ("colorMode", 1.0); // Dual Accent
            const auto saved = hr.saveModuleSpecificState();
            HarmonicRollModule hr2 (hub);
            hr2.restoreModuleSpecificState (saved);
            check (juce::roundToInt (hr2.getParamValue ("colorMode")) == 1, "HarmonicRoll roundtrip Dual Accent");

            juce::ValueTree oldPitch ("state");
            oldPitch.setProperty ("paletteId", "rainbow", nullptr);
            WaveformModule wave (hub);
            WovenScopeModule woven (hub);
            auto verifyPitch = [&] (ModulePanel& module, const juce::String& id)
            {
                module.restoreModuleSpecificState (oldPitch);
                check (module.getParamValue (id) == 11., "Old rainbow keeps its 12-note pitch colouring");
                module.setParamValue (id, 10.);
                auto spectral = module.saveModuleSpecificState();
                module.setParamValue (id, 0.);
                module.restoreModuleSpecificState (spectral);
                check (module.getParamValue (id) == 10., "Continuous rainbow and pitch round-trip independently");
            };
            verifyPitch (wave, "colorMap");
            verifyPitch (woven, "colorMap");
            verifyPitch (hr, "colorMode");

            VisualStageModule vs (hub);
            defs.clear();
            vs.buildParamDefs (defs);
            const auto* pc = findParam (defs, "polar_color");
            check (pc != nullptr && pc->choices.size() == 12, "Polar Radar exposes 12 polar_color choices");
            juce::ValueTree legacyVs ("state");
            legacyVs.setProperty ("polar_color", 4, nullptr); // old Phosphor
            vs.restoreModuleSpecificState (legacyVs);
            check (juce::roundToInt (vs.getParamValue ("polar_color")) == 11,
                   "Polar Radar legacy polar_color=4 migrates cleanly to Phosphor (idx 11)");
        }

        // 5. Oscilloscope, StereoField, Phase: separate 3-Band toggle + 3 custom band colours + 11-choice scatterColor
        {
            auto verifyScatterModule = [&] (ModulePanel& mod, const char* tag)
            {
                std::vector<ParamDef> defs;
                mod.buildParamDefs (defs);
                const auto* bc = findParam (defs, "bandColour");
                const auto* sc = findParam (defs, "scatterColor");
                const auto* lo = findParam (defs, "bandLowColour");
                const auto* mi = findParam (defs, "bandMidColour");
                const auto* hi = findParam (defs, "bandHighColour");
                const auto* cl = findParam (defs, "crossLow");
                const auto* ch = findParam (defs, "crossHigh");

                check (bc != nullptr && bc->kind == ParamDef::Kind::toggle, tag);
                check (sc != nullptr && sc->choices.size() == 11 && ! sc->choices.contains ("3-Band"), tag);
                check (lo != nullptr && lo->kind == ParamDef::Kind::colour, tag);
                check (mi != nullptr && mi->kind == ParamDef::Kind::colour, tag);
                check (hi != nullptr && hi->kind == ParamDef::Kind::colour, tag);
                check (cl != nullptr && ch != nullptr, tag);

                // Default: bandColour OFF -> scatterColor visible, 3-band colours & crossovers hidden
                check (sc != nullptr && (! sc->visibleIf || sc->visibleIf()), tag);
                check (lo != nullptr && lo->visibleIf && ! lo->visibleIf(), tag);
                check (mi != nullptr && mi->visibleIf && ! mi->visibleIf(), tag);
                check (hi != nullptr && hi->visibleIf && ! hi->visibleIf(), tag);
                check (cl != nullptr && cl->visibleIf && ! cl->visibleIf(), tag);

                // Pick Plasma (idx 5) in Colour mode, then toggle 3-Band ON + customize all 3 band colours
                mod.setParamValue ("scatterColor", 6.0);
                mod.setParamValue ("bandColour", 1.0);
                check (sc != nullptr && sc->visibleIf && ! sc->visibleIf(), tag);
                check (lo != nullptr && lo->visibleIf && lo->visibleIf(), tag);
                check (mi != nullptr && mi->visibleIf && mi->visibleIf(), tag);
                check (hi != nullptr && hi->visibleIf && hi->visibleIf(), tag);
                check (cl != nullptr && cl->visibleIf && cl->visibleIf(), tag);

                mod.setParamValue ("bandLowColour",  (double) 0xFF5511u);
                mod.setParamValue ("bandMidColour",  (double) 0x22DD88u);
                mod.setParamValue ("bandHighColour", (double) 0x3399FFu);

                // Toggling 3-Band OFF must preserve Plasma + custom band colours
                mod.setParamValue ("bandColour", 0.0);
                check (juce::roundToInt (mod.getParamValue ("scatterColor")) == 6, tag);
                check (y2k::palette::paramDoubleToRgb24 (mod.getParamValue ("bandLowColour"))  == 0xFF5511u, tag);
                check (y2k::palette::paramDoubleToRgb24 (mod.getParamValue ("bandMidColour"))  == 0x22DD88u, tag);
                check (y2k::palette::paramDoubleToRgb24 (mod.getParamValue ("bandHighColour")) == 0x3399FFu, tag);

                // Roundtrip with bandColour ON
                mod.setParamValue ("bandColour", 1.0);
                const auto saved = mod.saveModuleSpecificState();
                mod.setParamValue ("bandColour", 0.0);
                mod.setParamValue ("scatterColor", 0.0);
                mod.setParamValue ("bandLowColour", (double) 0x111111u);
                mod.restoreModuleSpecificState (saved);
                check (mod.getParamValue ("bandColour") >= 0.5, tag);
                check (juce::roundToInt (mod.getParamValue ("scatterColor")) == 6, tag);
                check (y2k::palette::paramDoubleToRgb24 (mod.getParamValue ("bandLowColour"))  == 0xFF5511u, tag);
                check (y2k::palette::paramDoubleToRgb24 (mod.getParamValue ("bandMidColour"))  == 0x22DD88u, tag);
                check (y2k::palette::paramDoubleToRgb24 (mod.getParamValue ("bandHighColour")) == 0x3399FFu, tag);
            };

            OscilloscopeModule osc (hub);
            osc.setParamValue ("displayMode", 1.0); // X-Y
            {
                std::vector<ParamDef> defs;
                osc.buildParamDefs (defs);
                const auto* wc = findParam (defs, "waveColor");
                check (wc != nullptr && wc->choices.size() == 12, "Oscilloscope exposes 12 waveColor choices");
                check (findParam (defs, "gradientColour") == nullptr,
                       "Oscilloscope legacy gradientColour toggle replaced by Colour mode dropdown");
            }
            verifyScatterModule (osc, "Oscilloscope 3-Band toggle + custom band colours");

            // Legacy migration: old bandColour=true (no scatterPaletteId) & intermediate scatterPaletteId="three_band"
            {
                juce::ValueTree legacyBand ("state");
                legacyBand.setProperty ("bandColour", true, nullptr);
                legacyBand.setProperty ("gradientColour", false, nullptr);
                osc.restoreModuleSpecificState (legacyBand);
                check (osc.getParamValue ("bandColour") >= 0.5, "Oscilloscope legacy bandColour -> bandColour ON");

                juce::ValueTree midThreeBand ("state");
                midThreeBand.setProperty ("scatterPaletteId", "three_band", nullptr);
                osc.restoreModuleSpecificState (midThreeBand);
                check (osc.getParamValue ("bandColour") >= 0.5, "Oscilloscope intermediate three_band -> bandColour ON");
            }

            StereoFieldModule sf (hub);
            verifyScatterModule (sf, "StereoField 3-Band toggle + custom band colours");
            {
                juce::ValueTree legacySolid ("state");
                legacySolid.setProperty ("bandColour", false, nullptr);
                legacySolid.setProperty ("gradientColour", false, nullptr);
                sf.restoreModuleSpecificState (legacySolid);
                check (sf.getParamValue ("bandColour") < 0.5, "StereoField legacy solid -> bandColour OFF");
                check (juce::roundToInt (sf.getParamValue ("scatterColor")) == 0, "StereoField legacy solid -> Theme");
            }

            // Exercise ModuleControlDrawer layout + inline colour picker open/close on StereoField
            {
                sf.setParamValue ("bandColour", 1.0);
                ModuleControlDrawer drawer (sf);
                check (drawer.getTabName (1) == "Style", "StereoField colours share the Style page");
                drawer.selectTab (1);
                const int prefW = drawer.getPreferredOuterWidth();
                const int collapsedH = drawer.getPreferredTotalHeight (prefW);
                drawer.setBounds (0, 0, prefW, collapsedH);
                check (drawer.openColourEditorForParam ("bandLowColour"),
                       "ModuleControlDrawer must open inline colour editor for visible colour param");
                check (drawer.isColourEditorOpen(), "Inline colour editor state must be open");
                const int expandedH = drawer.getPreferredTotalHeight (prefW);
                check (expandedH > collapsedH + 100,
                       "Expanding inline colour editor must grow drawer preferred height");
                drawer.setBounds (0, 0, prefW, expandedH);
                drawer.closeColourEditor();
                check (! drawer.isColourEditorOpen(), "Closing inline colour editor must clear active state");
                check (drawer.getPreferredTotalHeight (prefW) == collapsedH,
                       "Closing inline colour editor must restore collapsed drawer height");
                check (drawer.openColourEditorForParam ("bandLowColour"), "Reopen picker before undo");
                const int colourPage = drawer.getActiveTabIndex();
                drawer.revealParam ("showRings");
                check (drawer.getActiveTabIndex() != colourPage && ! drawer.isColourEditorOpen()
                       && drawer.getHighlightedParamId() == "showRings",
                       "Undo across tabs must dismiss the old colour picker before handling Escape");
            }

            PhaseModule ph (hub);
            ph.setParamValue ("gonioStyle", 1.0); // Trace mode (Bug B5!)
            verifyScatterModule (ph, "Phase Trace 3-Band toggle + custom band colours (Bug B5)");
        }

        // 6. StereoMap, VuMeter, Loudness, Dynamics
        {
            StereoMapModule sm (hub);
            checkPlotDrawerControls (sm);
            std::vector<ParamDef> defs;
            sm.buildParamDefs (defs);
            const auto* smC = findParam (defs, "colorMode");
            check (smC != nullptr && smC->choices.size() == 12, "StereoMap exposes 12 colorMode choices");
            sm.setParamValue ("colorMode", 1.0); // Dual Accent
            const auto smSaved = sm.saveModuleSpecificState();
            StereoMapModule sm2 (hub);
            sm2.restoreModuleSpecificState (smSaved);
            check (juce::roundToInt (sm2.getParamValue ("colorMode")) == 1, "StereoMap roundtrip Dual Accent");

            VuMeterModule vu (hub);
            defs.clear();
            vu.buildParamDefs (defs);
            const auto* vuC = findParam (defs, "colorMap");
            check (vuC != nullptr && vuC->choices.size() == 13, "VuMeter exposes 13 colorMap choices");
            vu.setParamValue ("colorMap", 1.0); // Dual Accent
            check (vu.getColorMap() == VuMeterModule::ColorMap::dualAccent, "VuMeter UI index 1 maps to dualAccent");
            const auto vuSaved = vu.saveModuleSpecificState();
            VuMeterModule vu2 (hub);
            vu2.restoreModuleSpecificState (vuSaved);
            check (vu2.getColorMap() == VuMeterModule::ColorMap::dualAccent, "VuMeter roundtrip Dual Accent");
            juce::ValueTree vuLegacy ("state");
            vuLegacy.setProperty ("colorMap", 4, nullptr); // legacy Ice
            vu2.restoreModuleSpecificState (vuLegacy);
            check (vu2.getColorMap() == VuMeterModule::ColorMap::ice, "VuMeter legacy colorMap=4 migrates to Ice");

            LoudnessModule ld (hub);
            defs.clear();
            ld.buildParamDefs (defs);
            const auto* ldC = findParam (defs, "colorMode");
            check (ldC != nullptr && ldC->choices.size() == 12, "Loudness exposes 12 colorMode choices");
            ld.setParamValue ("colorMode", 11.0); // Studio
            const auto ldSaved = ld.saveModuleSpecificState();
            LoudnessModule ld2 (hub);
            ld2.restoreModuleSpecificState (ldSaved);
            check (juce::roundToInt (ld2.getParamValue ("colorMode")) == 11, "Loudness roundtrip Studio");

            DynamicsModule dyn (hub);
            defs.clear();
            dyn.buildParamDefs (defs);
            const auto* dynC = findParam (defs, "colorMode");
            check (dynC != nullptr && dynC->choices.size() == 12, "Dynamics exposes 12 colorMode choices");
            dyn.setParamValue ("colorMode", 1.0); // Dual Accent
            const auto dynSaved = dyn.saveModuleSpecificState();
            DynamicsModule dyn2 (hub);
            dyn2.restoreModuleSpecificState (dynSaved);
            check (juce::roundToInt (dyn2.getParamValue ("colorMode")) == 1, "Dynamics roundtrip Dual Accent");
        }
    }
    void testPerModuleFftRulesAndSharedDeduplication()
    {
        std::printf ("  [Per-Module FFT Rules, Shared Cache Deduplication & Performance]\n");
        AnalyserHub hub;
        hub.prepare (48000.0, 256);

        // 1. Verify all 6 FFT modules expose tailored FFT options, roundtrip persistence, and default to Multi-Res (0)
        {
            std::vector<ParamDef> defs;

            // SpectrumModule (6 tailored modes)
            SpectrumModule sp (hub);
            sp.buildParamDefs (defs);
            const auto* spFft = findParam (defs, "fftMode");
            check (spFft != nullptr && spFft->choices.size() == 6, "Spectrum exposes 6 tailored fftMode choices");
            check (juce::roundToInt (sp.getParamValue ("fftMode")) == 0, "Spectrum defaults to Multi-Res (0)");
            sp.setParamValue ("fftMode", 5.0); // Sub-Bass 16K
            SpectrumModule sp2 (hub);
            sp2.restoreModuleSpecificState (sp.saveModuleSpecificState());
            check (juce::roundToInt (sp2.getParamValue ("fftMode")) == 5, "Spectrum roundtrips Sub-Bass 16K");

            // SpectrogramModule (6 tailored modes, Follow FFT removed)
            defs.clear();
            SpectrogramModule sg (hub);
            sg.buildParamDefs (defs);
            const auto* sgFft = findParam (defs, "resolution");
            check (sgFft != nullptr && sgFft->choices.size() == 6, "Spectrogram exposes 6 tailored FFT choices");
            check (sgFft != nullptr && ! sgFft->choices.contains ("Follow FFT"), "Spectrogram removed global Follow FFT choice");
            sg.setParamValue ("resolution", 4.0); // Harmonic 4K
            SpectrogramModule sg2 (hub);
            sg2.restoreModuleSpecificState (sg.saveModuleSpecificState());
            check (juce::roundToInt (sg2.getParamValue ("resolution")) == 4, "Spectrogram roundtrips Harmonic 4K");

            // Spectrogram3DModule (4 tailored FFT modes + 6 3D visual styles defaulting to Floating Silk + 360-deg interactive orbit camera)
            defs.clear();
            Spectrogram3DModule s3d (hub);
            checkPlotDrawerControls (s3d);
            s3d.setBounds (0, 0, 384, 256);
            s3d.buildParamDefs (defs);
            const auto* s3dFft   = findParam (defs, "fftMode");
            const auto* s3dStyle = findParam (defs, "renderStyle");
            const auto* s3dCam   = findParam (defs, "cameraPreset");
            const auto* s3dOrder = findParam (defs, "freqOrder");
            check (s3dOrder && s3dOrder->choices.size() == 2 && s3d.getParamValue ("freqOrder") == 0,
                   "Spectrogram3D exposes two frequency orders, initially low to high");
            check (s3dFft != nullptr && s3dFft->choices.size() == 4, "Spectrogram3D exposes 4 FFT terrain choices");
            check (s3dStyle != nullptr && s3dStyle->choices.size() == 6, "Spectrogram3D exposes 6 3D style modes including Floating Silk");
            check (s3dCam != nullptr && s3dCam->choices.size() == 6, "Spectrogram3D exposes 6 camera view presets");
            check (s3d.getStyleMode() == Spectrogram3DModule::StyleMode::floatingSilk
                   && juce::roundToInt (s3d.getParamValue ("renderStyle")) == 1,
                   "Newly constructed Spectrogram3DModule defaults to Floating Silk (renderStyle == 1)");
            check (juce::roundToInt (s3d.getParamValue ("cameraPreset")) == 5,
                   "Newly constructed Spectrogram3DModule defaults cameraPreset to Auto Orbit (5)");

            // Auto Orbit + Mouse Drag continuation:
            //   Dragging the camera while in Auto Orbit must NOT lock/cancel Auto Orbit,
            //   must have 0-degree snap on mouseDown and mouseUp, and must continue auto-orbiting after release!
            {
                Spectrogram3DModule s3dOrbit (hub);
                s3dOrbit.setBounds (0, 0, 384, 256);
                check (s3dOrbit.getCameraPreset() == Spectrogram3DModule::CameraPreset::autoOrbit,
                       "AutoOrbit drag test starts in CameraPreset::autoOrbit");

                // Advance orbit phase to a non-zero offset first so sin(orbitPhase_) & cos(orbitPhase_*0.72) != 0
                s3dOrbit.stepCameraAnimationForTest (1.1f);
                const float yawPreDown   = s3dOrbit.getEffectiveYawDeg();
                const float pitchPreDown = s3dOrbit.getEffectivePitchDeg();

                const auto startPt = s3dOrbit.getToyCanvasBounds().getCentre().toFloat();
                const auto dragPt  = startPt + juce::Point<float> (50.0f, 20.0f);
                auto ms = juce::Desktop::getInstance().getMainMouseSource();
                const auto downTime = juce::Time::getCurrentTime();

                juce::MouseEvent evDown (ms, startPt,
                                         juce::ModifierKeys (juce::ModifierKeys::leftButtonModifier),
                                         0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
                                         &s3dOrbit, &s3dOrbit, downTime,
                                         startPt, downTime, 1, false);
                s3dOrbit.mouseDown (evDown);
                check (s3dOrbit.isCameraDragging()
                       && s3dOrbit.getCameraPreset() == Spectrogram3DModule::CameraPreset::autoOrbit
                       && std::fabs (s3dOrbit.getEffectiveYawDeg() - yawPreDown) < 1.0e-3f
                       && std::fabs (s3dOrbit.getEffectivePitchDeg() - pitchPreDown) < 1.0e-3f,
                       "Spectrogram3D mouseDown in Auto Orbit preserves autoOrbit preset with zero visual angle snap");

                juce::MouseEvent evDrag (ms, dragPt,
                                         juce::ModifierKeys (juce::ModifierKeys::leftButtonModifier),
                                         0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
                                         &s3dOrbit, &s3dOrbit, downTime,
                                         startPt, downTime, 1, true);
                s3dOrbit.mouseDrag (evDrag);
                const float yawAtDragEnd   = s3dOrbit.getEffectiveYawDeg();
                const float pitchAtDragEnd = s3dOrbit.getEffectivePitchDeg();
                check (std::fabs (yawAtDragEnd - yawPreDown) > 10.0f
                       && std::fabs (pitchAtDragEnd - pitchPreDown) > 3.0f
                       && s3dOrbit.getCameraPreset() == Spectrogram3DModule::CameraPreset::autoOrbit,
                       "Spectrogram3D mouseDrag rotates camera smoothly while keeping CameraPreset::autoOrbit");

                juce::MouseEvent evUp (ms, dragPt,
                                       juce::ModifierKeys (),
                                       0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
                                       &s3dOrbit, &s3dOrbit, downTime,
                                       startPt, downTime, 1, true);
                s3dOrbit.mouseUp (evUp);
                check (! s3dOrbit.isCameraDragging()
                       && s3dOrbit.getCameraPreset() == Spectrogram3DModule::CameraPreset::autoOrbit
                       && juce::roundToInt (s3dOrbit.getParamValue ("cameraPreset")) == 5
                       && std::fabs (s3dOrbit.getEffectiveYawDeg() - yawAtDragEnd) < 1.0e-3f
                       && std::fabs (s3dOrbit.getEffectivePitchDeg() - pitchAtDragEnd) < 1.0e-3f,
                       "Spectrogram3D mouseUp preserves Auto Orbit (5) with zero release snap");

                // Let throw inertia damp out, then sample across an orbit cycle to verify continuous +/-34 deg auto-orbit!
                for (int step = 0; step < 30; ++step)
                    s3dOrbit.stepCameraAnimationForTest (0.05f);
                float minOrbitYaw =  999.0f;
                float maxOrbitYaw = -999.0f;
                for (int step = 0; step < 80; ++step)
                {
                    s3dOrbit.stepCameraAnimationForTest (0.10f);
                    const float y = s3dOrbit.getEffectiveYawDeg();
                    minOrbitYaw = juce::jmin (minOrbitYaw, y);
                    maxOrbitYaw = juce::jmax (maxOrbitYaw, y);
                }
                check ((maxOrbitYaw - minOrbitYaw) > 40.0f
                       && s3dOrbit.getCameraPreset() == Spectrogram3DModule::CameraPreset::autoOrbit,
                       "Spectrogram3D continues automatic camera orbiting after user mouse drag");
            }

            // Legacy ValueTree without "renderStyle" property must also default to Floating Silk (1)
            {
                Spectrogram3DModule s3dLegacy (hub);
                s3dLegacy.setParamValue ("renderStyle", 0.0); // mutate away from default first
                s3dLegacy.setParamValue ("freqOrder", 1);
                juce::ValueTree legacyTree ("state");
                legacyTree.setProperty ("fftMode", 2, nullptr);
                s3dLegacy.restoreModuleSpecificState (legacyTree);
                check (s3dLegacy.getParamValue ("freqOrder") == 0, "Legacy Spectrogram3D resets frequency order");
                check (s3dLegacy.getStyleMode() == Spectrogram3DModule::StyleMode::floatingSilk
                       && juce::roundToInt (s3dLegacy.getParamValue ("renderStyle")) == 1,
                       "Legacy Spectrogram3D ValueTree without renderStyle defaults to Floating Silk");
            }

            // Explicit renderStyle values 0..5 must roundtrip accurately
            for (int styleIdx = 0; styleIdx <= 5; ++styleIdx)
            {
                Spectrogram3DModule src (hub);
                src.setParamValue ("renderStyle", (double) styleIdx);
                check ((int) src.getStyleMode() == styleIdx, "Spectrogram3D setParamValue sets exact StyleMode 0..5");
                Spectrogram3DModule dst (hub);
                dst.restoreModuleSpecificState (src.saveModuleSpecificState());
                check ((int) dst.getStyleMode() == styleIdx
                       && juce::roundToInt (dst.getParamValue ("renderStyle")) == styleIdx,
                       "Spectrogram3D explicit renderStyle 0..5 roundtrips accurately");
            }

            s3d.setParamValue ("fftMode", 3.0);     // Peaks 8K
            s3d.setParamValue ("renderStyle", 1.0); // Floating Silk
            s3d.setParamValue ("silkFlow", 70.0);
            s3d.setCameraAngles (42.5f, 19.0f, 1.35f);
            s3d.setParamValue ("freqOrder", 1);
            Spectrogram3DModule s3d2 (hub);
            s3d2.restoreModuleSpecificState (s3d.saveModuleSpecificState());
            check (s3d2.getParamValue ("freqOrder") == 1, "Spectrogram3D roundtrips high to low");
            check (juce::roundToInt (s3d2.getParamValue ("fftMode")) == 3, "Spectrogram3D roundtrips Peaks 8K");
            check (s3d2.getStyleMode() == Spectrogram3DModule::StyleMode::floatingSilk, "Spectrogram3D roundtrips Floating Silk style");
            check (std::fabs (s3d2.getCameraYawDeg() - 42.5f) < 0.05f
                   && std::fabs (s3d2.getCameraPitchDeg() - 19.0f) < 0.05f
                   && std::fabs (s3d2.getCameraZoom() - 1.35f) < 0.05f,
                   "Spectrogram3D roundtrips custom 3D orbit camera yaw, pitch, and zoom");

            // StereoMapModule (4 tailored modes)
            defs.clear();
            StereoMapModule sm (hub);
            sm.buildParamDefs (defs);
            const auto* smFft = findParam (defs, "fftMode");
            check (smFft != nullptr && smFft->choices.size() == 4, "StereoMap exposes 4 matched-stereo FFT choices");
            sm.setParamValue ("fftMode", 3.0); // Sub-Mono 8K
            StereoMapModule sm2 (hub);
            sm2.restoreModuleSpecificState (sm.saveModuleSpecificState());
            check (juce::roundToInt (sm2.getParamValue ("fftMode")) == 3, "StereoMap roundtrips Sub-Mono 8K");

            // VisualStageModule / Polar Radar (4 tailored modes)
            defs.clear();
            VisualStageModule vs (hub);
            vs.buildParamDefs (defs);
            const auto* vsFft = findParam (defs, "polar_fft");
            check (vsFft != nullptr && vsFft->choices.size() == 4, "Polar Radar exposes 4 FFT response choices");
            vs.setParamValue ("polar_fft", 1.0); // Beat 512
            VisualStageModule vs2 (hub);
            vs2.restoreModuleSpecificState (vs.saveModuleSpecificState());
            check (juce::roundToInt (vs2.getParamValue ("polar_fft")) == 1, "Polar Radar roundtrips Beat 512");

            // HarmonicRollModule (4 tailored modes)
            defs.clear();
            HarmonicRollModule hr (hub);
            hr.buildParamDefs (defs);
            const auto* hrFft = findParam (defs, "fftWindow");
            check (hrFft != nullptr && hrFft->choices.size() == 4, "HarmonicRoll exposes 4 FFT window choices");
            check (juce::roundToInt (hr.getParamValue ("fftWindow")) == 0, "HarmonicRoll defaults to Multi-Res (0)");
            hr.setParamValue ("fftWindow", 1.0); // Fast 4K
            HarmonicRollModule hr2 (hub);
            hr2.restoreModuleSpecificState (hr.saveModuleSpecificState());
            check (juce::roundToInt (hr2.getParamValue ("fftWindow")) == 1, "HarmonicRoll roundtrips Fast 4K");
            checkDrawerGesture (vs, "polar_speed");
            checkDrawerGesture (hr, "sensitivity");
        }

        // 2. Audio-thread zero-FFT proof & pushStereo speed benchmark
        hub.retain (AnalyserHub::Kind::Spectrum);
        constexpr double sr = 48000.0;
        constexpr int kTotalSamples = 32768;
        constexpr int kBlock = 256;
        std::vector<float> sigL (kTotalSamples), sigR (kTotalSamples);
        constexpr double twoPi = 6.28318530717958647692;
        for (int n = 0; n < kTotalSamples; ++n)
        {
            const double t = (double) n / sr;
            const float bass  = 0.45f * (float) std::sin (twoPi * 60.0   * t); // Center sub-bass
            const float mid   = 0.35f * (float) std::sin (twoPi * 440.0  * t); // Center A4
            const float leftP = 0.30f * (float) std::sin (twoPi * 3520.0 * t); // Hard-left A7
            const float anti  = 0.25f * (float) std::sin (twoPi * 7040.0 * t); // Anti-phase L=-R (100% mono cancel!)
            sigL[(size_t) n] = bass + mid + leftP + anti;
            sigR[(size_t) n] = bass + mid - anti;
        }

        const auto execBeforePush = hub.getSharedFftExecutionCount();
        const double pushT0 = juce::Time::getMillisecondCounterHiRes();
        for (int pos = 0; pos < kTotalSamples; pos += kBlock)
            hub.pushStereo (sigL.data() + pos, sigR.data() + pos, kBlock);
        const double pushElapsedUs = (juce::Time::getMillisecondCounterHiRes() - pushT0) * 1000.0;
        const double avgBlockUs = pushElapsedUs / (double) (kTotalSamples / kBlock);

        check (hub.getSharedFftExecutionCount() == execBeforePush,
               "Audio-thread pushStereo executes ZERO FFTs (100% offloaded to shared UI SpectrumBank)");
        std::printf ("    Audio pushStereo avg (256-sample block): %.2f us (0 FFTs on audio thread)\n", avgBlockUs);

        // 3. Mathematical accuracy of Multi-Res Semi/Raw points, Reassigned Peaks, and Stereo Phase Cancel
        {
            juce::Array<float> mrMidMags, mrSideMags, mrFreqs;
            hub.copyMultiResSpectrumPoints (mrMidMags,  mrFreqs, AnalyserHub::SpectrumSource::mid,  20.0f, 20000.0f, false);
            hub.copyMultiResSpectrumPoints (mrSideMags, mrFreqs, AnalyserHub::SpectrumSource::side, 20.0f, 20000.0f, false);
            check (mrFreqs.size() > 200 && mrFreqs.size() == mrMidMags.size(),
                   "copyMultiResSpectrumPoints produces stitched native frequency points");

            bool strictlyIncreasing = true;
            float midNear7040 = 0.0f, sideNear7040 = 0.0f;
            for (int i = 0; i < mrFreqs.size(); ++i)
            {
                if (i > 0 && mrFreqs[i] <= mrFreqs[i - 1])
                    strictlyIncreasing = false;
                if (std::fabs (mrFreqs[i] - 7040.0f) < 120.0f)
                {
                    midNear7040  = juce::jmax (midNear7040,  mrMidMags[i]);
                    sideNear7040 = juce::jmax (sideNear7040, mrSideMags[i]);
                }
            }
            check (strictlyIncreasing, "copyMultiResSpectrumPoints frequencies are strictly monotonic");
            // Note: Hann-matched Classic calibration scales full-scale sine A to 0.5*A (0.5 * 0.25 = 0.125)
            check (sideNear7040 > 0.11f && sideNear7040 < 0.14f && midNear7040 < 1.0e-4f,
                   "Multi-Res stereo phase match: 7040 Hz anti-phase cancels cleanly in Mid while preserved in Side");

            std::vector<AnalyserHub::ReassignedPeak> peaks;
            hub.getSpectrumReassignedPeaks (peaks, 20.0f, 20000.0f, 16, AnalyserHub::FftSpec::multiRes());
            bool hit60 = false, hit440 = false, hit3520 = false;
            for (const auto& pk : peaks)
            {
                if (std::fabs (pk.freqHz - 60.0)   < 0.5) hit60   = true;
                if (std::fabs (pk.freqHz - 440.0)  < 0.5) hit440  = true;
                if (std::fabs (pk.freqHz - 3520.0) < 1.0) hit3520 = true;
            }
            check (hit60 && hit440 && hit3520,
                   "Multi-Res getSpectrumReassignedPeaks resolves 60 Hz, 440 Hz, and 3520 Hz simultaneously within <1 Hz");
        }

        // 4. Shared FFT Deduplication Proof & 6-Module Simultaneous Benchmark
        //    Push one fresh block so a new epoch starts, then query ALL 5 Spectrum consumers in the same epoch:
        //      - StereoMap (BlendedLR + Blended Mid in Multi-Res)
        //      - Polar Radar (BlendedLR in Multi-Res)
        //      - Spectrum (Multi-Res Semi points Mid+Side + ReassignedPeaks)
        //      - Spectrogram3D (Blended Mid in Multi-Res)
        //      - Spectrogram (getSharedRawMidFft 8192)
        hub.pushStereo (sigL.data(), sigR.data(), kBlock);
        const auto execStart = hub.getSharedFftExecutionCount();

        juce::Array<float> tmpA, tmpB, tmpF;
        std::vector<AnalyserHub::ReassignedPeak> tmpPeaks;
        std::vector<float> shRe, shIm;

        // Consumer 1: StereoMap (Multi-Res L+R + Mid) -> computes 5 orders x 2 stereo channels = 10 FFTs
        hub.getSpectrumMagnitudesBlendedLR (tmpA, tmpB, 256, 20.0f, 20000.0f, false, y2k::fscale::Scale::log, AnalyserHub::FftSpec::multiRes());
        hub.getSpectrumMagnitudesBlended   (tmpA,       256, 20.0f, 20000.0f, false, y2k::fscale::Scale::log, AnalyserHub::FftSpec::multiRes());
        const auto execAfterConsumer1 = hub.getSharedFftExecutionCount() - execStart;

        // Consumers 2..5 in the same audio epoch -> MUST add ZERO extra FFTs (100% cache hit!)
        hub.getSpectrumMagnitudesBlendedLR (tmpA, tmpB, 64,  28.0f, 18000.0f, false, y2k::fscale::Scale::log, AnalyserHub::FftSpec::multiRes());
        hub.copyMultiResSpectrumPoints     (tmpA, tmpF, AnalyserHub::SpectrumSource::mid,  20.0f, 20000.0f, false);
        hub.copyMultiResSpectrumPoints     (tmpB, tmpF, AnalyserHub::SpectrumSource::side, 20.0f, 20000.0f, false);
        hub.getSpectrumReassignedPeaks     (tmpPeaks, 20.0f, 20000.0f, 28, AnalyserHub::FftSpec::multiRes());
        hub.getSpectrumMagnitudesBlended   (tmpA, 128, 20.0f, 20000.0f, false, y2k::fscale::Scale::log, AnalyserHub::FftSpec::multiRes());
        hub.getSharedRawMidFft             (8192, shRe, shIm);

        const auto execTotalAll5Modules = hub.getSharedFftExecutionCount() - execStart;
        check (execAfterConsumer1 == 10 && execTotalAll5Modules == 10,
               "100% FFT deduplication: 5 simultaneous Multi-Res modules execute 10 total FFTs (0 duplicate FFTs across modules 2..5!)");

        // 120-frame continuous 60 FPS benchmark with new audio every frame across all 5 Multi-Res consumers
        const double benchT0 = juce::Time::getMillisecondCounterHiRes();
        constexpr int kBenchFrames = 120;
        for (int f = 0; f < kBenchFrames; ++f)
        {
            const int off = (f * 512) % (kTotalSamples - 1024);
            hub.pushStereo (sigL.data() + off, sigR.data() + off, 512);
            hub.dispatchFrameNow ((double) f / 60.0);

            hub.getSpectrumMagnitudesBlendedLR (tmpA, tmpB, 256, 20.0f, 20000.0f, false, y2k::fscale::Scale::log, AnalyserHub::FftSpec::multiRes());
            hub.getSpectrumMagnitudesBlended   (tmpA,       256, 20.0f, 20000.0f, false, y2k::fscale::Scale::log, AnalyserHub::FftSpec::multiRes());
            hub.getSpectrumMagnitudesBlendedLR (tmpA, tmpB, 64,  28.0f, 18000.0f, false, y2k::fscale::Scale::log, AnalyserHub::FftSpec::multiRes());
            hub.copyMultiResSpectrumPoints     (tmpA, tmpF, AnalyserHub::SpectrumSource::mid,  20.0f, 20000.0f, false);
            hub.copyMultiResSpectrumPoints     (tmpB, tmpF, AnalyserHub::SpectrumSource::side, 20.0f, 20000.0f, false);
            hub.getSpectrumReassignedPeaks     (tmpPeaks, 20.0f, 20000.0f, 28, AnalyserHub::FftSpec::multiRes());
            hub.getSpectrumMagnitudesBlended   (tmpA, 128, 20.0f, 20000.0f, false, y2k::fscale::Scale::log, AnalyserHub::FftSpec::multiRes());
            hub.getSharedRawMidFft             (8192, shRe, shIm);
        }
        const double avgFrameMs = (juce::Time::getMillisecondCounterHiRes() - benchT0) / (double) kBenchFrames;
        std::printf ("    Shared 5-Module Multi-Res DSP frame avg (60 FPS): %.3f ms/frame (%.1f%% of 16.67ms frame budget)\n",
                     avgFrameMs, (avgFrameMs / 16.6667) * 100.0);
        check (avgFrameMs < 3.0, "5 simultaneous Multi-Res modules stay well under 3.0 ms/frame budget");

        // 5. HarmonicPitchEngine all 4 FftWindowMode presets detect A2 + E3 + A3 + C#4 chord cleanly
        {
            y2k::harmonic::HarmonicPitchEngine hEng;
            hEng.prepare (48000.0);
            std::vector<float> chord (16384, 0.0f);
            const float chordFreqs[] = { 110.0f, 164.81f, 220.0f, 277.18f, 440.0f, 554.37f };
            for (int n = 0; n < 16384; ++n)
            {
                const double t = (double) n / 48000.0;
                float s = 0.0f;
                for (float cf : chordFreqs)
                    s += 0.15f * (float) std::sin (twoPi * (double) cf * t);
                chord[(size_t) n] = s;
            }
            hEng.pushMono (chord.data(), (int) chord.size());

            const y2k::harmonic::FftWindowMode hModes[] = {
                y2k::harmonic::FftWindowMode::multiRes,
                y2k::harmonic::FftWindowMode::fast4k,
                y2k::harmonic::FftWindowMode::balanced8k,
                y2k::harmonic::FftWindowMode::deep16k
            };
            for (auto hm : hModes)
            {
                y2k::harmonic::AnalysisConfig cfg;
                cfg.fftWindow = hm;
                const auto res = hEng.analyse (cfg);
                check (! res.activeNotes.empty() && res.pitchValid,
                       "HarmonicPitchEngine detects polyphonic notes in all 4 FftWindowMode presets");
            }
        }

        // 6. Pixel Classic and Windows share the original 3D canvas.
        // Exercise every distinct stage on both dark and light themes.
        {
            const auto prevSkin  = PinkXP::getCurrentSkin();
            const auto prevTheme = PinkXP::getCurrentThemeId();
            std::vector<PinkXP::SkinId> allSkins;
            for (const auto& family : PinkXP::getAllSkins())
                if (family.id != PinkXP::SkinId::pixelClassic) allSkins.push_back (family.id);
            check (allSkins.size() == 15, "all 15 distinct 3D stages registered");
            const PinkXP::ThemeId testThemes[2] = {
                PinkXP::ThemeId::blackPink,
                PinkXP::ThemeId::bubblegum
            };

            Spectrogram3DModule s3dCraft (hub);
            s3dCraft.setBounds (0, 0, 260, 180);
            s3dCraft.setParamValue ("showLabels", 0.0); // hash pure 3D stage geometry without font changes

            // Sample the interior, excluding title controls and frame edges.
            // The legacy paint path consumes the same vertex stream as GL.
            const auto interiorHash = [] (juce::Component& component)
            {
                juce::Image img (juce::Image::ARGB, 260, 180, true, juce::SoftwareImageType());
                {
                    juce::Graphics g (img);
                    component.paintEntireComponent (g, false);
                }
                juce::uint64 h = 14695981039346656037ull;
                for (int y = 34; y < 164; y += 2)
                    for (int x = 20; x < 240; x += 2)
                    {
                        h ^= (juce::uint64) img.getPixelAt (x, y).getARGB();
                        h *= 1099511628211ull;
                    }
                return h;
            };

            for (auto tid : testThemes)
            {
                PinkXP::applyTheme (tid);
                std::vector<juce::uint64> hashes (allSkins.size());
                for (size_t si = 0; si < allSkins.size(); ++si)
                {
                    PinkXP::applySkin (allSkins[si]);
                    hashes[si] = interiorHash (s3dCraft);
                }

                bool allDistinct = true;
                for (size_t a = 0; a < allSkins.size(); ++a)
                    for (size_t b = a + 1; b < allSkins.size(); ++b)
                        if (hashes[a] == hashes[b])
                        {
                            std::fprintf (stderr, "Duplicate 3D skins %d and %d, theme %d\n",
                                          (int) allSkins[a], (int) allSkins[b], (int) tid);
                            allDistinct = false;
                        }

                check (allDistinct,
                       "Spectrogram3D renders distinct orthogonal stage signatures");
            }

            // Reuse one instance per module to exercise the reticle cache on
            // device changes. Hold the palette and input constant.
            auto checkDeviceCraft = [&] (juce::Component& component, const char* name, int mode)
            {
                std::vector<juce::uint64> hashes;
                for (auto skin : allSkins)
                {
                    if (! PinkXP::isMillenniumSkin (skin)) continue;
                    PinkXP::applySkin (skin);
                    const auto h = interiorHash (component);
                    if (std::find (hashes.begin(), hashes.end(), h) != hashes.end())
                        std::fprintf (stderr, "Duplicate %s rendering for skin %d, mode %d\n", name, (int) skin, mode);
                    else
                        hashes.push_back (h);
                }
                check (hashes.size() == 9, "Lab module renders nine distinct device interiors");
            };
            HarmonicRollModule roll (hub);
            roll.setBounds (0, 0, 260, 180);
            roll.setParamValue ("itemWheel", 1.0);
            roll.setParamValue ("itemRoll", 0.0);
            roll.setParamValue ("itemTuner", 0.0);
            roll.setParamValue ("showGrid", 1.0);
            checkDeviceCraft (roll, "HarmonicRoll", 0);
            VisualStageModule stage (hub);
            stage.setBounds (0, 0, 260, 180);
            stage.setParamValue ("polar_reticle", 1.0);
            for (int mode = 0; mode < 8; ++mode)
            {
                stage.setParamValue ("polar_mode", (double) mode);
                checkDeviceCraft (stage, "VisualStage", mode);
            }

            PinkXP::applySkin (prevSkin);
            PinkXP::applyTheme (prevTheme);
        }

        hub.release (AnalyserHub::Kind::Spectrum);
    }

    void testSpectrogramContourAndLegacyParity()
    {
        std::printf ("  [Spectrogram Contour Options, Legacy Bit-Exact Parity & Preview Render]\n");
        const auto prevSkin     = PinkXP::getCurrentSkin();
        const auto prevTheme    = PinkXP::getCurrentThemeId();
        const auto prevBackdrop = PinkXP::getBackdropMode();
        PinkXP::applySkin (PinkXP::SkinId::pinkXP);
        PinkXP::applyTheme (PinkXP::ThemeId::blackPink);
        PinkXP::applyBackdropMode (PinkXP::BackdropMode::normal);

        AnalyserHub hubA, hubB;
        constexpr double sr = 48000.0;
        constexpr int kBlock = 512;
        hubA.prepare (sr, kBlock);
        hubB.prepare (sr, kBlock);

        // 1. Default opt-in invariant & conditional param visibility
        {
            SpectrogramModule sgDef (hubA);
            checkPlotDrawerControls (sgDef);
            check (sgDef.getContourMode() == SpectrogramModule::ContourMode::Off
                   && sgDef.getContourLevels() == 3
                   && sgDef.getChannelView() == SpectrogramModule::ChannelView::Mono
                   && std::fabs (sgDef.getTimeWarp()) < 1.0e-4f
                   && ! sgDef.isShowBeatGrid()
                   && ! hubA.isActive (AnalyserHub::Kind::MusicAnalysis),
                   "Spectrogram defaults all 5 new Contour options to OFF/Mono with zero MusicAnalysis overhead");

            std::vector<ParamDef> defs;
            sgDef.buildFullParamDefs (defs);
            const auto* pStyle  = findParam (defs, "displayStyle");
            const auto* pMode   = findParam (defs, "contourMode");
            const auto* pLevels = findParam (defs, "contourLevels");
            const auto* pChan   = findParam (defs, "channelView");
            const auto* pWarp   = findParam (defs, "timeWarp");
            const auto* pBeat   = findParam (defs, "beatGrid");
            const auto* pOrder  = findParam (defs, "freqOrder");
            check (pOrder && pOrder->group == "Axis" && pOrder->choices.size() == 2
                   && sgDef.getFullParamValue ("freqOrder") == 0,
                   "Spectrogram offers two frequency orders and defaults to low-to-high");
            check (pMode != nullptr && pMode->group == "Contour" && pMode->choices.size() == 8
                   && ! pMode->choices.contains ("Theme exclusive")
                   && pStyle != nullptr && pStyle->group == "Colour" && pStyle->choices.size() == 2
                   && pStyle->choices[1] == "Theme exclusive"
                   && pLevels != nullptr && pLevels->group == "Contour" && (bool) pLevels->visibleIf
                   && pChan != nullptr && pChan->group == "Contour" && pChan->choices.size() == 3
                   && pWarp != nullptr && pWarp->group == "Contour"
                   && pBeat != nullptr && pBeat->group == "Contour",
                   "Spectrogram preserves the five original Contour parameter definitions");
            check (! pLevels->visibleIf(), "contourLevels slider is hidden when contourMode == Off");
            sgDef.setFullParamValue ("displayStyle", 1);
            check (sgDef.isThemeExclusive() && ! pLevels->visibleIf() && sgDef.getFullParamValue ("contourMode") == 0,
                   "Theme exclusive does not enable the contour DSP or expose its levels");
            for (int mode = 0; mode < 8; ++mode)
            {
                sgDef.setFullParamValue ("contourMode", mode);
                SpectrogramModule restored (hubB);
                restored.restorePersistentState (sgDef.savePersistentState());
                check (restored.getFullParamValue ("contourMode") == mode && restored.isThemeExclusive(),
                       "Every contour independently round-trips with the theme style");
                restored.setFullParamValue ("displayStyle", 0);
                check (! restored.isThemeExclusive() && restored.getFullParamValue ("contourMode") == mode,
                       "Switching to Standard restores the same contour option");
            }
            sgDef.setFullParamValue ("displayStyle", 0);
            sgDef.setParamValue ("contourMode", 1.0);
            check (pLevels->visibleIf(), "contourLevels slider becomes visible when contourMode != Off");

            // Beat markers dynamic MusicAnalysis subscription lifecycle
            sgDef.setParamValue ("beatGrid", 1.0);
            check (sgDef.isShowBeatGrid() && hubA.isActive (AnalyserHub::Kind::MusicAnalysis),
                   "Enabling beatGrid retains AnalyserHub::Kind::MusicAnalysis");
            sgDef.setParamValue ("beatGrid", 0.0);
            check (! sgDef.isShowBeatGrid() && ! hubA.isActive (AnalyserHub::Kind::MusicAnalysis),
                   "Disabling beatGrid releases AnalyserHub::Kind::MusicAnalysis cleanly");
        }

        // 2. Roundtrip persistence for all 5 new parameters
        {
            SpectrogramModule src (hubA);
            src.setParamValue ("contourMode",   2.0);  // Contour Lines
            src.setParamValue ("contourLevels", 6.0);
            src.setParamValue ("channelView",   1.0);  // L/R Mirror
            src.setParamValue ("timeWarp",      65.0);
            src.setParamValue ("beatGrid",      1.0);
            const auto saved = src.saveModuleSpecificState();

            SpectrogramModule dst (hubA);
            dst.restoreModuleSpecificState (saved);
            check (dst.getContourMode() == SpectrogramModule::ContourMode::ContourLines
                   && dst.getContourLevels() == 6
                   && dst.getChannelView() == SpectrogramModule::ChannelView::LrMirror
                   && std::fabs (dst.getTimeWarp() - 65.0f) < 1.0e-3f
                   && dst.isShowBeatGrid()
                   && hubA.isActive (AnalyserHub::Kind::MusicAnalysis),
                   "Spectrogram roundtrips contourMode, contourLevels, channelView, timeWarp and beatGrid");
            src.setParamValue ("beatGrid", 0.0);
            dst.setParamValue ("beatGrid", 0.0);
            check (! hubA.isActive (AnalyserHub::Kind::MusicAnalysis),
                   "Both Spectrogram instances release MusicAnalysis cleanly after roundtrip test");
        }

        // Helper to drive deterministic musical stereo frames (kick pulses + L/R distinct melodic chords)
        auto feedMusicalTimeline = [] (AnalyserHub& hub, SpectrogramModule& sg, int numFrames,
                                       bool monoSymmetry = false, bool sweep = false)
        {
            constexpr double fs = 48000.0;
            constexpr double twoPi = 6.28318530717958647692;
            constexpr int stepSamples = 800; // 60 FPS @ 48 kHz
            std::vector<float> bufL (stepSamples), bufR (stepSamples);
            int sampleCursor = 0;
            double phase = 0.0;

            for (int f = 0; f < numFrames; ++f)
            {
                const double frameTimeSec = (double) f / 60.0;
                // 120 BPM kick pulse every 30 frames (0.5 s)
                const int frameInBeat = f % 30;
                const float kickEnv = (frameInBeat < 7) ? std::exp (-0.42f * (float) frameInBeat) : 0.0f;
                // Melodic note islands every 15 frames
                const int noteIdx = (f / 15) % 4;
                const double noteHzL = (noteIdx == 0) ? 523.25 : (noteIdx == 1) ? 659.25 : (noteIdx == 2) ? 783.99 : 1046.50;
                const double noteHzR = monoSymmetry ? noteHzL
                                     : ((noteIdx == 0) ? 1567.98 : (noteIdx == 1) ? 2093.00 : (noteIdx == 2) ? 2637.02 : 3135.96);
                const float noteEnv = std::exp (-0.16f * (float) (f % 15));

                for (int n = 0; n < stepSamples; ++n, ++sampleCursor)
                {
                    const double t = (double) sampleCursor / fs;
                    if (sweep)
                    {
                        // Continuous phase pitch sweep and overtones expose subtle
                        // ridge motion that stationary test tones cannot reveal.
                        const double bend = .42 * std::sin (3.95 * t) + .19 * std::sin (7.7 * t);
                        phase += twoPi * 159.0 * std::exp (bend) / fs;
                        const double swell = .43 + .32 * std::cos (5.3 * t) + .18 * std::sin (9.6 * t);
                        const double body = .18 * std::sin (phase) + .08 * std::sin (2 * phase)
                            + .057 * std::sin (4 * phase) + .033 * std::sin (7 * phase)
                            + .024 * std::sin (12 * phase) + .009 * std::sin (19 * phase);
                        const double hit = kickEnv * (.16 * std::sin (twoPi * 62.0 * t)
                                                    + .017 * std::sin (27.0 * phase));
                        bufL[(size_t) n] = bufR[(size_t) n] = (float) (swell * body + hit);
                        continue;
                    }
                    const float kick = kickEnv * (0.62f * (float) std::sin (twoPi * 62.0 * t)
                                                + 0.25f * (float) std::sin (twoPi * 124.0 * t));
                    const float pad  = 0.14f * (float) std::sin (twoPi * 220.0 * t);
                    const float leadL = noteEnv * (0.36f * (float) std::sin (twoPi * noteHzL * t)
                                                 + 0.15f * (float) std::sin (twoPi * noteHzL * 2.0 * t));
                    const float leadR = noteEnv * (0.36f * (float) std::sin (twoPi * noteHzR * t)
                                                 + 0.15f * (float) std::sin (twoPi * noteHzR * 2.0 * t));
                    bufL[(size_t) n] = kick + pad + leadL;
                    bufR[(size_t) n] = kick + pad + leadR;
                }

                hub.pushStereo (bufL.data(), bufR.data(), stepSamples);
                AnalyserHub::FrameSnapshot snap {};
                snap.activeMask = (1u << (int) AnalyserHub::Kind::Spectrum)
                                | (hub.isActive (AnalyserHub::Kind::MusicAnalysis)
                                       ? (1u << (int) AnalyserHub::Kind::MusicAnalysis) : 0u);
                snap.timeSec = frameTimeSec;
                snap.dtSec = 1.0f / 60.0f;
                snap.musicAnalysis.bpm = 120.0f;
                snap.musicAnalysis.bpmConfidence = 0.92f;
                sg.onFrame (snap);
            }
        };

        auto renderModule = [] (SpectrogramModule& sg, int w = 420, int h = 240) -> juce::Image
        {
            juce::Image img (juce::Image::ARGB, w, h, true, juce::SoftwareImageType());
            juce::Graphics g (img);
            g.fillAll (PinkXP::face);
            sg.paintEntireComponent (g, false);
            return img;
        };

        auto hashImage = [] (const juce::Image& img) -> juce::uint64
        {
            juce::uint64 h = 14695981039346656037ull;
            for (int y = 0; y < img.getHeight(); ++y)
            {
                for (int x = 0; x < img.getWidth(); ++x)
                {
                    h ^= (juce::uint64) img.getPixelAt (x, y).getARGB();
                    h *= 1099511628211ull;
                }
            }
            return h;
        };

        // 3. STRICT BACKWARDS COMPATIBILITY PROOF:
        //    A legacy v3.7 ValueTree (missing all 5 new properties) restored onto an instance that was
        //    previously mutated across ALL 5 new modes MUST produce 100% BIT-FOR-BIT IDENTICAL pixels
        //    to a clean default instance loaded with that same legacy ValueTree!
        juce::Image imgLegacyClean;
        {
            juce::ValueTree legacySave ("Spectrogram");
            legacySave.setProperty ("displayMode", 1,     nullptr); // Sharp
            legacySave.setProperty ("resolution",  0,     nullptr); // Multi-Res
            legacySave.setProperty ("speed",       72.0,  nullptr);
            legacySave.setProperty ("direction",   0,     nullptr); // Leftwards
            legacySave.setProperty ("colour",      4,     nullptr); // Magma
            legacySave.setProperty ("fftScale",    0,     nullptr); // Log
            legacySave.setProperty ("floorDb",    -84.0,  nullptr);
            legacySave.setProperty ("ceilDb",     -10.0,  nullptr);
            legacySave.setProperty ("gamma",       1.10,  nullptr);
            legacySave.setProperty ("slope",       3.0,   nullptr);
            legacySave.setProperty ("timeSmooth",  25.0,  nullptr);
            legacySave.setProperty ("smooth",      true,  nullptr);
            legacySave.setProperty ("pixelSize",   1,     nullptr);
            legacySave.setProperty ("freqRange",   0,     nullptr);
            legacySave.setProperty ("showGrid",    true,  nullptr);
            legacySave.setProperty ("showLabels",  true,  nullptr);

            SpectrogramModule sgClean (hubA);
            sgClean.setVisible (true);
            sgClean.setBounds (0, 0, 420, 240);
            sgClean.restoreModuleSpecificState (legacySave);

            SpectrogramModule sgMutated (hubB);
            sgMutated.setVisible (true);
            sgMutated.setBounds (0, 0, 420, 240);
            sgMutated.setParamValue ("contourMode",   1.0);  // Topo Dither
            sgMutated.setParamValue ("contourLevels", 7.0);
            sgMutated.setParamValue ("channelView",   1.0);  // L/R Mirror
            sgMutated.setParamValue ("timeWarp",      80.0);
            sgMutated.setParamValue ("beatGrid",      1.0);
            feedMusicalTimeline (hubB, sgMutated, 18);

            // Reset hubB2 to identical fresh DSP state before restoring legacySave onto a mutated module
            AnalyserHub hubB2;
            hubB2.prepare (sr, kBlock);
            SpectrogramModule sgRestored (hubB2);
            sgRestored.setVisible (true);
            sgRestored.setBounds (0, 0, 420, 240);
            sgRestored.setParamValue ("contourMode",   3.0);
            sgRestored.setParamValue ("contourLevels", 6.0);
            sgRestored.setParamValue ("channelView",   2.0);
            sgRestored.setParamValue ("timeWarp",      70.0);
            sgRestored.setParamValue ("beatGrid",      1.0);
            sgRestored.setParamValue ("freqOrder",     1.0);
            sgRestored.restoreModuleSpecificState (legacySave);

            check (sgRestored.getParamValue ("freqOrder") == 0.0,
                   "A legacy Spectrogram layout resets the frequency order even on a reused module");
            check (sgRestored.getContourMode() == SpectrogramModule::ContourMode::Off
                   && sgRestored.getContourLevels() == 3
                   && sgRestored.getChannelView() == SpectrogramModule::ChannelView::Mono
                   && std::fabs (sgRestored.getTimeWarp()) < 1.0e-4f
                   && ! sgRestored.isShowBeatGrid()
                   && ! hubB2.isActive (AnalyserHub::Kind::MusicAnalysis),
                   "Restoring a legacy ValueTree resets all 5 new Spectrogram options to canonical OFF/Mono defaults");

            feedMusicalTimeline (hubA,  sgClean,    150);
            feedMusicalTimeline (hubB2, sgRestored, 150);

            imgLegacyClean = renderModule (sgClean);
            const auto imgRestored = renderModule (sgRestored);

            int diffPixels = 0;
            int litWaterfallPixels = 0;
            for (int y = 0; y < imgLegacyClean.getHeight(); ++y)
            {
                for (int x = 0; x < imgLegacyClean.getWidth(); ++x)
                {
                    const auto pxA = imgLegacyClean.getPixelAt (x, y);
                    const auto pxB = imgRestored.getPixelAt (x, y);
                    if (pxA.getARGB() != pxB.getARGB())
                        ++diffPixels;
                    if (pxA.getBrightness() > 0.22f && y > 32 && y < imgLegacyClean.getHeight() - 22)
                        ++litWaterfallPixels;
                }
            }

            check (diffPixels == 0 && litWaterfallPixels > 3000,
                   "Legacy Spectrogram save renders 100% bit-for-bit identical live waterfall pixels (0 pixel drift)");
        }

        // Every texture row is a frequency slice at a single time. Flipping it
        // must preserve the history and channel slots, including unequal halves.
        for (int direction = 0; direction < 4; ++direction)
        for (int channel = 0; channel < 3; ++channel)
        {
            SpectrogramModule sg (hubB);
            sg.setVisible (true);
            sg.setBounds (0, 0, 249, 153);
            sg.setGlHostAvailable (true);
            sg.setParamValue ("direction", direction);
            sg.setParamValue ("channelView", channel);
            sg.setParamValue ("showGrid", 0);
            sg.setParamValue ("showLabels", 0);
            feedMusicalTimeline (hubB, sg, 24);

            for (int warp : { 0, 65 })
            {
                sg.setParamValue ("timeWarp", warp);
                const auto normal = sg.getGlSnapshot();
                const auto cpu = hashImage (renderModule (sg, 249, 153));
                sg.setFullParamValue ("freqOrder", 1);
                const auto flipped = sg.getGlSnapshot();
                check (cpu != hashImage (renderModule (sg, 249, 153)),
                       "Spectrogram CPU waterfall flips immediately with no new audio or labels");
                SpectrogramModule restored (hubA);
                restored.restorePersistentState (sg.savePersistentState());
                check (restored.getFullParamValue ("freqOrder") == 1
                       && restored.getFullParamValue ("direction") == direction,
                       "Spectrogram persists scroll direction independently of frequency order");
                sg.setFullParamValue ("freqOrder", 0);
                const auto reset = sg.getGlSnapshot();
                if (! normal || ! flipped || ! reset || normal->texPixels.empty()
                    || normal->texPixels.size() != (size_t) normal->texW * (size_t) normal->texH)
                {
                    check (false, "Spectrogram order test requires populated GL snapshots");
                    continue;
                }
                const int w = normal->texW;
                const int split = channel == 0 ? w : (direction < 2 ? w / 2 : w - w / 2);
                auto expected = normal->texPixels;
                for (int i = 0; i < normal->texH; ++i)
                {
                    const auto row = expected.begin() + i * w;
                    std::reverse (row, row + split);
                    std::reverse (row + split, row + w);
                }
                check (flipped->texPixels == expected && flipped->texPixels != normal->texPixels
                       && flipped->texScrollU == normal->texScrollU && flipped->texWinW == normal->texWinW
                       && flipped->texTransposed == normal->texTransposed && reset->texPixels == normal->texPixels,
                       "Spectrogram flips only frequency within each GL channel and restores every pixel");
            }
        }

        // 4. Visual distinctness & GL/CPU parity across Topo Dither, Contour Lines, Terraced, L/R Mirror, Time Warp & Beat Markers
        {
            AnalyserHub hubLive;
            hubLive.prepare (sr, kBlock);
            SpectrogramModule sg (hubLive);
            sg.setVisible (true);
            sg.setBounds (0, 0, 480, 270);
            sg.setGlHostAvailable (true);
            sg.setParamValue ("colour",      5.0);   // Inferno
            sg.setParamValue ("floorDb",   -82.0);
            sg.setParamValue ("ceilDb",    -10.0);
            sg.setParamValue ("slope",       3.5);
            sg.setParamValue ("speed",      90.0);
            sg.setParamValue ("beatGrid",    1.0);
            sg.setParamValue ("channelView", 1.0);  // L/R Mirror

            feedMusicalTimeline (hubLive, sg, 180, false);

            // Capture hashes across all contour choices on the exact same live stereo buffer.
            juce::uint64 modeHashes[8] = {};
            juce::Image modeImgs[8];
            for (int m = 0; m < 8; ++m)
            {
                sg.setParamValue ("contourMode", (double) m);
                const auto snap = sg.getGlSnapshot();
                check (snap != nullptr && (! snap->texRowPatches.empty() || ! snap->texPixels.empty()),
                       "Spectrogram GL snapshot emits valid texture payload in ring mode");
                modeImgs[m] = renderModule (sg, 480, 270);
                modeHashes[m] = hashImage (modeImgs[m]);
            }
            bool allDistinct = true;
            for (int a = 0; a < 8; ++a)
                for (int b = a + 1; b < 8; ++b)
                    if (modeHashes[a] == modeHashes[b])
                        allDistinct = false;
            check (allDistinct, "Off and all seven contours produce distinct waterfall renders");

            // Verify Beat markers toggle visibly changes rendered timeline
            sg.setParamValue ("contourMode", 1.0); // Topo Dither
            const auto hashWithBeats = hashImage (renderModule (sg, 480, 270));
            sg.setParamValue ("beatGrid", 0.0);
            const auto hashWithoutBeats = hashImage (renderModule (sg, 480, 270));
            check (hashWithBeats != hashWithoutBeats,
                   "Beat markers toggle stamps visible beat/bar lines onto the waterfall");
            sg.setParamValue ("beatGrid", 1.0);

            // Verify Time Warp exponential fisheye (horizontal + vertical GL & CPU + hover ruler timestamp math)
            sg.setParamValue ("timeWarp", 75.0);
            const auto warpSnapH = sg.getGlSnapshot();
            const auto imgTopoMirrorWarpBeat = renderModule (sg, 480, 270);
            check (warpSnapH != nullptr && ! warpSnapH->texPixels.empty()
                   && warpSnapH->texW > 20 && warpSnapH->texH > 20
                   && hashImage (imgTopoMirrorWarpBeat) != hashWithBeats,
                   "Time Warp (75%) unrolls exponential acoustic fisheye in both GL texPixels and CPU render");

            // Verify hoverToFreqAndAge under L/R Mirror + Time Warp
            const auto canvas = sg.getToyCanvasBounds();
            const juce::Point<int> ptUpper (canvas.getX() + (canvas.getWidth() * 3) / 4, canvas.getY() + canvas.getHeight() / 4);
            const juce::Point<int> ptLower (canvas.getX() + (canvas.getWidth() * 3) / 4, canvas.getY() + (canvas.getHeight() * 3) / 4);
            auto ms = juce::Desktop::getInstance().getMainMouseSource();
            const auto now = juce::Time::getCurrentTime();
            sg.mouseMove (juce::MouseEvent (ms, ptUpper.toFloat(), juce::ModifierKeys(), 0, 0, 0, 0, 0, &sg, &sg, now, ptUpper.toFloat(), now, 0, false));
            const auto imgHoverL = renderModule (sg, 480, 270);
            sg.mouseMove (juce::MouseEvent (ms, ptLower.toFloat(), juce::ModifierKeys(), 0, 0, 0, 0, 0, &sg, &sg, now, ptLower.toFloat(), now, 0, false));
            const auto imgHoverR = renderModule (sg, 480, 270);
            check (hashImage (imgHoverL) != hashImage (imgHoverR),
                   "Hover ruler updates cleanly across L/R Mirror upper (L) and lower (R) stereo halves");
            sg.mouseExit (juce::MouseEvent (ms, { -5.0f, -5.0f }, juce::ModifierKeys(), 0, 0, 0, 0, 0, &sg, &sg, now, { -5.0f, -5.0f }, now, 0, false));

            // Also test Vertical scroll direction + Time Warp + Terraced + L/R Split
            sg.setParamValue ("direction",   2.0); // Upwards
            sg.setParamValue ("contourMode", 3.0); // Terraced
            sg.setParamValue ("channelView", 2.0); // L/R Split
            feedMusicalTimeline (hubLive, sg, 120, false);
            const auto warpSnapV = sg.getGlSnapshot();
            const auto imgTerracedVertical = renderModule (sg, 480, 270);
            check (warpSnapV != nullptr && ! warpSnapV->texPixels.empty()
                   && hashImage (imgTerracedVertical) != 0,
                   "Vertical scroll + Time Warp + Terraced + L/R Split renders cleanly in GL and CPU");

            // Each former Contour control must still be reachable through parameter focus.
            PinkXPLookAndFeel drawerLnf;
            ModuleControlDrawer drawer (sg);
            drawer.setLookAndFeel (&drawerLnf);
            const int dw = drawer.getPreferredOuterWidth();
            drawer.setSize (dw, drawer.getTallestTabTotalHeight (dw));
            check (drawer.getTabCount() == 4 && drawer.getTabName (0) == "View"
                   && drawer.getTabName (1) == "Style" && drawer.getTabName (2) == "Analysis"
                   && drawer.getTabName (3) == "Interact", "Spectrogram uses the four standard settings tabs");
            const auto checkFocus = [&] (const char* id, int tab)
            {
                drawer.revealParam (id);
                check (drawer.getActiveTabIndex() == tab && drawer.getHighlightedParamId() == id,
                       (juce::String ("Spectrogram drawer focus: ") + id).toRawUTF8());
            };
            checkFocus ("channelView", 0);
            checkFocus ("timeWarp", 2);
            checkFocus ("contourMode", 1);
            checkFocus ("contourLevels", 1);
            checkFocus ("beatGrid", 1);
            const int dh = drawer.getPreferredTotalHeight (dw);
            drawer.setBounds (0, 0, dw, dh);
            drawer.ensureLayoutCurrent();

            // Optional preview PNG export when Y2K_DUMP_SPECTROGRAM_PREVIEWS is set
            const auto dumpEnv = juce::SystemStats::getEnvironmentVariable ("Y2K_DUMP_SPECTROGRAM_PREVIEWS", {});
            if (dumpEnv.isNotEmpty())
            {
                juce::File outDir (dumpEnv);
                outDir.createDirectory();
                auto savePng = [&] (const juce::Image& im, const char* filename)
                {
                    juce::PNGImageFormat png;
                    juce::File f = outDir.getChildFile (filename);
                    f.deleteFile();
                    if (auto stream = f.createOutputStream())
                        png.writeImageToStream (im, *stream);
                };
                savePng (imgLegacyClean,        "01_legacy_off_magma.png");
                savePng (modeImgs[1],           "02a_topo_dither_mirror_linear.png");
                savePng (imgTopoMirrorWarpBeat, "02b_topo_dither_mirror_warp_beat.png");
                savePng (modeImgs[2],           "03_contour_lines_mirror_beat.png");
                savePng (modeImgs[3],           "04_terraced_mirror_beat.png");
                savePng (modeImgs[4],           "04a_paper.png");
                savePng (modeImgs[5],           "04b_neon.png");
                savePng (modeImgs[6],           "04c_mercury.png");
                savePng (modeImgs[7],           "04d_zebra.png");
                savePng (imgTerracedVertical,   "05_terraced_split_vertical_warp.png");

                juce::Image drawerImg (juce::Image::ARGB, dw, dh, true, juce::SoftwareImageType());
                {
                    juce::Graphics gd (drawerImg);
                    gd.fillAll (PinkXP::face);
                    drawer.paintEntireComponent (gd, false);
                }
                savePng (drawerImg, "06_contour_drawer_ui.png");
                sg.setFullParamValue ("contourMode", 0);
                sg.setFullParamValue ("displayStyle", 1);
                drawer.syncFromModule();
                drawer.selectTab (1); // Style includes the theme-exclusive display choice.
                const auto displayH = drawer.getPreferredTotalHeight (dw);
                drawer.setBounds (0, 0, dw, displayH);
                drawer.ensureLayoutCurrent();
                juce::Image displayImg (juce::Image::ARGB, dw, displayH, true, juce::SoftwareImageType());
                juce::Graphics displayG (displayImg);
                displayG.fillAll (PinkXP::face);
                drawer.paintEntireComponent (displayG, false);
                savePng (displayImg, "07_display_drawer_ui.png");
            }
            drawer.setLookAndFeel (nullptr);
        }

        // Compare actual GL pixel payloads with an identical fixed palette so
        // window chrome and a skin's default colours cannot fake distinctness.
        {
            using Skin = PinkXP::SkinId;
            const int xp = PinkXP::getSkinVariant (Skin::pinkXP);
            const int chrome = PinkXP::getSkinVariant (Skin::chrome);
            const auto dump = juce::SystemStats::getEnvironmentVariable ("Y2K_DUMP_SPECTROGRAM_PREVIEWS", {});
            AnalyserHub live;
            live.prepare (sr, kBlock);
            SpectrogramModule view (live);
            view.setVisible (true);
            view.setBounds (0, 0, 384, 220);
            view.setGlHostAvailable (true);
            view.setFullParamValue ("speed", 118);
            view.setFullParamValue ("colour", 5);
            view.setFullParamValue ("displayStyle", 1);
            feedMusicalTimeline (live, view, 212, true, true);

            std::vector<juce::uint64> seen;
            for (const auto& family : PinkXP::getAllSkins())
            {
                const bool dual = family.id == Skin::pinkXP || family.id == Skin::chrome;
                for (int variant = 0; variant <= (dual ? 1 : 0); ++variant)
                {
                    PinkXP::applySkinVariant (family.id, variant);
                    view.setFullParamValue ("displayStyle", 0);
                    const auto ordinary = view.getGlSnapshot();
                    view.setFullParamValue ("displayStyle", 1);
                    const auto themed = view.getGlSnapshot();
                    check (ordinary && themed && ! themed->texPixels.empty()
                           && ordinary->texPixels != themed->texPixels
                           && view.getContourMode() == SpectrogramModule::ContourMode::Off,
                           "Themed waterfall changes the signal texture with contours disabled");
                    if (! themed) continue;
                    juce::uint64 hash = 14695981039346656037ull;
                    for (auto pixel : themed->texPixels)
                        hash = (hash ^ pixel) * 1099511628211ull;
                    check (std::find (seen.begin(), seen.end(), hash) == seen.end(),
                           "Every skin has a distinct continuous spectrum treatment on the same palette");
                    seen.push_back (hash);
                    view.setFullParamValue ("contourLevels", 7);
                    const auto same = view.getGlSnapshot();
                    check (same && same->texPixels == themed->texPixels,
                           "Inactive contour controls cannot affect the themed spectrum");
                    view.setFullParamValue ("contourLevels", 3);
                    if (dump.isNotEmpty())
                    {
                        PinkXP::applyMatchingSkinPalette();
                        view.setFullParamValue ("colour", 0);
                        const auto file = juce::File (dump).getChildFile ("skin-"
                            + juce::String ((int) family.id) + "-" + juce::String (variant) + ".png");
                        file.deleteFile();
                        if (auto stream = file.createOutputStream())
                            juce::PNGImageFormat().writeImageToStream (renderModule (view, 384, 220), *stream);
                        view.setFullParamValue ("colour", 5);
                    }
                }
            }
            check (seen.size() == 18, "All eighteen spectrogram styles rendered");
            PinkXP::restoreSkin (prevSkin, xp, chrome);
        }

        PinkXP::applyBackdropMode (prevBackdrop);
        PinkXP::applySkin (prevSkin);
        PinkXP::applyTheme (prevTheme);
    }
}

struct Spectrogram3DOrderTest
{
    static void checkFraming()
    {
        using View = Spectrogram3DModule;
        const auto prevSkin = PinkXP::getCurrentSkin();
        const auto prevTheme = PinkXP::getCurrentThemeId();
        const int prevXp = PinkXP::getSkinVariant (PinkXP::SkinId::pinkXP);
        const int prevChrome = PinkXP::getSkinVariant (PinkXP::SkinId::chrome);
        AnalyserHub hub;
        hub.prepare (48000.0, 512);
        View view (hub);
        const auto path = juce::SystemStats::getEnvironmentVariable ("Y2KM_S3D_DUMP", {});
        view.setVisible (true);
        view.setThemeExclusive (false);
        view.setParamValue ("showLabels", 1);
        view.setParamValue ("showGrid", 1);
        // Repeatable history, independent of audio devices and the wall clock.
        std::vector<float> row ((size_t) view.numBins);
        for (int n = 0; n < 50; ++n)
        {
            for (int i = 0; i < view.numBins; ++i)
            {
                const float u = (float) i / (float) (view.numBins - 1);
                const float peak = std::sin (i * .133f + .52f * std::sin (n * .22f));
                const float db = -74.f + (57.f - 19.f * u) * peak * peak
                               + 6.f * std::sin (i * .55f - n * .28f) + 4.f * std::cos (n * .52f);
                row[(size_t) i] = juce::Decibels::decibelsToGain (db);
            }
            view.pushCommittedRow (row);
        }
        view.liveFrontRow_ = row;
        view.columnAccumulator = .5f;
        const auto draw = [&] (int width, int height, const char* name)
        {
            view.setSize (width, height);
            const auto plot = view.getToyCanvasBounds().reduced (2);
            std::vector<float> vertices;
            view.buildSceneVertices (vertices, view.getToyCanvasBounds(), plot, false);
            // Measure the data, excluding the floor grid and frame.
            float lo = (float) width, hi = 0, top = (float) height, bottom = 0;
            for (size_t i = view.stageFloorVertsCache_.size(); i + 5 < vertices.size(); i += 6)
            {
                lo = juce::jmin (lo, vertices[i]);
                hi = juce::jmax (hi, vertices[i]);
                top = juce::jmin (top, vertices[i + 1]);
                bottom = juce::jmax (bottom, vertices[i + 1]);
            }
            const float xCoverage = (hi - lo) / (float) plot.getWidth();
            const float yCoverage = (bottom - top) / (float) plot.getHeight();
            std::printf ("[3D fit] %s %dx%d, %.1f%% width, %.1f%% height, y=%.1f..%.1f\n",
                         name, width, height, xCoverage * 100.f, yCoverage * 100.f, top, bottom);
            check (lo >= plot.getX() && hi <= plot.getRight() && xCoverage > 0.f,
                   "Spectrogram3D data stays inside horizontal edges at 1x");
            if (height > width)
                check (top >= plot.getY() && bottom <= plot.getBottom() && xCoverage > .70f,
                       "Portrait data fits vertically and uses the short axis");
            if (path.isNotEmpty())
            {
                const juce::File dir (path);
                dir.createDirectory();
                juce::Image img (juce::Image::ARGB, width, height, true, juce::SoftwareImageType());
                juce::Graphics g (img);
                view.paintEntireComponent (g, false);
                juce::FileOutputStream out (dir.getChildFile (juce::String (name) + ".png"));
                out.setPosition (0);
                out.truncate();
                check (out.openedOk() && juce::PNGImageFormat().writeImageToStream (img, out), "Write 3D framing preview");
            }
            return height > width ? yCoverage : xCoverage;
        };
        PinkXP::applySkinVariant (PinkXP::SkinId::pixelClassic, 0);
        PinkXP::applyTheme (PinkXP::ThemeId::blackPink);
        view.resetCameraToPreset (View::CameraPreset::autoOrbit, false);
        const float standard = draw (384, 256, "standard");
        check (standard > .63f && standard < .73f, "Spectrogram3D keeps the original default framing");
        check (draw (1440, 240, "wide") > .85f, "Spectrogram3D uses a wide panel in orbit mode");
        check (draw (1920, 150, "strip") > .85f, "Spectrogram3D fills an ultra-wide strip");
        check (draw (240, 960, "tall") > .70f, "Orbit history uses the height of a portrait panel");
        check (draw (150, 1440, "tower") > .70f, "Orbit history fills a narrow vertical strip");
        check (draw (300, 480, "portrait") > .60f, "Intermediate portrait sizes ease into the full-height view");
        check (view.frameCount == 50 && view.liveFrontRow_ == row && view.columnAccumulator == .5f
               && view.getCameraPreset() == View::CameraPreset::autoOrbit && view.getCameraZoom() == 1.f,
               "Resizing keeps history, scroll phase and camera settings");
        view.resetCameraToPreset (View::CameraPreset::frontStage, false);
        check (draw (1120, 240, "front") > .85f, "Spectrogram3D fills the front view");
        check (draw (240, 900, "tall-front") > .60f, "Front view expands the time axis vertically");
        view.setParamValue ("renderStyle", 5);
        view.resetCameraToPreset (View::CameraPreset::classicLeft, false);
        check (draw (1120, 240, "voxel") > .85f, "Spectrogram3D fills the rotated voxel view");
        check (draw (240, 900, "tall-voxel") > .70f, "Voxel view fits tall panels");
        PinkXP::applySkinVariant (PinkXP::SkinId::chrome, 1);
        view.setThemeExclusive (true);
        view.setParamValue ("freqOrder", 1);
        view.resetCameraToPreset (View::CameraPreset::highTopo, false);
        check (draw (1120, 240, "chrome") > .80f, "Spectrogram3D fits the reversed theme style");
        check (draw (240, 900, "tall-chrome") > .70f, "Reversed theme view fits tall panels");

        // Bound the full stage at 1x even when the signal is quiet. Rotating
        // past a side view must not move the scene outside the plot.
        for (const auto strip : { juce::Rectangle<int> (12, 28, 1600, 150),
                                  juce::Rectangle<int> (12, 28, 150, 1600) })
        {
            for (float height : { .3f, 1.f, 2.f })
            {
                view.setParamValue ("heightScale", height);
                for (float yaw : { -165.f, -90.f, -28.f, 0.f, 63.f, 90.f, 135.f })
                    for (float pitch : { 8.f, 32.f, 78.f })
                    {
                        view.setCameraAngles (yaw, pitch, 1.f);
                        const auto cam = view.computeCameraFit (strip);
                        for (float x : { -1.18f, 1.18f })
                            for (float z : { -1.f, 1.f })
                                for (float y : { 0.f, .78f * height })
                                {
                                    juce::Point<float> p;
                                    cam.project (x, y, z, p.x, p.y);
                                    check (strip.toFloat().contains (p), "3D stage fits at extreme camera angles");
                                }
                    }
            }
            view.setCameraAngles (-22.f, 13.5f, .60f);
            const auto zoomedOut = view.computeCameraFit (strip);
            view.setCameraAngles (-22.f, 13.5f, 1.80f);
            const auto zoomedIn = view.computeCameraFit (strip);
            check (std::abs (zoomedIn.fitX / zoomedOut.fitX - 3.f) < .001f
                   && std::abs (zoomedIn.fitY / zoomedOut.fitY - 3.f) < .001f,
                   "Panoramic framing respects manual zoom on both axes");
        }
        PinkXP::restoreSkin (prevSkin, prevXp, prevChrome);
        PinkXP::applyTheme (prevTheme);
    }

    static void run()
    {
        AnalyserHub hub;
        hub.prepare (48000.0, 512);
        Spectrogram3DModule view (hub);
        const juce::Rectangle<int> canvas (9, 18, 401, 250);
        const auto plot = canvas.reduced (2);
        view.setThemeExclusive (false);
        view.setParamValue ("slope", 4.5);
        std::vector<float> row ((size_t) view.numBins, 0.0f), vertices;
        row[18] = 0.35f;
        view.pushCommittedRow (row);
        view.liveFrontRow_[85] = 0.11f;
        view.columnAccumulator = 0.75f;
        for (int style = 0; style < 6; ++style)
        {
            view.setParamValue ("renderStyle", style);
            view.setParamValue ("freqOrder", 0);
            view.buildSceneVertices (vertices, canvas, plot, false);
            const auto colours = view.gridColIdx_;
            const auto heights = view.gridH01_;
            const auto columns = view.voxelItems_;
            view.setParamValue ("freqOrder", 1);
            view.buildSceneVertices (vertices, canvas, plot, false);
            if (view.getStyleMode() == Spectrogram3DModule::StyleMode::voxelPillars)
            {
                bool mirrored = columns.size() == 2 && view.voxelItems_.size() == 2;
                for (const auto& c : columns)
                    mirrored &= std::any_of (view.voxelItems_.begin(), view.voxelItems_.end(), [&] (const auto& item)
                    {
                        return std::abs (c.wx + item.wx) < 0.0001f && c.wh == item.wh
                            && c.depthFrac == item.depthFrac && c.maxIdx == item.maxIdx;
                    });
                check (mirrored, "Spectrogram3D mirrors whole voxel bands without changing time or tilt");
            }
            else
            {
                const auto width = colours.size() / 2; // live + one history row
                bool mirrored = width > 0 && colours.size() == view.gridColIdx_.size()
                                && heights.size() == view.gridH01_.size();
                for (size_t i = 0; mirrored && i < 2 * width; ++i)
                {
                    const size_t j = (i / width + 1) * width - 1 - i % width;
                    mirrored &= heights[i] == view.gridH01_[j] && colours[i] == view.gridColIdx_[j];
                }
                check (mirrored, "Spectrogram3D mirrors mesh heights and colours for both live and historical data");
            }
        }
        check (view.frameCount == 1 && view.historyRing[0] == row && view.liveFrontRow_[85] == 0.11f
               && view.columnAccumulator == 0.75f, "Spectrogram3D order preserves history and scroll phase");
        for (int order : { 0, 1 })
        {
            view.setParamValue ("freqOrder", order);
            for (float yaw : { -37.f, 0.f, 68.f, 139.f })
            {
                view.setCameraAngles (yaw, 31.f);
                for (const auto area : { plot, juce::Rectangle<int> (9, 18, 1440, 200),
                                         juce::Rectangle<int> (9, 18, 200, 1440) })
                {
                    const auto cam = view.computeCameraFit (area);
                    for (float u : { 0.f, 0.22f, 0.67f, 1.f })
                    {
                        juce::Point<float> p;
                        cam.project ((order ? 1.f - 2.f * u : 2.f * u - 1.f) * 1.18f, 0.f, cam.frontEdgeZ(), p.x, p.y);
                        const float hz = (float) y2k::fscale::fromUnit (view.fftScale, u, 20.0, 20000.0);
                        check (std::abs (view.frequencyAtProjection (cam, p) - hz) < 0.0001f * hz,
                               "Spectrogram3D projected frequency and hover agree at oblique camera angles");
                    }
                }
            }
        }
    }
};

// Feed deterministic display bands directly: no FFT smoothing, audio device
// or real GL context is needed to verify the contour independently of peaks.
struct StereoMapRenderTest
{
    using Mode = StereoMapModule::Mode;
    using Style = StereoMapModule::VisualStyle;

    static void checkOrientation (AnalyserHub& hub)
    {
        StereoMapModule map (hub);
        map.setSize (321, 168);
        map.setGlHostAvailable (true);
        map.setShowGrid (false);
        const auto canvas = map.canvasBounds();
        const auto plot = map.getPlotBounds (canvas);
        for (auto mode : { Mode::pan, Mode::cancel })
        {
            map.setMode (mode);
            // A single visible band 1/4 of the way from the low end, 3/8
            // of the way from L (or 100% mono) to the opposite edge.
            map.strengthByBand.assign (13, 0.0f);
            map.strengthByBand[3] = 1.0f;
            map.panByBand.assign (13, 0.25f);
            map.cancelByBand.assign (13, 0.1875f);
            for (int d = 0; d < 4; ++d)
                for (int order = 0; order < 2; ++order)
                {
                    map.setParamValue ("direction", d);
                    map.setParamValue ("freqOrder", order);
                    map.buildGlSnapshot();
                    const auto expected = [&] (float freq, float loss)
                    {
                        const float f = order ? 1.0f - freq : freq;
                        const float a = d == 1 || d == 3 ? 1.0f - loss : loss;
                        return juce::Point<int> (plot.getX() + juce::roundToInt (plot.getWidth() * (d < 2 ? f : a)),
                                                 plot.getY() + juce::roundToInt (plot.getHeight() * (d < 2 ? a : 1.0f - f)));
                    };
                    const auto low = map.makeCoordReadout (expected (0, 0), plot);
                    const auto high = map.makeCoordReadout (expected (1, 1), plot);
                    check (low.startsWith (PinkXP::formatFreqHz (20.0f) + (mode == Mode::pan ? "  L 1.00" : "  100%"))
                           && high.startsWith (PinkXP::formatFreqHz (20000.0f) + (mode == Mode::pan ? "  R 1.00" : "  50%")),
                           "StereoMap hover follows both frequency and PAN / MONO axes");

                    const auto p = expected (0.25f, 0.375f);
                    const auto snap = map.getGlSnapshot();
                    bool glHit = false;
                    if (snap && snap->segments.size() >= 2)
                    {
                        const auto& v = snap->vertices;
                        for (size_t i = (size_t) snap->segments.back().offset * 6; i + 5 < v.size(); i += 6)
                            glHit |= std::abs (v[i] - p.x) <= 3 && std::abs (v[i + 1] - p.y) <= 3 && v[i + 5] > 0.5f;
                    }
                    check (glHit, "StereoMap GL band follows both axes");
                    juce::Image img (juce::Image::ARGB, map.getWidth(), map.getHeight(), true);
                    juce::Graphics g (img);
                    map.paintLegacyContent (g, canvas);
                    bool cpuHit = false;
                    for (int y = p.y - 2; y <= p.y + 2; ++y)
                        for (int x = p.x - 2; x <= p.x + 2; ++x)
                            cpuHit |= wcagContrast (img.getPixelAt (x, y), PinkXP::content) > 2.0f;
                    check (cpuHit, "StereoMap CPU band follows both axes");
                }
        }
        auto saved = map.saveModuleSpecificState();
        auto legacy = saved.createCopy();
        legacy.removeProperty ("direction", nullptr);
        legacy.removeProperty ("freqOrder", nullptr);
        map.restoreModuleSpecificState (legacy);
        check (map.getParamValue ("direction") == 0 && map.getParamValue ("freqOrder") == 0,
               "StereoMap legacy layouts restore the original orientation");
        map.restoreModuleSpecificState (saved);
        check (map.getParamValue ("direction") == 3 && map.getParamValue ("freqOrder") == 1,
               "StereoMap round-trips both independent axis settings");
    }

    static void checkGradientEdges()
    {
        PinkXP::applySkin (PinkXP::SkinId::modern);
        using Point = juce::Point<float>;
        const Point pts[] { { 7.2f, 110.5f }, { 8.7f, 9.4f } };
        const juce::Colour colours[] { juce::Colour (0xdb31efb2), juce::Colour (0xffea9152) };
        for (float scale : { 1.0f, 1.25f, 1.5f, 2.0f })
        {
            std::vector<float> v;
            GlDirectModuleBase::appendStyledPolyline (v, pts, 2, juce::Colours::transparentBlack,
                                                       2.0f, 1.0f / scale, colours);
            const auto delta = pts[1] - pts[0];
            const auto normal = Point (-delta.y, delta.x) / delta.getDistanceFromOrigin();
            for (int end = 0; end < 2; ++end)
            {
                bool full = false, left = false, right = false;
                for (size_t i = 0; i + 5 < v.size(); i += 6)
                {
                    auto d = Point (v[i], v[i + 1]) - pts[end];
                    if (d.getDistanceFromOrigin() > 2.0f) continue;
                    const auto c = colours[end];
                    check (v[i + 2] == c.getFloatRed() && v[i + 3] == c.getFloatGreen() && v[i + 4] == c.getFloatBlue(),
                           "StereoMap GL normal and fringe retain each endpoint colour");
                    const float side = d.x * normal.x + d.y * normal.y;
                    const float offset = (std::abs (side) - 1.0f) * scale;
                    if (v[i + 5] == 0.0f && std::abs (offset - 0.5f) < 0.001f)
                    {
                        left |= side < 0.0f;
                        right |= side > 0.0f;
                    }
                    full |= v[i + 5] == c.getFloatAlpha() && std::abs (offset + 0.5f) < 0.001f;
                }
                check (full && left && right, "StereoMap steep live line has one physical pixel of AA per side");
            }
        }
    }

    static void checkSparseTrace()
    {
        // A single active bin needs only the spans touching that bin, even
        // when it is the first or last point of a 512-band plot.
        std::vector<juce::Point<float>> points (512);
        std::vector<juce::Colour> colours (512, juce::Colours::transparentBlack);
        for (size_t i = 0; i < points.size(); ++i)
            points[i] = { (float) i, 20.0f };
        std::vector<float> v;
        for (int active : { 0, 255, 511 })
        {
            colours[(size_t) active] = juce::Colours::cyan;
            v.clear();
            GlDirectModuleBase::appendStyledPolyline (v, points.data(), 512, juce::Colours::white,
                                                       2.0f, 1.0f, colours.data());
            const int first = juce::jmax (0, active - 1), last = juce::jmin (511, active + 1);
            std::vector<float> edges;
            GlDirectModuleBase::appendStyledPolyline (edges, points.data() + first, last - first + 1,
                                                       juce::Colours::white, 2.0f, 1.0f, colours.data() + first);
            check (! edges.empty() && v == edges,
                   "StereoMap sparse GL keeps both adjacent fades without emitting silent spans");
            colours[(size_t) active] = juce::Colours::transparentBlack;
        }
        v.clear();
        GlDirectModuleBase::appendStyledPolyline (v, points.data(), 512, juce::Colours::white,
                                                   2.0f, 1.0f, colours.data());
        check (v.empty(), "StereoMap silent GL polyline emits no triangles");
    }

    static void checkSilenceTransition (StereoMapModule& map, Mode mode)
    {
        map.setVisible (true);
        map.setMode (mode);
        map.setVisualStyle (Style::curve);
        map.setPeakHold (false);
        map.buildGlSnapshot();
        AnalyserHub::FrameSnapshot frame;
        frame.activeMask = 1u << (int) AnalyserHub::Kind::Spectrum;
        frame.dtSec = 0.001f;
        map.onFrame (frame);
        const auto quiet = map.getGlSnapshot();
        if (map.strengthByBand.empty() || quiet == nullptr)
        {
            check (false, "StereoMap silence test requires initialised spectrum bands and GL snapshot");
            return;
        }

        // The empty analyser decays this to 0.014784, still visible in both
        // modes but below the old 0.015 early-out. A settled map must wake.
        map.strengthByBand.assign (map.strengthByBand.size(), 0.0154f);
        map.onFrame (frame);
        const auto faint = map.getGlSnapshot();
        check (! map.settledSilent_ && faint != nullptr && faint->vertices.size() > quiet->vertices.size(),
               "StereoMap wakes from silence for the last visible weak readings");

        frame.dtSec = 0.1f;
        map.onFrame (frame);
        const auto clear = map.getGlSnapshot();
        check (map.settledSilent_ && clear != nullptr && clear->vertices == quiet->vertices && clear != faint,
               "StereoMap publishes a clean background before it stops refreshing");
        map.onFrame (frame);
        check (map.getGlSnapshot() == clear, "StereoMap reuses the settled silent frame");
    }

    static void checkGradientReuse (StereoMapModule& map)
    {
        map.mode = Mode::pan;
        map.visualStyle = Style::curve;
        juce::Image image (juce::Image::ARGB, 240, 80, true);
        juce::Graphics g (image);
        for (int width : { 96, 192, 144 })
        {
            const int n = width == 144 ? 29 : 17;
            map.panByBand.assign ((size_t) n, 0.25f);
            map.strengthByBand.assign ((size_t) n, width == 192 ? 0.18f : 1.0f);
            map.drawCurve (g, { 8, 8, width, 64 });
            const auto& ramp = map.liveGradient_;
            check (ramp.getNumColours() == n && ramp.point1.x == 8.0f && ramp.point2.x == (float) width + 8.0f
                   && ramp.getColour (n / 2) == map.liveColours_[(size_t) n / 2],
                   "StereoMap cached CPU gradient refreshes colours, geometry and band count");
        }
    }

    static void checkLiveTrace (StereoMapModule& map, Mode mode, Style style)
    {
        map.mode = mode;
        map.visualStyle = style;
        map.peakHoldEnabled = false;
        map.strengthByBand.assign (13, 0.18f);
        map.panByBand.assign (13, 0.25f);
        map.cancelByBand.assign (13, 0.125f);
        map.panByBand[1] = -0.9f;
        map.cancelByBand[1] = 0.49f;
        map.strengthByBand[1] = 1.0f;
        map.strengthByBand[11] = 0.0f;
        const juce::Rectangle<int> plot (8, 8, 96, 64);
        juce::Image image (juce::Image::ARGB, 112, 80, true);
        {
            juce::Graphics g (image);
            g.fillAll (PinkXP::content);
            map.drawCurve (g, plot);
        }
        if (map.livePoints_.size() != 13 || map.liveColours_.size() != 13)
        {
            check (false, "StereoMap CPU must draw every live sample even with peak hold off");
            return;
        }
        const auto& p = map.livePoints_;
        const float crest = mode == Mode::pan ? 40.0f + 0.9f * 32.0f : 9.0f + 0.98f * 63.0f;
        check (p[1].x == 16.0f && std::abs (p[1].y - crest) < 0.001f
               && p.front().x == 8.0f && p.back().x == 104.0f,
               "StereoMap live trace retains original data positions at sharp turns and endpoints");
        check (map.liveColours_[11].isTransparent() && map.liveColours_[1].isOpaque()
               && map.liveColours_[4].getFloatAlpha() >= 0.8f && ! map.liveColours_[4].isOpaque(),
               "StereoMap weak readings remain visible, stronger readings brighter and silent bands transparent");
        check (wcagContrast (map.liveColours_[4], PinkXP::content) >= 4.4f,
               "StereoMap live stroke colour must contrast with the canvas");
        const int y = (int) std::floor (p[4].y);
        check (wcagContrast (image.getPixelAt (44, y), PinkXP::content) >= 2.8f,
               "StereoMap CPU weak live line is readable between nodes in curve and fill modes");

        map.buildGlSnapshot();
        const auto live = map.getGlSnapshot();
        if (live == nullptr || live->segments.size() < 2)
        {
            check (false, "StereoMap live GL trace missing without peak hold");
            return;
        }
        const auto& verts = live->vertices;
        bool fadeEdge = false, liveColour = false;
        const auto tint = map.liveColours_[4];
        for (size_t i = (size_t) live->segments.back().offset * 6; i + 5 < verts.size(); i += 6)
        {
            if (std::abs (verts[i] - map.livePoints_[4].x) < 0.01f
                && verts[i + 2] == tint.getFloatRed() && verts[i + 3] == tint.getFloatGreen()
                && verts[i + 4] == tint.getFloatBlue())
            {
                fadeEdge |= verts[i + 5] == 0.0f;
                liveColour |= verts[i + 5] == tint.getFloatAlpha();
            }
        }
        check (fadeEdge && liveColour, "StereoMap GL fades the live colour to transparent at the edges");

        map.peakPanByBand.assign (13, 0.75f);
        map.peakCancelByBand.assign (13, 0.40f);
        map.peakHoldEnabled = true;
        map.buildGlSnapshot();
        const auto withPeak = map.getGlSnapshot();
        check (withPeak != nullptr && withPeak->vertices.size() > verts.size()
               && std::equal (verts.begin(), verts.end(), withPeak->vertices.begin()),
               "StereoMap peak draws above the complete unmodified live trace");
        map.peakHoldEnabled = false;
        map.strengthByBand.assign (13, 0.0f);
        check (! map.prepareLiveTrace (plot), "StereoMap silence must not light the live baseline");
    }

    static void run()
    {
        using PinkXP::SkinId;
        const auto skin = PinkXP::getCurrentSkin();
        const auto theme = PinkXP::getCurrentThemeId();
        const int pixel = PinkXP::getSkinVariant (SkinId::pinkXP);
        const int metal = PinkXP::getSkinVariant (SkinId::chrome);
        checkGradientEdges();
        checkSparseTrace();
        AnalyserHub hub;
        hub.prepare (48000.0, 512);
        checkOrientation (hub);
        StereoMapModule map (hub);
        map.setSize (320, 168);
        map.setGlHostAvailable (true);
        checkSilenceTransition (map, Mode::pan);
        checkSilenceTransition (map, Mode::cancel);
        checkGradientReuse (map);
        int styles = 0;
        for (const auto& family : PinkXP::getAllSkins())
        {
            const bool dual = family.id == SkinId::pinkXP || family.id == SkinId::chrome;
            for (int variant = 0; variant <= (dual ? 1 : 0); ++variant)
            {
                PinkXP::applySkinVariant (family.id, variant);
                ++styles;
                for (auto id : { PinkXP::ThemeId::blackPink, PinkXP::ThemeId::paperGrey })
                {
                    PinkXP::applyTheme (id);
                    for (auto mode : { Mode::pan, Mode::cancel })
                        for (auto style : { Style::curve, Style::fill })
                            checkLiveTrace (map, mode, style);
                }
            }
        }
        check (styles == 18, "StereoMap checks all eighteen visual styles");
        PinkXP::restoreSkin (skin, pixel, metal);
        PinkXP::applyTheme (theme);
    }
};

namespace
{
    void testStereoFieldRadarFanAndExclusiveSuite (const juce::String& renderOutDir)
    {
        std::printf ("  [StereoField Permanent Radar Fan + 18-Theme Creative Exclusive Suite]\n");
        const auto prevSkin     = PinkXP::getCurrentSkin();
        const auto prevTheme    = PinkXP::getCurrentThemeId();
        const auto prevBackdrop = PinkXP::getBackdropMode();
        const int  prevXp       = PinkXP::getSkinVariant (PinkXP::SkinId::pinkXP);
        const int  prevChrome   = PinkXP::getSkinVariant (PinkXP::SkinId::chrome);

        PinkXP::applyBackdropMode (PinkXP::BackdropMode::normal);
        PinkXP::applySkin (PinkXP::SkinId::modern);
        PinkXP::applyTheme (PinkXP::ThemeId::blackPink);

        AnalyserHub hub;
        hub.prepare (48000.0, 512);

        // 1. ParamDefs, backward compatibility, visibleIf & persistence roundtrip
        {
            StereoFieldModule sf (hub);
            std::vector<ParamDef> fullDefs;
            sf.buildFullParamDefs (fullDefs);

            const auto* ds = findParam (fullDefs, "dotShape");
            const auto* ff = findParam (fullDefs, "fanFillStyle");
            const auto* fp = findParam (fullDefs, "fanPointerStyle");
            const auto* fa = findParam (fullDefs, "fanPeakArc");

            check (ds != nullptr && ds->choices.size() == 4
                   && ds->choices[0] == "Square"
                   && ds->choices[1] == "Glow"
                   && ds->choices[2] == "Radar Fan"
                   && ds->choices[3] == "Theme exclusive",
                   "StereoField dotShape exposes Square(0), Glow(1), Radar Fan(2), Theme exclusive(3)");
            check (ff != nullptr && ff->choices.size() == 4, "StereoField exposes 4 fanFillStyle choices");
            check (fp != nullptr && fp->choices.size() == 5, "StereoField exposes 5 fanPointerStyle choices");
            check (fa != nullptr && fa->kind == ParamDef::Kind::toggle, "StereoField exposes fanPeakArc toggle");

            // Secondary Radar Fan params hidden in Square (0), Glow (1), and Theme exclusive (3)
            sf.setFullParamValue ("dotShape", 0.0);
            check (ff != nullptr && ff->visibleIf && ! ff->visibleIf(), "fanFillStyle hidden in Square");
            check (fp != nullptr && fp->visibleIf && ! fp->visibleIf(), "fanPointerStyle hidden in Square");
            check (fa != nullptr && fa->visibleIf && ! fa->visibleIf(), "fanPeakArc hidden in Square");

            sf.setFullParamValue ("dotShape", 1.0);
            check (ff != nullptr && ff->visibleIf && ! ff->visibleIf(), "fanFillStyle hidden in Glow");

            sf.setFullParamValue ("dotShape", 3.0);
            check (sf.isThemeExclusive(), "dotShape=3 activates Theme exclusive");
            check (ff != nullptr && ff->visibleIf && ! ff->visibleIf(), "fanFillStyle hidden in Theme exclusive");

            // Secondary Radar Fan params visible in Radar Fan (2)
            sf.setFullParamValue ("dotShape", 2.0);
            check (! sf.isThemeExclusive() && juce::roundToInt (sf.getFullParamValue ("dotShape")) == 2,
                   "dotShape=2 activates permanent Radar Fan mode");
            check (ff != nullptr && ff->visibleIf && ff->visibleIf(), "fanFillStyle visible in Radar Fan");
            check (fp != nullptr && fp->visibleIf && fp->visibleIf(), "fanPointerStyle visible in Radar Fan");
            check (fa != nullptr && fa->visibleIf && fa->visibleIf(), "fanPeakArc visible in Radar Fan");

            // Persistence roundtrip of all new Radar Fan params
            sf.setFullParamValue ("fanFillStyle", 3.0);    // Ribbon
            sf.setFullParamValue ("fanPointerStyle", 3.0); // Bracket
            sf.setFullParamValue ("fanPeakArc", 0.0);
            const auto saved = sf.savePersistentState();

            StereoFieldModule restored (hub);
            restored.restorePersistentState (saved);
            check (! restored.isThemeExclusive()
                   && juce::roundToInt (restored.getFullParamValue ("dotShape")) == 2
                   && juce::roundToInt (restored.getFullParamValue ("fanFillStyle")) == 3
                   && juce::roundToInt (restored.getFullParamValue ("fanPointerStyle")) == 3
                   && restored.getFullParamValue ("fanPeakArc") < 0.5,
                   "StereoField Radar Fan mode & all new parameters roundtrip cleanly");

            // Legacy state backward compatibility (dotShape=0/1 without fan* keys)
            juce::ValueTree legacy ("state");
            legacy.setProperty ("dotShape", 1, nullptr);
            restored.restoreModuleSpecificState (legacy);
            check (juce::roundToInt (restored.getParamValue ("dotShape")) == 1
                   && juce::roundToInt (restored.getParamValue ("fanFillStyle")) == 0
                   && juce::roundToInt (restored.getParamValue ("fanPointerStyle")) == 0
                   && restored.getParamValue ("fanPeakArc") >= 0.5,
                   "Legacy StereoField state keeps dotShape=1 and defaults new Radar Fan params safely");
        }

        // Helper: feed lively, wide musical stereo signal (centered bass + wide mid chorus + right-leaning melody + stereo sparkle)
        auto feedMusicalStereo = [] (StereoFieldModule& sf, int numFrames, float panBias = 0.24f)
        {
            constexpr double fs = 48000.0;
            constexpr double twoPi = 6.28318530717958647692;
            constexpr int N = (int) AnalyserHub::oscilloscopeBufferSize;
            AnalyserHub::FrameSnapshot frame {};
            frame.activeMask = 1u << (int) AnalyserHub::Kind::Oscilloscope;
            frame.dtSec = 1.0f / 60.0f;

            for (int f = 0; f < numFrames; ++f)
            {
                frame.timeSec = (double) f / 60.0;
                const float beatEnv = (f % 24 < 6) ? std::exp (-0.38f * (float) (f % 24)) : 0.08f;
                const float swell = 0.65f + 0.35f * std::sin (0.14f * (float) f);
                const float panL = juce::jlimit (0.15f, 1.0f, 0.85f - panBias * 0.65f);
                const float panR = juce::jlimit (0.15f, 1.0f, 0.85f + panBias * 0.65f);

                for (int i = 0; i < N; ++i)
                {
                    const double t = ((double) f * 800.0 + (double) i) / fs;
                    // Centered bass foundation (82 Hz)
                    const float bass = beatEnv * 0.44f * (float) std::sin (twoPi * 82.4 * t);
                    // Wide stereo mid synth chord (310 Hz L / 465 Hz R with slight phase offset)
                    const float midL = swell * 0.34f * (float) std::sin (twoPi * 310.0 * t + 0.25)
                                     + 0.22f * (float) std::sin (twoPi * 620.0 * t);
                    const float midR = swell * 0.38f * (float) std::sin (twoPi * 465.0 * t + 1.45)
                                     + 0.26f * (float) std::sin (twoPi * 740.0 * t);
                    // High stereo shimmer & panned lead (2.6 kHz / 4.2 kHz)
                    const float hiL  = 0.20f * (float) std::sin (twoPi * 2650.0 * t) * (0.5f + 0.5f * std::sin (0.21f * (float) f));
                    const float hiR  = 0.34f * (float) std::sin (twoPi * 3840.0 * t) * (0.6f + 0.4f * std::cos (0.19f * (float) f));

                    frame.oscL[(size_t) i] = juce::jlimit (-0.98f, 0.98f, bass + panL * midL + hiL);
                    frame.oscR[(size_t) i] = juce::jlimit (-0.98f, 0.98f, bass + panR * midR + hiR);
                }
                sf.onFrame (frame);
            }
        };

        auto renderSf = [] (StereoFieldModule& sf, int w, int h) -> juce::Image
        {
            sf.setBounds (0, 0, w, h);
            juce::Image img (juce::Image::ARGB, w, h, true, juce::SoftwareImageType());
            juce::Graphics g (img);
            g.fillAll (PinkXP::face);
            sf.paintEntireComponent (g, false);
            return img;
        };

        auto hashImg = [] (const juce::Image& img) -> juce::uint64
        {
            juce::uint64 h = 14695981039346656037ull;
            for (int y = 0; y < img.getHeight(); ++y)
                for (int x = 0; x < img.getWidth(); ++x)
                    h = (h ^ (juce::uint64) img.getPixelAt (x, y).getARGB()) * 1099511628211ull;
            return h;
        };

        auto hashGlVerts = [] (const StereoFieldModule& sf) -> juce::uint64
        {
            const auto snap = sf.getGlSnapshot();
            if (snap == nullptr || snap->vertices.empty()) return 0ull;
            juce::uint64 h = 14695981039346656037ull;
            bool allFinite = true;
            for (float v : snap->vertices)
            {
                if (! std::isfinite (v)) { allFinite = false; break; }
                const int q = juce::roundToInt (v * 100.0f);
                h = (h ^ (juce::uint64) (juce::uint32) q) * 1099511628211ull;
            }
            return allFinite ? h : 0ull;
        };

        // 2. Verify all 4 Radar Fan fill styles, all 5 pointer styles, and Peak Hold Rim ON/OFF
        {
            StereoFieldModule sf (hub);
            sf.setVisible (true);
            sf.setBounds (0, 0, 310, 210);
            sf.setGlHostAvailable (true);
            sf.setFullParamValue ("dotShape", 2.0); // Radar Fan
            sf.setFullParamValue ("scatterColor", 1.0); // Dual Accent
            sf.setFullParamValue ("fanPeakArc", 1.0);
            feedMusicalStereo (sf, 42, 0.28f);

            // Check 4 fanFillStyle modes
            std::vector<juce::uint64> fillHashes;
            juce::Image fillImgs[4];
            for (int f = 0; f < 4; ++f)
            {
                sf.setFullParamValue ("fanFillStyle", (double) f);
                const auto vh = hashGlVerts (sf);
                check (vh != 0ull, "Radar Fan fillStyle produces finite non-empty GL geometry");
                fillImgs[f] = renderSf (sf, 310, 210);
                const auto ih = hashImg (fillImgs[f]);
                check (std::find (fillHashes.begin(), fillHashes.end(), ih) == fillHashes.end(),
                       "Each Radar Fan fillStyle (Dual Layer / Tri-Band / Outline / Ribbon) renders distinctly");
                fillHashes.push_back (ih);
            }

            // Check Peak Hold Rim OFF vs ON
            sf.setFullParamValue ("fanFillStyle", 0.0);
            sf.setFullParamValue ("fanPeakArc", 0.0);
            const auto imgPeakOff = renderSf (sf, 310, 210);
            check (hashImg (imgPeakOff) != fillHashes[0],
                   "Radar Fan Peak hold rim toggle visibly toggles outer peak-hold rim & ticks");

            // Check 5 fanPointerStyle modes
            sf.setFullParamValue ("fanPeakArc", 1.0);
            feedMusicalStereo (sf, 18, 0.30f);
            std::vector<juce::uint64> ptrHashes;
            juce::Image ptrImgs[5];
            for (int p = 0; p < 5; ++p)
            {
                sf.setFullParamValue ("fanPointerStyle", (double) p);
                const auto vh = hashGlVerts (sf);
                check (vh != 0ull, "Radar Fan pointerStyle produces finite non-empty GL geometry");
                ptrImgs[p] = renderSf (sf, 310, 210);
                const auto ih = hashImg (ptrImgs[p]);
                check (std::find (ptrHashes.begin(), ptrHashes.end(), ih) == ptrHashes.end(),
                       "Each Radar Fan pointerStyle (Needle / Arrow / Beacon / Bracket / Minimal) renders distinctly");
                ptrHashes.push_back (ih);
            }

            // Optional render: stereofield_radar_params.png
            if (renderOutDir.isNotEmpty())
            {
                juce::File outDir (renderOutDir);
                outDir.createDirectory();
                constexpr int tileW = 310, tileH = 210, gap = 12, lblH = 22, hdrH = 38;
                const int sheetW = gap + 5 * (tileW + gap);
                const int sheetH = hdrH + gap + 2 * (tileH + lblH + gap);
                juce::Image sheet (juce::Image::ARGB, sheetW, sheetH, true, juce::SoftwareImageType());
                juce::Graphics g (sheet);
                g.fillAll (juce::Colour (0xff14161e));
                g.setColour (juce::Colours::white);
                g.setFont (juce::FontOptions (16.0f, juce::Font::bold));
                g.drawText ("StereoField - Permanent Radar Fan Mode: Fan Layering (Top) & Balance Pointers (Bottom)",
                            gap, 6, sheetW - 2 * gap, hdrH - 8, juce::Justification::centredLeft, false);

                const char* row1Labels[5] = {
                    "Fan: Dual Layer (Peak Rim ON)",
                    "Fan: Tri-Band (Low / Mid / High)",
                    "Fan: Outline (Contour Only)",
                    "Fan: Ribbon (RMS-to-Peak Band)",
                    "Fan: Dual Layer (Peak Rim OFF)"
                };
                const char* row2Labels[5] = {
                    "Pointer: Needle",
                    "Pointer: Arrow",
                    "Pointer: Beacon",
                    "Pointer: Bracket (Spread)",
                    "Pointer: Minimal"
                };

                auto drawTile = [&] (int col, int row, const juce::Image& im, const char* caption)
                {
                    const int x = gap + col * (tileW + gap);
                    const int y = hdrH + gap + row * (tileH + lblH + gap);
                    g.setColour (juce::Colour (0xff232836));
                    g.fillRect (x, y, tileW, lblH);
                    g.setColour (juce::Colour (0xffe8edf7));
                    g.setFont (juce::FontOptions (12.0f, juce::Font::bold));
                    g.drawText (caption, x + 6, y, tileW - 12, lblH, juce::Justification::centredLeft, false);
                    g.drawImageAt (im, x, y + lblH);
                    g.setColour (juce::Colour (0xff3c445c));
                    g.drawRect (x, y, tileW, lblH + tileH, 1);
                };

                for (int c = 0; c < 4; ++c) drawTile (c, 0, fillImgs[c], row1Labels[c]);
                drawTile (4, 0, imgPeakOff, row1Labels[4]);
                for (int c = 0; c < 5; ++c) drawTile (c, 1, ptrImgs[c], row2Labels[c]);

                auto outFile = outDir.getChildFile ("stereofield_radar_params.png");
                outFile.deleteFile();
                if (auto stream = outFile.createOutputStream())
                    juce::PNGImageFormat().writeImageToStream (sheet, *stream);
            }
        }

        // 3. Verify ALL 18 Brand-New Creative Packaged StereoField Theme Exclusive Themes
        {
            struct SkinEntry { PinkXP::SkinId id; int variant; const char* label; };
            static constexpr SkinEntry k18Skins[18] = {
                { PinkXP::SkinId::pixelClassic, 0, "00 Pixel Classic" },
                { PinkXP::SkinId::pinkXP,       0, "01 Classic Desktop" },
                { PinkXP::SkinId::pinkXP,       1, "02 Luna Desktop" },
                { PinkXP::SkinId::chrome,       0, "03 Mirror Silver" },
                { PinkXP::SkinId::chrome,       1, "04 Liquid Mercury" },
                { PinkXP::SkinId::modern,       0, "05 Paper White" },
                { PinkXP::SkinId::glass,        0, "06 Liquid Glass" },
                { PinkXP::SkinId::neon,         0, "07 Neon Cyber" },
                { PinkXP::SkinId::crt,          0, "08 CRT Terminal" },
                { PinkXP::SkinId::blueberryMD,  0, "09 Blueberry MD" },
                { PinkXP::SkinId::midnightVCD,  0, "10 Midnight VCD" },
                { PinkXP::SkinId::dolphinDeck,  0, "11 Dolphin Deck" },
                { PinkXP::SkinId::purikura,     0, "12 Purikura" },
                { PinkXP::SkinId::basementRave, 0, "13 B1 Rave" },
                { PinkXP::SkinId::flipPhone,    0, "14 Flip Phone" },
                { PinkXP::SkinId::airPop,       0, "15 Air Pop" },
                { PinkXP::SkinId::miniDV,       0, "16 Mini DV" },
                { PinkXP::SkinId::redline,      0, "17 Redline 02" }
            };

            StereoFieldModule sf (hub);
            sf.setVisible (true);
            sf.setBounds (0, 0, 316, 224);
            sf.setGlHostAvailable (true);
            sf.setFullParamValue ("dotShape", 3.0); // Theme exclusive
            feedMusicalStereo (sf, 46, 0.22f);

            // First check all 18 skins on the SAME fixed palette to prove genuine structural distinctness!
            std::vector<juce::uint64> fixedPaletteHashes;
            for (int i = 0; i < 18; ++i)
            {
                PinkXP::applySkinVariant (k18Skins[i].id, k18Skins[i].variant);
                PinkXP::applyTheme (PinkXP::ThemeId::blackPink);
                sf.forceRebuildGlSnapshot();
                const auto vh = hashGlVerts (sf);
                check (vh != 0ull, "StereoField Theme Exclusive skin emits finite non-empty GL vertex mesh");
                check (std::find (fixedPaletteHashes.begin(), fixedPaletteHashes.end(), vh) == fixedPaletteHashes.end(),
                       "Every one of the 18 StereoField Theme Exclusive skins has distinct geometry on an identical palette");
                fixedPaletteHashes.push_back (vh);

                // Also verify compact size & light palette safety
                PinkXP::applyTheme (PinkXP::ThemeId::paperGrey);
                const auto compactImg = renderSf (sf, 110, 74);
                check (hashImg (compactImg) != 0ull, "StereoField Theme Exclusive renders safely at compact size on light palette");
                sf.setBounds (0, 0, 316, 224);
            }
            check (fixedPaletteHashes.size() == 18, "All 18 StereoField Theme Exclusive skins verified");

            // Optional 6x3 contact sheet render with each theme's matching signature palette!
            if (renderOutDir.isNotEmpty())
            {
                juce::File outDir (renderOutDir);
                outDir.createDirectory();
                constexpr int cols = 6, rows = 3;
                constexpr int tileW = 316, tileH = 224, gap = 10, lblH = 22, hdrH = 38;
                const int sheetW = gap + cols * (tileW + gap);
                const int sheetH = hdrH + gap + rows * (tileH + lblH + gap);
                juce::Image sheet (juce::Image::ARGB, sheetW, sheetH, true, juce::SoftwareImageType());
                juce::Graphics g (sheet);
                g.fillAll (juce::Colour (0xff12141c));
                g.setColour (juce::Colours::white);
                g.setFont (juce::FontOptions (16.0f, juce::Font::bold));
                g.drawText ("StereoField - 18-Theme Creative Packaged Theme Exclusive Suite (Signature Palettes + Live Stereo Signal)",
                            gap, 6, sheetW - 2 * gap, hdrH - 8, juce::Justification::centredLeft, false);

                for (int i = 0; i < 18; ++i)
                {
                    PinkXP::applySkinVariant (k18Skins[i].id, k18Skins[i].variant);
                    PinkXP::applyMatchingSkinPalette();
                    // Advance a couple frames so animations sit at lively distinct phases
                    feedMusicalStereo (sf, 5, 0.24f * std::sin ((float) i * 0.7f));
                    const auto tile = renderSf (sf, tileW, tileH);

                    const int col = i % cols;
                    const int row = i / cols;
                    const int x = gap + col * (tileW + gap);
                    const int y = hdrH + gap + row * (tileH + lblH + gap);

                    g.setColour (juce::Colour (0xff212634));
                    g.fillRect (x, y, tileW, lblH);
                    g.setColour (juce::Colour (0xfff0f4fc));
                    g.setFont (juce::FontOptions (12.0f, juce::Font::bold));
                    g.drawText (k18Skins[i].label, x + 6, y, tileW - 12, lblH, juce::Justification::centredLeft, false);
                    g.drawImageAt (tile, x, y + lblH);
                    g.setColour (juce::Colour (0xff3c445c));
                    g.drawRect (x, y, tileW, lblH + tileH, 1);
                }

                auto outFile = outDir.getChildFile ("stereofield_exclusive_18.png");
                outFile.deleteFile();
                if (auto stream = outFile.createOutputStream())
                    juce::PNGImageFormat().writeImageToStream (sheet, *stream);
            }
        }

        PinkXP::applyBackdropMode (prevBackdrop);
        PinkXP::restoreSkin (prevSkin, prevXp, prevChrome);
        PinkXP::applyTheme (prevTheme);
    }
}

int main (int argc, char** argv)
{
    // Keep CI's last completed step visible even during GUI shutdown.
    std::setvbuf (stdout, nullptr, _IONBF, 0);
    y2k::test::ScopedTestGui juceInit;

    juce::String stereoFieldRenderDir;
    for (int i = 1; i < argc; ++i)
    {
        if (juce::String (argv[i]) == "--render-stereofield-v390" && i + 1 < argc)
            stereoFieldRenderDir = juce::String (argv[++i]);
    }

    testSerialization();
    testDevicePalettes();
    testThemeAnchorsAndDualAccent();
    testDarkAndLightPolarityMonotonicity();
    testPeakEnvelopeCoverage();
    StereoMapRenderTest::run();
    Spectrogram3DOrderTest::run();
    testAllModulesParamsAndPersistence();
    testPerModuleFftRulesAndSharedDeduplication();
    testSpectrogramContourAndLegacyParity();
    testStereoFieldRadarFanAndExclusiveSuite (stereoFieldRenderDir);
    testSpectrumDirections();
    Spectrogram3DOrderTest::checkFraming();

    if (gFailures == 0)
    {
        std::printf ("MODULE_PALETTE_TEST_ALL_OK\n");
        return 0;
    }

    std::fprintf (stderr, "MODULE_PALETTE_TEST_FAILED: %d failure(s)\n", gFailures);
    return 1;
}
