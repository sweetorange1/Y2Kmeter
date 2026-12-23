#include "source/ui/LiquidGlass.h"
#include "source/ui/Paper.h"
#include "source/ui/toys/ToyKit.h"
#include "source/ui/toys/ToySkinRig.h"
#include "source/i18n/Localisation.h"
#include <cmath>

// ==========================================================
// ToyModuleFx.cpp —— Shared Toybox Utilities & 6-Skin Readout Bubble
//
//   Module-specific × 6-skin orthogonal actors are sharded across:
//     - source/ui/toys/fx/ToyFx_Oscilloscope.cpp
//     - source/ui/toys/fx/ToyFx_WaveOsc.cpp
//     - source/ui/toys/fx/ToyFx_SpectrumFamily.cpp
//     - source/ui/toys/fx/ToyFx_StageMedia.cpp
//     - source/ui/toys/fx/ToyFx_StereoPhase.cpp
//     - source/ui/toys/fx/ToyFx_MetersAudio.cpp
//     - source/ui/toys/fx/ToyFx_MusicSysUtil.cpp
// ==========================================================

namespace
{
    juce::String freqToNoteNameImpl (float freq)
    {
        if (! std::isfinite (freq) || freq <= 0.0f || freq > 20000.0f)
            return {};
        const float midi = 69.0f + 12.0f * std::log2 (freq / 440.0f);
        const int n = juce::roundToInt (midi);
        static const char* const names[] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
        const int idx = ((n % 12) + 12) % 12;
        const int oct = n / 12 - 1;
        const int cents = juce::roundToInt ((midi - (float) n) * 100.0f);
        juce::String s;
        s << names[idx] << oct;
        if (cents != 0)
            s << (cents > 0 ? " +" : " ") << cents << "c";
        s << " " << juce::roundToInt (freq) << "Hz";
        return s;
    }

    struct ReadoutBubbleActor final : public ToyActor
    {
        juce::Point<float>   at;
        juce::String         text;
        EmojiId              icon;
        juce::Colour         accentColour;
        juce::Rectangle<int> clampRect;
        y2ktoy::ToySkin      skin = y2ktoy::ToySkin::pinkXP;
        int                  cachedWidth = 120;
        mutable juce::String cachedTrText;
        mutable int          cachedTextW   = 32;
        mutable juce::uint32 cachedFontGen = 0;
        mutable juce::uint32 cachedLangGen = 0;

        void ensureTextMetrics() const
        {
            const juce::uint32 fg = PinkXP::getFontGeneration();
            const juce::uint32 lg = y2k::i18n::getGeneration();
            if (cachedFontGen == fg && cachedLangGen == lg && cachedTrText.isNotEmpty())
                return;
            cachedFontGen = fg;
            cachedLangGen = lg;
            cachedTrText  = y2k::tr (text);
            const juce::Font f = PinkXP::getFont (11.0f, juce::Font::bold);
            cachedTextW   = juce::roundToInt (juce::GlyphArrangement::getStringWidth (f, cachedTrText)) + 10;
        }

        ReadoutBubbleActor (juce::Point<float> p, const juce::String& t, EmojiId ic, juce::Colour c,
                            juce::Rectangle<int> clamp)
            : at (p), text (t), icon (ic), accentColour (c), clampRect (clamp),
              skin (y2ktoy::resolveToySkin())
        {
            ttl = 1.6f;
            ensureTextMetrics();
            const int iconW = (icon != EmojiId::Count) ? 22 : 0;
            cachedWidth = juce::jmax (42, iconW + cachedTextW + 2 * sidePad() + 4);
        }

        int sidePad() const noexcept
        {
            return skin == y2ktoy::ToySkin::glass || skin == y2ktoy::ToySkin::modern ? 5 : 0;
        }

        bool isReadoutBubble() const noexcept override { return true; }

        void step (float dt, ToyDirector&) override
        {
            age += dt;
            if (skin == y2ktoy::ToySkin::glass)
            {
                at.y -= 18.0f * dt;
                at.x += std::sin (age * 6.0f) * 8.0f * dt;
            }
            else
            {
                at.y -= 14.0f * dt;
            }
            if (age >= ttl)
                alive = false;
        }

        void paint (juce::Graphics& g, ToyDirector& dir) override
        {
            const float a = age < ttl * 0.78f ? 1.0f : juce::jlimit (0.0f, 1.0f, 1.0f - (age - ttl * 0.78f) / (ttl * 0.22f));
            if (a <= 0.01f)
                return;

            const int iconW = (icon != EmojiId::Count) ? 22 : 0;
            const int h = 22;
            ensureTextMetrics();
            const int pad = sidePad();
            const int w = iconW + cachedTextW + 2 * pad;
            auto b = juce::Rectangle<int> ((int) std::round (at.x) - w / 2, (int) std::round (at.y) - h - 8, w, h);
            if (! clampRect.isEmpty())
                b = b.constrainedWithin (clampRect);

            juce::Graphics::ScopedSaveState ss (g);
            g.setOpacity (a);

            juce::Colour bgFill = PinkXP::face;
            juce::Colour textCol = PinkXP::readableInkOn (bgFill);

            switch (skin)
            {
                case y2ktoy::ToySkin::pinkXP:
                    PinkXP::drawRaised (g, b, PinkXP::face);
                    break;
                case y2ktoy::ToySkin::chrome:
                    bgFill = PinkXP::btnFace;
                    textCol = PinkXP::readableInkOn (bgFill);
                    g.setColour (bgFill);
                    g.fillRect (b);
                    y2ktoy::drawChromeBevelShutter (g, b.toFloat(), 3.5f, accentColour, a);
                    break;
                case y2ktoy::ToySkin::modern:
                    g.setColour (PinkXP::Paper::paper().withAlpha (a));
                    g.fillRect (b);
                    g.setColour (PinkXP::Paper::ruleColour().withAlpha (a));
                    g.drawRect (b, 1);
                    g.setColour (PinkXP::Paper::accent().withAlpha (a));
                    g.fillRect (b.getX(), b.getY(), 3, b.getHeight());
                    textCol = PinkXP::Paper::textColour();
                    break;
                case y2ktoy::ToySkin::glass:
                    bgFill = PinkXP::face.interpolatedWith (accentColour, .09f);
                    textCol = PinkXP::readableInkOn (bgFill);
                    PinkXP::Liquid::drawSurface (g, b.toFloat(), PinkXP::Liquid::Surface::band,
                                                 bgFill, accentColour, 11.f, .94f * a);
                    break;
                case y2ktoy::ToySkin::neon:
                    bgFill = juce::Colour (0xff100b1c);
                    textCol = PinkXP::hl;
                    g.setColour (bgFill.withAlpha (0.90f));
                    g.fillRect (b);
                    g.setColour (accentColour.withAlpha (0.35f));
                    g.drawRect (b.expanded (1), 2);
                    g.setColour (accentColour);
                    g.drawRect (b, 1);
                    break;
                case y2ktoy::ToySkin::crt:
                    bgFill = juce::Colour (0xff07110a);
                    textCol = accentColour.interpolatedWith (PinkXP::hl, 0.35f);
                    g.setColour (bgFill.withAlpha (0.92f));
                    g.fillRect (b);
                    y2ktoy::drawCrtScanlineBar (g, b.toFloat(), accentColour, 0.32f, 2);
                    g.setColour (accentColour.withAlpha (0.88f));
                    g.drawRect (b, 1);
                    break;
            }

            b.reduce (pad, 0);
        if (pad > 0) g.setOpacity (a);
        if (icon != EmojiId::Count && dir.atlas != nullptr)
            {
                const auto& img = dir.atlas->themedImage (icon, EmojiAtlas::Size::S);
                if (img.isValid())
                    g.drawImage (img, b.getX() + 3, b.getY() + (h - 16) / 2, 16, 16,
                                 0, 0, img.getWidth(), img.getHeight());
            }

            PinkXP::drawCachedText (g, text, b.withTrimmedLeft (iconW).reduced (2, 0),
                                    juce::Justification::centredLeft,
                                    11.0f, juce::Font::bold,
                                    textCol.withMultipliedAlpha (a));
        }

        juce::Rectangle<float> getBounds() const override
        {
            constexpr int h = 22;
            auto b = juce::Rectangle<int> ((int) std::round (at.x) - cachedWidth / 2,
                                           (int) std::round (at.y) - h - 8, cachedWidth, h);
            if (! clampRect.isEmpty())
                b = b.constrainedWithin (clampRect);
            auto expanded = b.toFloat().expanded (12.0f, 8.0f);
            if (! clampRect.isEmpty())
                expanded = expanded.getIntersection (clampRect.toFloat());
            return expanded;
        }
    };
} // namespace

juce::String toyFreqToNoteName (float freq)
{
    return freqToNoteNameImpl (freq);
}

std::unique_ptr<ToyActor> makeReadoutBubble (juce::Point<float> at, const juce::String& text,
                                             EmojiId icon, juce::Colour accentColour,
                                             juce::Rectangle<int> clampRect)
{
    return std::make_unique<ReadoutBubbleActor> (at, text, icon, accentColour, clampRect);
}
