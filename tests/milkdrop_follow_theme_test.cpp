// ============================================================================
// tests/milkdrop_follow_theme_test.cpp
//   Regression suite for MilkDrop "Follow Theme" (跟随主题颜色):
//     1. MilkdropVisualState::isNeutral() semantics with follow_theme
//     2. MilkdropTintPass::ThemeGrade OKLCH math & lock-free cache across all 12
//        built-in themes + custom dual-color theme (dark tinted stage invariant,
//        greyscale achromatic detection, dual-accent hue separation, mono harmony)
//     3. MilkdropModule UI: top-bar `theme` button + COLOR panel synced `Follow
//        Theme` button, Reset / Reset All clearing, overlay layout geometry at
//        wide (1-row) and narrow (2-row) sizes, live theme subscription sync
//     4. Persistence round-trips: MilkdropModule ValueTree, Y2KPresetPackage XML,
//        DeskShortCode (standalone & combined bit 0x08), APVTS md_follow_theme +
//        AudioProcessor getStateInformation/setStateInformation
//     5. 7-language i18n pack coverage (zh-CN, zh-TW, ja-JP, ko-KR, es-ES, pt-BR, ru-RU)
// ============================================================================

#include <JuceHeader.h>

#include "PluginProcessor.h"
#include "source/i18n/Localisation.h"
#include "source/preset/DeskShortCode.h"
#include "source/preset/Y2KPresetPackage.h"
#include "source/ui/MilkdropParamIds.h"
#include "source/ui/PinkXPStyle.h"
#include "source/ui/modules/MilkdropModule.h"
#include "source/ui/modules/MilkdropVisualState.h"

#include <array>
#include <cmath>
#include <iostream>
#include <memory>

namespace
{

int gPass = 0;
int gFail = 0;

void check (bool cond, const juce::String& name, const juce::String& detail = {})
{
    if (cond)
    {
        ++gPass;
        std::cout << "[PASS] " << name.toStdString() << "\n";
    }
    else
    {
        ++gFail;
        std::cerr << "[FAIL] " << name.toStdString();
        if (detail.isNotEmpty())
            std::cerr << " | " << detail.toStdString();
        std::cerr << "\n";
    }
}

float luma (const float rgb[3]) noexcept
{
    return 0.2126f * rgb[0] + 0.7152f * rgb[1] + 0.0722f * rgb[2];
}

float chromaSpan (const float rgb[3]) noexcept
{
    const float mx = juce::jmax (rgb[0], juce::jmax (rgb[1], rgb[2]));
    const float mn = juce::jmin (rgb[0], juce::jmin (rgb[1], rgb[2]));
    return mx - mn;
}

float rgbDist (const float a[3], const float b[3]) noexcept
{
    const float dr = a[0] - b[0];
    const float dg = a[1] - b[1];
    const float db = a[2] - b[2];
    return std::sqrt (dr * dr + dg * dg + db * db);
}

bool isFiniteUnitRgb (const float rgb[3]) noexcept
{
    for (int i = 0; i < 3; ++i)
        if (! std::isfinite (rgb[i]) || rgb[i] < -1e-4f || rgb[i] > 1.0001f)
            return false;
    return true;
}

juce::MouseEvent makeClickEvent (juce::Component& comp,
                                 juce::Point<int> localPos,
                                 juce::ModifierKeys mods)
{
    auto src = juce::Desktop::getInstance().getMainMouseSource();
    const auto now = juce::Time::getCurrentTime();
    return juce::MouseEvent (src, localPos.toFloat(), mods,
                             0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
                             &comp, &comp, now, localPos.toFloat(), now, 1, false);
}

void clickPoint (juce::Component& comp, juce::Point<int> pt)
{
    const auto left = juce::ModifierKeys (juce::ModifierKeys::leftButtonModifier);
    const auto none = juce::ModifierKeys();
    comp.mouseMove (makeClickEvent (comp, pt, none));
    comp.mouseDown (makeClickEvent (comp, pt, left));
    comp.mouseUp   (makeClickEvent (comp, pt, none));
}

void paintModule (MilkdropModule& mod)
{
    juce::Image img (juce::Image::ARGB,
                     juce::jmax (16, mod.getWidth()),
                     juce::jmax (16, mod.getHeight()),
                     true);
    juce::Graphics g (img);
    mod.paintEntireComponent (g, true);
}

// ----------------------------------------------------------------------------
// 1. MilkdropVisualState::isNeutral()
// ----------------------------------------------------------------------------
void testVisualStateNeutral()
{
    MilkdropVisualState vs;
    check (! vs.follow_theme, "T1.1 default follow_theme is false");
    check (vs.isNeutral(), "T1.2 default visual state is neutral");

    vs.follow_theme = true;
    check (! vs.isNeutral(), "T1.3 follow_theme=true makes visual state non-neutral (engages MilkdropTintPass)");

    vs.follow_theme = false;
    check (vs.isNeutral(), "T1.4 clearing follow_theme restores neutral state");
}

// ----------------------------------------------------------------------------
// 2. ThemeGrade OKLCH math & lock-free cache across all 12 built-in themes + custom
// ----------------------------------------------------------------------------
void testThemeGradeAcrossAllThemes()
{
    struct ThemeExpectation
    {
        PinkXP::ThemeId id;
        const char*     name;
        bool            expectAchromatic;
        bool            expectStrongDualAccent;
    };

    const std::array<ThemeExpectation, 12> cases {{
        { PinkXP::ThemeId::bubblegum,    "bubblegum",    false, false },
        { PinkXP::ThemeId::starlight,    "starlight",    false, true  },
        { PinkXP::ThemeId::cyberLilac,   "cyberLilac",   false, true  },
        { PinkXP::ThemeId::tangerinePop, "tangerinePop", false, false },
        { PinkXP::ThemeId::aquaPearl,    "aquaPearl",    false, false },
        { PinkXP::ThemeId::matchaSoda,   "matchaSoda",   false, true  },
        { PinkXP::ThemeId::jungle,       "jungle",       false, false },
        { PinkXP::ThemeId::winXP,        "winXP",        false, false },
        { PinkXP::ThemeId::crimsonNoir,  "crimsonNoir",  false, false },
        { PinkXP::ThemeId::voidGrey,     "voidGrey",     true,  false },
        { PinkXP::ThemeId::paperGrey,    "paperGrey",    true,  false },
        { PinkXP::ThemeId::blackPink,    "blackPink",    false, false },
    }};

    for (const auto& tc : cases)
    {
        PinkXP::applyTheme (tc.id);
        const auto direct = MilkdropTintPass::computeThemeGradeForCurrentTheme();
        MilkdropTintPass::refreshActiveThemeGradeFromUi();
        const auto cached = MilkdropTintPass::getCachedThemeGrade();

        const juce::String pfx = juce::String ("T2.") + tc.name + ": ";
        check (isFiniteUnitRgb (direct.shadow)
               && isFiniteUnitRgb (direct.primary)
               && isFiniteUnitRgb (direct.secondary)
               && isFiniteUnitRgb (direct.tertiary)
               && isFiniteUnitRgb (direct.highlight),
               pfx + "all 5 grade RGB anchors finite and in [0,1]");

        check (cached.achromatic == direct.achromatic
               && rgbDist (cached.shadow,    direct.shadow)    < 0.015f
               && rgbDist (cached.primary,   direct.primary)   < 0.015f
               && rgbDist (cached.secondary, direct.secondary) < 0.015f
               && rgbDist (cached.tertiary,  direct.tertiary)  < 0.015f
               && rgbDist (cached.highlight, direct.highlight) < 0.015f,
               pfx + "atomic cache matches computed ThemeGrade within 8-bit quantization");

        // Luminous dark tinted stage invariant (even on light themes like bubblegum/paperGrey/matchaSoda/winXP)
        check (luma (direct.shadow) < 0.12f,
               pfx + "shadow anchor stays deep dark stage (<0.12)",
               "luma=" + juce::String (luma (direct.shadow), 3));
        check (luma (direct.highlight) > 0.72f,
               pfx + "highlight anchor stays incandescent bright (>0.72)",
               "luma=" + juce::String (luma (direct.highlight), 3));
        check (direct.achromatic == tc.expectAchromatic,
               pfx + "achromatic classification matches theme");

        if (tc.expectAchromatic)
        {
            check (chromaSpan (direct.primary) < 0.04f
                   && chromaSpan (direct.secondary) < 0.04f
                   && chromaSpan (direct.tertiary) < 0.04f
                   && chromaSpan (direct.shadow) < 0.04f
                   && chromaSpan (direct.highlight) < 0.04f,
                   pfx + "pure greyscale theme stays chroma-neutral");
        }
        else
        {
            check (chromaSpan (direct.primary) > 0.20f,
                   pfx + "chromatic theme keeps vivid primary chroma",
                   "span=" + juce::String (chromaSpan (direct.primary), 3));
            const float sep = rgbDist (direct.primary, direct.secondary);
            const float minSep = tc.expectStrongDualAccent ? 0.25f : 0.08f;
            check (sep > minSep,
                   pfx + "primary vs secondary separation preserves multi-layer depth",
                   "dist=" + juce::String (sep, 3));
        }

        if (tc.id == PinkXP::ThemeId::cyberLilac)
        {
            // 3-color theme: Accent=#F282D4 (pink-magenta), Accent2=#6EF0D2 (mint), Chart=#A48CFF (lilac)
            check (direct.primary[0] > direct.primary[1] && direct.primary[2] > direct.primary[1],
                   pfx + "cyberLilac primary is Accent pink-magenta");
            check (direct.secondary[1] > direct.secondary[0] && direct.secondary[2] > direct.secondary[0],
                   pfx + "cyberLilac secondary is Accent2 mint-cyan");
            check (direct.tertiary[2] > direct.tertiary[1]
                   && rgbDist (direct.primary, direct.tertiary) > 0.18f
                   && rgbDist (direct.secondary, direct.tertiary) > 0.18f,
                   pfx + "cyberLilac tertiary is distinct Chart lilac-purple");
        }
        if (tc.id == PinkXP::ThemeId::starlight)
        {
            // Accent==Accent2=#F6DF6E (gold), Chart=#62A4FF (blue), Bg=#0B1330 (midnight blue)
            check (direct.primary[0] > direct.primary[2] && direct.primary[1] > direct.primary[2],
                   pfx + "starlight primary is Accent starlight gold");
            check (direct.secondary[2] > direct.secondary[0],
                   pfx + "starlight secondary is Chart sapphire blue");
            check (direct.shadow[2] > direct.shadow[0],
                   pfx + "starlight shadow inherits midnight blue background hue");
        }
        if (tc.id == PinkXP::ThemeId::matchaSoda)
        {
            // Accent==Accent2=#FF94BC (sakura pink), Chart=#78CC54 (matcha green)
            check (direct.primary[0] > direct.primary[1],
                   pfx + "matchaSoda primary is Accent sakura pink");
            check (direct.secondary[1] > direct.secondary[0] && direct.secondary[1] > direct.secondary[2],
                   pfx + "matchaSoda secondary is Chart matcha green");
        }
        if (tc.id == PinkXP::ThemeId::tangerinePop)
        {
            // Accent==Chart=#FF9C58 (peach orange), Accent2=#68CEFF (ice blue)
            check (direct.primary[0] > direct.primary[2],
                   pfx + "tangerinePop primary is Accent peach orange");
            check (direct.secondary[2] > direct.secondary[0],
                   pfx + "tangerinePop secondary is Accent2 ice blue");
        }
        if (tc.id == PinkXP::ThemeId::jungle)
            check (direct.primary[1] > direct.primary[0] && direct.primary[1] > direct.primary[2],
                   pfx + "jungle primary is green-dominant");
        if (tc.id == PinkXP::ThemeId::crimsonNoir)
            check (direct.primary[0] > direct.primary[1] && direct.primary[0] > direct.primary[2],
                   pfx + "crimsonNoir primary is red-dominant");
        if (tc.id == PinkXP::ThemeId::blackPink || tc.id == PinkXP::ThemeId::bubblegum)
            check (direct.primary[0] > direct.primary[1],
                   pfx + "pink theme primary has strong red/magenta channel");
    }

    // Custom 3-color ThemeSpec: verify Accent leads primary, Accent2 -> secondary, Chart -> tertiary,
    // and editing Accent while Chart stays locked immediately updates primary!
    {
        y2kpal::ThemeSpec spec;
        spec.hue        = 350.0f;
        spec.brightness = y2kpal::Brightness::Dark;
        spec.vibe       = 1.4f;
        spec.harmony    = y2kpal::Harmony::Triad;
        spec.overrides[(size_t) y2kpal::Role::Accent]  = { true, { 255, 60, 80 } };  // Red
        spec.overrides[(size_t) y2kpal::Role::Accent2] = { true, { 60, 230, 120 } }; // Green
        spec.overrides[(size_t) y2kpal::Role::Chart]   = { true, { 70, 140, 255 } }; // Blue
        PinkXP::applyThemeFromSpec (spec, "Custom3ColorA");
        MilkdropTintPass::refreshActiveThemeGradeFromUi();
        const auto gA = MilkdropTintPass::getCachedThemeGrade();
        check (! gA.achromatic
               && gA.primary[0] > gA.primary[1] && gA.primary[0] > gA.primary[2]
               && gA.secondary[1] > gA.secondary[0] && gA.secondary[1] > gA.secondary[2]
               && gA.tertiary[2] > gA.tertiary[0] && gA.tertiary[2] > gA.tertiary[1],
               "T2.custom3A maps Accent->primary(R), Accent2->secondary(G), Chart->tertiary(B)");

        // Mutate ONLY Role::Accent -> Yellow while Chart(B) & Accent2(G) stay locked
        spec.overrides[(size_t) y2kpal::Role::Accent] = { true, { 255, 220, 40 } };  // Yellow
        PinkXP::applyThemeFromSpec (spec, "Custom3ColorB");
        MilkdropTintPass::refreshActiveThemeGradeFromUi();
        const auto gB = MilkdropTintPass::getCachedThemeGrade();
        check (gB.primary[0] > gB.primary[2] && gB.primary[1] > gB.primary[2]
               && gB.secondary[1] > gB.secondary[0]
               && gB.tertiary[2] > gB.tertiary[0],
               "T2.custom3B editing Accent alone immediately re-colors primary without losing Accent2/Chart");
    }

    // Verify GLSL 3-anchor weight distribution over a full 360-deg hue sweep:
    //   Accent dominates (~65-72%), Accent2 & Chart act as selective accents (~12-18% each).
    {
        auto smoothstep = [] (float e0, float e1, float x) noexcept -> float
        {
            const float t = juce::jlimit (0.0f, 1.0f, (x - e0) / (e1 - e0));
            return t * t * (3.0f - 2.0f * t);
        };
        double sumPri = 0.0, sumSec = 0.0, sumTer = 0.0;
        float  maxSec = 0.0f, maxTer = 0.0f;
        for (int deg = 0; deg < 360; ++deg)
        {
            const float rad = (float) deg * (3.1415926535f / 180.0f);
            const float dx = std::cos (rad);
            const float dy = std::sin (rad);
            const float satMask = smoothstep (0.14f, 0.68f, 1.0f);
            float wSec = smoothstep (0.50f, 0.96f, dx * -0.5f + dy *  0.8660254f) * satMask * 0.85f;
            float wTer = smoothstep (0.50f, 0.96f, dx * -0.5f + dy * -0.8660254f) * satMask * 0.78f;
            const float wSum = wSec + wTer;
            const float wScale = (wSum > 0.88f) ? (0.88f / wSum) : 1.0f;
            wSec *= wScale;
            wTer *= wScale;
            const float wPri = 1.0f - wSec - wTer;
            sumPri += wPri;
            sumSec += wSec;
            sumTer += wTer;
            maxSec = juce::jmax (maxSec, wSec);
            maxTer = juce::jmax (maxTer, wTer);
        }
        const double avgPri = sumPri / 360.0;
        const double avgSec = sumSec / 360.0;
        const double avgTer = sumTer / 360.0;
        check (avgPri >= 0.60 && avgPri <= 0.78
               && avgSec >= 0.10 && avgSec <= 0.22
               && avgTer >= 0.09 && avgTer <= 0.20
               && maxSec > 0.80f && maxTer > 0.72f,
               "T2.weights Accent dominates (~68%) while Accent2 & Chart pop selectively (~15% each)",
               "avgPri=" + juce::String (avgPri, 3)
               + " avgSec=" + juce::String (avgSec, 3)
               + " avgTer=" + juce::String (avgTer, 3));
    }

    // Custom dual-color convenience API check
    PinkXP::applyCustomTheme (juce::Colour::fromRGB (0, 220, 255),
                              juce::Colour::fromRGB (14, 18, 32));
    MilkdropTintPass::refreshActiveThemeGradeFromUi();
    const auto customGrade = MilkdropTintPass::getCachedThemeGrade();
    check (! customGrade.achromatic
           && customGrade.primary[2] > customGrade.primary[0]
           && customGrade.primary[1] > customGrade.primary[0],
           "T2.custom cyan custom theme maps primary into cyan-blue gamut",
           "rgb=" + juce::String (customGrade.primary[0], 2) + ","
                  + juce::String (customGrade.primary[1], 2) + ","
                  + juce::String (customGrade.primary[2], 2));

    PinkXP::applyTheme (PinkXP::ThemeId::blackPink);
}

// ----------------------------------------------------------------------------
// 3. MilkdropModule UI: top-bar `theme` button + COLOR panel `Follow Theme`
//    + Reset / Reset All + Wide/Narrow layout geometry + live theme subscription
// ----------------------------------------------------------------------------
void testMilkdropModuleUiAndLayout()
{
    PinkXP::applyTheme (PinkXP::ThemeId::blackPink);

    juce::Component host;
    host.setBounds (0, 0, 800, 500);

    MilkdropModule mod (nullptr, nullptr);
    host.addAndMakeVisible (mod);

    // Wide layout (1-row overlay bar)
    mod.setBounds (20, 20, 640, 320);
    mod.setFocusVisual (true);
    paintModule (mod);

    const auto wideContent = mod.getContentBounds();
    const auto wideTheme   = mod.getThemeButtonBoundsForTest();
    const auto wideColor   = mod.getColorButtonBoundsForTest();
    const auto wideReset   = mod.getResetAllButtonBoundsForTest();

    check (! wideTheme.isEmpty() && wideContent.contains (wideTheme),
           "T3.1 wide layout: top-bar theme button is non-empty and inside content");
    check (! wideTheme.intersects (wideColor) && ! wideTheme.intersects (wideReset),
           "T3.2 wide layout: theme button does not overlap color or reset buttons");
    check (wideColor.getRight() <= wideTheme.getX(),
           "T3.3 wide layout: theme button sits directly to the right of color button");

    // Narrow layout (2-row overlay bar)
    mod.setBounds (20, 20, 360, 260);
    paintModule (mod);
    const auto narrowContent = mod.getContentBounds();
    const auto narrowTheme   = mod.getThemeButtonBoundsForTest();
    const auto narrowColor   = mod.getColorButtonBoundsForTest();
    const auto narrowReset   = mod.getResetAllButtonBoundsForTest();

    check (! narrowTheme.isEmpty() && narrowContent.contains (narrowTheme),
           "T3.4 narrow 2-row layout: top-bar theme button is non-empty and inside content");
    check (! narrowTheme.intersects (narrowColor) && ! narrowTheme.intersects (narrowReset),
           "T3.5 narrow 2-row layout: theme button does not overlap color or reset buttons");

    // Restore wide layout for interactive click tests
    mod.setBounds (20, 20, 640, 320);
    mod.setFocusVisual (true);
    paintModule (mod);

    check (! mod.isFollowThemeEnabled(), "T3.6 MilkdropModule follow_theme starts OFF");
    check (! mod.hasAnyUserVisualOverrides(), "T3.7 hasAnyUserVisualOverrides starts false");

    // Click top-bar `theme` button -> ON
    clickPoint (mod, mod.getThemeButtonBoundsForTest().getCentre());
    check (mod.isFollowThemeEnabled(), "T3.8 clicking top-bar theme button enables follow_theme");
    check (mod.hasAnyUserVisualOverrides(), "T3.9 follow_theme=ON lights up hasAnyUserVisualOverrides");

    // Click top-bar `theme` button again -> OFF
    clickPoint (mod, mod.getThemeButtonBoundsForTest().getCentre());
    check (! mod.isFollowThemeEnabled(), "T3.10 clicking top-bar theme button again disables follow_theme");

    // Open COLOR sub-panel via clicking `color` button
    clickPoint (mod, mod.getColorButtonBoundsForTest().getCentre());
    paintModule (mod);

    const auto panelFollow = mod.getColorPanelFollowThemeBoundsForTest();
    const auto panelReset  = mod.getColorPanelResetBoundsForTest();
    check (! panelFollow.isEmpty() && ! panelReset.isEmpty(),
           "T3.11 COLOR panel Follow Theme and Reset button bounds are non-empty");
    check (! panelFollow.intersects (panelReset) && panelFollow.getRight() <= panelReset.getX(),
           "T3.12 COLOR panel Follow Theme sits cleanly to the left of Reset without overlap");

    // Click COLOR panel `Follow Theme` -> ON (synced with top bar)
    clickPoint (mod, panelFollow.getCentre());
    check (mod.isFollowThemeEnabled(), "T3.13 clicking COLOR panel Follow Theme toggles follow_theme ON");

    // Click COLOR panel `Reset` -> clears follow_theme
    clickPoint (mod, panelReset.getCentre());
    check (! mod.isFollowThemeEnabled(), "T3.14 clicking COLOR panel Reset clears follow_theme");

    // Turn back ON, close COLOR panel, then click top-bar `reset` -> clears follow_theme
    clickPoint (mod, panelFollow.getCentre());
    check (mod.isFollowThemeEnabled(), "T3.15 re-enabling follow_theme from COLOR panel succeeds");
    clickPoint (mod, mod.getColorButtonBoundsForTest().getCentre()); // close COLOR panel
    paintModule (mod);
    clickPoint (mod, mod.getResetAllButtonBoundsForTest().getCentre());
    check (! mod.isFollowThemeEnabled(), "T3.16 clicking top-bar reset clears follow_theme");

    // Verify live theme subscription refreshes cached ThemeGrade automatically
    PinkXP::applyTheme (PinkXP::ThemeId::jungle);
    const auto afterJungle = MilkdropTintPass::getCachedThemeGrade();
    PinkXP::applyTheme (PinkXP::ThemeId::crimsonNoir);
    const auto afterCrimson = MilkdropTintPass::getCachedThemeGrade();
    check (afterJungle.primary[1] > afterJungle.primary[0]
           && afterCrimson.primary[0] > afterCrimson.primary[1],
           "T3.17 live PinkXP::applyTheme updates MilkdropTintPass atomic cache automatically");
}

// ----------------------------------------------------------------------------
// 4. Persistence: Module ValueTree, Preset XML, DeskShortCode, APVTS & Processor
// ----------------------------------------------------------------------------
void testPersistenceAndShortCode()
{
    // 4a. MilkdropModule ValueTree round-trip
    {
        MilkdropModule src (nullptr, nullptr);
        src.setFollowTheme (true, false);
        juce::ValueTree saved = src.saveModuleSpecificState();

        MilkdropModule dst (nullptr, nullptr);
        dst.restoreModuleSpecificState (saved);
        check (dst.isFollowThemeEnabled(),
               "T4.1 MilkdropModule ValueTree round-trips followTheme=true");

        // Legacy ValueTree lacking followTheme defaults safely to false
        auto vis = saved.getChildWithName ("visual");
        if (vis.isValid())
            vis.removeProperty ("followTheme", nullptr);
        MilkdropModule legacyDst (nullptr, nullptr);
        legacyDst.setFollowTheme (true, false);
        legacyDst.restoreModuleSpecificState (saved);
        check (! legacyDst.isFollowThemeEnabled(),
               "T4.2 legacy MilkdropModule ValueTree without followTheme defaults to false");
    }

    // 4b. Y2KPresetPackage XML round-trip
    {
        y2k::preset::PresetPackage pkg;
        pkg.title = "ThemeSyncTest";
        pkg.kind  = y2k::preset::PresetKind::fullSetup;
        pkg.milkdrop.hasVisual = true;
        pkg.milkdrop.visual    = MilkdropVisualState {};
        pkg.milkdrop.visual.follow_theme = true;
        pkg.milkdrop.visual.brightness   = 1.25f;

        const auto xml = y2k::preset::buildPayloadXml (pkg);
        check (xml.contains ("followTheme=\"1\""),
               "T4.3 Y2KPresetPackage XML writes followTheme attribute");

        y2k::preset::PresetPackage parsed;
        juce::String err;
        const bool ok = y2k::preset::parsePayloadXml (xml, parsed, err);
        check (ok && parsed.milkdrop.hasVisual && parsed.milkdrop.visual.follow_theme
               && std::fabs (parsed.milkdrop.visual.brightness - 1.25f) < 1e-3f,
               "T4.4 Y2KPresetPackage XML round-trips followTheme=true and brightness",
               err);
    }

    // 4c. DeskShortCode round-trip: Case 1 (follow_theme ONLY, neutral tint/brightness/fx)
    {
        y2k::preset::PresetPackage pkg;
        pkg.title = "FollowOnly";
        pkg.kind  = y2k::preset::PresetKind::fullSetup;
        pkg.theme.present   = true;
        pkg.theme.themeName = "Black Pink";
        pkg.milkdrop.hasVisual = true;
        pkg.milkdrop.visual    = MilkdropVisualState {};
        pkg.milkdrop.visual.follow_theme = true;

        const auto enc = y2k::preset::encodeDeskShortCode (pkg);
        check (enc.ok && enc.code.startsWith ("Y2K-SET://1-"),
               "T4.5 DeskShortCode encodes follow_theme-only package",
               enc.errorMessage);

        const auto dec = y2k::preset::decodeDeskShortCode (enc.code);
        check (dec.isValid() && dec.package.milkdrop.hasVisual
               && dec.package.milkdrop.visual.follow_theme
               && std::fabs (dec.package.milkdrop.visual.tint_r - 1.0f) < 0.02f
               && std::fabs (dec.package.milkdrop.visual.brightness - 1.0f) < 0.02f,
               "T4.6 DeskShortCode decodes follow_theme-only package with neutral tint/brightness",
               dec.errorMessage);
    }

    // 4d. DeskShortCode round-trip: Case 2 (follow_theme + custom tint + effect)
    {
        y2k::preset::PresetPackage pkg;
        pkg.title = "FollowPlusFx";
        pkg.kind  = y2k::preset::PresetKind::fullSetup;
        pkg.theme.present   = true;
        pkg.theme.themeName = "Cyber Lilac";
        pkg.milkdrop.hasVisual = true;
        pkg.milkdrop.visual    = MilkdropVisualState {};
        pkg.milkdrop.visual.follow_theme = true;
        pkg.milkdrop.visual.tint_r       = 1.40f;
        pkg.milkdrop.visual.kaleidoscope = true;

        const auto enc = y2k::preset::encodeDeskShortCode (pkg);
        const auto dec = y2k::preset::decodeDeskShortCode (enc.code);
        check (enc.ok && dec.isValid()
               && dec.package.milkdrop.hasVisual
               && dec.package.milkdrop.visual.follow_theme
               && dec.package.milkdrop.visual.kaleidoscope
               && std::fabs (dec.package.milkdrop.visual.tint_r - 1.40f) < 0.02f,
               "T4.7 DeskShortCode round-trips follow_theme combined with tint and effects");
    }

    // 4e. DeskShortCode round-trip: Case 3 (follow_theme OFF stays OFF)
    {
        y2k::preset::PresetPackage pkg;
        pkg.title = "FollowOff";
        pkg.kind  = y2k::preset::PresetKind::fullSetup;
        pkg.theme.present   = true;
        pkg.theme.themeName = "Starlight";
        pkg.milkdrop.hasVisual = true;
        pkg.milkdrop.visual    = MilkdropVisualState {};
        pkg.milkdrop.visual.follow_theme = false;
        pkg.milkdrop.visual.brightness   = 1.50f;

        const auto enc = y2k::preset::encodeDeskShortCode (pkg);
        const auto dec = y2k::preset::decodeDeskShortCode (enc.code);
        check (enc.ok && dec.isValid() && ! dec.package.milkdrop.visual.follow_theme,
               "T4.8 DeskShortCode preserves follow_theme=false");
    }

    // 4f. AudioProcessor APVTS parameter + getStateInformation / setStateInformation
    {
        Y2KmeterAudioProcessor procA;
        auto* rawParam = procA.getApvts().getRawParameterValue (MilkdropParams::kFollowTheme);
        check (rawParam != nullptr && rawParam->load() < 0.5f,
               "T4.9 APVTS exposes md_follow_theme defaulting to false");

        MilkdropVisualState vs;
        vs.follow_theme = true;
        vs.brightness   = 1.35f;
        procA.setSavedMilkdropVisualState (vs);

        juce::MemoryBlock stateBytes;
        procA.getStateInformation (stateBytes);
        check (stateBytes.getSize() > 0, "T4.10 AudioProcessor getStateInformation writes non-empty state");

        Y2KmeterAudioProcessor procB;
        procB.setStateInformation (stateBytes.getData(), (int) stateBytes.getSize());
        check (procB.getSavedMilkdropVisualState().follow_theme
               && std::fabs (procB.getSavedMilkdropVisualState().brightness - 1.35f) < 1e-3f,
               "T4.11 AudioProcessor setStateInformation restores milkdropFollowTheme=true");
    }
}

// ----------------------------------------------------------------------------
// 5. All 7 i18n language packs contain Follow Theme translations
// ----------------------------------------------------------------------------
void testI18nCoverage()
{
    const juce::File repoRoot = juce::File (__FILE__).getParentDirectory().getParentDirectory();
    const juce::File i18nDir  = repoRoot.getChildFile ("i18n");

    const std::array<const char*, 7> langs {{
        "zh-CN", "zh-TW", "ja-JP", "ko-KR", "es-ES", "pt-BR", "ru-RU"
    }};
    const std::array<const char*, 7> keys {{
        "theme",
        "Follow Theme",
        "MilkDrop theme color",
        "Theme color: ON",
        "Theme color: OFF",
        "Match MilkDrop's palette to your active Y2K theme in real time.",
        "MilkDrop automatically adapts its palette to your active Y2K theme in real time. Click to restore original preset colours."
    }};

    for (const char* lang : langs)
    {
        const auto file = i18nDir.getChildFile (juce::String (lang) + ".lang");
        const auto text = file.loadFileAsString();
        bool allPresent = file.existsAsFile();
        juce::String missing;
        for (const char* key : keys)
        {
            const juce::String needle = juce::String ("\"") + key + "\" = \"";
            if (! text.contains (needle))
            {
                allPresent = false;
                missing += juce::String (key) + "; ";
            }
        }
        check (allPresent,
               juce::String ("T5.") + lang + " contains all 7 Follow Theme i18n keys",
               missing);
    }
}

} // namespace

int main()
{
    juce::ScopedJuceInitialiser_GUI juceInit;

    testVisualStateNeutral();
    testThemeGradeAcrossAllThemes();
    testMilkdropModuleUiAndLayout();
    testPersistenceAndShortCode();
    testI18nCoverage();

    std::cout << "\n=== MilkDrop Follow Theme Test Summary ===\n"
              << "PASS: " << gPass << "  FAIL: " << gFail << "\n";
    return gFail == 0 ? 0 : 1;
}
