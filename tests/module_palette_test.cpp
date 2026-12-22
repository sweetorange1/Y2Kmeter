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
            s3d.setBounds (0, 0, 384, 256);
            s3d.buildParamDefs (defs);
            const auto* s3dFft   = findParam (defs, "fftMode");
            const auto* s3dStyle = findParam (defs, "renderStyle");
            const auto* s3dCam   = findParam (defs, "cameraPreset");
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
                auto& ms = juce::Desktop::getInstance().getMainMouseSource();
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
                juce::ValueTree legacyTree ("state");
                legacyTree.setProperty ("fftMode", 2, nullptr);
                s3dLegacy.restoreModuleSpecificState (legacyTree);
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
            Spectrogram3DModule s3d2 (hub);
            s3d2.restoreModuleSpecificState (s3d.saveModuleSpecificState());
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

        // 6. Orthogonal SkinId craft signatures on Spectrogram3D (all 6 skins produce distinct 3D stage renders on dark & light themes)
        {
            const auto prevSkin  = PinkXP::getCurrentSkin();
            const auto prevTheme = PinkXP::getCurrentThemeId();
            const PinkXP::SkinId allSkins[6] = {
                PinkXP::SkinId::pinkXP,
                PinkXP::SkinId::chrome,
                PinkXP::SkinId::modern,
                PinkXP::SkinId::glass,
                PinkXP::SkinId::neon,
                PinkXP::SkinId::crt
            };
            const PinkXP::ThemeId testThemes[2] = {
                PinkXP::ThemeId::blackPink,
                PinkXP::ThemeId::bubblegum
            };

            Spectrogram3DModule s3dCraft (hub);
            s3dCraft.setBounds (0, 0, 260, 180);
            s3dCraft.setParamValue ("showLabels", 0.0); // hash pure 3D stage geometry without font changes

            for (auto tid : testThemes)
            {
                PinkXP::applyTheme (tid);
                juce::uint64 hashes[6] = {};
                for (int si = 0; si < 6; ++si)
                {
                    PinkXP::applySkin (allSkins[si]);
                    juce::Image img (juce::Image::ARGB, 260, 180, true, juce::SoftwareImageType());
                    {
                        juce::Graphics g (img);
                        s3dCraft.paintEntireComponent (g, false);
                    }
                    juce::uint64 h = 14695981039346656037ull;
                    for (int y = 34; y < 164; y += 2)
                    {
                        for (int x = 20; x < 240; x += 2)
                        {
                            h ^= (juce::uint64) img.getPixelAt (x, y).getARGB();
                            h *= 1099511628211ull;
                        }
                    }
                    hashes[si] = h;
                }

                bool allDistinct = true;
                for (int a = 0; a < 6; ++a)
                    for (int b = a + 1; b < 6; ++b)
                        if (hashes[a] == hashes[b])
                            allDistinct = false;

                check (allDistinct,
                       "Spectrogram3D renders 6 distinct orthogonal 3D stage craft signatures across all 6 SkinIds");
            }

            PinkXP::applySkin (prevSkin);
            PinkXP::applyTheme (prevTheme);
        }

        hub.release (AnalyserHub::Kind::Spectrum);
    }
}

int main()
{
    juce::ScopedJuceInitialiser_GUI juceInit;

    testSerialization();
    testThemeAnchorsAndDualAccent();
    testDarkAndLightPolarityMonotonicity();
    testAllModulesParamsAndPersistence();
    testPerModuleFftRulesAndSharedDeduplication();

    if (gFailures == 0)
    {
        std::printf ("MODULE_PALETTE_TEST_ALL_OK\n");
        return 0;
    }

    std::fprintf (stderr, "MODULE_PALETTE_TEST_FAILED: %d failure(s)\n", gFailures);
    return 1;
}
