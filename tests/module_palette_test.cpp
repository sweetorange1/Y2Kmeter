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
#include <cmath>
#include <cstdio>
#include <vector>

#include "source/analysis/AnalyserHub.h"
#include "source/ui/ModuleControlDrawer.h"
#include "source/ui/PinkXPStyle.h"
#include "source/ui/SkinCraft.h"
#include "source/ui/palette/ModulePalette.h"
#include "source/ui/modules/LabRenderUtils.h"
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

    void testAllModulesParamsAndPersistence()
    {
        PinkXP::applyTheme (PinkXP::ThemeId::blackPink);
        AnalyserHub hub;
        hub.prepare (48000.0, 512);

        // 1. WaveformModule: orthogonal colorSource + 11-choice colorMap hidden in Sibilance mode
        {
            WaveformModule mod (hub);
            std::vector<ParamDef> defs;
            mod.buildParamDefs (defs);
            const auto* cs = findParam (defs, "colorSource");
            const auto* cm = findParam (defs, "colorMap");
            const auto* st = findParam (defs, "sibThreshold");
            check (cs != nullptr && cs->choices.size() == 3, "Waveform exposes 3 colorSource choices");
            check (cm != nullptr && cm->choices.size() == 11, "Waveform exposes 11 colorMap choices");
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

        // 3. Spectrogram & Spectrogram3D: 10 canonical choices + roundtrip + legacy migration
        {
            SpectrogramModule sg (hub);
            std::vector<ParamDef> defs;
            sg.buildParamDefs (defs);
            const auto* c = findParam (defs, "colour");
            check (c != nullptr && c->choices.size() == 10, "Spectrogram exposes 10 canonical choices");
            sg.setParamValue ("colour", 1.0); // Dual Accent
            const auto saved = sg.saveModuleSpecificState();
            SpectrogramModule sg2 (hub);
            sg2.restoreModuleSpecificState (saved);
            check (juce::roundToInt (sg2.getParamValue ("colour")) == 1, "Spectrogram roundtrip Dual Accent");

            Spectrogram3DModule sg3 (hub);
            defs.clear();
            sg3.buildParamDefs (defs);
            const auto* c3 = findParam (defs, "colourMode");
            check (c3 != nullptr && c3->choices.size() == 10, "Spectrogram3D exposes 10 canonical choices");
            sg3.setParamValue ("colourMode", 1.0); // Dual Accent
            const auto saved3 = sg3.saveModuleSpecificState();
            Spectrogram3DModule sg3b (hub);
            sg3b.restoreModuleSpecificState (saved3);
            check (juce::roundToInt (sg3b.getParamValue ("colourMode")) == 1, "Spectrogram3D roundtrip Dual Accent");
        }

        // 4. HarmonicRoll & VisualStage: 11 choices + legacy migration
        {
            HarmonicRollModule hr (hub);
            std::vector<ParamDef> defs;
            hr.buildParamDefs (defs);
            const auto* cm = findParam (defs, "colorMode");
            check (cm != nullptr && cm->choices.size() == 11, "HarmonicRoll exposes 11 colorMode choices");
            hr.setParamValue ("colorMode", 2.0); // Dual Accent
            const auto saved = hr.saveModuleSpecificState();
            HarmonicRollModule hr2 (hub);
            hr2.restoreModuleSpecificState (saved);
            check (juce::roundToInt (hr2.getParamValue ("colorMode")) == 2, "HarmonicRoll roundtrip Dual Accent");

            VisualStageModule vs (hub);
            defs.clear();
            vs.buildParamDefs (defs);
            const auto* pc = findParam (defs, "polar_color");
            check (pc != nullptr && pc->choices.size() == 11, "Polar Radar exposes 11 polar_color choices");
            juce::ValueTree legacyVs ("state");
            legacyVs.setProperty ("polar_color", 4, nullptr); // old Phosphor
            vs.restoreModuleSpecificState (legacyVs);
            check (juce::roundToInt (vs.getParamValue ("polar_color")) == 9,
                   "Polar Radar legacy polar_color=4 migrates cleanly to Phosphor (idx 9)");
        }

        // 5. Oscilloscope, StereoField, Phase: separate 3-Band toggle + 3 custom band colours + 7-choice scatterColor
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
                check (sc != nullptr && sc->choices.size() == 7 && ! sc->choices.contains ("3-Band"), tag);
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
                mod.setParamValue ("scatterColor", 5.0);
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
                check (juce::roundToInt (mod.getParamValue ("scatterColor")) == 5, tag);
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
                check (juce::roundToInt (mod.getParamValue ("scatterColor")) == 5, tag);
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
                check (wc != nullptr && wc->choices.size() == 6, "Oscilloscope exposes 6 waveColor choices");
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
                if (drawer.hasTabs())
                {
                    for (int t = 0; t < drawer.getTabCount(); ++t)
                        if (drawer.getTabName (t) == "Colour")
                            drawer.selectTab (t);
                }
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
            }

            PhaseModule ph (hub);
            ph.setParamValue ("gonioStyle", 1.0); // Trace mode (Bug B5!)
            verifyScatterModule (ph, "Phase Trace 3-Band toggle + custom band colours (Bug B5)");
        }

        // 6. StereoMap, VuMeter, Loudness, Dynamics
        {
            StereoMapModule sm (hub);
            std::vector<ParamDef> defs;
            sm.buildParamDefs (defs);
            const auto* smC = findParam (defs, "colorMode");
            check (smC != nullptr && smC->choices.size() == 3, "StereoMap exposes 3 colorMode choices");
            sm.setParamValue ("colorMode", 1.0); // Dual Accent
            const auto smSaved = sm.saveModuleSpecificState();
            StereoMapModule sm2 (hub);
            sm2.restoreModuleSpecificState (smSaved);
            check (juce::roundToInt (sm2.getParamValue ("colorMode")) == 1, "StereoMap roundtrip Dual Accent");

            VuMeterModule vu (hub);
            defs.clear();
            vu.buildParamDefs (defs);
            const auto* vuC = findParam (defs, "colorMap");
            check (vuC != nullptr && vuC->choices.size() == 6, "VuMeter exposes 6 colorMap choices");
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
            check (ldC != nullptr && ldC->choices.size() == 3, "Loudness exposes 3 colorMode choices");
            ld.setParamValue ("colorMode", 2.0); // Studio
            const auto ldSaved = ld.saveModuleSpecificState();
            LoudnessModule ld2 (hub);
            ld2.restoreModuleSpecificState (ldSaved);
            check (juce::roundToInt (ld2.getParamValue ("colorMode")) == 2, "Loudness roundtrip Studio");

            DynamicsModule dyn (hub);
            defs.clear();
            dyn.buildParamDefs (defs);
            const auto* dynC = findParam (defs, "colorMode");
            check (dynC != nullptr && dynC->choices.size() == 3, "Dynamics exposes 3 colorMode choices");
            dyn.setParamValue ("colorMode", 1.0); // Dual Accent
            const auto dynSaved = dyn.saveModuleSpecificState();
            DynamicsModule dyn2 (hub);
            dyn2.restoreModuleSpecificState (dynSaved);
            check (juce::roundToInt (dyn2.getParamValue ("colorMode")) == 1, "Dynamics roundtrip Dual Accent");
        }
    }
}

int main()
{
    juce::ScopedJuceInitialiser_GUI juceInit;

    testSerialization();
    testThemeAnchorsAndDualAccent();
    testDarkAndLightPolarityMonotonicity();
    testAllModulesParamsAndPersistence();

    if (gFailures == 0)
    {
        std::printf ("MODULE_PALETTE_TEST_ALL_OK\n");
        return 0;
    }

    std::fprintf (stderr, "MODULE_PALETTE_TEST_FAILED: %d failure(s)\n", gFailures);
    return 1;
}
