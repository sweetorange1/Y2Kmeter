#include "source/ui/LiquidGlass.h"
#include "source/ui/Paper.h"
#include "source/ui/toys/ToyKit.h"
#include "source/ui/toys/ToySkinRig.h"
#include "source/ui/modules/SpectrumModule.h"
#include "source/ui/modules/WaveformModule.h"
#include "source/ui/modules/SpectrogramModule.h"
#include "source/ui/modules/HarmonicRollModule.h"
#include "source/i18n/Localisation.h"
#include <cmath>

// ==========================================================
// ToyModuleFx.cpp —— Shared Toybox utilities, desktop marquee and readouts
//
//   Module-specific actors are sharded across:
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

    // Shared by the BPM/key readouts and short click probes. The small
    // information glyph is drawn at native resolution on both desktops.
    void desktopTip (juce::Graphics& g, juce::Rectangle<int> b, const juce::String& text, float a)
    {
        if (b.getWidth() < 32 || b.getHeight() < 16 || a <= .01f) return;
        const auto ink = juce::Colour (0xff201f18).withAlpha (a);
        g.setColour (juce::Colours::black.withAlpha (.24f * a));
        g.fillRect (b.translated (2, 2));
        g.setColour (juce::Colour (0xffffffdf).withAlpha (a));
        g.fillRect (b);
        g.setColour (ink);
        g.drawRect (b, 1);
        const int x = b.getX() + 5, y = b.getCentreY() - 5;
        g.setColour (PinkXP::sel.interpolatedWith (juce::Colours::black, .20f).withAlpha (a));
        g.fillRect (x, y, 10, 10);
        g.setColour (PinkXP::readableInkOn (PinkXP::sel).withAlpha (a));
        g.fillRect (x + 5, y + 1, 1, 1);
        g.fillRect (x + 4, y + 3, 2, 1);
        g.fillRect (x + 5, y + 4, 1, 4);
        g.fillRect (x + 4, y + 8, 3, 1);
        g.setColour (ink);
        g.setFont (y2ktoy::desktopReadoutFont());
        g.drawFittedText (text, b.withTrimmedLeft (20).withTrimmedRight (4),
                          juce::Justification::centredLeft, 1, .8f);
    }

    // Sample once on mouse-down. Never synthesize meter values from pointer
    // coordinates. Non-meter panels show the rectangle's dimensions on drag.
    juce::String desktopReading (const ToyContext& ctx, const ToyHit& hit)
    {
        const auto type = ctx.panel->getModuleType();
        // Piano/roll, stereo-map, and bar VU tape already have their own
        // moving labels. Only the wheel needs an extra note readout.
        if (type == ModuleType::harmonicRoll && hit.kind == (int) HarmonicRollModule::ToyZone::wheel)
            return freqToNoteNameImpl (hit.v[0]);
        if (const auto* s = dynamic_cast<const SpectrumModule*> (ctx.panel))
        {
            const auto db = s->toyReadDbAtX (hit.pos.x);
            if (std::isfinite (db) && db > -144.f) return juce::String (db, 1) + " dB";
            return juce::String (juce::roundToInt (s->toyXToFreq (hit.pos.x))) + " Hz";
        }
        if (const auto* w = dynamic_cast<const WaveformModule*> (ctx.panel))
        {
            const float peak = w->toyReadColumnPeak (hit.pos.x);
            if (peak > 0.f) return juce::String (juce::Decibels::gainToDecibels (peak, -144.f), 1) + " dB";
        }
        if (const auto* sg = dynamic_cast<const SpectrogramModule*> (ctx.panel))
            return juce::String (sg->getToyScrollPxPerSec(), 1) + " px/s";
        if (ctx.director == nullptr) return {};
        const auto f = ctx.director->hub.getLatestFrame();
        if (! f) return {};
        using Kind = AnalyserHub::Kind;
        if (type == ModuleType::loudness && f->has (Kind::Loudness) && f->loudness.lufsM > -144.f)
            return juce::String (f->loudness.lufsM, 1) + " LUFS M";
        if (type == ModuleType::vuMeter && hit.kind == 2 && f->has (Kind::Loudness))
        {
            const auto db = juce::jmax (f->loudness.rmsL, f->loudness.rmsR);
            if (db > -144.f) return "RMS " + juce::String (db, 1) + " dB";
        }
        if (type == ModuleType::dynamics && f->has (Kind::Dynamics))
            return hit.kind == 3 ? "Crest " + juce::String (f->dynamics.crest, 1) + " dB"
                                 : "DR " + juce::String (f->dynamics.shortDR, 1) + " dB";
        if (type == ModuleType::phase && f->has (Kind::Phase))
        {
            if (hit.kind == 4) return "WIDTH " + juce::String (100.f * f->phase.width, 0) + "%";
            if (hit.kind == 5) return "BAL " + juce::String (100.f * f->phase.balance, 0) + "%";
            return "CORR " + juce::String (f->phase.correlation, 2);
        }
        return {};
    }

    struct DesktopGesture final : public ToyActor
    {
        juce::Rectangle<int> clip, frame, tip;
        juce::Point<int> origin, target, measured;
        juce::String reading;
        float lastMove = 0.f, closingAt = -1.f, opacity = 1.f, lastMeasure = -1.f;
        bool dragged = false, released = false;

        DesktopGesture (const ToyContext& ctx, const ToyHit& hit)
            : clip (ctx.contentBounds()), origin (clip.getConstrainedPoint (hit.pos.roundToInt())),
              target (origin), reading (desktopReading (ctx, hit))
        {
            layoutTip (origin);
            layoutFrame (1.f);
        }

        void layoutTip (juce::Point<int> at)
        {
            tip = {};
            if (reading.isEmpty() || clip.getHeight() < 25) return;
            const auto font = y2ktoy::desktopReadoutFont();
            const int width = juce::roundToInt (juce::GlyphArrangement::getStringWidth (font, reading)) + 28;
            if (width + 4 > clip.getWidth()) return;
            const int top = at.y - 32 < clip.getY() ? at.y + 10 : at.y - 32;
            tip = juce::Rectangle<int> (at.x + 11, top, width, 21).constrainedWithin (clip.reduced (2));
        }

        void move (juce::Point<float> p, bool up)
        {
            if (released) return;
            target = clip.getConstrainedPoint (p.roundToInt());
            dragged = dragged || target.getDistanceFrom (origin) >= 4;
            lastMove = age;
            released = up;
        }

        // Commit geometry only in step(): the dirty-region tracker needs
        // to collect the old bounds before a drag/release moves the frame.
        void layoutFrame (float scale)
        {
            const auto corner = [scale] (int delta, int limit)
            {
                return juce::roundToInt (scale * (float) juce::jlimit (-limit, limit, delta));
            };
            const auto d = origin - target;
            const auto delta = dragged ? juce::Point<int> (corner (d.x, 112), corner (d.y, 68))
                                       : juce::Point<int> (corner (22, 22), corner (14, 14));
            const auto end = dragged ? target : origin + delta;
            const auto start = dragged ? target + delta : origin - delta;
            frame = juce::Rectangle<int> (start, end).withSizeKeepingCentre (
                        juce::jmax (4, std::abs (start.x - end.x)),
                        juce::jmax (4, std::abs (start.y - end.y))).getIntersection (clip);
        }

        void step (float dt, ToyDirector&) override
        {
            age += dt;
            if (! y2ktoy::isWindowsDesktopToy()) { alive = false; return; }
            if (closingAt < 0.f && (released || age - lastMove > 2.5f))
                closingAt = dragged ? age : juce::jmax (age, .48f);
            const float t = closingAt < 0.f ? 0.f : juce::jlimit (0.f, 1.f, (age - closingAt) / .20f);
            opacity = 1.f - t * t;
            layoutFrame (1.f - t * t * (3.f - 2.f * t));
            // As soon as we drag away from the sample, report the selected
            // distance instead of mislabelling it with the original reading.
            if (dragged && target != measured && (age - lastMeasure >= .08f || released))
            {
                measured = target;
                lastMeasure = age;
                const auto d = target - origin;
                reading = juce::String (std::abs (d.x)) + " x " + juce::String (std::abs (d.y)) + " px";
                layoutTip (target);
            }
            // Leave sustained native hold-to-read overlays unobstructed.
            if (! dragged && age > .72f) tip = {};
            if (t >= 1.f) alive = false;
        }

        void paint (juce::Graphics& g, ToyDirector&) override
        {
            if (! y2ktoy::isWindowsDesktopToy()) return;
            y2ktoy::drawDesktopSelection (g, frame, PinkXP::sel, opacity, .12f);
            desktopTip (g, tip, reading, opacity);
        }

        juce::Rectangle<float> getBounds() const override
        {
            return frame.getUnion (tip).expanded (2).getIntersection (clip).toFloat();
        }
    };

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
            const auto f = desktop() ? y2ktoy::desktopReadoutFont() : PinkXP::getFont (11.0f, juce::Font::bold);
            cachedTextW   = juce::roundToInt (juce::GlyphArrangement::getStringWidth (f, cachedTrText)) + 10;
        }

        ReadoutBubbleActor (juce::Point<float> p, const juce::String& t, EmojiId ic, juce::Colour c,
                            juce::Rectangle<int> clamp)
            : at (p), text (t), icon (ic), accentColour (c), clampRect (clamp),
              skin (y2ktoy::resolveToySkin())
        {
            ttl = 1.6f;
            ensureTextMetrics();
            const int iconW = icon != EmojiId::Count || desktop() ? 22 : 0;
            cachedWidth = juce::jmax (42, iconW + cachedTextW + 2 * sidePad() + 4);
        }

        int sidePad() const noexcept
        {
            return skin == y2ktoy::ToySkin::glass || skin == y2ktoy::ToySkin::modern ? 5 : 0;
        }

        bool desktop() const noexcept
        {
            return skin == y2ktoy::ToySkin::pinkXP && y2ktoy::isWindowsDesktopToy();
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

            const int iconW = icon != EmojiId::Count || desktop() ? 22 : 0;
            const int h = 22;
            ensureTextMetrics();
            const int pad = sidePad();
            const int w = iconW + cachedTextW + 2 * pad;
            auto b = juce::Rectangle<int> ((int) std::round (at.x) - w / 2, (int) std::round (at.y) - h - 8, w, h);
            if (! clampRect.isEmpty())
                b = b.constrainedWithin (clampRect);

            juce::Graphics::ScopedSaveState ss (g);
            if (desktop())
            {
                desktopTip (g, b, cachedTrText, a);
                return;
            }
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

void beginDesktopToyGesture (ToyContext& ctx, const ToyHit& hit)
{
    if (! y2ktoy::isWindowsDesktopToy() || ! ctx.panel || ! ctx.state || ctx.contentBounds().isEmpty()) return;
    auto& actors = ctx.state->actors;
    for (auto it = actors.begin(); it != actors.end(); ++it)
        if (auto* old = dynamic_cast<DesktopGesture*> (it->get()))
        {
            ctx.panel->invalidateToyDirtyRect (old->getBounds().getSmallestIntegerContainer());
            actors.erase (it);
            break;
        }
    ctx.addModuleActor (std::make_unique<DesktopGesture> (ctx, hit));
}

void updateDesktopToyGesture (ModulePanel& panel, juce::Point<float> pos, bool release)
{
    if (! panel.toyState) return;
    for (auto& actor : panel.toyState->actors)
        if (auto* gesture = dynamic_cast<DesktopGesture*> (actor.get()))
        {
            gesture->move (pos, release);
            return;
        }
}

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
