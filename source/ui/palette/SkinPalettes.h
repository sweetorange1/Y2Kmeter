#pragma once

#include "source/ui/PinkXPStyle.h"
#include "source/ui/palette/PaletteGenerator.h"
#include <optional>

namespace PinkXP
{
    namespace skinPaletteDetail
    {
        struct Recipe
        {
            SkinId skin;
            int variant;
            const char* name;
            y2kpal::Brightness brightness;
            float vibe, tint, neon;
            y2kpal::Harmony harmony;
            y2kpal::Pattern pattern;
            std::uint32_t accent, secondary, desktop, surface, control, chart;
            // A pair of explicit inks is optional. Existing recipes keep the
            // generator's contrast rules, including any legacy overrides.
            std::uint32_t text = 0, onAccent = 0;
        };

        // The colour roles remain editable in Palette Studio. A separate chart
        // anchor keeps the accent for peaks from shifting the whole meter ramp.
        inline constexpr Recipe recipes[] {
            { SkinId::pinkXP, 0, "Classic Desktop", y2kpal::Brightness::Light,
              1.28f, 1.68f, .00f, y2kpal::Harmony::Analogous, y2kpal::Pattern::Checker,
              0x000080, 0x000080, 0x008080, 0xffffff, 0xc0c0c0, 0x007472 },
            { SkinId::pinkXP, 1, "Luna Desktop", y2kpal::Brightness::Light,
              1.55f, 1.60f, .23f, y2kpal::Harmony::Triad, y2kpal::Pattern::BigDots,
              0x0054e3, 0x2c801d, 0x4276ab, 0xfdfdff, 0xece9d8, 0x135cc9 },
            { SkinId::chrome, 0, "Mirror Silver", y2kpal::Brightness::Light,
              1.24f, .48f, .32f, y2kpal::Harmony::Analogous, y2kpal::Pattern::DiagStripes,
              0x155b89, 0x6335c8, 0xb4c5d9, 0xf5faff, 0xdce5ef, 0x006ba3 },
            { SkinId::chrome, 1, "Liquid Mercury", y2kpal::Brightness::Dark,
              1.25f, .76f, .46f, y2kpal::Harmony::Triad, y2kpal::Pattern::ScanGrid,
              0xbfc6ff, 0xc4fa42, 0x090b15, 0x101421, 0x242939, 0x91b2ee },
            { SkinId::modern, 0, "Paper White", y2kpal::Brightness::Light,
              1.40f, .10f, .04f, y2kpal::Harmony::Mono, y2kpal::Pattern::ScanGrid,
              0x151a1b, 0xf24718, 0xe9e9e4, 0xfbfaf6, 0xfafaf8, 0x343434 },
            { SkinId::glass, 0, "Liquid Glass", y2kpal::Brightness::Dark,
              1.42f, 1.18f, .38f, y2kpal::Harmony::Split, y2kpal::Pattern::Bubbles,
              0xf798db, 0x60f3dc, 0x131534, 0x111629, 0x262b48, 0xad9bff },
            { SkinId::blueberryMD, 0, "Blueberry MD", y2kpal::Brightness::Dark,
              1.62f, 1.50f, .30f, y2kpal::Harmony::Triad, y2kpal::Pattern::DiagStripes,
              0xbda4ff, 0xd4ff4a, 0x623ad1, 0x131947, 0x4a2d94, 0x54f4fe, 0xf4f6ff, 0x171033 },
            { SkinId::midnightVCD, 0, "Midnight VCD", y2kpal::Brightness::Dark,
              1.82f, 1.75f, .05f, y2kpal::Harmony::Split, y2kpal::Pattern::ScanGrid,
              0x47ff91, 0xfff23c, 0x041295, 0x0718cd, 0x0616b5, 0xfff23c, 0xffffff, 0x040530 },
            { SkinId::dolphinDeck, 0, "Dolphin Deck", y2kpal::Brightness::Dark,
              1.66f, 1.21f, .68f, y2kpal::Harmony::Complementary, y2kpal::Pattern::Zigzag,
              0x65faff, 0xff8838, 0x050911, 0x050c16, 0x182638, 0x65faff, 0xe8fdff, 0x050c16 },
            { SkinId::purikura, 0, "Shibuya Purikura", y2kpal::Brightness::Light,
              1.86f, 1.22f, .10f, y2kpal::Harmony::Triad, y2kpal::Pattern::Hearts,
              0xf52a89, 0x00bcbe, 0xff80bf, 0xfffbe9, 0xffcee8, 0xd91170, 0x2b0d35, 0x17041c },
            { SkinId::basementRave, 0, "B1 Rave", y2kpal::Brightness::Light,
              1.78f, 1.98f, .01f, y2kpal::Harmony::Split, y2kpal::Pattern::CrossHatch,
              0x10100a, 0xff4823, 0xafc715, 0xdcff21, 0xccf21a, 0x10100a, 0x10100a, 0xdcff21 },
            { SkinId::flipPhone, 0, "Flip Phone", y2kpal::Brightness::Light,
              1.08f, 1.60f, .00f, y2kpal::Harmony::Mono, y2kpal::Pattern::ScanGrid,
              0x162711, 0x405122, 0x7f924a, 0xc3d878, 0xb1ca6a, 0x162711, 0x162711, 0xc3d878 },
            { SkinId::airPop, 0, "Air Pop", y2kpal::Brightness::Light,
              1.45f, 1.22f, .14f, y2kpal::Harmony::Complementary, y2kpal::Pattern::Bubbles,
              0xff418b, 0x03c7be, 0x61afaf, 0xe2ffff, 0x9fede6, 0x008f96, 0x063947, 0x261126 },
            { SkinId::miniDV, 0, "Mini DV", y2kpal::Brightness::Dark,
              1.18f, .42f, .05f, y2kpal::Harmony::Split, y2kpal::Pattern::ScanGrid,
              0xffb625, 0x9edfe3, 0x393b41, 0x10171b, 0x5a5c65, 0x9edfe3, 0xf4faed, 0x151820 },
            { SkinId::redline, 0, "Redline 02", y2kpal::Brightness::Dark,
              1.55f, .56f, .06f, y2kpal::Harmony::Analogous, y2kpal::Pattern::CrossHatch,
              0xff5024, 0xffcb42, 0x8d8278, 0x1c1b20, 0x373339, 0xffcb42, 0xf5e9cf, 0x160d09 }
        };

        inline const Recipe* find (SkinId skin, int variant) noexcept
        {
            for (const auto& recipe : recipes)
                if (recipe.skin == skin && recipe.variant == variant)
                    return &recipe;
            return nullptr;
        }

        inline const y2kpal::BuiltinPresetDef* builtin (SkinId skin, int variant)
        {
            if (variant != 0) return nullptr;
            if (skin == SkinId::pixelClassic) return y2kpal::findBuiltinPresetSpec ((int) ThemeId::blackPink);
            if (skin == SkinId::neon) return y2kpal::findBuiltinPresetSpec ((int) ThemeId::cyberLilac);
            if (skin == SkinId::crt)  return y2kpal::findBuiltinPresetSpec ((int) ThemeId::jungle);
            return nullptr;
        }

        constexpr y2kpal::Rgb8 rgb (std::uint32_t value) noexcept
        {
            return { static_cast<std::uint8_t> (value >> 16),
                     static_cast<std::uint8_t> (value >> 8),
                     static_cast<std::uint8_t> (value) };
        }
    }

    // Recognise the editable colours after a save or Workshop round trip too.
    inline bool usesDesktopPair() noexcept
    {
        for (const auto& recipe : skinPaletteDetail::recipes)
            if (recipe.skin == SkinId::pinkXP && face == juce::Colour (0xff000000u | recipe.control)
                && sel == juce::Colour (0xff000000u | recipe.accent))
                return true;
        return false;
    }

    inline bool usesPaperPair() noexcept
    {
        const auto* paper = skinPaletteDetail::find (SkinId::modern, 0);
        return paper != nullptr && face == juce::Colour (0xff000000u | paper->control)
            && chartAnchor == juce::Colour (0xff000000u | paper->chart)
            && sel == juce::Colour (0xff000000u | paper->accent);
    }

    inline std::optional<y2kpal::ThemeSpec> skinPaletteSpec (SkinId skin, int variant)
    {
        if (const auto* p = skinPaletteDetail::builtin (skin, variant))
            return p->spec;
        const auto* r = skinPaletteDetail::find (skin, variant);
        if (r == nullptr)
            return std::nullopt;

        using y2kpal::Role;
        y2kpal::ThemeSpec spec;
        spec.hue = skin == SkinId::modern ? 216.0f
                                         : y2kpal::rgbToOkLch (skinPaletteDetail::rgb (r->chart)).H;
        spec.brightness = r->brightness;
        spec.vibe = r->vibe;
        spec.bgTint = r->tint;
        spec.neon = r->neon;
        spec.harmony = r->harmony;
        spec.pattern = r->pattern;
        const auto set = [&] (Role role, std::uint32_t value)
        {
            spec.overrides[static_cast<std::size_t> (role)] = { true, skinPaletteDetail::rgb (value) };
        };
        set (Role::Accent, r->accent);
        set (Role::Accent2, r->secondary);
        set (Role::Background, r->desktop);
        set (Role::Surface, r->surface);
        set (Role::Control, r->control);
        set (Role::Chart, r->chart);
        if (r->text != 0)     set (Role::Text, r->text);
        if (r->onAccent != 0) set (Role::OnAccent, r->onAccent);
        if (skin == SkinId::modern)
            set (Role::Text, 0x151a1b);
        if (skin == SkinId::pinkXP)
        {
            set (Role::Text, 0x000000);
            set (Role::OnAccent, 0xffffff);
        }
        return spec.quantized();
    }

    inline bool isSkinPaletteName (const juce::String& name)
    {
        for (const auto& recipe : skinPaletteDetail::recipes)
            if (name == recipe.name)
                return true;
        return false;
    }

    inline juce::String skinPaletteName (SkinId skin, int variant)
    {
        if (const auto* p = skinPaletteDetail::builtin (skin, variant))
            return juce::String::fromUTF8 (p->displayName);
        if (const auto* r = skinPaletteDetail::find (skin, variant))
            return r->name;
        return {};
    }
}
