#include "source/ui/LiquidGlass.h"
#include "source/ui/modules/winamp/WinampVectorRenderer.h"

#include "source/i18n/Localisation.h"
#include "source/ui/PinkXPStyle.h"
#include "source/ui/SkinCraft.h"
#include "source/ui/PixelDesktop.h"
#include "source/ui/Paper.h"
#include "source/ui/SignalChrome.h"
#include "source/ui/Millennium.h"
#include "source/ui/MillenniumGlyphs.h"
#include "source/ui/PurikuraStickers.h"
#include "source/ui/modules/MillenniumModuleIcons.h"
#include "source/ui/ModuleWorkspace.h"
#include "source/ui/AcidMetal.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>

namespace y2k::winamp
{

namespace
{
    // ========================================================================
    // Shared exact-edge pixel mapper (zero 1px seams at 1x/1.25x/1.5x/2x/4K)
    // ========================================================================
    struct RectMapper
    {
        float ox = 0.0f;
        float oy = 0.0f;
        float sc = 1.0f;

        juce::Rectangle<int> rect (float lx, float ly, float lw, float lh) const noexcept
        {
            const int x0 = (int) std::lround (ox + lx * sc);
            const int y0 = (int) std::lround (oy + ly * sc);
            const int x1 = (int) std::lround (ox + (lx + lw) * sc);
            const int y1 = (int) std::lround (oy + (ly + lh) * sc);
            return { x0, y0, juce::jmax (1, x1 - x0), juce::jmax (1, y1 - y0) };
        }

        juce::Rectangle<float> rectF (float lx, float ly, float lw, float lh) const noexcept
        {
            return { ox + lx * sc, oy + ly * sc, lw * sc, lh * sc };
        }
    };

    juce::String formatDurationMinSec (double seconds)
    {
        if (seconds <= 0.0 || ! std::isfinite (seconds))
            return "0:00";
        const int total = (int) std::llround (seconds);
        const int mins  = total / 60;
        const int secs  = total % 60;
        return juce::String (mins) + ":" + juce::String (secs).paddedLeft ('0', 2);
    }

    juce::Colour liftOnDarkLcd (juce::Colour preferred, juce::Colour lcdBg) noexcept
    {
        float h = 0.0f, s = 0.0f, b = 0.0f;
        preferred.getHSB (h, s, b);
        const float bgLum = lcdBg.getPerceivedBrightness();
        if (b < bgLum + 0.62f)
            b = juce::jlimit (0.74f, 1.0f, bgLum + 0.68f);
        if (s < 0.14f && preferred.getPerceivedBrightness() < 0.50f)
            return juce::Colours::white.withAlpha (0.94f);
        return juce::Colour::fromHSV (h, juce::jmin (1.0f, s * 1.05f), b, 1.0f);
    }

    inline constexpr int kOuterFramePx = 2;

    inline void fillRectFrame1Px (juce::Graphics& g, juce::Rectangle<int> r, juce::Colour c)
    {
        if (r.getWidth() < 2 || r.getHeight() < 2)
            return;
        g.setColour (c);
        g.fillRect (r.getX(), r.getY(), r.getWidth(), 1);
        g.fillRect (r.getX(), r.getBottom() - 1, r.getWidth(), 1);
        g.fillRect (r.getX(), r.getY() + 1, 1, r.getHeight() - 2);
        g.fillRect (r.getRight() - 1, r.getY() + 1, 1, r.getHeight() - 2);
    }

    // Inset deck titlebar rect inside the 2px outer chassis border so both the outer
    // top frame (y=0..1) and the titlebar top horizontal line (y=2) align pixel-for-pixel
    // with adjacent standard ModulePanels across all 6 visual skins & render scales.
    inline juce::Rectangle<int> makeInsetTitleBarRect (juce::Rectangle<int> deckRect,
                                                       int titleBottomPx) noexcept
    {
        const int x = deckRect.getX() + kOuterFramePx;
        const int y = deckRect.getY() + kOuterFramePx;
        const int w = juce::jmax (1, deckRect.getWidth() - kOuterFramePx * 2);
        const int h = juce::jmax (6, titleBottomPx - y);
        return { x, y, w, h };
    }

    inline juce::Rectangle<int> makeTitleMiniBtnRect (const RectMapper& rm,
                                                      juce::Rectangle<int> tbRect,
                                                      float lx,
                                                      float lw) noexcept
    {
        const auto raw = rm.rect (lx, 3.0f, lw, lw);
        const int maxH = juce::jmax (5, tbRect.getHeight() - 2);
        const int s    = juce::jlimit (5, maxH, raw.getWidth());
        int x = raw.getX();
        if (x < tbRect.getX())
            x = tbRect.getX();
        if (x + s > tbRect.getRight())
            x = juce::jmax (tbRect.getX(), tbRect.getRight() - s);
        const int y = tbRect.getY() + (tbRect.getHeight() - s) / 2;
        return { x, y, s, s };
    }

    inline juce::Rectangle<int> clampVerticallyToTitleBar (juce::Rectangle<int> r,
                                                           juce::Rectangle<int> tbRect) noexcept
    {
        if (r.getY() < tbRect.getY())
            r.setY (tbRect.getY());
        if (r.getBottom() > tbRect.getBottom())
            r.setHeight (juce::jmax (2, tbRect.getBottom() - r.getY()));
        return r;
    }

    // ========================================================================
    // Orthogonal 6-Skin x All-Color-Themes Palette Derivation
    //   Reads live PinkXP theme slots + PinkXP::getSkinTokens() on every frame
    //   so 60Hz Palette Studio drags, Dark/Light presets, and all 6 SkinIds
    //   compose cleanly with zero cached stale colors.
    // ========================================================================
    enum class DeckFinish { standard, classic, luna, silver, mercury, paper, signal };

    struct DeckPalette
    {
        DeckFinish finish = DeckFinish::standard;
        bool desktop() const noexcept { return finish == DeckFinish::classic || finish == DeckFinish::luna; }
        bool metal() const noexcept { return finish == DeckFinish::silver || finish == DeckFinish::mercury; }
        bool paper() const noexcept { return finish == DeckFinish::paper; }
        PinkXP::SkinTokens tokens {};
        PinkXP::FrameStyle style  = PinkXP::FrameStyle::pixelBevel;
        bool isDark         = true;
        bool isChromaKey    = false;
        bool isGreenScreen  = false;
        bool isTransparent  = false;
        bool dualAccent     = false;
        bool activeFocus    = true;
        bool millennium     = false;

        juce::Colour body;
        juce::Colour bodyDark;
        juce::Colour btnBg;
        juce::Colour btnHover;
        juce::Colour btnDown;
        juce::Colour bevelHi;
        juce::Colour bevelLo;
        juce::Colour bevelShdw;
        juce::Colour titleBg;
        juce::Colour titleInk;
        juce::Colour bodyInk;
        juce::Colour btnInk;
        juce::Colour accent;
        juce::Colour accent2;
        juce::Colour iconInk;
        juce::Colour iconActive;
        juce::Colour lcdBg;
        juce::Colour lcdGrid;
        juce::Colour lcdPrimary;
        juce::Colour lcdHot;
        juce::Colour lcdText;
        juce::Colour listBg;
        juce::Colour listInk;
        juce::Colour listCurInk;
        juce::Colour listSelBg;
        juce::Colour listSelInk;
    };

    bool isLiquidDeck (const DeckPalette& p) noexcept
    {
        return p.style == PinkXP::FrameStyle::frostedGlass && PinkXP::Liquid::enabled();
    }

    DeckPalette makeDeckPalette (const RenderState& state) noexcept
    {
        const bool activeFocus = state.activeFocus;
        DeckPalette p;
        p.tokens        = PinkXP::getSkinTokens();
        p.style         = (p.tokens.frameStyle == PinkXP::FrameStyle::chromaNone)
                              ? PinkXP::FrameStyle::modernStudio
                              : p.tokens.frameStyle;
        p.isChromaKey   = PinkXP::isChromaKeySkin();
        p.isGreenScreen = PinkXP::isGreenScreenBackdrop();
        p.isTransparent = PinkXP::isTransparentBackdrop();
        p.dualAccent    = PinkXP::Craft::hasDistinctAccent2();
        p.activeFocus   = activeFocus;

        // Chassis body: pixelBevel keeps classic PinkXP::face; other 5 skins follow
        // polarity-safe SkinCraft::panelSurfaceColour() (smoked slightly on dark neon/crt).
        p.body = (p.style == PinkXP::FrameStyle::pixelBevel)
                     ? PinkXP::face
                     : PinkXP::Craft::panelSurfaceColour();

        p.isDark    = (p.body.getPerceivedBrightness() < 0.48f);
        p.bodyDark  = p.isDark ? p.body.darker (0.28f) : p.body.darker (0.09f);
        p.btnBg     = PinkXP::btnFace;
        p.btnHover  = p.btnBg.interpolatedWith (PinkXP::sel, p.isDark ? 0.16f : 0.12f);
        p.btnDown   = p.isDark ? p.btnBg.darker (0.32f) : PinkXP::pink100;
        p.bevelHi   = PinkXP::hl;
        p.bevelLo   = PinkXP::dark;
        p.bevelShdw = PinkXP::shdw;

        p.accent    = PinkXP::sel;
        p.accent2   = p.dualAccent ? PinkXP::accent2 : PinkXP::pink400;

        p.titleBg   = activeFocus
                          ? PinkXP::sel
                          : p.body.interpolatedWith (PinkXP::sel, p.isDark ? 0.32f : 0.24f);
        p.titleInk  = activeFocus
                          ? PinkXP::selInk
                          : PinkXP::readableInkOn (p.titleBg);

        p.bodyInk   = PinkXP::readableInkOn (p.body);
        p.btnInk    = PinkXP::readableInkOn (p.btnBg);

        // Button icon colors: high WCAG contrast on both dark & light themes
        if (p.isDark)
        {
            const auto baseIcon = p.dualAccent
                                      ? PinkXP::Craft::secondaryAccentOn (p.btnBg, p.btnInk, 4.0f)
                                      : p.btnInk;
            p.iconInk    = liftOnDarkLcd (baseIcon, p.btnBg);
            p.iconActive = liftOnDarkLcd (p.accent, p.btnDown);
        }
        else
        {
            p.iconInk    = p.btnInk;
            p.iconActive = PinkXP::Craft::readableAccentOn (p.accent, p.btnDown, 4.5f);
        }

        // Deep theme-tinted hardware LCD well (>9:1 luminous contrast on Dark & Light themes)
        if (p.isDark)
        {
            p.lcdBg = PinkXP::content.darker (0.46f);
            if (p.lcdBg.getPerceivedBrightness() > 0.16f)
                p.lcdBg = p.lcdBg.interpolatedWith (juce::Colour (0xFF0A0B12), 0.55f);
        }
        else
        {
            p.lcdBg = juce::Colour (0xFF13121A).interpolatedWith (PinkXP::sel.darker (0.86f), 0.24f);
        }
        p.lcdGrid = p.lcdBg.brighter (0.15f);

        if (p.dualAccent)
        {
            p.lcdPrimary = liftOnDarkLcd (PinkXP::accent2, p.lcdBg);
            p.lcdHot     = liftOnDarkLcd (PinkXP::sel,     p.lcdBg);
        }
        else
        {
            // Monochrome / greyscale preset: stay strictly within theme hue (zero color bleed)
            p.lcdPrimary = liftOnDarkLcd (PinkXP::pink400, p.lcdBg);
            p.lcdHot     = PinkXP::Craft::adaptiveNeonCore (liftOnDarkLcd (PinkXP::sel, p.lcdBg), 0.42f);
        }
        p.lcdText = liftOnDarkLcd (p.lcdPrimary.interpolatedWith (juce::Colours::white, 0.34f), p.lcdBg);

        // Playlist track box adapts natively to active theme content surface (Light on Light, Dark on Dark)
        p.listBg     = PinkXP::content;
        p.listInk    = PinkXP::readableInkOn (p.listBg);
        p.listCurInk = PinkXP::Craft::readableAccentOn (PinkXP::sel, p.listBg, 4.5f);
        p.listSelBg  = PinkXP::sel;
        p.listSelInk = PinkXP::selInk;
        if (isLiquidDeck (p))
        {
            // Use a quiet body and a bright readout. Saturated accent is reserved for state.
            p.body = PinkXP::face.interpolatedWith (PinkXP::chartAnchor, p.isDark ? .08f : .055f);
            p.bodyDark = p.body.interpolatedWith (PinkXP::content, .67f);
            p.titleBg = p.body.interpolatedWith (PinkXP::content, activeFocus ? .22f : .55f);
            p.bodyInk = p.titleInk = p.btnInk = PinkXP::Liquid::textColour();
            p.btnBg = p.body.interpolatedWith (juce::Colours::white, p.isDark ? .055f : .36f);
            p.iconInk = p.btnInk;
            p.iconActive = p.btnInk;
            p.accent2 = PinkXP::accent2;
            p.lcdBg = juce::Colour (0xff0c0b1c).interpolatedWith (PinkXP::chartAnchor, .076f);
            p.lcdPrimary = PinkXP::Craft::readableAccentOn (p.accent2, p.lcdBg, 5.2f);
            p.lcdHot = PinkXP::Craft::readableAccentOn (p.accent, p.lcdBg, 4.5f);
            p.lcdGrid = p.lcdBg.interpolatedWith (p.lcdPrimary, .16f);
            p.lcdText = p.lcdPrimary.interpolatedWith (juce::Colours::white, .49f);
            p.listSelBg = p.listBg.interpolatedWith (PinkXP::chartAnchor, p.isDark ? .32f : .21f);
            p.listSelInk = PinkXP::readableInkOn (p.listSelBg);
        }
        // A partial .wsz may still request a vector EQ, playlist or cover. Keep its
        // original fallback and let makeCoverDeckPalette apply the archive's colours.
        if (state.coverUseWszTint)
            return p;

        if (PinkXP::Millennium::enabled())
        {
            p.millennium = true;
            p.titleBg = PinkXP::Millennium::titleBase();
            p.titleInk = PinkXP::Millennium::titleInk();
            p.tokens.useTextShadow = false;
            p.lcdBg = PinkXP::content;
            p.lcdPrimary = PinkXP::Craft::readableAccentOn (PinkXP::chartAnchor, p.lcdBg, 5.0f);
            p.lcdHot = PinkXP::Craft::readableAccentOn (PinkXP::accent2, p.lcdBg, 4.5f);
            p.lcdGrid = p.lcdBg.interpolatedWith (p.lcdPrimary, 0.18f);
            p.lcdText = PinkXP::readableInkOn (p.lcdBg);
            return p;
        }

        if (PinkXP::SignalChrome::enabled())
        {
            p.finish = DeckFinish::signal;
            p.titleInk = PinkXP::SignalChrome::titleInk();
            return p;
        }

        if (PinkXP::Paper::enabled())
        {
            // Printed controls and a matte display share the active palette. Keep
            // this after the .wsz early-out, including partially skinned decks.
            p.finish = DeckFinish::paper;
            p.tokens.useTextShadow = p.tokens.statusDotCircular = false;
            p.btnBg = p.titleBg = PinkXP::Paper::paper();
            p.body = p.btnBg.interpolatedWith (PinkXP::desktop, .28f);
            p.isDark = p.body.getPerceivedBrightness() < .48f;
            p.bevelLo = PinkXP::Paper::ruleColour();
            p.bodyDark = p.body.interpolatedWith (p.bevelLo, .5f);
            p.bodyInk = PinkXP::readableInkOn (p.body);
            p.iconInk = p.btnInk = p.titleInk = PinkXP::Paper::textColour();
            p.accent = p.accent2 = PinkXP::Paper::accent();
            p.btnHover = p.btnBg.interpolatedWith (p.btnInk, .11f);
            p.btnDown = p.btnInk;
            p.iconActive = PinkXP::readableInkOn (p.btnDown);
            p.lcdBg = PinkXP::content;
            p.lcdPrimary = PinkXP::Craft::readableAccentOn (PinkXP::chartAnchor, p.lcdBg, 5.5f);
            p.lcdHot = PinkXP::Craft::readableAccentOn (p.accent, p.lcdBg, 4.5f);
            p.lcdText = PinkXP::readableInkOn (p.lcdBg);
            p.lcdGrid = p.lcdBg.interpolatedWith (p.lcdPrimary, .12f);
            p.listCurInk = p.lcdHot;
            p.listSelBg = p.btnDown;
            p.listSelInk = p.iconActive;
            return p;
        }

        if (PinkXP::Desktop::enabled())
        {
            p.finish = PinkXP::Desktop::luna() ? DeckFinish::luna : DeckFinish::classic;
            p.titleBg = PinkXP::Desktop::menuHighlight();
            p.titleInk = PinkXP::Desktop::textColour();
            p.tokens.useTextShadow = p.finish == DeckFinish::luna;

            // Both desktops use the palette's Control face, keys and four bevel tones.
            // Recess the panel slightly towards Surface, keeping raised keys on btnFace.
            p.body = PinkXP::face.interpolatedWith (PinkXP::content, .16f);
        }
        else if (PinkXP::Metal::enabled())
        {
            // The finish changes the reflections. Both alloys share the same palette.
            p.finish = PinkXP::getSkinVariant (PinkXP::SkinId::chrome) == 1
                           ? DeckFinish::mercury : DeckFinish::silver;
            const auto pigment = PinkXP::chartAnchor.interpolatedWith (p.accent, .18f);
            p.body = PinkXP::face.interpolatedWith (pigment, .13f);
            p.btnBg = PinkXP::btnFace.interpolatedWith (pigment, .08f);
            p.titleBg = p.body.interpolatedWith (pigment, .20f);
            p.titleInk = PinkXP::Metal::textColour();
            p.tokens.useTextShadow = false;
        }
        else
        {
            return p;
        }

        p.isDark = p.body.getPerceivedBrightness() < .48f;
        p.bodyDark = p.body.interpolatedWith (p.bevelShdw, .56f);
        p.bodyInk = PinkXP::readableInkOn (p.body);
        p.btnHover = p.btnBg.interpolatedWith (p.accent, .12f);
        p.btnDown = p.btnBg.interpolatedWith (p.accent, .18f);
        p.iconInk = p.btnInk = PinkXP::readableInkOn (p.btnBg);
        p.iconActive = PinkXP::Craft::readableAccentOn (p.accent, p.btnDown, 4.5f);

        // Keep the hardware display dark without replacing the user's meter hue.
        const auto tint = PinkXP::content.interpolatedWith (PinkXP::chartAnchor, .22f);
        p.lcdBg = tint.withBrightness (juce::jlimit (.05f, .16f, tint.getBrightness() * .42f));
        p.lcdPrimary = PinkXP::Craft::readableAccentOn (PinkXP::chartAnchor, p.lcdBg, 5.5f);
        p.lcdHot = PinkXP::Craft::readableAccentOn (p.dualAccent ? PinkXP::accent2 : p.accent, p.lcdBg, 4.5f);
        p.lcdGrid = p.lcdBg.interpolatedWith (p.lcdPrimary, .16f);
        p.lcdText = p.lcdPrimary.interpolatedWith (juce::Colours::white, .34f);
        return p;
    }

    // ========================================================================
    // Typography helpers (Skin-aware Latin headers + CJK-safe live-typeface UI fonts)
    // ========================================================================
    juce::Font makeCompactFont (float pt, float sc, bool bold = true)
    {
        return PinkXP::getNoteFont (juce::jmax (6.5f, pt * sc), bold ? juce::Font::bold : juce::Font::plain);
    }

    juce::Font makeLocalizedBodyFont (float pt, float sc, bool bold = false)
    {
        return WinampVectorRenderer::makeUiTextFont (pt, sc, bold);
    }

    void drawTitleHeadingText (juce::Graphics& g,
                               const juce::String& text,
                               juce::Rectangle<int> area,
                               const DeckPalette& p,
                               float basePt,
                               float sc,
                               juce::Justification just = juce::Justification::centred)
    {
        if (area.isEmpty() || text.isEmpty())
            return;

        // Latin deck names keep the skin's caption face even in a CJK host UI.
        // User-provided source badges may need the existing localised fallback.
        const float maxH = (float) juce::jmax (6, area.getHeight());
        const float height = juce::jmax (7.5f, basePt * sc);
        const bool skinCaption = (p.desktop() || p.metal() || p.paper() || isLiquidDeck (p))
                              && text.getNumBytesAsUTF8() == (size_t) text.length();
        auto f = PinkXP::fitFontToHeight (skinCaption ? PinkXP::captionFont (text, 10.f).withHeight (height)
                                                     : PinkXP::getAxisFont (height, juce::Font::bold),
                                           maxH * 0.94f);
        const float textW = juce::GlyphArrangement::getStringWidth (f, text);
        if (textW > (float) area.getWidth() - 2.0f)
        {
            const float ratio = ((float) area.getWidth() - 2.0f) / juce::jmax (1.0f, textW);
            if (ratio >= 0.72f)
                f = f.withHeight (juce::jmax (6.5f, f.getHeight() * ratio));
            else
                f = makeCompactFont (basePt * 0.90f, sc, true);
        }

        const float nudge = PinkXP::opticalNudge (f);
        g.setFont (f);

        if (p.tokens.useTextShadow)
        {
            g.setColour (p.titleBg.darker (0.55f).withAlpha (0.60f));
            g.drawText (text, area.toFloat().translated (1.0f, 1.0f + nudge), just, true);
        }

        g.setColour (p.titleInk);
        g.drawText (text, area.toFloat().translated (0.0f, nudge), just, true);
    }

    // ========================================================================
    // 6-Skin Chassis, Titlebar, Well, Button, LED, and Accent Primitives
    // ========================================================================
    void drawHardBevel (juce::Graphics& g,
                        juce::Rectangle<int> r,
                        juce::Colour fill,
                        juce::Colour hi,
                        juce::Colour lo,
                        int bw = 1,
                        bool sunken = false)
    {
        if (r.isEmpty())
            return;
        bw = juce::jlimit (1, juce::jmax (1, juce::jmin (r.getWidth(), r.getHeight()) / 3), bw);
        g.setColour (fill);
        g.fillRect (r);
        g.setColour (sunken ? lo : hi);
        g.fillRect (r.getX(), r.getY(), r.getWidth(), bw);
        g.fillRect (r.getX(), r.getY(), bw, r.getHeight());
        g.setColour (sunken ? hi : lo);
        g.fillRect (r.getX(), r.getBottom() - bw, r.getWidth(), bw);
        g.fillRect (r.getRight() - bw, r.getY(), bw, r.getHeight());
    }

    // All decks share the same docking rectangle. Glass paints its rounded shell
    // directly on the outer edge and leaves the corner cutouts transparent.
    void drawDeckChassis (juce::Graphics& g,
                          juce::Rectangle<int> r,
                          const DeckPalette& p,
                          float sc,
                          int titleBarH)
    {
        if (r.isEmpty())
            return;

        juce::Graphics::ScopedSaveState ss (g);
        const int bw = juce::jlimit (1, 2, (int) std::lround (sc));
        const auto rf = r.toFloat();
        const auto white = juce::Colours::white;
        const auto black = juce::Colours::black;

        if (isLiquidDeck (p))
        {
            PinkXP::Liquid::drawDeckShell (g, r, titleBarH, p.body, p.activeFocus ? p.accent : p.body);
            return;
        }
        if (p.millennium)
            return PinkXP::Millennium::drawKey (g, r, p.body, PinkXP::Millennium::Relief::raised);
        if (p.paper())
        {
            g.setColour (PinkXP::desktop);
            g.fillRect (r);
            g.setColour (p.body);
            g.fillRect (r.reduced (1));
            fillRectFrame1Px (g, r.reduced (1), p.bevelLo);
            return;
        }
        if (p.desktop())
        {
            PinkXP::Desktop::dialogFrame (g, r);
            g.setColour (p.body);
            g.fillRect (r.reduced (p.finish == DeckFinish::luna ? 3 : 2));
            return;
        }
        if (p.metal())
        {
            const bool mercury = p.finish == DeckFinish::mercury;
            // A satin panel behind the controls. Keep the mirror confined to the
            // thin machined perimeter, including where two decks dock together.
            const auto light = p.body.interpolatedWith (p.bevelHi, mercury ? .90f : .60f);
            auto satin = juce::ColourGradient::vertical (light, rf.getY(), p.bodyDark, rf.getBottom());
            satin.addColour (mercury ? .26 : .48, p.body);
            if (mercury)
            {
                satin.addColour (.68, p.bodyDark);
                satin.addColour (.94, light);
            }
            g.setGradientFill (satin);
            g.fillRect (r);
            fillRectFrame1Px (g, r, p.bevelLo);
            fillRectFrame1Px (g, r.reduced (1), p.bevelHi);
            return;
        }

        switch (p.style)
        {
            case PinkXP::FrameStyle::pixelBevel:
            {
                g.setColour (p.body);
                g.fillRect (r);

                // Subtle retro hardware pinstripes below titlebar (skip in chroma-key)
                if (! p.isGreenScreen && r.getHeight() > titleBarH + kOuterFramePx + 4)
                {
                    g.setColour ((p.isDark ? black : p.bevelLo).withAlpha (p.isDark ? 0.11f : 0.038f));
                    const int step = juce::jmax (2, bw * 2);
                    for (int sy = r.getY() + titleBarH + 1; sy < r.getBottom() - kOuterFramePx; sy += step)
                        g.fillRect (r.getX() + kOuterFramePx, sy, juce::jmax (1, r.getWidth() - kOuterFramePx * 2), 1);
                }

                // Classic 2px Win95/XP hard outer bevel (exact match to PinkXP::drawRaisedFrame)
                // + 1px inner chamfer so top/side frames align seamlessly with adjacent ModulePanels.
                g.setColour (p.bevelHi);
                g.fillRect (r.getX(), r.getY(), r.getWidth(), kOuterFramePx);
                g.fillRect (r.getX(), r.getY(), kOuterFramePx, r.getHeight());
                g.setColour (p.bevelLo);
                g.fillRect (r.getX(), r.getBottom() - kOuterFramePx, r.getWidth(), kOuterFramePx);
                g.fillRect (r.getRight() - kOuterFramePx, r.getY(), kOuterFramePx, r.getHeight());

                if (r.getWidth() > kOuterFramePx * 2 + 2 && r.getHeight() > kOuterFramePx * 2 + 2)
                {
                    const auto inner = r.reduced (kOuterFramePx);
                    g.setColour (p.bevelHi.interpolatedWith (p.body, 0.28f));
                    g.fillRect (inner.getX(), inner.getY(), inner.getWidth(), 1);
                    g.fillRect (inner.getX(), inner.getY(), 1, inner.getHeight());
                    g.setColour (p.bevelShdw);
                    g.fillRect (inner.getX(), inner.getBottom() - 1, inner.getWidth(), 1);
                    g.fillRect (inner.getRight() - 1, inner.getY(), 1, inner.getHeight());
                }
                break;
            }

            case PinkXP::FrameStyle::machinedChrome:
            {
                // 4-stop brushed metal chassis (anodized gunmetal in dark themes, brushed silver in light)
                juce::ColourGradient grad (p.body.interpolatedWith (white, p.isDark ? 0.08f : 0.22f),
                                           0.0f, rf.getY(),
                                           p.body.interpolatedWith (black, p.isDark ? 0.12f : 0.07f),
                                           0.0f, rf.getBottom(), false);
                grad.addColour (0.34, p.body.interpolatedWith (white, p.isDark ? 0.04f : 0.10f));
                grad.addColour (0.64, p.body.interpolatedWith (black, p.isDark ? 0.04f : 0.03f));
                g.setGradientFill (grad);
                g.fillRect (r);

                // Subtle brushed horizontal hairline grain
                if (! p.isGreenScreen && r.getHeight() > titleBarH + 4)
                {
                    const int step = juce::jmax (3, (int) std::lround (3.0f * sc));
                    for (int sy = r.getY() + titleBarH + 2; sy < r.getBottom() - 2; sy += step)
                    {
                        const bool lightGrain = (((sy / step) & 1) == 0);
                        g.setColour ((lightGrain ? white : black).withAlpha (p.isDark ? 0.035f : 0.045f));
                        g.fillRect (r.getX() + 2, sy, juce::jmax (1, r.getWidth() - 4), 1);
                    }
                }

                // 1px dark CNC outer edge + 1px inner specular chrome bevel
                const auto outerEdge = p.isDark ? p.body.interpolatedWith (black, 0.72f) : p.bevelLo;
                fillRectFrame1Px (g, r, outerEdge);
                const auto in = r.reduced (1);
                if (! in.isEmpty())
                {
                    const auto lit  = p.isDark ? p.body.interpolatedWith (white, 0.34f)
                                               : p.bevelHi.interpolatedWith (white, 0.56f);
                    const auto shad = p.isDark ? p.body.interpolatedWith (black, 0.46f)
                                               : p.bevelShdw;
                    g.setColour (lit);
                    g.fillRect (in.getX(), in.getY(), in.getWidth(), 1);
                    g.fillRect (in.getX(), in.getY(), 1, in.getHeight());
                    g.setColour (shad);
                    g.fillRect (in.getX(), in.getBottom() - 1, in.getWidth(), 1);
                    g.fillRect (in.getRight() - 1, in.getY(), 1, in.getHeight());
                }
                break;
            }

            case PinkXP::FrameStyle::modernStudio:
            {
                // Clean flat studio hardware panel + subtle top micro-lift + 1px hairline border
                juce::ColourGradient grad (p.body.interpolatedWith (white, p.isDark ? 0.025f : 0.035f),
                                           0.0f, rf.getY(),
                                           p.body,
                                           0.0f, rf.getBottom(), false);
                g.setGradientFill (grad);
                g.fillRect (r);

                const auto border = PinkXP::skinHairlineOn (p.body, p.isDark ? 0.18f : 0.16f);
                fillRectFrame1Px (g, r, border);
                if (r.getWidth() >= 6 && r.getHeight() >= 6)
                {
                    g.setColour (white.withAlpha (p.isDark ? 0.07f : 0.46f));
                    g.fillRect (r.getX() + 1, r.getY() + 1, r.getWidth() - 2, 1);
                    g.setColour (p.body.interpolatedWith (black, p.isDark ? 0.40f : 0.18f));
                    g.fillRect (r.getX() + 1, r.getBottom() - 1, r.getWidth() - 2, 1);
                }
                break;
            }

            case PinkXP::FrameStyle::frostedGlass:
            {
                // Adaptive smoked obsidian crystal (dark) / icy acrylic (light)
                if (p.isDark)
                {
                    juce::ColourGradient grad (p.body.interpolatedWith (white, 0.12f), 0.0f, rf.getY(),
                                               p.body.interpolatedWith (black, 0.09f), 0.0f, rf.getBottom(), false);
                    grad.addColour (0.45, p.body.interpolatedWith (white, 0.03f));
                    g.setGradientFill (grad);
                }
                else
                {
                    juce::ColourGradient grad (p.body.interpolatedWith (white, 0.36f), 0.0f, rf.getY(),
                                               p.body.interpolatedWith (white, 0.06f), 0.0f, rf.getBottom(), false);
                    grad.addColour (0.48, p.body.interpolatedWith (white, 0.16f));
                    g.setGradientFill (grad);
                }
                g.fillRect (r);

                // Top convex frosted dome sheen over chassis body (skip in greenScreen)
                if (! p.isGreenScreen && r.getHeight() > titleBarH + 8)
                {
                    const auto sheenRect = juce::Rectangle<float> (
                        rf.getX() + 1.0f, rf.getY() + (float) titleBarH,
                        juce::jmax (1.0f, rf.getWidth() - 2.0f),
                        juce::jmax (4.0f, (rf.getHeight() - (float) titleBarH) * 0.36f));
                    juce::ColourGradient dome (white.withAlpha (p.isDark ? 0.09f : 0.18f), 0.0f, sheenRect.getY(),
                                               white.withAlpha (0.0f),                     0.0f, sheenRect.getBottom(), false);
                    g.setGradientFill (dome);
                    g.fillRect (sheenRect);
                }

                // Crisp glass rim + inner 1px ice highlight
                fillRectFrame1Px (g, r, p.isDark ? black.withAlpha (0.46f) : p.bevelLo.withAlpha (0.36f));
                const auto in = r.reduced (1);
                if (! in.isEmpty())
                {
                    if (p.isDark)
                        fillRectFrame1Px (g, in, white.withAlpha (0.11f));
                    g.setColour (white.withAlpha (p.isDark ? 0.32f : 0.72f));
                    g.fillRect (in.getX(), in.getY(), in.getWidth(), 1);
                    g.setColour (white.withAlpha (p.isDark ? 0.14f : 0.30f));
                    g.fillRect (in.getX(), in.getBottom() - 1, in.getWidth(), 1);
                }
                break;
            }

            case PinkXP::FrameStyle::neonTube:
            {
                const auto smoked = p.body.interpolatedWith (black, p.isDark ? 0.22f : 0.07f);
                g.setColour (smoked);
                g.fillRect (r);

                // Dual-channel neon tube perimeter: outer aura + inner glowing filament
                // (matches PinkXP::neonFrame alpha/mix so adjacent Neon modules share a seamless horizon)
                const auto neonEdge = p.isDark ? p.accent : PinkXP::Craft::readableAccentOn (p.accent, smoked, 3.0f);
                const auto coreCol  = p.isDark ? PinkXP::Craft::adaptiveNeonCore (p.accent, 0.24f) : neonEdge;
                fillRectFrame1Px (g, r, neonEdge.interpolatedWith (p.accent2, 0.25f).withAlpha (p.isGreenScreen ? 1.0f : 0.34f));
                if (r.getWidth() >= 6 && r.getHeight() >= 6)
                    fillRectFrame1Px (g, r.reduced (1), coreCol.withAlpha (0.78f));

                // Corner cyber energy brackets
                if (r.getWidth() >= 24 && r.getHeight() >= 24)
                {
                    const auto cornerCol = p.isDark ? PinkXP::Craft::adaptiveNeonCore (p.accent2, 0.36f)
                                                    : PinkXP::Craft::readableAccentOn (p.accent2, smoked, 3.0f);
                    PinkXP::drawPixelCorners (g, r.reduced (1), cornerCol.withAlpha (0.90f),
                                              juce::jmax (4, (int) std::lround (5.0f * sc)), 1);
                }
                break;
            }

            case PinkXP::FrameStyle::crtPhosphor:
            {
                g.setColour (p.body);
                g.fillRect (r);

                // Crisp 2px CRT scanlines over chassis (skip in greenScreen)
                if (! p.isGreenScreen && r.getHeight() > titleBarH + 4)
                {
                    g.setColour (black.withAlpha (p.isDark ? 0.14f : 0.055f));
                    for (int sy = r.getY() + titleBarH + 1; sy < r.getBottom() - 1; sy += 2)
                        g.fillRect (r.getX() + 1, sy, juce::jmax (1, r.getWidth() - 2), 1);
                }

                // Sharp 0px phosphor terminal border + subtle inner phosphor echo
                const auto crtEdge = p.isDark ? p.accent : PinkXP::Craft::readableAccentOn (p.accent, p.body, 3.0f);
                fillRectFrame1Px (g, r, crtEdge.withAlpha (0.90f));
                if (r.getWidth() >= 6 && r.getHeight() >= 6)
                    fillRectFrame1Px (g, r.reduced (1), crtEdge.withAlpha (0.24f));
                break;
            }

            case PinkXP::FrameStyle::chromaNone:
            default:
                g.setColour (p.body);
                g.fillRect (r);
                fillRectFrame1Px (g, r, PinkXP::skinHairlineOn (p.body, 0.20f));
                break;
        }
    }

    // Themed sub-deck titlebar matching PinkXP::drawPinkTitleBar across ALL 6 SkinIds
    void drawDeckTitleBar (juce::Graphics& g,
                           juce::Rectangle<int> tbRect,
                           const DeckPalette& p,
                           float sc,
                           bool drawStripes,
                           juce::Rectangle<int> leftStripeBand = {},
                           juce::Rectangle<int> rightStripeBand = {},
                           bool mainSticker = false)
    {
        if (tbRect.isEmpty())
            return;

        juce::Graphics::ScopedSaveState ss (g);
        const float y0 = (float) tbRect.getY();
        const float y1 = (float) tbRect.getBottom();
        const auto white = juce::Colours::white;
        const auto black = juce::Colours::black;
        const int bw = juce::jlimit (1, 2, (int) std::lround (sc));

        if (p.millennium)
        {
            PinkXP::Millennium::drawBand (g, tbRect, false, 0);
            if (drawStripes)
            {
                // The left bay is independent of the centred title. Keep the
                // original device engraving in the right bay if it fits.
                const int side = juce::jmin (leftStripeBand.getWidth() - 2, tbRect.getHeight());
                if (side >= 12)
                {
                    const int d = side > 13 ? side - 2 : side;
                    const auto icon = leftStripeBand.withSizeKeepingCentre (d, d).getIntersection (tbRect);
                    if (PinkXP::followsThemeIcon())
                        PinkXP::Millennium::drawModuleMark (g, icon, ModuleType::winampPlayer, p.titleInk, p.titleBg);
                    else
                        PinkXP::drawSelectedTitleIcon (g, icon, p.titleInk);
                }
                if (mainSticker && PinkXP::getCurrentSkin() == PinkXP::SkinId::purikura)
                    PinkXP::Purikura::draw (g, tbRect.withX (rightStripeBand.getX()).withWidth (rightStripeBand.getWidth()),
                                            ModuleType::winampPlayer);
                else if (rightStripeBand.getWidth() >= 13 && rightStripeBand.getHeight() >= 9)
                    PinkXP::Millennium::drawMark (g, rightStripeBand.reduced (1), p.titleInk, p.activeFocus);
            }
            return;
        }

        if (p.paper())
        {
            g.setColour (p.titleBg);
            g.fillRect (tbRect);
            g.setColour (p.bevelLo);
            g.fillRect (tbRect.withTrimmedTop (tbRect.getHeight() - 1));
            if (drawStripes)
            {
                // Paired speaker perforations leave the heading and the mini buttons clear.
                const auto pitch = juce::jmax (3, (int) std::round (3.5f * sc));
                const int size = juce::jmax (1, pitch / 3);
                for (auto band : { leftStripeBand, rightStripeBand })
                {
                    if (band.getWidth() < 3 * pitch || band.isEmpty()) continue;
                    int count = juce::jmin (15, band.getWidth() / pitch - 2);
                    int x = band.getCentreX() - (count - 1) * pitch / 2;
                    for (int i = 0; i < count; ++i)
                    {
                        g.setColour (i == 0 && p.activeFocus ? p.accent : p.bodyInk.withAlpha (.32f));
                        g.fillRect (x + i * pitch, band.getCentreY() - size / 2, size, size);
                    }
                }
            }
            return;
        }
        if (isLiquidDeck (p))
        {
            if (drawStripes)
                for (auto band : { leftStripeBand, rightStripeBand })
                {
                    if (band.getWidth() < 6 || band.isEmpty()) continue;
                    const float cy = band.toFloat().getCentreY();
                    const auto c = p.titleInk.interpolatedWith (p.accent2, .44f);
                    const auto x0 = (float) band.getX(), x1 = (float) band.getRight();
                    juce::ColourGradient line (c.withAlpha (.10f), x0, cy, c.withAlpha (.10f), x1, cy, false);
                    line.addColour (.46, c.withAlpha (.78f));
                    g.setGradientFill (line);
                    g.drawLine (x0, cy, x1, cy, juce::jmax (1.f, .9f * sc));
                }
            return;
        }

        if (p.desktop())
        {
            PinkXP::Desktop::drawDeckCaption (g, tbRect);
            if (! p.activeFocus)
            {
                g.setColour (p.titleBg.darker (.35f).withAlpha (.48f));
                g.fillRect (tbRect);
            }
            return;
        }
        if (p.metal())
        {
            PinkXP::Metal::drawDeckCaption (g, tbRect);
            if (! p.activeFocus)
            {
                g.setColour (p.titleBg.withAlpha (.26f));
                g.fillRect (tbRect);
            }
            if (drawStripes)
                for (const auto band : { leftStripeBand, rightStripeBand })
                {
                    if (band.getWidth() < 4 || band.isEmpty()) continue;
                    g.setColour (p.titleInk.withAlpha (.24f));
                    g.fillRect (band.getX(), band.getCentreY(), band.getWidth(), 1);
                }
            return;
        }

        switch (p.style)
        {
            case PinkXP::FrameStyle::machinedChrome:
            {
                // Exact 4-stop brushed chrome crease titlebar (38% / 42% specular ridge)
                juce::ColourGradient grad (p.titleBg.interpolatedWith (white, 0.36f), 0.0f, y0,
                                           p.titleBg.interpolatedWith (white, 0.08f), 0.0f, y1, false);
                grad.addColour (0.38, p.titleBg.interpolatedWith (white, 0.16f));
                grad.addColour (0.42, p.titleBg.interpolatedWith (black, 0.10f));
                g.setGradientFill (grad);
                g.fillRect (tbRect);
                g.setColour (p.titleBg.interpolatedWith (white, 0.72f));
                g.fillRect (tbRect.getX(), tbRect.getY(), tbRect.getWidth(), 1);
                g.setColour (p.titleBg.darker (0.55f));
                g.fillRect (tbRect.getX(), tbRect.getBottom() - 1, tbRect.getWidth(), 1);
                break;
            }

            case PinkXP::FrameStyle::modernStudio:
            {
                // Clean flat studio titlebar + crisp 1px subtle bottom divider
                g.setColour (p.titleBg);
                g.fillRect (tbRect);
                g.setColour (p.titleBg.darker (0.22f));
                g.fillRect (tbRect.getX(), tbRect.getBottom() - 1, tbRect.getWidth(), 1);
                break;
            }

            case PinkXP::FrameStyle::frostedGlass:
            {
                // Frosted glass 3-stop luminous fill + 40% white dome sheen + 1px ice highlight
                juce::ColourGradient grad (p.titleBg.interpolatedWith (white, 0.34f), 0.0f, y0,
                                           p.titleBg.darker (0.06f),                 0.0f, y1, false);
                grad.addColour (0.52, p.titleBg);
                g.setGradientFill (grad);
                g.fillRect (tbRect);

                const auto dome = tbRect.withHeight (juce::jmax (2, tbRect.getHeight() * 2 / 5)).toFloat();
                juce::ColourGradient dg (white.withAlpha (0.24f), 0.0f, dome.getY(),
                                         white.withAlpha (0.04f), 0.0f, dome.getBottom(), false);
                g.setGradientFill (dg);
                g.fillRect (dome);

                g.setColour (white.withAlpha (0.68f));
                g.fillRect (tbRect.getX(), tbRect.getY(), tbRect.getWidth(), 1);
                g.setColour (white.withAlpha (0.22f));
                g.fillRect (tbRect.getX(), tbRect.getBottom() - 1, tbRect.getWidth(), 1);
                break;
            }

            case PinkXP::FrameStyle::neonTube:
            {
                // Neon lightbox titlebar (exact PinkXP::drawPinkTitleBar neon recipe)
                if (p.finish == DeckFinish::signal)
                {
                    PinkXP::SignalChrome::drawBand (g, tbRect);
                    break;
                }
                const auto upper = p.titleBg;
                const auto lower = PinkXP::interpolateOkLab (p.titleBg, p.accent2, 0.40f);
                juce::ColourGradient grad (upper.interpolatedWith (white, 0.12f), 0.0f, y0,
                                           lower,                                 0.0f, y1, false);
                grad.addColour (0.40, upper);
                g.setGradientFill (grad);
                g.fillRect (tbRect);

                // Top tube filament + subtle halo
                g.setColour (upper.interpolatedWith (white, 0.55f).withAlpha (0.85f));
                g.fillRect (tbRect.getX(), tbRect.getY(), tbRect.getWidth(), 1);
                if (tbRect.getHeight() >= 8)
                {
                    g.setColour (upper.interpolatedWith (white, 0.28f).withAlpha (0.30f));
                    g.fillRect (tbRect.getX(), tbRect.getY() + 1, tbRect.getWidth(), 1);
                }
                // Bottom luminous tube + bloom (leaks neon glow into deck below!)
                const auto botCore = lower.interpolatedWith (white, 0.50f);
                if (tbRect.getHeight() >= 10)
                {
                    g.setColour (lower.interpolatedWith (white, 0.25f).withAlpha (0.36f));
                    g.fillRect (tbRect.getX(), tbRect.getBottom() - 3, tbRect.getWidth(), 2);
                }
                g.setColour (botCore);
                g.fillRect (tbRect.getX(), tbRect.getBottom() - 1, tbRect.getWidth(), 1);
                break;
            }

            case PinkXP::FrameStyle::crtPhosphor:
            {
                // Phosphor bar + 2px scanlines + bright top phosphor edge
                if (p.finish == DeckFinish::signal)
                {
                    PinkXP::SignalChrome::drawBand (g, tbRect);
                    break;
                }
                g.setColour (p.titleBg);
                g.fillRect (tbRect);
                if (! p.isGreenScreen)
                {
                    g.setColour (black.withAlpha (0.12f));
                    for (int sy = tbRect.getY() + 1; sy < tbRect.getBottom(); sy += 2)
                        g.fillRect (tbRect.getX(), sy, tbRect.getWidth(), 1);
                }
                g.setColour (p.titleBg.interpolatedWith (white, 0.32f));
                g.fillRect (tbRect.getX(), tbRect.getY(), tbRect.getWidth(), 1);
                g.setColour (p.titleBg.darker (0.52f));
                g.fillRect (tbRect.getX(), tbRect.getBottom() - 1, tbRect.getWidth(), 1);
                break;
            }

            case PinkXP::FrameStyle::pixelBevel:
            default:
            {
                g.setColour (p.titleBg);
                g.fillRect (tbRect);
                g.setColour (p.titleBg.brighter (0.35f));
                g.fillRect (tbRect.getX(), tbRect.getY(), tbRect.getWidth(), 1);
                g.setColour (p.bevelLo);
                g.fillRect (tbRect.getX(), tbRect.getBottom() - 1, tbRect.getWidth(), 1);
                break;
            }
        }

        // Flanking titlebar decorative pinstripes tailored to each skin
        if (! drawStripes)
            return;

        auto paintBand = [&] (juce::Rectangle<int> band)
        {
            if (band.getWidth() < 4 || band.getHeight() < 3)
                return;

            if (p.style == PinkXP::FrameStyle::modernStudio)
            {
                // Refined single minimal 1px hairline
                g.setColour (p.titleInk.withAlpha (0.28f));
                g.fillRect (band.getX(), band.getCentreY(), band.getWidth(), 1);
            }
            else if (p.style == PinkXP::FrameStyle::machinedChrome)
            {
                // Machined engraved dual metallic grooves (dark groove + bright catchlight)
                const int cy = band.getCentreY();
                const int gap = juce::jmax (2, (int) std::lround (2.2f * sc));
                for (int off : { -gap, gap })
                {
                    const int ly = juce::jlimit (band.getY(), band.getBottom() - 2, cy + off);
                    g.setColour (black.withAlpha (0.32f));
                    g.fillRect (band.getX(), ly, band.getWidth(), 1);
                    g.setColour (white.withAlpha (0.38f));
                    g.fillRect (band.getX(), ly + 1, band.getWidth(), 1);
                }
            }
            else if (p.style == PinkXP::FrameStyle::frostedGlass)
            {
                // Soft translucent frosted glass horizontal bar
                const int barH = juce::jmax (2, (int) std::lround (2.4f * sc));
                const auto pill = juce::Rectangle<float> ((float) band.getX(),
                                                          (float) band.getCentreY() - (float) barH * 0.5f,
                                                          (float) band.getWidth(),
                                                          (float) barH);
                g.setColour (white.withAlpha (0.26f));
                g.fillRoundedRectangle (pill, (float) barH * 0.5f);
            }
            else if (p.style == PinkXP::FrameStyle::neonTube)
            {
                // Crisp dual glowing neon rails
                const int cy = band.getCentreY();
                const int gap = juce::jmax (2, (int) std::lround (2.0f * sc));
                g.setColour (p.titleInk.withAlpha (0.55f));
                g.fillRect (band.getX(), cy - gap / 2, band.getWidth(), 1);
                g.setColour (p.titleInk.withAlpha (0.25f));
                g.fillRect (band.getX(), cy + gap / 2 + 1, band.getWidth(), 1);
            }
            else if (p.style == PinkXP::FrameStyle::crtPhosphor)
            {
                // Segmented terminal block dashes (4px on, 2px off)
                const int segOn = juce::jmax (3, (int) std::lround (4.0f * sc));
                const int step  = segOn + juce::jmax (2, (int) std::lround (2.0f * sc));
                const int cy    = band.getCentreY();
                g.setColour (p.titleInk.withAlpha (0.45f));
                for (int x = band.getX(); x < band.getRight(); x += step)
                    g.fillRect (x, cy, juce::jmin (segOn, band.getRight() - x), juce::jmax (1, bw));
            }
            else
            {
                // Classic Pixel XP 3-row retro Winamp pinstripes
                const int stripeH = juce::jmax (1, bw / 2);
                const int gap     = juce::jmax (2, (int) std::lround (2.0f * sc));
                const int startY  = band.getCentreY() - gap;
                g.setColour (p.titleInk.withAlpha (0.36f));
                for (int row = 0; row < 3; ++row)
                {
                    const int sy = startY + row * gap;
                    if (sy >= band.getY() && sy < band.getBottom())
                        g.fillRect (band.getX(), sy, band.getWidth(), stripeH);
                }
            }
        };

        paintBand (leftStripeBand);
        paintBand (rightStripeBand);
    }

    // Recessed hardware well (LCD displays, slider grooves, playlist box) across ALL 6 skins.
    // NEVER no-ops in Green Screen / Transparent backdrop modes (unlike SkinCraft::drawPanelWell).
    void drawDeckWell (juce::Graphics& g,
                       juce::Rectangle<int> r,
                       juce::Colour fill,
                       const DeckPalette& p,
                       float sc,
                       bool isLcd = true,
                       int pixelBevelW = 1)
    {
        if (r.isEmpty())
            return;

        juce::Graphics::ScopedSaveState ss (g);
        const auto rf = r.toFloat();
        const auto white = juce::Colours::white;
        const auto black = juce::Colours::black;
        const bool darkFill = (fill.getPerceivedBrightness() < 0.45f);

        if (p.millennium)
            return PinkXP::Millennium::drawKey (g, r, fill, PinkXP::Millennium::Relief::recessed);

        if (p.paper())
        {
            g.setColour (fill);
            g.fillRect (r);
            fillRectFrame1Px (g, r, p.bevelLo);
            return;
        }

        if (isLiquidDeck (p))
        {
            const auto radius = juce::jmin (4.5f * sc, rf.getHeight() * .3f);
            PinkXP::Liquid::drawSurface (g, rf, PinkXP::Liquid::Surface::well,
                                         fill, isLcd ? p.lcdPrimary : p.accent, radius);
            return;
        }

        switch (p.style)
        {
            case PinkXP::FrameStyle::pixelBevel:
            {
                drawHardBevel (g, r, fill, p.bevelHi, p.bevelLo, pixelBevelW, true);
                if (pixelBevelW >= 2 && r.getWidth() >= 8 && r.getHeight() >= 8)
                {
                    const auto in = r.reduced (pixelBevelW);
                    g.setColour (p.bevelShdw.withAlpha (0.55f));
                    g.fillRect (in.getX(), in.getY(), in.getWidth(), 1);
                    g.fillRect (in.getX(), in.getY(), 1, in.getHeight());
                }
                break;
            }

            case PinkXP::FrameStyle::machinedChrome:
            {
                // CNC milled deep trough + top 2-3px cast inner shadow + bottom metallic catchlight
                g.setColour (fill);
                g.fillRect (r);

                const auto in = r.reduced (1);
                if (! in.isEmpty())
                {
                    const int shadowRows = juce::jmin (3, juce::jmax (1, in.getHeight() / 4));
                    const float alphas[3] = { 0.34f, 0.18f, 0.08f };
                    for (int i = 0; i < shadowRows; ++i)
                    {
                        g.setColour (black.withAlpha (alphas[i]));
                        g.fillRect (in.getX(), in.getY() + i, in.getWidth(), 1);
                    }
                    if (in.getHeight() >= 4)
                    {
                        g.setColour (white.withAlpha (darkFill ? 0.14f : 0.44f));
                        g.fillRect (in.getX(), in.getBottom() - 1, in.getWidth(), 1);
                    }
                }
                fillRectFrame1Px (g, r, p.isDark ? black.withAlpha (0.78f) : p.bevelLo.withAlpha (0.85f));
                break;
            }

            case PinkXP::FrameStyle::modernStudio:
            {
                const float rad = (r.getWidth() >= 8 && r.getHeight() >= 8)
                                      ? juce::jmin (2.5f * sc, (float) juce::jmin (r.getWidth(), r.getHeight()) * 0.25f)
                                      : 0.0f;
                g.setColour (fill);
                if (rad > 0.6f) g.fillRoundedRectangle (rf, rad);
                else            g.fillRect (r);

                const auto border = p.isDark
                                        ? p.body.interpolatedWith (white, 0.15f)
                                        : p.body.interpolatedWith (black, 0.18f);
                g.setColour (border);
                if (rad > 0.6f) g.drawRoundedRectangle (rf.reduced (0.5f), rad, 1.0f);
                else            fillRectFrame1Px (g, r, border);

                if (r.getHeight() >= 8 && r.getWidth() >= 8)
                {
                    const int inset = juce::jmax (1, (int) std::ceil (rad * 0.7f));
                    g.setColour (black.withAlpha (darkFill ? 0.24f : 0.08f));
                    g.fillRect (r.getX() + inset, r.getY() + 1, juce::jmax (1, r.getWidth() - inset * 2), 1);
                }
                break;
            }

            case PinkXP::FrameStyle::frostedGlass:
            {
                const float rad = (r.getWidth() >= 8 && r.getHeight() >= 8)
                                      ? juce::jmin (3.5f * sc, (float) juce::jmin (r.getWidth(), r.getHeight()) * 0.30f)
                                      : 0.0f;
                juce::ColourGradient grad (fill.interpolatedWith (black, darkFill ? 0.12f : 0.04f), 0.0f, rf.getY(),
                                           fill.interpolatedWith (white, darkFill ? 0.04f : 0.05f), 0.0f, rf.getBottom(), false);
                g.setGradientFill (grad);
                if (rad > 0.6f) g.fillRoundedRectangle (rf, rad);
                else            g.fillRect (r);

                // Subtle glass cover reflection across top 35% of LCD wells (skip in greenScreen)
                if (isLcd && ! p.isGreenScreen && r.getHeight() >= 10)
                {
                    const auto sheen = rf.reduced (1.0f).withHeight (juce::jmax (2.0f, rf.getHeight() * 0.34f));
                    juce::ColourGradient dg (white.withAlpha (0.09f), 0.0f, sheen.getY(),
                                             white.withAlpha (0.0f),  0.0f, sheen.getBottom(), false);
                    g.setGradientFill (dg);
                    if (rad > 0.8f) g.fillRoundedRectangle (sheen, juce::jmax (1.0f, rad - 1.0f));
                    else            g.fillRect (sheen);
                }

                g.setColour (black.withAlpha (p.isDark ? 0.56f : 0.36f));
                if (rad > 0.6f) g.drawRoundedRectangle (rf.reduced (0.5f), rad, 1.0f);
                else            fillRectFrame1Px (g, r, black.withAlpha (p.isDark ? 0.56f : 0.36f));

                if (r.getWidth() >= 8 && r.getHeight() >= 6)
                {
                    const int inset = juce::jmax (1, (int) std::ceil (rad * 0.65f));
                    g.setColour (white.withAlpha (p.isDark ? 0.24f : 0.56f));
                    g.fillRect (r.getX() + inset, r.getBottom() - 1, juce::jmax (1, r.getWidth() - inset * 2), 1);
                }
                break;
            }

            case PinkXP::FrameStyle::neonTube:
            {
                const float rad = (r.getWidth() >= 10 && r.getHeight() >= 10)
                                      ? juce::jmin (2.0f * sc, (float) juce::jmin (r.getWidth(), r.getHeight()) * 0.20f)
                                      : 0.0f;
                g.setColour (fill);
                if (rad > 0.6f) g.fillRoundedRectangle (rf, rad);
                else            g.fillRect (r);

                // Subtle inner neon rim bloom (skip in greenScreen)
                const auto neonRim = darkFill
                                         ? p.accent
                                         : PinkXP::Craft::readableAccentOn (p.accent, fill, 2.8f);
                if (isLcd && ! p.isGreenScreen && r.getHeight() >= 12)
                {
                    const float rimH = juce::jmin (4.0f, rf.getHeight() * 0.18f);
                    juce::ColourGradient topBloom (neonRim.withAlpha (0.20f), 0.0f, rf.getY(),
                                                   neonRim.withAlpha (0.0f),  0.0f, rf.getY() + rimH, false);
                    g.setGradientFill (topBloom);
                    g.fillRect (rf.getX() + 1.0f, rf.getY() + 1.0f, juce::jmax (1.0f, rf.getWidth() - 2.0f), rimH);
                }

                if (rad > 0.6f)
                {
                    g.setColour (p.bevelLo.withAlpha (0.88f));
                    g.drawRoundedRectangle (rf.reduced (0.5f), rad, 1.0f);
                    if (r.getWidth() >= 6 && r.getHeight() >= 6)
                    {
                        g.setColour (neonRim.withAlpha (isLcd ? 0.62f : 0.48f));
                        g.drawRoundedRectangle (rf.reduced (1.3f), juce::jmax (0.5f, rad - 0.6f), 0.9f);
                    }
                }
                else
                {
                    fillRectFrame1Px (g, r, p.bevelLo.withAlpha (0.88f));
                    if (r.getWidth() >= 6 && r.getHeight() >= 6)
                        fillRectFrame1Px (g, r.reduced (1), neonRim.withAlpha (isLcd ? 0.62f : 0.48f));
                }
                break;
            }

            case PinkXP::FrameStyle::crtPhosphor:
            {
                g.setColour (fill);
                g.fillRect (r);
                const auto crtEdge = darkFill
                                         ? p.accent
                                         : PinkXP::Craft::readableAccentOn (p.accent, fill, 3.0f);
                fillRectFrame1Px (g, r, crtEdge.withAlpha (isLcd ? 0.78f : 0.62f));
                if (r.getWidth() >= 6 && r.getHeight() >= 6)
                    fillRectFrame1Px (g, r.reduced (1), crtEdge.withAlpha (0.18f));
                break;
            }

            case PinkXP::FrameStyle::chromaNone:
            default:
                g.setColour (fill);
                g.fillRect (r);
                fillRectFrame1Px (g, r, p.bevelLo.withAlpha (0.5f));
                break;
        }
    }

    // Subtle CRT scanline post-pass inside LCD wells only (zero chroma bleed)
    void applyLcdPostFx (juce::Graphics& g, juce::Rectangle<int> inner, const DeckPalette& p)
    {
        if (inner.isEmpty() || p.isGreenScreen)
            return;
        if (p.style == PinkXP::FrameStyle::crtPhosphor)
        {
            g.setColour (juce::Colours::black.withAlpha (0.18f));
            for (int y = inner.getY() + 1; y < inner.getBottom(); y += 2)
                g.fillRect (inner.getX(), y, inner.getWidth(), 1);
        }
    }

    // Interactive button chrome across ALL 6 SkinIds:
    //   - Standard buttons (>= 18x14 px) delegate directly to PinkXP::Craft::drawControlChrome
    //     for 100% authentic Y2Kmeter skin parity (4x4 active pixel dither on pinkXP, 4-stop
    //     crease + LED on chrome, rounded studio lip on modern, frosted dome on glass, glowing
    //     dual neon rim on neon, sharp phosphor frame on crt).
    //   - Compact micro-buttons (< 18 or < 14 px, e.g. 9x9 titlebar & mini transport at 1x)
    //     use crisp 1px-bevel micro-chrome per skin so icons never get crushed by 3px bevels.
    void drawDeckButton (juce::Graphics& g,
                         juce::Rectangle<int> r,
                         const DeckPalette& p,
                         float sc,
                         bool active,
                         bool pressed,
                         bool hovered,
                         bool accentFillWhenPressed = false)
    {
        if (r.isEmpty())
            return;

        juce::Graphics::ScopedSaveState ss (g);

        if (p.millennium)
            return PinkXP::Millennium::drawKey (g, r, pressed || active ? p.btnDown : hovered ? p.btnHover : p.btnBg,
                pressed || active ? PinkXP::Millennium::Relief::pressed : PinkXP::Millennium::Relief::raised);

        if (isLiquidDeck (p))
        {
            const auto tone = p.btnBg.interpolatedWith (p.accent, pressed ? .39f : active ? .28f : hovered ? .14f : .015f);
            const auto cap = r.toFloat().reduced (pressed ? .82f : .12f);
            PinkXP::Liquid::drawSurface (g, cap, pressed ? PinkXP::Liquid::Surface::well : PinkXP::Liquid::Surface::key,
                                         tone, p.accent2, cap.getHeight() * .5f);
            if (active || hovered)
            {
                g.setColour ((active ? p.accent2 : p.btnInk).withAlpha (active ? .92f : .42f));
                g.drawRoundedRectangle (cap.reduced (.65f), juce::jmin (cap.getWidth(), cap.getHeight()) * .45f,
                                        active ? 1.25f : .9f);
            }
            return;
        }

        if (p.paper())
        {
            g.setColour (pressed || active ? p.btnDown : hovered ? p.btnHover : p.btnBg);
            g.fillRect (r);
            fillRectFrame1Px (g, r, pressed || active ? p.btnDown : hovered ? p.btnInk : p.bevelLo);
            return;
        }
        if (p.desktop())
        {
            const auto fill = active || pressed ? p.btnDown : p.btnBg;
            if (r.getHeight() >= 10 && r.getWidth() >= 9)
                PinkXP::Desktop::drawControl (g, r, fill, pressed, hovered, active && p.finish == DeckFinish::luna);
            else
                drawHardBevel (g, r, hovered ? fill.brighter (.12f) : fill, p.bevelHi, p.bevelLo, 1, pressed);
            return;
        }
        if (p.metal())
        {
            PinkXP::Metal::drawControl (g, r, p.btnBg, pressed, hovered, active);
            return;
        }

        // When a .wsz needs a vector fallback, keep its controls on the local
        // palette. Craft would otherwise pick up the app's active metal variant.
        const bool useFullCraft = r.getWidth() >= 18 && r.getHeight() >= 14 && ! PinkXP::Metal::enabled();
        if (useFullCraft)
        {
            const auto state = pressed ? PinkXP::ControlState::pressed
                             : active  ? PinkXP::ControlState::active
                             : hovered ? PinkXP::ControlState::hover
                                       : PinkXP::ControlState::normal;

            const auto fillCol = (pressed && accentFillWhenPressed) ? p.accent : p.btnBg;
            float radOverride = -1.0f;
            if (p.style == PinkXP::FrameStyle::modernStudio)
                radOverride = juce::jmin (p.tokens.controlRadius * juce::jmax (0.75f, sc * 0.72f),
                                          (float) juce::jmin (r.getWidth(), r.getHeight()) * 0.30f);
            else if (p.style == PinkXP::FrameStyle::frostedGlass)
                radOverride = juce::jmin (p.tokens.controlRadius * juce::jmax (0.75f, sc * 0.72f),
                                          (float) juce::jmin (r.getWidth(), r.getHeight()) * 0.36f);
            else if (p.style == PinkXP::FrameStyle::neonTube)
                radOverride = juce::jmin (p.tokens.controlRadius,
                                          (float) juce::jmin (r.getWidth(), r.getHeight()) * 0.22f);

            PinkXP::Craft::drawControlChrome (g, r, fillCol, state, radOverride);
            return;
        }

        // Micro-button path (< 18x14 px) — 1px skin-faithful craft so glyphs stay spacious & razor-sharp
        const auto rf = r.toFloat();
        const auto white = juce::Colours::white;
        const auto black = juce::Colours::black;
        const auto fillBase = (pressed && accentFillWhenPressed)
                                  ? p.accent
                                  : (pressed ? p.btnDown : (hovered ? p.btnHover : p.btnBg));

        switch (p.style)
        {
            case PinkXP::FrameStyle::pixelBevel:
            {
                drawHardBevel (g, r, fillBase, p.bevelHi, p.bevelLo, 1, pressed || active);
                if (active && ! pressed && r.getWidth() >= 8 && r.getHeight() >= 8)
                {
                    g.setColour (PinkXP::pink200.withAlpha (0.55f));
                    for (int py = r.getY() + 2; py < r.getBottom() - 2; py += 2)
                        for (int px = r.getX() + 2 + ((py & 2) ? 1 : 0); px < r.getRight() - 2; px += 2)
                            g.fillRect (px, py, 1, 1);
                }
                break;
            }

            case PinkXP::FrameStyle::machinedChrome:
            {
                const bool darkBtn = fillBase.getPerceivedBrightness() < 0.45f;
                juce::ColourGradient grad (
                    fillBase.interpolatedWith (pressed ? black : white, darkBtn ? 0.14f : 0.34f), 0.0f, rf.getY(),
                    fillBase.interpolatedWith (pressed ? white : black, darkBtn ? 0.10f : 0.12f), 0.0f, rf.getBottom(), false);
                g.setGradientFill (grad);
                g.fillRect (r);
                fillRectFrame1Px (g, r, darkBtn ? black.withAlpha (0.76f) : p.bevelLo);
                if (! pressed && r.getWidth() >= 5 && r.getHeight() >= 5)
                {
                    g.setColour (white.withAlpha (darkBtn ? 0.30f : 0.56f));
                    g.fillRect (r.getX() + 1, r.getY() + 1, r.getWidth() - 2, 1);
                }
                if (active && r.getWidth() >= 6)
                {
                    g.setColour (p.accent);
                    g.fillRect (r.getX() + 1, r.getY() + 1, r.getWidth() - 2, 1);
                }
                break;
            }

            case PinkXP::FrameStyle::modernStudio:
            {
                const float rad = juce::jmin (2.0f, (float) juce::jmin (r.getWidth(), r.getHeight()) * 0.25f);
                const auto f = (active && ! pressed)
                                   ? fillBase.interpolatedWith (p.accent, p.isDark ? 0.24f : 0.16f)
                                   : fillBase;
                g.setColour (f);
                g.fillRoundedRectangle (rf, rad);
                const auto rim = (pressed || active)
                                     ? p.accent
                                     : PinkXP::skinHairlineOn (f, hovered ? 0.24f : 0.16f);
                g.setColour (rim);
                g.drawRoundedRectangle (rf.reduced (0.5f), rad, 1.0f);
                break;
            }

            case PinkXP::FrameStyle::frostedGlass:
            {
                const float rad = juce::jmin (2.5f, (float) juce::jmin (r.getWidth(), r.getHeight()) * 0.32f);
                const bool darkBtn = fillBase.getPerceivedBrightness() < 0.45f;
                const auto f = (active && ! pressed)
                                   ? fillBase.interpolatedWith (p.accent, darkBtn ? 0.22f : 0.16f)
                                   : fillBase;
                juce::ColourGradient grad (f.interpolatedWith (white, darkBtn ? 0.16f : 0.36f), 0.0f, rf.getY(),
                                           f.interpolatedWith (black, darkBtn ? 0.08f : 0.04f), 0.0f, rf.getBottom(), false);
                g.setGradientFill (grad);
                g.fillRoundedRectangle (rf, rad);
                if (! pressed && r.getHeight() >= 6)
                {
                    g.setColour (white.withAlpha (darkBtn ? 0.38f : 0.72f));
                    g.fillRect (r.getX() + 2, r.getY() + 1, juce::jmax (1, r.getWidth() - 4), 1);
                }
                g.setColour ((pressed || active) ? p.accent.withAlpha (0.80f)
                                                 : (darkBtn ? black.withAlpha (0.44f) : p.bevelLo.withAlpha (0.36f)));
                g.drawRoundedRectangle (rf.reduced (0.5f), rad, 1.0f);
                break;
            }

            case PinkXP::FrameStyle::neonTube:
            {
                const auto smoked = fillBase.interpolatedWith (black, p.isDark ? 0.22f : 0.08f);
                const auto body   = (pressed || active) ? smoked.interpolatedWith (p.accent, 0.24f) : smoked;
                g.setColour (body);
                g.fillRect (r);
                const auto neon = (pressed || active || hovered)
                                      ? (p.isDark ? PinkXP::Craft::adaptiveNeonCore (p.accent, 0.36f)
                                                  : PinkXP::Craft::readableAccentOn (p.accent, body, 3.0f))
                                      : p.accent.withAlpha (0.64f);
                fillRectFrame1Px (g, r, neon);
                break;
            }

            case PinkXP::FrameStyle::crtPhosphor:
            {
                const auto body = (pressed || active)
                                      ? fillBase.interpolatedWith (p.accent, p.isDark ? 0.26f : 0.20f)
                                      : fillBase;
                g.setColour (body);
                g.fillRect (r);
                const auto edge = p.isDark ? p.accent : PinkXP::Craft::readableAccentOn (p.accent, body, 3.0f);
                fillRectFrame1Px (g, r, edge.withAlpha ((pressed || active || hovered) ? 1.0f : 0.74f));
                break;
            }

            case PinkXP::FrameStyle::chromaNone:
            default:
                drawHardBevel (g, r, fillBase, p.bevelHi, p.bevelLo, 1, pressed || active);
                break;
        }
    }

    // ========================================================================
    // Crisp Native-DPI Vector Glyphs (7-seg digits, transport, titlebar, bolt)
    // ========================================================================
    void drawVector7SegDigit (juce::Graphics& g,
                              juce::Rectangle<float> box,
                              int digit,
                              juce::Colour litCol,
                              juce::Colour dimCol,
                              const DeckPalette& p)
    {
        static constexpr uint8_t kSegs[10] = {
            0x3F, 0x06, 0x5B, 0x4F, 0x66,
            0x6D, 0x7D, 0x07, 0x7F, 0x6F
        };
        const uint8_t mask = (digit >= 0 && digit <= 9) ? kSegs[digit] : 0u;
        const float x = box.getX();
        const float y = box.getY();
        const float w = box.getWidth();
        const float h = box.getHeight();
        const float t = juce::jmax (1.25f, juce::jmin (w * 0.22f, h * 0.14f));
        const float gap = juce::jmax (0.6f, t * 0.35f);
        const float midY = y + (h - t) * 0.5f;
        const float halfH = juce::jmax (1.0f, (h - t * 3.0f) * 0.5f);

        const bool wantGlow = ! p.isGreenScreen
                           && (p.style == PinkXP::FrameStyle::neonTube
                               || p.style == PinkXP::FrameStyle::crtPhosphor);
        const auto coreLit  = (p.style == PinkXP::FrameStyle::neonTube)
                                  ? PinkXP::Craft::adaptiveNeonCore (litCol, 0.30f)
                                  : litCol;

        auto seg = [&] (int bit, juce::Rectangle<float> sr)
        {
            const bool on = (mask & (1u << bit)) != 0u;
            if (on && wantGlow)
            {
                g.setColour (litCol.withAlpha (p.style == PinkXP::FrameStyle::neonTube ? 0.28f : 0.20f));
                g.fillRect (sr.expanded (0.85f));
            }
            g.setColour (on ? coreLit : dimCol);
            if (p.tokens.pixelSnapped)
                g.fillRect (sr.toNearestInt());
            else
                g.fillRect (sr);
        };

        seg (0, { x + t * 0.7f,   y,                     w - t * 1.4f, t });       // top
        seg (1, { x + w - t,      y + t + gap * 0.3f,    t,            halfH });   // upper-right
        seg (2, { x + w - t,      midY + t + gap * 0.3f, t,            halfH });   // lower-right
        seg (3, { x + t * 0.7f,   y + h - t,             w - t * 1.4f, t });       // bottom
        seg (4, { x,              midY + t + gap * 0.3f, t,            halfH });   // lower-left
        seg (5, { x,              y + t + gap * 0.3f,    t,            halfH });   // upper-left
        seg (6, { x + t * 0.7f,   midY,                  w - t * 1.4f, t });       // middle
    }

    // kind: 0=Prev, 1=Play, 2=Pause, 3=Stop, 4=Next, 5=Eject
    void drawVectorTransportGlyph (juce::Graphics& g,
                                   juce::Rectangle<int> box,
                                   int kind,
                                   juce::Colour col,
                                   bool mini = false)
    {
        g.setColour (col);
        const auto bf  = box.toFloat();
        const float cx = bf.getCentreX();
        const float cy = bf.getCentreY();
        const float s  = juce::jmin (bf.getWidth(), bf.getHeight()) * (mini ? 0.33f : 0.28f);
        const float barW = juce::jmax (1.2f, s * 0.38f);

        if (kind == 0) // Prev |<<
        {
            if (mini)
            {
                g.fillRect (cx - s, cy - s * 0.85f, barW, s * 1.7f);
                juce::Path p;
                p.addTriangle (cx - s + barW, cy, cx + s, cy - s * 0.85f, cx + s, cy + s * 0.85f);
                g.fillPath (p);
            }
            else
            {
                g.fillRect (cx - s * 1.25f, cy - s * 0.85f, barW, s * 1.7f);
                juce::Path p1, p2;
                p1.addTriangle (cx - s * 0.90f, cy, cx + s * 0.20f, cy - s * 0.85f, cx + s * 0.20f, cy + s * 0.85f);
                p2.addTriangle (cx + s * 0.15f, cy, cx + s * 1.25f, cy - s * 0.85f, cx + s * 1.25f, cy + s * 0.85f);
                g.fillPath (p1);
                g.fillPath (p2);
            }
        }
        else if (kind == 1) // Play >
        {
            juce::Path p;
            p.addTriangle (cx - s * 0.70f, cy - s * 0.95f, cx - s * 0.70f, cy + s * 0.95f, cx + s * 1.05f, cy);
            g.fillPath (p);
        }
        else if (kind == 2) // Pause ||
        {
            const float pw  = juce::jmax (1.3f, s * 0.56f);
            const float gap = juce::jmax (1.1f, s * 0.36f);
            g.fillRect (cx - gap * 0.5f - pw, cy - s * 0.90f, pw, s * 1.8f);
            g.fillRect (cx + gap * 0.5f,      cy - s * 0.90f, pw, s * 1.8f);
        }
        else if (kind == 3) // Stop []
        {
            g.fillRect (cx - s * 0.85f, cy - s * 0.85f, s * 1.7f, s * 1.7f);
        }
        else if (kind == 4) // Next >>|
        {
            if (mini)
            {
                juce::Path p;
                p.addTriangle (cx - s, cy - s * 0.85f, cx - s, cy + s * 0.85f, cx + s - barW, cy);
                g.fillPath (p);
                g.fillRect (cx + s - barW, cy - s * 0.85f, barW, s * 1.7f);
            }
            else
            {
                juce::Path p1, p2;
                p1.addTriangle (cx - s * 1.25f, cy - s * 0.85f, cx - s * 1.25f, cy + s * 0.85f, cx - s * 0.15f, cy);
                p2.addTriangle (cx - s * 0.20f, cy - s * 0.85f, cx - s * 0.20f, cy + s * 0.85f, cx + s * 0.90f, cy);
                g.fillPath (p1);
                g.fillPath (p2);
                g.fillRect (cx + s * 1.25f - barW, cy - s * 0.85f, barW, s * 1.7f);
            }
        }
        else if (kind == 5) // Eject ^_
        {
            juce::Path p;
            p.addTriangle (cx, cy - s * 0.95f, cx - s * 0.95f, cy + s * 0.20f, cx + s * 0.95f, cy + s * 0.20f);
            g.fillPath (p);
            const float bh = juce::jmax (1.3f, s * 0.38f);
            g.fillRect (cx - s * 0.95f, cy + s * 0.50f, s * 1.90f, bh);
        }
    }

    // Keep the classic transport geometry for external archives. In the device
    // decks add a stop line to the two arrows so Next differs from Play.
    void drawTransportKey (juce::Graphics& g, juce::Rectangle<int> key, const DeckPalette& p, int kind,
                           bool down, bool active, bool hovered, bool mini)
    {
        if (down) key.translate (1, 1);
        if (! p.millennium)
            return drawVectorTransportGlyph (g, key, kind, down || active ? p.iconActive : p.iconInk, mini);
        using PinkXP::Millennium::Glyph;
        static constexpr Glyph symbols[] { Glyph::previous, Glyph::play, Glyph::pause, Glyph::stop, Glyph::next };
        const auto surface = down || active ? p.btnDown : hovered ? p.btnHover : p.btnBg;
        const auto fg = PinkXP::readableInkOn (surface);
        if (kind < 0 || kind >= 5) return drawVectorTransportGlyph (g, key, kind, fg, mini);
        const int side = juce::jmin (key.getWidth(), key.getHeight());
        const int d = juce::jmax (3, juce::roundToInt (side * .70f));
        auto icon = key.withSizeKeepingCentre (d, d);
        if (kind == 0 || kind == 4)
        {
            const int stop = juce::jmax (1, d / 8);
            g.setColour (fg);
            g.fillRect (kind == 0 ? icon.removeFromLeft (stop) : icon.removeFromRight (stop));
        }
        PinkXP::Millennium::drawGlyph (g, icon, symbols[kind], fg, PinkXP::Millennium::edgeInk (surface));
    }

    // Titlebar mini button ('O'=menu, '_'=min/detach, '='=shade/unshade, 'X'=close)
    void drawTitleMiniButton (juce::Graphics& g,
                              juce::Rectangle<int> r,
                              char sym,
                              bool down,
                              bool hovered,
                              bool activeToggle,
                              const DeckPalette& p,
                              float sc)
    {
        const auto side = juce::jmin (r.getWidth(), r.getHeight());
        if ((sym == 'X' || sym == '_' || (sym == '=' && ! activeToggle && side >= 12))
             && ((p.desktop() && side >= 8) || (p.metal() && side >= 12)))
        {
            using PinkXP::Liquid::Glyph;
            const auto glyph = sym == 'X' ? Glyph::close : sym == '=' ? Glyph::dock : Glyph::minimise;
            if (p.metal()) PinkXP::Metal::drawAction (g, { r, glyph, hovered, down });
            else           PinkXP::Desktop::drawAction (g, { r, glyph, hovered, down });
            return;
        }
        drawDeckButton (g, r, p, sc, activeToggle, down, hovered, true);

        if (p.millennium)
        {
            using PinkXP::Millennium::Glyph;
            const auto glyph = sym == 'X' ? Glyph::close : sym == 'O' ? Glyph::more : sym == '_' ? Glyph::minimise
                             : activeToggle ? Glyph::up : Glyph::down;
            const auto surface = down || activeToggle ? p.btnDown : hovered ? p.btnHover : p.btnBg;
            const int d = juce::jmax (3, side - juce::jmax (2, side / 4));
            auto icon = r.withSizeKeepingCentre (d, d);
            if (down) icon.translate (1, 1);
            return PinkXP::Millennium::drawGlyph (g, icon, glyph, PinkXP::readableInkOn (surface),
                                                  PinkXP::Millennium::edgeInk (surface));
        }

        const auto fg = p.paper() ? (down || activeToggle ? p.iconActive : p.btnInk)
                                  : down && ! p.metal() && ! p.desktop() ? p.titleInk : p.btnInk;
        g.setColour (fg);

        auto inner = r.reduced (juce::jmax (2, r.getWidth() / 4));
        if (down && ! p.paper())
            inner.translate (1, 1);

        const float stroke = juce::jmax (1.2f, (float) r.getWidth() * 0.13f);
        const int lineH = juce::jmax (1, (int) std::round (stroke));

        if (sym == 'O') // Menu hamburger
        {
            g.fillRect (inner.getX(), inner.getY(), inner.getWidth(), lineH);
            g.fillRect (inner.getX(), inner.getCentreY() - lineH / 2, inner.getWidth(), lineH);
            g.fillRect (inner.getX(), inner.getBottom() - lineH, inner.getWidth(), lineH);
        }
        else if (sym == '_') // Minimize / detach
        {
            const int h = juce::jmax (1, (int) std::round (stroke * 1.15f));
            g.fillRect (inner.getX(), inner.getBottom() - h, inner.getWidth(), h);
        }
        else if (sym == '=') // Shade / Unshade
        {
            if (activeToggle)
            {
                // Unshade glyph: crisp hollow box icon indicating expand back to full deck
                fillRectFrame1Px (g, inner, fg);
                g.fillRect (inner.getX(), inner.getY(), inner.getWidth(), lineH);
            }
            else
            {
                // Shade glyph: crisp horizontal double-bar
                g.fillRect (inner.getX(), inner.getY() + inner.getHeight() / 4, inner.getWidth(), lineH);
                g.fillRect (inner.getX(), inner.getBottom() - inner.getHeight() / 4 - lineH, inner.getWidth(), lineH);
            }
        }
        else if (sym == 'X') // Close
        {
            g.drawLine ((float) inner.getX(), (float) inner.getY(),
                        (float) inner.getRight(), (float) inner.getBottom(), stroke);
            g.drawLine ((float) inner.getRight(), (float) inner.getY(),
                        (float) inner.getX(), (float) inner.getBottom(), stroke);
        }
    }

    // Crisp vector lightning bolt for Skin Store button
    void drawVectorLightning (juce::Graphics& g, juce::Rectangle<int> box, juce::Colour col)
    {
        const auto r = box.toFloat().reduced ((float) box.getWidth() * 0.22f, (float) box.getHeight() * 0.15f);
        juce::Path bolt;
        bolt.startNewSubPath (r.getX() + r.getWidth() * 0.62f, r.getY());
        bolt.lineTo          (r.getX() + r.getWidth() * 0.12f, r.getY() + r.getHeight() * 0.56f);
        bolt.lineTo          (r.getX() + r.getWidth() * 0.48f, r.getY() + r.getHeight() * 0.56f);
        bolt.lineTo          (r.getX() + r.getWidth() * 0.34f, r.getBottom());
        bolt.lineTo          (r.getX() + r.getWidth() * 0.88f, r.getY() + r.getHeight() * 0.42f);
        bolt.lineTo          (r.getX() + r.getWidth() * 0.52f, r.getY() + r.getHeight() * 0.42f);
        bolt.closeSubPath();
        g.setColour (col);
        g.fillPath (bolt);
    }

    // LED toggle button (EQ / PL / SHUFFLE / REP / ON / AUTO) — orthogonal across all 6 skins
    void drawLedToggleButton (juce::Graphics& g,
                              juce::Rectangle<int> r,
                              const char* label,
                              bool on,
                              bool down,
                              bool hovered,
                              const DeckPalette& p,
                              float sc,
                              float fontPt)
    {
        drawDeckButton (g, r, p, sc, on, down, hovered, false);

        const int shift = down && ! p.paper() ? 1 : 0;
        const bool thickBevel = (p.style == PinkXP::FrameStyle::pixelBevel && r.getWidth() >= 18 && r.getHeight() >= 14);
        const int pad   = juce::jmax (thickBevel ? 3 : 2, (int) std::round ((thickBevel ? 2.8f : 2.2f) * sc));
        const int ledW  = juce::jmax (2, (int) std::round (2.6f * sc));

        if (p.tokens.statusDotCircular && r.getHeight() >= 12)
        {
            // Circular skin LED (Chrome jewel / Modern studio / Glass bead / Neon halo)
            const float dia = juce::jlimit (3.5f, (float) r.getHeight() * 0.44f, 3.8f * sc);
            const juce::Rectangle<float> ledBox (
                (float) (r.getX() + pad + shift),
                (float) r.getCentreY() - dia * 0.5f + (float) shift,
                dia, dia);
            PinkXP::Craft::drawStatusLed (g, ledBox, p.accent, on, ! p.isGreenScreen);
        }
        else
        {
            // Crisp vertical pixel LED bar (Pixel XP / CRT / very compact height)
            const auto ledRect = juce::Rectangle<int> (
                r.getX() + pad + shift,
                r.getY() + pad + shift,
                ledW,
                juce::jmax (2, r.getHeight() - pad * 2));
            if (on && p.style == PinkXP::FrameStyle::crtPhosphor && ! p.isGreenScreen)
            {
                g.setColour (p.accent.withAlpha (0.28f));
                g.fillRect (ledRect.expanded (1));
            }
            const auto lit = p.desktop() ? p.iconActive : p.accent;
            g.setColour (on ? lit : p.bodyInk.withAlpha (0.24f));
            g.fillRect (ledRect);
        }

        const int ledSpace = p.tokens.statusDotCircular
                                 ? juce::jmax (ledW + 2, (int) std::ceil (4.5f * sc))
                                 : (ledW + 1);
        const auto tx = juce::Rectangle<int> (
            r.getX() + pad + ledSpace + shift,
            r.getY() + shift,
            juce::jmax (1, r.getWidth() - pad * 2 - ledSpace),
            r.getHeight());

        g.setColour (p.paper() && (on || down) ? p.iconActive : on ? p.btnInk : p.btnInk.withAlpha (0.68f));
        g.setFont (makeCompactFont (fontPt, sc, true));
        g.drawText (label, tx, juce::Justification::centred, false);
    }

    // Horizontal slider (Volume / Balance / Seek / EQ Shade Vol & Bal)
    void drawHorizontalSliderTrack (juce::Graphics& g,
                                    juce::Rectangle<int> r,
                                    const DeckPalette& p,
                                    float sc)
    {
        drawDeckWell (g, r, p.lcdBg, p, sc, true, 1);
    }

    void drawSliderThumb (juce::Graphics& g,
                          juce::Rectangle<int> thumb,
                          bool verticalGroove,
                          bool down,
                          bool hovered,
                          const DeckPalette& p,
                          float sc)
    {
        if (p.paper())
        {
            g.setColour (down || hovered ? p.accent : p.btnInk);
            g.fillRect (thumb);
            const int w = juce::jmax (1, (int) std::round (sc));
            g.setColour (PinkXP::readableInkOn (down || hovered ? p.accent : p.btnInk));
            if (verticalGroove)
                g.fillRect (thumb.getCentreX() - w / 2, thumb.getY() + 1, w, juce::jmax (1, thumb.getHeight() - 2));
            else
                g.fillRect (thumb.getX() + 1, thumb.getCentreY() - w / 2, juce::jmax (1, thumb.getWidth() - 2), w);
            return;
        }
        if (isLiquidDeck (p))
        {
            const auto cap = thumb.toFloat().reduced (down ? .78f : .05f);
            const auto ice = p.accent2.interpolatedWith (juce::Colours::white, down ? .29f : hovered ? .78f : .52f);
            PinkXP::Liquid::drawSurface (g, cap, PinkXP::Liquid::Surface::bead, ice, p.accent2, cap.getHeight() * .5f);
            g.setColour (juce::Colour (0xff0c0b1c).withAlpha (.62f));
            const auto c = cap.getCentre();
            if (verticalGroove)
                g.drawLine (c.x, c.y - cap.getHeight() * .23f, c.x, c.y + cap.getHeight() * .23f, 1.f);
            else
                g.drawLine (c.x - cap.getWidth() * .21f, c.y, c.x + cap.getWidth() * .21f, c.y, 1.f);
            return;
        }
        drawDeckButton (g, thumb, p, sc, false, down, hovered, true);

        const int bw = juce::jlimit (1, 2, (int) std::lround (sc));
        g.setColour (down && ! p.metal() && ! p.desktop() ? p.titleInk : p.iconInk);
        if (verticalGroove)
        {
            g.fillRect (thumb.getCentreX(), thumb.getY() + 2,
                        bw, juce::jmax (2, thumb.getHeight() - 4));
        }
        else
        {
            const int inset = juce::jmax (2, thumb.getWidth() / 5);
            g.fillRect (thumb.getX() + inset, thumb.getCentreY(),
                        juce::jmax (2, thumb.getWidth() - inset * 2), bw);
        }
    }

    // Build marquee string from RenderState
    juce::String resolveMarqueeString (const RenderState& state, bool& outIsTransient)
    {
        if (state.transientMarquee.isNotEmpty())
        {
            outIsTransient = true;
            return state.transientMarquee;
        }
        outIsTransient = false;
        if (state.externalFollowMarquee.isNotEmpty())
            return state.externalFollowMarquee;
        if (state.currentTrack != nullptr)
        {
            if (state.currentTrack->isStream())
            {
                juce::String prefix;
                if (state.radioStatus == RadioStreamStatus::connecting)
                {
                    prefix = "[CONNECTING...] ";
                }
                else if (state.radioStatus == RadioStreamStatus::buffering)
                {
                    const int pct = juce::jlimit (0, 99, (int) std::lround (state.radioBufferProgress01 * 100.0f));
                    if (state.radioDownloadSpeedKBps >= 0.05f)
                        prefix = "[BUF " + juce::String (pct) + "% | "
                               + juce::String (state.radioDownloadSpeedKBps, 1) + " KB/s] ";
                    else
                        prefix = "[BUF " + juce::String (pct) + "%] ";
                }
                else if (state.playState == PlayState::playing)
                {
                    if (state.radioDownloadSpeedKBps >= 0.05f)
                        prefix = "[LIVE " + juce::String (state.radioDownloadSpeedKBps, 1) + " KB/s] ";
                    else
                        prefix = "[LIVE] ";
                }

                const juce::String live = state.radioLiveTitle.isNotEmpty()
                                              ? state.radioLiveTitle
                                              : state.currentTrack->liveStreamTitle;
                if (live.isNotEmpty())
                    return prefix + live + "  (" + state.currentTrack->displayTitle + ")";
                return prefix + state.currentTrack->displayTitle;
            }

            juce::String text = juce::String (juce::jmax (1, state.currentTrackIndex + 1))
                              + ". " + state.currentTrack->displayTitle;
            if (state.currentTrack->durationSec > 0.0)
                text += " (" + formatDurationMinSec (state.currentTrack->durationSec) + ")";
            return text;
        }
        return "Y2K AMP  -  DROP AUDIO / .M3U / .PLS / .WSZ";
    }

    void drawScrollingMarqueeText (juce::Graphics& g,
                                   juce::Rectangle<int> inner,
                                   const juce::String& text,
                                   bool isTransient,
                                   float marqueeScrollPx,
                                   const DeckPalette& p,
                                   float sc,
                                   float fontPt)
    {
        if (inner.isEmpty())
            return;

        juce::Graphics::ScopedSaveState clip (g);
        g.reduceClipRegion (inner);

        const auto mf = makeLocalizedBodyFont (fontPt, sc, true);
        g.setFont (mf);
        g.setColour (isTransient ? p.lcdHot : p.lcdText);

        struct MarqueeMeasureCache
        {
            juce::String text;
            juce::String looped;
            float        fontPt      = -1.0f;
            float        sc          = -1.0f;
            juce::uint32 fontGen     = 0;
            juce::uint32 appGen      = 0;
            uintptr_t    typefaceKey = 0;
            float        textW       = 0.0f;
            float        loopW       = 1.0f;
        };
        thread_local MarqueeMeasureCache sCache[2] {};
        const juce::uint32 curFontGen   = PinkXP::getFontGeneration();
        const juce::uint32 curAppGen    = PinkXP::getAppearanceGeneration();
        const uintptr_t    curTypeface  = reinterpret_cast<uintptr_t> (mf.getTypefacePtr().get());
        const size_t slotIdx = isTransient ? 1u : 0u;
        auto& entry = sCache[slotIdx];
        if (entry.fontGen != curFontGen
            || entry.appGen != curAppGen
            || entry.typefaceKey != curTypeface
            || entry.fontPt != fontPt
            || entry.sc != sc
            || entry.text != text)
        {
            entry.text        = text;
            entry.fontPt      = fontPt;
            entry.sc          = sc;
            entry.fontGen     = curFontGen;
            entry.appGen      = curAppGen;
            entry.typefaceKey = curTypeface;
            entry.textW       = juce::GlyphArrangement::getStringWidth (mf, text);
            entry.looped      = text + "   ***   ";
            entry.loopW       = juce::jmax (1.0f, juce::GlyphArrangement::getStringWidth (mf, entry.looped));
        }

        if (entry.textW <= (float) inner.getWidth() || isTransient)
        {
            g.drawText (text, inner, juce::Justification::centredLeft, true);
        }
        else
        {
            const float loopW = entry.loopW;
            const float scrollPx = std::fmod (juce::jmax (0.0f, marqueeScrollPx) * sc, loopW);
            const float x1 = (float) inner.getX() - scrollPx;
            g.drawText (entry.looped, (int) std::round (x1), inner.getY(),
                        (int) std::ceil (loopW) + 6, inner.getHeight(),
                        juce::Justification::centredLeft, false);
            g.drawText (entry.looped, (int) std::round (x1 + loopW), inner.getY(),
                        (int) std::ceil (loopW) + 6, inner.getHeight(),
                        juce::Justification::centredLeft, false);
        }
    }

    // Native-DPI Mini Visualizer (76x16 logical) — skin-aware bars & glow scope
    void drawMiniVisualizer (juce::Graphics& g,
                             juce::Rectangle<int> vr,
                             const RenderState& state,
                             const DeckPalette& p,
                             float sc)
    {
        if (vr.isEmpty())
            return;

        // A held peak or the trace end cap may reach beyond the last sample.
        juce::Graphics::ScopedSaveState guard (g);
        if (! g.reduceClipRegion (vr)) return;
        g.setColour (p.lcdBg);
        g.fillRect (vr);

        auto ramp = state.visRamp;
        const bool mapped = ! ramp.front().isTransparent() && state.visMode != VisMode::off;
        if (mapped)
            for (auto& row : ramp)
                row = PinkXP::Craft::readableAccentOn (row, p.lcdBg, 2.9f);

        // Background micro grid tailored to skin
        const int gStep = juce::jmax (3, (int) std::round (2.5f * sc));
        if (p.millennium)
            PinkXP::Craft::drawCanvasFinishOverlay (g, vr);
        else if (p.style == PinkXP::FrameStyle::pixelBevel || p.style == PinkXP::FrameStyle::crtPhosphor)
        {
            g.setColour (mapped ? ramp[6].withAlpha (.30f) : p.lcdGrid);
            for (int gy = vr.getY() + 1; gy < vr.getBottom() - 1; gy += gStep)
                for (int gx = vr.getX() + 1; gx < vr.getRight() - 1; gx += gStep)
                    g.fillRect (gx, gy, 1, 1);
        }
        else if (p.style == PinkXP::FrameStyle::neonTube)
        {
            g.setColour ((mapped ? ramp[6] : p.accent).withAlpha (0.13f));
            g.fillRect (vr.getX(), vr.getCentreY(), vr.getWidth(), 1);
        }
        else
        {
            g.setColour (mapped ? ramp[6].withAlpha (.27f) : p.lcdGrid.withAlpha (0.55f));
            g.fillRect (vr.getX(), vr.getCentreY(), vr.getWidth(), 1);
        }

        const int bw = juce::jlimit (1, 2, (int) std::lround (sc));

        if (state.visMode == VisMode::spectrum)
        {
            const float slotW = (float) vr.getWidth() / 19.0f;
            const int barGap  = juce::jmax (1, (int) std::round (0.9f * sc));
            const int segStep = juce::jmax (2, (int) std::round ((p.millennium ? 2.5f : 1.5f) * sc));
            const float cellRad = isLiquidDeck (p) ? 0.f : (p.style == PinkXP::FrameStyle::frostedGlass) ? juce::jmin (2.0f, sc)
                                : (p.style == PinkXP::FrameStyle::modernStudio) ? juce::jmin (1.25f, sc * 0.7f)
                                                                                : 0.0f;

            for (int b = 0; b < 19; ++b)
            {
                const int bx    = vr.getX() + (int) std::floor ((float) b * slotW);
                const int bx1   = vr.getX() + (int) std::floor ((float) (b + 1) * slotW);
                const int bwBar = juce::jmax (1, bx1 - bx - barGap);
                const int hPx   = juce::jlimit (0, vr.getHeight(),
                                                (int) std::lround (state.visBars[(size_t) b] * (float) vr.getHeight()));

                for (int yOff = 0; yOff < hPx; yOff += segStep)
                {
                    const float ratio = (float) yOff / (float) juce::jmax (1, vr.getHeight());
                    const auto segCol = mapped ? ramp[(size_t) juce::roundToInt (ratio * 15.f)]
                                        : p.dualAccent
                                            ? PinkXP::Craft::interpolateVivid (p.lcdPrimary, p.lcdHot, ratio)
                                            : p.lcdPrimary.interpolatedWith (p.lcdHot, ratio);
                    const int sh = juce::jmin (juce::jmax (1, segStep - 1), hPx - yOff);
                    const int sy = vr.getBottom() - yOff - sh;

                    if (p.millennium)
                        PinkXP::Millennium::drawCell (g, { bx, sy, bwBar, sh }, segCol, true);
                    else if (p.style == PinkXP::FrameStyle::neonTube && ! p.isGreenScreen)
                    {
                        g.setColour (segCol.withAlpha (0.30f));
                        g.fillRect (bx - 1, sy, bwBar + 2, sh);
                        g.setColour (PinkXP::Craft::adaptiveNeonCore (segCol, 0.25f));
                        g.fillRect (bx, sy, bwBar, sh);
                    }
                    else if (cellRad > 0.4f && bwBar >= 3 && sh >= 2)
                    {
                        g.setColour (segCol);
                        g.fillRoundedRectangle ((float) bx, (float) sy, (float) bwBar, (float) sh, cellRad);
                    }
                    else
                    {
                        g.setColour (segCol);
                        g.fillRect (bx, sy, bwBar, sh);
                        if (p.style == PinkXP::FrameStyle::machinedChrome && bwBar >= 3 && sh >= 2)
                        {
                            g.setColour (juce::Colours::white.withAlpha (0.30f));
                            g.fillRect (bx, sy, bwBar, 1);
                        }
                    }
                }

                const int pkPx = juce::jlimit (0, vr.getHeight() - 1,
                                               (int) std::lround (state.visPeaks[(size_t) b] * (float) (vr.getHeight() - 1)));
                if (pkPx > 0 || state.visPeaks[(size_t) b] > 0.02f)
                {
                    const auto peakCol = PinkXP::Craft::adaptiveNeonCore (mapped ? ramp.back() : p.lcdHot, 0.42f);
                    if (p.millennium)
                    {
                        const int cap = juce::jlimit (1, 3, (int) std::round (sc * 1.5f));
                        const int top = juce::jlimit (vr.getY(), juce::jmax (vr.getY(), vr.getBottom() - cap),
                                                     vr.getBottom() - 1 - pkPx);
                        PinkXP::Millennium::drawPeakCap (g, { bx, top, bwBar, cap }, peakCol);
                        continue;
                    }
                    if (p.tokens.peakCapGlow && ! p.isGreenScreen)
                    {
                        g.setColour (peakCol.withAlpha (0.34f));
                        g.fillRect (bx - 1, vr.getBottom() - 2 - pkPx, bwBar + 2, juce::jmax (2, bw + 1));
                    }
                    g.setColour (peakCol);
                    g.fillRect (bx, vr.getBottom() - 1 - pkPx, bwBar, juce::jmax (1, bw));
                }
            }
        }
        else if (state.visMode == VisMode::oscilloscope)
        {
            juce::Path wave;
            const float cy  = (float) vr.getCentreY();
            const float amp = (float) vr.getHeight() * 0.45f;
            for (int i = 0; i < 76; ++i)
            {
                const float wx = (float) vr.getX() + ((float) i / 75.0f) * (float) vr.getWidth();
                const float wy = cy - juce::jlimit (-1.0f, 1.0f, state.visScope[(size_t) i]) * amp;
                if (i == 0) wave.startNewSubPath (wx, wy);
                else        wave.lineTo (wx, wy);
            }
            const auto ink = mapped ? PinkXP::Craft::readableAccentOn (ramp[10], p.lcdBg, 4.5f) : p.lcdPrimary;
            PinkXP::Craft::drawStyledStroke (g, wave, ink, juce::jmax (1.15f, 1.05f * sc));
        }

        applyLcdPostFx (g, vr, p);
    }

    // Format time string for compact shade bars (elapsed or remaining)
    juce::String formatDisplayTime (const RenderState& state, bool& outNegative)
    {
        double sec = state.isDraggingSeek
                         ? (state.seekDragNorm * state.durationSec)
                         : state.positionSec;
        outNegative = false;
        if (state.showRemaining && state.durationSec > 0.0)
        {
            sec = juce::jmax (0.0, state.durationSec - sec);
            outNegative = true;
        }
        const int total = (int) std::floor (juce::jmax (0.0, sec));
        const int mins  = juce::jmin (99, total / 60);
        const int secs  = total % 60;
        return (outNegative ? "-" : "") + juce::String (mins).paddedLeft ('0', 2)
             + ":" + juce::String (secs).paddedLeft ('0', 2);
    }

    // ========================================================================
    // Shade Mode Deck Painters (Main 275x14, EQ 275x14, Playlist Wx14)
    // ========================================================================
    void paintMainDeckShaded (juce::Graphics& g,
                              const RenderState& state,
                              const RectMapper& rm,
                              const DeckPalette& p)
    {
        const float sc = rm.sc;
        const auto barRect = rm.rect (0.0f, 0.0f, (float) kMainWidth, (float) kShadeHeight);
        const auto tbRect  = barRect.reduced (kOuterFramePx);

        // Styled 2px outer chassis frame + inset shade titlebar (aligns top edge with ModulePanel)
        drawDeckChassis (g, barRect, p, sc, barRect.getHeight());
        drawDeckTitleBar (g, tbRect, p, sc, false);

        // 1) Menu button (6, 3, 9x9)
        drawTitleMiniButton (g, makeTitleMiniBtnRect (rm, tbRect, 6.0f, 9.0f), 'O',
                             state.pressedZone == HitZone::mainMenu,
                             state.hoveredZone == HitZone::mainMenu, false, p, sc);

        // 2) Compact scrolling track title / status LCD (18, 2, 106x10)
        {
            const auto titleLcd = clampVerticallyToTitleBar (rm.rect (18.0f, 2.0f, 106.0f, 10.0f), tbRect);
            drawDeckWell (g, titleLcd, p.lcdBg, p, sc, true, 1);
            bool isTransient = false;
            const auto text = resolveMarqueeString (state, isTransient);
            drawScrollingMarqueeText (g, titleLcd.reduced (juce::jmax (2, (int) std::round (2.0f * sc)), 0),
                                      text, isTransient, state.marqueeScrollPx, p, sc, 7.2f);
            applyLcdPostFx (g, titleLcd.reduced (1), p);
        }

        // 3) Compact elapsed / remaining time LCD (127, 2, 38x10)
        {
            const auto timeLcd = clampVerticallyToTitleBar (rm.rect (127.0f, 2.0f, 38.0f, 10.0f), tbRect);
            drawDeckWell (g, timeLcd, p.lcdBg, p, sc, true, 1);
            bool neg = false;
            const bool hasAny = (state.playState != PlayState::stopped || (state.tracks != nullptr && ! state.tracks->empty()));
            const auto tStr = hasAny ? formatDisplayTime (state, neg) : juce::String ("--:--");
            g.setColour (neg ? p.lcdHot : p.lcdPrimary);
            g.setFont (makeCompactFont (7.0f, sc, true));
            g.drawText (tStr, timeLcd.reduced (1, 0), juce::Justification::centred, false);
        }

        // 4) 6 Crisp Mini Transport Buttons (|< > || [] >| ^_) at x=168..226
        {
            static constexpr HitZone kZones[6] = {
                HitZone::btnPrev, HitZone::btnPlay, HitZone::btnPause,
                HitZone::btnStop, HitZone::btnNext, HitZone::btnEject
            };
            static constexpr float kXs[6] = { 168.0f, 177.0f, 187.0f, 196.0f, 206.0f, 216.0f };
            static constexpr float kWs[6] = {   9.0f,  10.0f,   9.0f,  10.0f,  10.0f,  10.0f };

            for (int i = 0; i < 6; ++i)
            {
                const auto br = clampVerticallyToTitleBar (rm.rect (kXs[i], 2.0f, kWs[i], 10.0f), tbRect);
                const bool down   = (state.pressedZone == kZones[i]);
                const bool hov    = (state.hoveredZone == kZones[i]);
                const bool active = (kZones[i] == HitZone::btnPlay  && state.playState == PlayState::playing)
                                 || (kZones[i] == HitZone::btnPause && state.playState == PlayState::paused);
                drawDeckButton (g, br, p, sc, active, down, hov, false);
                drawTransportKey (g, br, p, i, down, active, hov, true);
            }
        }

        // 5) Mini Seek Progress Groove (228, 3, 14x8)
        {
            const auto seekR = clampVerticallyToTitleBar (rm.rect (228.0f, 3.0f, 14.0f, 8.0f), tbRect);
            drawDeckWell (g, seekR, p.lcdBg, p, sc, true, 1);
            if (state.durationSec > 0.0)
            {
                const double norm = juce::jlimit (0.0, 1.0,
                                                  state.isDraggingSeek
                                                      ? state.seekDragNorm
                                                      : (state.positionSec / state.durationSec));
                const auto in = seekR.reduced (1);
                const int fillW = (int) std::lround (norm * (double) in.getWidth());
                if (fillW > 0)
                {
                    g.setColour (p.lcdPrimary);
                    g.fillRect (in.getX(), in.getY(), fillW, in.getHeight());
                }
                const int pipW = juce::jmax (2, (int) std::lround (2.5f * sc));
                const int pipX = in.getX() + (int) std::lround (norm * (double) juce::jmax (0, in.getWidth() - pipW));
                g.setColour (state.isDraggingSeek ? p.lcdHot : p.lcdText);
                g.fillRect (pipX, in.getY(), pipW, in.getHeight());
            }
        }

        // 6) Min / Unshade / Close buttons at identical X to normal mode (244, 254, 264)
        drawTitleMiniButton (g, makeTitleMiniBtnRect (rm, tbRect, 244.0f, 9.0f), '_',
                             state.pressedZone == HitZone::mainMin,
                             state.hoveredZone == HitZone::mainMin, false, p, sc);
        drawTitleMiniButton (g, makeTitleMiniBtnRect (rm, tbRect, 254.0f, 9.0f), '=',
                             state.pressedZone == HitZone::mainShade,
                             state.hoveredZone == HitZone::mainShade, true, p, sc);
        drawTitleMiniButton (g, makeTitleMiniBtnRect (rm, tbRect, 264.0f, 9.0f), 'X',
                             state.pressedZone == HitZone::mainClose,
                             state.hoveredZone == HitZone::mainClose, false, p, sc);
    }

    void paintEqDeckShaded (juce::Graphics& g,
                            const RenderState& state,
                            const RectMapper& rm,
                            const DeckPalette& p)
    {
        const float sc = rm.sc;
        const auto barRect = rm.rect (0.0f, 0.0f, (float) kEqWidth, (float) kShadeHeight);
        const auto tbRect  = barRect.reduced (kOuterFramePx);

        drawDeckChassis (g, barRect, p, sc, barRect.getHeight());
        drawDeckTitleBar (g, tbRect, p, sc, false);

        // 1) "EQUALIZER" heading (6, 1, 52x12)
        {
            const auto hr = rm.rect (6.0f, 1.0f, 52.0f, 12.0f);
            drawTitleHeadingText (g, "EQUALIZER",
                                  { hr.getX(), tbRect.getY(), hr.getWidth(), tbRect.getHeight() },
                                  p, 7.2f, sc, juce::Justification::centredLeft);
        }

        // 2) Classic Winamp EQ Shade mini Volume slider (61, 3, 97x8)
        {
            const auto vr = clampVerticallyToTitleBar (rm.rect (61.0f, 3.0f, 97.0f, 8.0f), tbRect);
            drawHorizontalSliderTrack (g, vr, p, sc);
            const float vol = juce::jlimit (0.0f, 1.0f, state.volume);
            const auto in = vr.reduced (1, juce::jmax (1, (int) std::round (1.5f * sc)));
            const int fillW = (int) std::lround (vol * (float) in.getWidth());
            if (fillW > 0)
            {
                const auto col = p.dualAccent
                                     ? PinkXP::Craft::interpolateVivid (p.lcdPrimary, p.lcdHot, vol)
                                     : p.lcdPrimary.interpolatedWith (p.lcdHot, vol);
                g.setColour (col);
                g.fillRect (in.getX(), in.getY(), fillW, in.getHeight());
            }
            const int tw = juce::jmax (5, (int) std::round (6.0f * sc));
            const int tx = vr.getX() + (int) std::lround (vol * (float) juce::jmax (1, vr.getWidth() - tw));
            drawSliderThumb (g, { tx, vr.getY(), tw, vr.getHeight() }, true,
                             state.pressedZone == HitZone::eqShadeVol,
                             state.hoveredZone == HitZone::eqShadeVol, p, sc);
        }

        // 3) Classic Winamp EQ Shade mini Balance slider (164, 3, 43x8)
        {
            const auto br = clampVerticallyToTitleBar (rm.rect (164.0f, 3.0f, 43.0f, 8.0f), tbRect);
            drawHorizontalSliderTrack (g, br, p, sc);
            const float bal = juce::jlimit (-1.0f, 1.0f, state.balance);
            const auto in = br.reduced (1, juce::jmax (1, (int) std::round (1.5f * sc)));
            const int cx = in.getCentreX();
            const int off = (int) std::lround (bal * (float) (in.getWidth() / 2));
            g.setColour (p.lcdPrimary.interpolatedWith (p.lcdHot, std::abs (bal)));
            if (off >= 0) g.fillRect (cx, in.getY(), juce::jmax (1, off), in.getHeight());
            else          g.fillRect (cx + off, in.getY(), -off, in.getHeight());

            const int tw = juce::jmax (5, (int) std::round (6.0f * sc));
            const int tx = br.getX() + (int) std::lround (((bal + 1.0f) * 0.5f) * (float) juce::jmax (1, br.getWidth() - tw));
            drawSliderThumb (g, { tx, br.getY(), tw, br.getHeight() }, true,
                             state.pressedZone == HitZone::eqShadeBal,
                             state.hoveredZone == HitZone::eqShadeBal, p, sc);
        }

        // 4) Interactive EQ ON/OFF status badge (212, 2, 36x10) — shows "EQ N/A" when following system audio
        const auto shadeEqBadgeRc = clampVerticallyToTitleBar (rm.rect (212.0f, 2.0f, 36.0f, 10.0f), tbRect);
        if (state.eqUnavailableForSystemAudio)
        {
            g.setColour (p.lcdBg);
            g.fillRect (shadeEqBadgeRc);
            g.setColour (p.lcdHot);
            g.drawRect (shadeEqBadgeRc, 1);
            g.setFont (PinkXP::getNoteFont (juce::jmax (6.2f, 6.4f * sc), juce::Font::bold));
            g.drawFittedText (y2k::tr ("EQ N/A"), shadeEqBadgeRc.reduced (2, 0), juce::Justification::centred, 1, 0.72f);
        }
        else
        {
            drawLedToggleButton (g, shadeEqBadgeRc,
                                 state.eqEnabled ? "ON" : "OFF",
                                 state.eqEnabled,
                                 state.pressedZone == HitZone::eqOn,
                                 state.hoveredZone == HitZone::eqOn,
                                 p, sc, 6.2f);
        }

        // 5) Unshade (=) & Close (X) at identical X (254, 264)
        drawTitleMiniButton (g, makeTitleMiniBtnRect (rm, tbRect, 254.0f, 9.0f), '=',
                             state.pressedZone == HitZone::eqShade,
                             state.hoveredZone == HitZone::eqShade, true, p, sc);
        drawTitleMiniButton (g, makeTitleMiniBtnRect (rm, tbRect, 264.0f, 9.0f), 'X',
                             state.pressedZone == HitZone::eqClose,
                             state.hoveredZone == HitZone::eqClose, false, p, sc);
    }

    void paintPlaylistDeckShaded (juce::Graphics& g,
                                  const RenderState& state,
                                  const RectMapper& rm,
                                  const DeckPalette& p,
                                  int W)
    {
        const float sc = rm.sc;
        const auto barRect = rm.rect (0.0f, 0.0f, (float) W, (float) kShadeHeight);
        const auto tbRect  = barRect.reduced (kOuterFramePx);

        drawDeckChassis (g, barRect, p, sc, barRect.getHeight());
        drawDeckTitleBar (g, tbRect, p, sc, false);

        // 1) Expandable current-track LCD (5, 2, W - 70, 10)
        {
            const auto trLcd = clampVerticallyToTitleBar (rm.rect (5.0f, 2.0f, (float) juce::jmax (40, W - 70), 10.0f), tbRect);
            drawDeckWell (g, trLcd, p.lcdBg, p, sc, true, 1);

            juce::String titleText;
            if (state.currentTrack != nullptr)
            {
                if (state.currentTrack->isStream())
                {
                    juce::String badge = "[LIVE] ";
                    if (state.radioStatus == RadioStreamStatus::buffering)
                        badge = "[BUF " + juce::String (juce::jlimit (0, 99, (int) std::lround (state.radioBufferProgress01 * 100.0f))) + "%] ";
                    else if (state.radioStatus == RadioStreamStatus::connecting)
                        badge = "[CONN] ";
                    const auto live = state.radioLiveTitle.isNotEmpty() ? state.radioLiveTitle : state.currentTrack->liveStreamTitle;
                    titleText = live.isNotEmpty()
                                    ? (badge + live)
                                    : (badge + state.currentTrack->displayTitle);
                }
                else
                {
                    titleText = juce::String (juce::jmax (1, state.currentTrackIndex + 1)) + ". " + state.currentTrack->displayTitle;
                }
            }
            else if (state.tracks != nullptr && ! state.tracks->empty())
                titleText = "PLAYLIST (" + juce::String ((int) state.tracks->size()) + ")";
            else
                titleText = "PLAYLIST  -  EMPTY";

            g.setColour (p.lcdText);
            g.setFont (makeLocalizedBodyFont (7.2f, sc, true));
            g.drawText (titleText, trLcd.reduced (juce::jmax (2, (int) std::round (2.0f * sc)), 0),
                        juce::Justification::centredLeft, true);
            applyLcdPostFx (g, trLcd.reduced (1), p);
        }

        // 2) Right-anchored time readout (W - 62, 2, 32x10)
        {
            const auto tmLcd = clampVerticallyToTitleBar (rm.rect ((float) (W - 62), 2.0f, 32.0f, 10.0f), tbRect);
            drawDeckWell (g, tmLcd, p.lcdBg, p, sc, true, 1);
            const bool isStream = (state.currentTrack != nullptr && state.currentTrack->isStream());
            const double dur = (state.currentTrack != nullptr && state.currentTrack->durationSec > 0.0)
                                   ? state.currentTrack->durationSec
                                   : state.positionSec;
            g.setColour (p.lcdPrimary);
            g.setFont (makeCompactFont (6.8f, sc, true));
            g.drawText (isStream && state.positionSec <= 0.1 ? juce::String ("LIVE") : formatDurationMinSec (dur),
                        tmLcd.reduced (1, 0), juce::Justification::centred, false);
        }

        // 3) Subtle width-resize grip ridges (W - 29, 3, 7x9)
        {
            const auto gr = clampVerticallyToTitleBar (rm.rect ((float) (W - 29), 3.0f, 7.0f, 9.0f), tbRect);
            const bool active = (state.pressedZone == HitZone::plResizeGrip || state.hoveredZone == HitZone::plResizeGrip);
            g.setColour (active ? p.titleInk : p.titleInk.withAlpha (0.45f));
            const int cx = gr.getCentreX();
            const int h  = juce::jmax (3, gr.getHeight() - 2);
            g.fillRect (cx - 2, gr.getY() + 1, 1, h);
            g.fillRect (cx + 1, gr.getY() + 1, 1, h);
        }

        // 4) Unshade (=) & Close (X) anchored to right edge
        drawTitleMiniButton (g, makeTitleMiniBtnRect (rm, tbRect, (float) (W - 21), 9.0f), '=',
                             state.pressedZone == HitZone::plShade,
                             state.hoveredZone == HitZone::plShade, true, p, sc);
        drawTitleMiniButton (g, makeTitleMiniBtnRect (rm, tbRect, (float) (W - 11), 9.0f), 'X',
                             state.pressedZone == HitZone::plClose,
                             state.hoveredZone == HitZone::plClose, false, p, sc);
    }
    // ========================================================================
    // DPI-Aware SoftwareImageType Static Deck Caches (Main shell, EQ, Playlist)
    //   Eliminates re-rasterizing brushed gradients, scanlines, 18 beveled buttons,
    //   113-pt EQ splines, and 24 track drawText calls on 30Hz playback ticks!
    // ========================================================================
    inline uint64_t hashMix64 (uint64_t h, uint64_t v) noexcept
    {
        h ^= v + 0x9e3779b97f4a7c15ull + (h << 6) + (h >> 2);
        return h;
    }

    inline uint64_t hashFloatBits (float f) noexcept
    {
        uint32_t b = 0;
        std::memcpy (&b, &f, sizeof (b));
        return (uint64_t) b;
    }

    inline uint64_t hashCommonDeckKey (float sc, float dpi, const DeckPalette& p, bool shaded) noexcept
    {
        uint64_t h = 0xcbf29ce484222325ull;
        h = hashMix64 (h, (uint64_t) PinkXP::getAppearanceGeneration());
        h = hashMix64 (h, (uint64_t) PinkXP::getFontGeneration());
        h = hashMix64 (h, (uint64_t) p.style);
        h = hashMix64 (h, (uint64_t) p.finish);
        h = hashMix64 (h, (uint64_t) (PinkXP::isGreenScreenBackdrop() ? 1u : 0u)
                        | ((uint64_t) (PinkXP::isTransparentBackdrop() ? 1u : 0u) << 1)
                        | ((uint64_t) (p.activeFocus ? 1u : 0u) << 2)
                        | ((uint64_t) (shaded ? 1u : 0u) << 3));
        h = hashMix64 (h, hashFloatBits (sc));
        h = hashMix64 (h, hashFloatBits (dpi));
        return h;
    }

    inline HitZone zoneForMainStaticCache (HitZone z) noexcept
    {
        switch (z)
        {
            case HitZone::mainMenu:
            case HitZone::mainMin:
            case HitZone::mainShade:
            case HitZone::mainClose:
            case HitZone::mainVolume:
            case HitZone::mainBalance:
            case HitZone::mainEqToggle:
            case HitZone::mainPlToggle:
            case HitZone::mainArtToggle:
            case HitZone::btnPrev:
            case HitZone::btnPlay:
            case HitZone::btnPause:
            case HitZone::btnStop:
            case HitZone::btnNext:
            case HitZone::btnEject:
            case HitZone::btnShuffle:
            case HitZone::btnRepeat:
            case HitZone::btnSkinStore:
            case HitZone::clutterO:
            case HitZone::clutterA:
            case HitZone::clutterI:
            case HitZone::clutterD:
            case HitZone::clutterV:
                return z;
            default:
                return HitZone::none;
        }
    }

    inline HitZone zoneForEqCache (HitZone z) noexcept
    {
        if ((int) z >= (int) HitZone::eqShade && (int) z <= (int) HitZone::eqBand9)
            return z;
        return HitZone::none;
    }

    inline HitZone zoneForPlaylistCache (HitZone z) noexcept
    {
        if ((int) z >= (int) HitZone::btnPrev && (int) z <= (int) HitZone::btnEject)
            return z;
        switch (z)
        {
            case HitZone::plShade:
            case HitZone::plClose:
            case HitZone::plScrollbar:
            case HitZone::plAdd:
            case HitZone::plRem:
            case HitZone::plSel:
            case HitZone::plMisc:
            case HitZone::plListMenu:
            case HitZone::plResizeGrip:
                return z;
            default:
                return HitZone::none;
        }
    }

    inline HitZone zoneForCoverCache (HitZone z) noexcept
    {
        switch (z)
        {
            case HitZone::coverShade:
            case HitZone::coverClose:
            case HitZone::coverArtArea:
            case HitZone::coverModeToggle:
                return z;
            default:
                return HitZone::none;
        }
    }

    struct VectorDeckCacheSlot
    {
        uint64_t    key   = 0;
        int         physW = 0;
        int         physH = 0;
        juce::Image img;
    };

    inline float resolvePhysicalDpiScale (const juce::Graphics& g) noexcept
    {
        return juce::jlimit (1.0f, 4.0f, (float) g.getInternalContext().getPhysicalPixelScaleFactor());
    }

    inline void blitCachedDeckImage (juce::Graphics& g,
                                     const juce::Image& img,
                                     juce::Rectangle<int> deckRect)
    {
        juce::Graphics::ScopedSaveState ss (g);
        g.setOpacity (1.0f);
        g.setImageResamplingQuality (juce::Graphics::lowResamplingQuality);
        const float dpi = resolvePhysicalDpiScale (g);
        const int expectedW = juce::jmax (1, (int) std::ceil ((float) deckRect.getWidth()  * dpi));
        const int expectedH = juce::jmax (1, (int) std::ceil ((float) deckRect.getHeight() * dpi));
        // When physical pixel dimensions match 1:1 with the Graphics DPI scale, cancel the
        // scale and use drawImageAt so JUCE's SoftwareRenderer hits its fast unscaled blit!
        if (img.getWidth() == expectedW && img.getHeight() == expectedH && dpi >= 0.999f)
        {
            const float invDpi = 1.0f / dpi;
            g.addTransform (juce::AffineTransform::scale (invDpi, invDpi));
            g.drawImageAt (img,
                           (int) std::lround ((float) deckRect.getX() * dpi),
                           (int) std::lround ((float) deckRect.getY() * dpi));
            return;
        }
        g.drawImage (img,
                     deckRect.getX(), deckRect.getY(),
                     deckRect.getWidth(), deckRect.getHeight(),
                     0, 0, img.getWidth(), img.getHeight());
    }
}

// ============================================================================
// Public Deck Painters
// ============================================================================
void WinampVectorRenderer::paintDeckShadow (juce::Graphics& g,
                                            float ox, float oy,
                                            int logicalW, int logicalH,
                                            float scale,
                                            int offsetPx)
{
    if (PinkXP::isChromaKeySkin() || offsetPx <= 0 || logicalW <= 0 || logicalH <= 0)
        return;

    const RectMapper rm { ox, oy, juce::jmax (0.25f, scale) };
    const auto r = rm.rect (0.0f, 0.0f, (float) logicalW, (float) logicalH);
    PinkXP::drawHardShadow (g, r, offsetPx);
}

void WinampVectorRenderer::paintMainDeck (juce::Graphics& g,
                                          const RenderState& state,
                                          float ox, float oy,
                                          bool shaded)
{
    const float sc = juce::jmax (0.25f, state.scale);
    const RectMapper rm { ox, oy, sc };
    const auto p = makeDeckPalette (state);

    if (shaded)
    {
        paintMainDeckShaded (g, state, rm, p);
        return;
    }

    const int bw = juce::jlimit (1, 2, (int) std::lround (sc));
    const auto deckRect = rm.rect (0.0f, 0.0f, (float) kMainWidth, (float) kMainHeight);
    const float dpi = resolvePhysicalDpiScale (g);
    const int physW = juce::jmax (1, (int) std::ceil ((float) deckRect.getWidth()  * dpi));
    const int physH = juce::jmax (1, (int) std::ceil ((float) deckRect.getHeight() * dpi));

    const auto* curTrack = state.currentTrack;
    const int kbps  = (curTrack != nullptr && curTrack->bitrateKbps > 0) ? curTrack->bitrateKbps : 0;
    const int khz   = (curTrack != nullptr && curTrack->sampleRateHz > 0)
                          ? (int) std::lround ((double) curTrack->sampleRateHz / 1000.0) : 0;
    const int numCh = (curTrack != nullptr) ? curTrack->numChannels : 0;

    uint64_t staticKey = hashCommonDeckKey (sc, dpi, p, false);
    staticKey = hashMix64 (staticKey, (uint64_t) deckRect.getWidth() | ((uint64_t) deckRect.getHeight() << 16));
    staticKey = hashMix64 (staticKey, (uint64_t) state.playState
                                    | ((uint64_t) (state.showEq    ? 1u : 0u) << 4)
                                    | ((uint64_t) (state.showPl    ? 1u : 0u) << 5)
                                    | ((uint64_t) (state.shuffle   ? 1u : 0u) << 6)
                                    | ((uint64_t) (state.repeat    ? 1u : 0u) << 7)
                                    | ((uint64_t) (state.showCover ? 1u : 0u) << 8)
                                    | ((uint64_t) (state.showTitleSticker ? 1u : 0u) << 9));
    staticKey = hashMix64 (staticKey, hashFloatBits (state.volume));
    staticKey = hashMix64 (staticKey, hashFloatBits (state.balance));
    staticKey = hashMix64 (staticKey, (uint64_t) (kbps & 0xFFFF) | ((uint64_t) (khz & 0xFF) << 16) | ((uint64_t) (numCh & 0xFF) << 24));
    staticKey = hashMix64 (staticKey, (uint64_t) zoneForMainStaticCache (state.pressedZone)
                                    | ((uint64_t) zoneForMainStaticCache (state.hoveredZone) << 16));

    thread_local VectorDeckCacheSlot mainCache[2] {};
    thread_local int mainNextSlot = 0;
    VectorDeckCacheSlot* mainSlot = nullptr;
    for (auto& slot : mainCache)
    {
        if (slot.key == staticKey && slot.physW == physW && slot.physH == physH && slot.img.isValid())
        {
            mainSlot = &slot;
            break;
        }
    }

    if (mainSlot == nullptr)
    {
        auto& slot = mainCache[mainNextSlot++ & 1];
        if (! slot.img.isValid() || slot.physW != physW || slot.physH != physH)
            slot.img = juce::Image (juce::Image::ARGB, physW, physH, true, juce::SoftwareImageType());
        else
            slot.img.clear ({ 0, 0, physW, physH });

        {
            juce::Graphics cg (slot.img);
            cg.addTransform (juce::AffineTransform::scale ((float) physW / (float) juce::jmax (1, deckRect.getWidth()),
                                                           (float) physH / (float) juce::jmax (1, deckRect.getHeight())));
            const RectMapper lrm { 0.0f, 0.0f, sc };
            const auto lDeckRect = lrm.rect (0.0f, 0.0f, (float) kMainWidth, (float) kMainHeight);
            const auto lTbSpan   = lrm.rect (0.0f, 0.0f, (float) kMainWidth, 14.0f);
            const auto lTbRect   = makeInsetTitleBarRect (lDeckRect, lTbSpan.getBottom());

            drawDeckChassis (cg, lDeckRect, p, sc, lTbRect.getBottom() - lDeckRect.getY());

            {
                const auto ls = lrm.rect (20.0f,  0.0f, 74.0f, 14.0f);
                const auto rs = lrm.rect (181.0f, 0.0f, 33.0f, 14.0f);
                const auto hd = lrm.rect (96.0f,  0.0f, 83.0f, 14.0f);
                const int stripeY = lTbRect.getY() + juce::jmax (1, lTbRect.getHeight() / 6);
                const int stripeH = juce::jmax (4, lTbRect.getHeight() - juce::jmax (1, lTbRect.getHeight() / 6) * 2);
                drawDeckTitleBar (cg, lTbRect, p, sc, true,
                                  { ls.getX(), stripeY, ls.getWidth(), stripeH },
                                  { rs.getX(), stripeY, rs.getWidth(), stripeH }, state.showTitleSticker);
                if (p.finish == DeckFinish::signal && lTbRect.getHeight() >= 10)
                    PinkXP::SignalChrome::drawMark (cg, lrm.rect (98.f, 1.f, 13.f, 12.f)
                        .getIntersection (lTbRect.reduced (0, 1)), ModuleType::winampPlayer);
                drawTitleHeadingText (cg, "Y2K AMP",
                                      { hd.getX(), lTbRect.getY() + 1, hd.getWidth(), juce::jmax (6, lTbRect.getHeight() - 2) },
                                      p, 8.4f, sc);
            }

            drawTitleMiniButton (cg, makeTitleMiniBtnRect (lrm, lTbRect, 6.0f,   9.0f), 'O',
                                 state.pressedZone == HitZone::mainMenu,
                                 state.hoveredZone == HitZone::mainMenu, false, p, sc);
            {
                const auto artRc = clampVerticallyToTitleBar (lrm.rect (216.0f, 2.0f, 26.0f, 10.0f), lTbRect);
                drawLedToggleButton (cg, artRc, "ART", state.showCover,
                                     state.pressedZone == HitZone::mainArtToggle,
                                     state.hoveredZone == HitZone::mainArtToggle, p, sc, 6.2f);
            }
            drawTitleMiniButton (cg, makeTitleMiniBtnRect (lrm, lTbRect, 244.0f, 9.0f), '_',
                                 state.pressedZone == HitZone::mainMin,
                                 state.hoveredZone == HitZone::mainMin, false, p, sc);
            drawTitleMiniButton (cg, makeTitleMiniBtnRect (lrm, lTbRect, 254.0f, 9.0f), '=',
                                 state.pressedZone == HitZone::mainShade,
                                 state.hoveredZone == HitZone::mainShade, false, p, sc);
            drawTitleMiniButton (cg, makeTitleMiniBtnRect (lrm, lTbRect, 264.0f, 9.0f), 'X',
                                 state.pressedZone == HitZone::mainClose,
                                 state.hoveredZone == HitZone::mainClose, false, p, sc);

            {
                const auto cbRect = lrm.rect (10.0f, 22.0f, 8.0f, 43.0f);
                drawDeckWell (cg, cbRect, p.bodyDark, p, sc, false, 1);
                static const char* kClLetters[5] = { "O", "A", "I", "D", "V" };
                cg.setFont (makeCompactFont (6.2f, sc, true));
                for (int i = 0; i < 5; ++i)
                {
                    const auto z = (HitZone) ((int) HitZone::clutterO + i);
                    const bool hi = (state.hoveredZone == z || state.pressedZone == z);
                    cg.setColour (hi ? PinkXP::Craft::readableAccentOn (p.accent, p.bodyDark, 3.5f)
                                     : p.bodyInk.withAlpha (0.56f));
                    cg.drawText (kClLetters[i], lrm.rect (10.0f, 22.0f + (float) i * 8.4f, 8.0f, 8.4f),
                                 juce::Justification::centred, false);
                }
            }

            {
                const auto kbpsBox = lrm.rect (109.0f, 41.0f, 21.0f, 11.0f);
                const auto khzBox  = lrm.rect (154.0f, 41.0f, 17.0f, 11.0f);
                drawDeckWell (cg, kbpsBox, p.lcdBg, p, sc, true, 1);
                drawDeckWell (cg, khzBox,  p.lcdBg, p, sc, true, 1);

                cg.setFont (makeCompactFont (7.2f, sc, true));
                cg.setColour (p.lcdPrimary);
                if (kbps > 0)
                    cg.drawText (juce::String (juce::jlimit (0, 999, kbps)), kbpsBox, juce::Justification::centred, false);
                if (khz > 0)
                    cg.drawText (juce::String (juce::jlimit (0, 99, khz)), khzBox, juce::Justification::centred, false);

                cg.setColour (p.bodyInk.withAlpha (0.74f));
                cg.drawText ("kbps", lrm.rect (132.0f, 41.0f, 22.0f, 11.0f), juce::Justification::centredLeft, false);
                cg.drawText ("kHz",  lrm.rect (173.0f, 41.0f, 20.0f, 11.0f), juce::Justification::centredLeft, false);

                const bool isStereo = (numCh >= 2);
                const bool isMono   = (numCh == 1);
                const auto litBadge = PinkXP::Craft::readableAccentOn (p.accent, p.body, 4.0f);

                cg.setFont (makeCompactFont (6.8f, sc, true));
                cg.setColour (isMono ? litBadge : p.bodyInk.withAlpha (0.34f));
                cg.drawText ("MONO",   lrm.rect (208.0f, 41.0f, 26.0f, 12.0f), juce::Justification::centred, false);
                cg.setColour (isStereo ? litBadge : p.bodyInk.withAlpha (0.34f));
                cg.drawText ("STEREO", lrm.rect (235.0f, 41.0f, 34.0f, 12.0f), juce::Justification::centred, false);
            }

            {
                const auto volRect = lrm.rect (107.0f, 57.0f, 68.0f, 13.0f);
                drawHorizontalSliderTrack (cg, volRect, p, sc);
                const float vol = juce::jlimit (0.0f, 1.0f, state.volume);
                const auto volInner = volRect.reduced (juce::jmax (2, bw), juce::jmax (3, (int) std::round (3.5f * sc)));
                const int fillW = (int) std::lround (vol * (float) volInner.getWidth());
                if (fillW > 0)
                {
                    const auto fillCol = p.dualAccent
                                             ? PinkXP::Craft::interpolateVivid (p.lcdPrimary, p.lcdHot, vol)
                                             : p.lcdPrimary.interpolatedWith (p.lcdHot, vol);
                    cg.setColour (fillCol);
                    cg.fillRect (volInner.getX(), volInner.getY(), fillW, volInner.getHeight());
                }
                const int vThumbW = juce::jmax (8, (int) std::round (11.0f * sc));
                const int vThumbX = volRect.getX() + (int) std::lround (vol * (float) juce::jmax (1, volRect.getWidth() - vThumbW));
                drawSliderThumb (cg, { vThumbX, volRect.getY() + 1, vThumbW, juce::jmax (4, volRect.getHeight() - 2) },
                                 true, state.pressedZone == HitZone::mainVolume, state.hoveredZone == HitZone::mainVolume, p, sc);

                const auto balRect = lrm.rect (177.0f, 57.0f, 38.0f, 13.0f);
                drawHorizontalSliderTrack (cg, balRect, p, sc);
                const float bal = juce::jlimit (-1.0f, 1.0f, state.balance);
                const auto balInner = balRect.reduced (juce::jmax (2, bw), juce::jmax (3, (int) std::round (3.5f * sc)));
                const int balCx  = balInner.getCentreX();
                const int balOff = (int) std::lround (bal * (float) (balInner.getWidth() / 2));
                cg.setColour (p.lcdPrimary.interpolatedWith (p.lcdHot, std::abs (bal)));
                if (balOff >= 0) cg.fillRect (balCx, balInner.getY(), juce::jmax (1, balOff), balInner.getHeight());
                else             cg.fillRect (balCx + balOff, balInner.getY(), -balOff, balInner.getHeight());

                const int bThumbW = juce::jmax (7, (int) std::round (9.5f * sc));
                const int bThumbX = balRect.getX() + (int) std::lround (((bal + 1.0f) * 0.5f) * (float) juce::jmax (1, balRect.getWidth() - bThumbW));
                drawSliderThumb (cg, { bThumbX, balRect.getY() + 1, bThumbW, juce::jmax (4, balRect.getHeight() - 2) },
                                 true, state.pressedZone == HitZone::mainBalance, state.hoveredZone == HitZone::mainBalance, p, sc);
            }

            drawLedToggleButton (cg, lrm.rect (219.0f, 58.0f, 23.0f, 12.0f), "EQ", state.showEq,
                                 state.pressedZone == HitZone::mainEqToggle,
                                 state.hoveredZone == HitZone::mainEqToggle, p, sc, 6.8f);
            drawLedToggleButton (cg, lrm.rect (242.0f, 58.0f, 23.0f, 12.0f), "PL", state.showPl,
                                 state.pressedZone == HitZone::mainPlToggle,
                                 state.hoveredZone == HitZone::mainPlToggle, p, sc, 6.8f);

            {
                struct BtnSpec { HitZone z; float x, y, w, h; int glyph; };
                static constexpr BtnSpec kBtns[6] = {
                    { HitZone::btnPrev,  16.0f,  88.0f, 23.0f, 18.0f, 0 },
                    { HitZone::btnPlay,  39.0f,  88.0f, 23.0f, 18.0f, 1 },
                    { HitZone::btnPause, 62.0f,  88.0f, 23.0f, 18.0f, 2 },
                    { HitZone::btnStop,  85.0f,  88.0f, 23.0f, 18.0f, 3 },
                    { HitZone::btnNext,  108.0f, 88.0f, 22.0f, 18.0f, 4 },
                    { HitZone::btnEject, 136.0f, 89.0f, 22.0f, 16.0f, 5 }
                };

                for (const auto& tb : kBtns)
                {
                    const auto br = lrm.rect (tb.x, tb.y, tb.w, tb.h);
                    const bool down   = (state.pressedZone == tb.z);
                    const bool hov    = (state.hoveredZone == tb.z);
                    const bool active = (tb.z == HitZone::btnPlay  && state.playState == PlayState::playing)
                                     || (tb.z == HitZone::btnPause && state.playState == PlayState::paused);

                    drawDeckButton (cg, br, p, sc, active, down, hov, false);
                    drawTransportKey (cg, br, p, tb.glyph, down, active, hov, false);
                }
            }

            drawLedToggleButton (cg, lrm.rect (164.0f, 89.0f, 47.0f, 15.0f), "SHUFFLE", state.shuffle,
                                 state.pressedZone == HitZone::btnShuffle,
                                 state.hoveredZone == HitZone::btnShuffle, p, sc, 6.8f);
            drawLedToggleButton (cg, lrm.rect (210.0f, 89.0f, 28.0f, 15.0f), "REP", state.repeat,
                                 state.pressedZone == HitZone::btnRepeat,
                                 state.hoveredZone == HitZone::btnRepeat, p, sc, 6.8f);

            {
                const auto sr   = lrm.rect (250.0f, 88.0f, 19.0f, 18.0f);
                const bool down = (state.pressedZone == HitZone::btnSkinStore);
                const bool hov  = (state.hoveredZone == HitZone::btnSkinStore);
                drawDeckButton (cg, sr, p, sc, false, down, hov, true);
                const auto boltCol = down ? (p.paper() ? p.iconActive : p.metal() || p.desktop() ? p.btnInk : p.titleInk)
                                          : PinkXP::Craft::readableAccentOn (p.accent, hov ? p.btnHover : p.btnBg, 3.8f);
                drawVectorLightning (cg, down && ! p.paper() ? sr.translated (1, 1) : sr, boltCol);
            }
        }
        slot.key   = staticKey;
        slot.physW = physW;
        slot.physH = physH;
        mainSlot   = &slot;
    }

    blitCachedDeckImage (g, mainSlot->img, deckRect);

    // 4) Dynamic Left LCD well: Play/Pause/Stop + Vector 7-Segment Time + Native-DPI Mini Visualizer
    {
        const auto lcdRect = rm.rect (20.0f, 22.0f, 84.0f, 42.0f);
        if (g.clipRegionIntersects (lcdRect))
        {
            drawDeckWell (g, lcdRect, p.lcdBg, p, sc, true, bw);

            const auto indBox = rm.rect (24.0f, 27.0f, 9.0f, 9.0f);
            if (state.playState == PlayState::playing)
                drawVectorTransportGlyph (g, indBox, 1, p.lcdPrimary, true);
            else if (state.playState == PlayState::paused)
                drawVectorTransportGlyph (g, indBox, 2, p.lcdText, true);
            else
                drawVectorTransportGlyph (g, indBox, 3, p.lcdHot, true);

            double sec = state.isDraggingSeek
                             ? (state.seekDragNorm * state.durationSec)
                             : state.positionSec;
            bool negative = false;
            if (state.showRemaining && state.durationSec > 0.0)
            {
                sec = juce::jmax (0.0, state.durationSec - sec);
                negative = true;
            }
            const int total = (int) std::floor (juce::jmax (0.0, sec));
            const int mins  = juce::jmin (99, total / 60);
            const int secs  = total % 60;
            const bool hasTracks  = (state.tracks != nullptr && ! state.tracks->empty());
            const bool showDigits = (state.playState != PlayState::stopped || hasTracks);
            const auto dimSeg     = p.lcdPrimary.withAlpha (0.11f);

            if (negative && showDigits)
            {
                g.setColour (p.lcdHot);
                const auto mr = rm.rect (38.0f, 31.0f, 6.0f, 2.0f);
                g.fillRect (mr.getX(), mr.getY(), mr.getWidth(), juce::jmax (1, (int) std::round (1.5f * sc)));
            }

            drawVector7SegDigit (g, rm.rectF (47.0f, 25.5f, 8.6f, 13.0f), showDigits ? (mins / 10) : -1, p.lcdPrimary, dimSeg, p);
            drawVector7SegDigit (g, rm.rectF (58.5f, 25.5f, 8.6f, 13.0f), showDigits ? (mins % 10) : -1, p.lcdPrimary, dimSeg, p);
            drawVector7SegDigit (g, rm.rectF (74.5f, 25.5f, 8.6f, 13.0f), showDigits ? (secs / 10) : -1, p.lcdPrimary, dimSeg, p);
            drawVector7SegDigit (g, rm.rectF (86.0f, 25.5f, 8.6f, 13.0f), showDigits ? (secs % 10) : -1, p.lcdPrimary, dimSeg, p);

            const int dotSz = juce::jmax (2, (int) std::round (1.8f * sc));
            g.setColour (showDigits ? p.lcdPrimary : dimSeg);
            const auto c1 = rm.rect (70.0f, 29.0f, 2.0f, 2.0f);
            const auto c2 = rm.rect (70.0f, 34.5f, 2.0f, 2.0f);
            g.fillRect (c1.getX(), c1.getY(), dotSz, dotSz);
            g.fillRect (c2.getX(), c2.getY(), dotSz, dotSz);

            drawMiniVisualizer (g, rm.rect (24.0f, 43.0f, 76.0f, 16.0f), state, p, sc);
        }
    }

    // 5) Dynamic Song Title Marquee LCD (109, 22, 158x16)
    {
        const auto mr = rm.rect (109.0f, 22.0f, 158.0f, 16.0f);
        if (g.clipRegionIntersects (mr))
        {
            drawDeckWell (g, mr, p.lcdBg, p, sc, true, 1);

            bool isTransient = false;
            const auto text = resolveMarqueeString (state, isTransient);
            drawScrollingMarqueeText (g, mr.reduced (juce::jmax (3, (int) std::round (3.0f * sc)), 1),
                                      text, isTransient, state.marqueeScrollPx, p, sc, 8.6f);
            applyLcdPostFx (g, mr.reduced (1), p);
        }
    }

    // 9) Dynamic Seek Position Bar (16, 72, 248x10)
    {
        const auto seekRect = rm.rect (16.0f, 72.0f, 248.0f, 10.0f);
        if (g.clipRegionIntersects (seekRect))
        {
            drawHorizontalSliderTrack (g, seekRect, p, sc);

            const auto trackLine = seekRect.reduced (juce::jmax (3, (int) std::round (3.0f * sc)),
                                                     juce::jmax (2, seekRect.getHeight() / 3));
            g.setColour (p.lcdGrid.brighter (0.18f));
            g.fillRect (trackLine);

            const bool hasTrack = (state.tracks != nullptr && ! state.tracks->empty());
            if (hasTrack && state.durationSec > 0.0)
            {
                const double norm = juce::jlimit (0.0, 1.0,
                                                  state.isDraggingSeek
                                                      ? state.seekDragNorm
                                                      : (state.positionSec / state.durationSec));
                const int fillW = (int) std::lround (norm * (double) trackLine.getWidth());
                g.setColour (p.lcdPrimary);
                g.fillRect (trackLine.getX(), trackLine.getY(), fillW, trackLine.getHeight());

                const int tW = juce::jmax (14, (int) std::round (26.0f * sc));
                const int tX = seekRect.getX() + (int) std::lround (norm * (double) juce::jmax (1, seekRect.getWidth() - tW));
                drawSliderThumb (g, { tX, seekRect.getY() + 1, tW, juce::jmax (4, seekRect.getHeight() - 2) },
                                 false, state.isDraggingSeek, state.hoveredZone == HitZone::mainSeek, p, sc);
            }
        }
    }
}

void WinampVectorRenderer::paintEqDeck (juce::Graphics& outerG,
                                        const RenderState& state,
                                        float outerOx, float outerOy,
                                        bool shaded)
{
    const float sc = juce::jmax (0.25f, state.scale);
    const RectMapper outerRm { outerOx, outerOy, sc };
    const auto p = makeDeckPalette (state);

    if (shaded)
    {
        paintEqDeckShaded (outerG, state, outerRm, p);
        return;
    }

    const auto outerDeckRect = outerRm.rect (0.0f, 0.0f, (float) kEqWidth, (float) kEqHeight);
    const float dpi = resolvePhysicalDpiScale (outerG);
    const int physW = juce::jmax (1, (int) std::ceil ((float) outerDeckRect.getWidth()  * dpi));
    const int physH = juce::jmax (1, (int) std::ceil ((float) outerDeckRect.getHeight() * dpi));

    uint64_t eqKey = hashCommonDeckKey (sc, dpi, p, false);
    eqKey = hashMix64 (eqKey, (uint64_t) outerDeckRect.getWidth() | ((uint64_t) outerDeckRect.getHeight() << 16));
    eqKey = hashMix64 (eqKey, (uint64_t) (state.eqEnabled ? 1u : 0u)
                                  | ((uint64_t) (state.eqAuto ? 1u : 0u) << 1)
                                  | ((uint64_t) (state.eqUnavailableForSystemAudio ? 1u : 0u) << 2));
    if (state.eqUnavailableForSystemAudio)
        eqKey = hashMix64 (eqKey, (uint64_t) y2k::i18n::getCurrentLanguageCode().hashCode64());
    eqKey = hashMix64 (eqKey, hashFloatBits (state.preampDb));
    for (float b : state.eqBandsDb)
        eqKey = hashMix64 (eqKey, hashFloatBits (b));
    eqKey = hashMix64 (eqKey, (uint64_t) zoneForEqCache (state.pressedZone)
                            | ((uint64_t) zoneForEqCache (state.hoveredZone) << 16));

    thread_local VectorDeckCacheSlot eqCache[2] {};
    thread_local int eqNextSlot = 0;
    for (const auto& slot : eqCache)
    {
        if (slot.key == eqKey && slot.physW == physW && slot.physH == physH && slot.img.isValid())
        {
            blitCachedDeckImage (outerG, slot.img, outerDeckRect);
            return;
        }
    }

    auto& slot = eqCache[eqNextSlot++ & 1];
    if (! slot.img.isValid() || slot.physW != physW || slot.physH != physH)
        slot.img = juce::Image (juce::Image::ARGB, physW, physH, true, juce::SoftwareImageType());
    else
        slot.img.clear ({ 0, 0, physW, physH });

    {
    juce::Graphics g (slot.img);
    g.addTransform (juce::AffineTransform::scale ((float) physW / (float) juce::jmax (1, outerDeckRect.getWidth()),
                                                  (float) physH / (float) juce::jmax (1, outerDeckRect.getHeight())));
    const float ox = 0.0f, oy = 0.0f;
    const RectMapper rm { ox, oy, sc };
    const auto deckRect = rm.rect (0.0f, 0.0f, (float) kEqWidth, (float) kEqHeight);
    const auto tbSpan   = rm.rect (0.0f, 0.0f, (float) kEqWidth, 14.0f);
    const auto tbRect   = makeInsetTitleBarRect (deckRect, tbSpan.getBottom());

    // 1) Outer EQ chassis (exact 2px outer border)
    drawDeckChassis (g, deckRect, p, sc, tbRect.getBottom() - deckRect.getY());

    // 2) Inset themed EQ titlebar + shade (=) + close (X)
    {
        const auto ls = rm.rect (12.0f,  0.0f, 78.0f, 14.0f);
        const auto rs = rm.rect (185.0f, 0.0f, 65.0f, 14.0f);
        const auto hd = rm.rect (92.0f,  0.0f, 90.0f, 14.0f);
        const int stripeY = tbRect.getY() + juce::jmax (1, tbRect.getHeight() / 6);
        const int stripeH = juce::jmax (4, tbRect.getHeight() - juce::jmax (1, tbRect.getHeight() / 6) * 2);
        drawDeckTitleBar (g, tbRect, p, sc, true,
                          { ls.getX(), stripeY, ls.getWidth(), stripeH },
                          { rs.getX(), stripeY, rs.getWidth(), stripeH });
        drawTitleHeadingText (g, "EQUALIZER",
                              { hd.getX(), tbRect.getY() + 1, hd.getWidth(), juce::jmax (6, tbRect.getHeight() - 2) },
                              p, 8.2f, sc);
    }

    drawTitleMiniButton (g, makeTitleMiniBtnRect (rm, tbRect, 254.0f, 9.0f), '=',
                         state.pressedZone == HitZone::eqShade,
                         state.hoveredZone == HitZone::eqShade, false, p, sc);
    drawTitleMiniButton (g, makeTitleMiniBtnRect (rm, tbRect, 264.0f, 9.0f), 'X',
                         state.pressedZone == HitZone::eqClose,
                         state.hoveredZone == HitZone::eqClose, false, p, sc);

    const bool eqEffectiveOn = state.eqEnabled && ! state.eqUnavailableForSystemAudio;

    // 3) ON / AUTO / PRESETS buttons
    drawLedToggleButton (g, rm.rect (14.0f, 18.0f, 25.0f, 12.0f), "ON", eqEffectiveOn,
                         state.pressedZone == HitZone::eqOn,
                         state.hoveredZone == HitZone::eqOn, p, sc, 6.8f);
    drawLedToggleButton (g, rm.rect (39.0f, 18.0f, 33.0f, 12.0f), "AUTO", state.eqAuto && ! state.eqUnavailableForSystemAudio,
                         state.pressedZone == HitZone::eqAuto,
                         state.hoveredZone == HitZone::eqAuto, p, sc, 6.8f);

    {
        const auto pr   = rm.rect (217.0f, 18.0f, 44.0f, 12.0f);
        const bool down = (state.pressedZone == HitZone::eqPresets);
        const bool hov  = (state.hoveredZone == HitZone::eqPresets);
        drawDeckButton (g, pr, p, sc, false, down, hov, false);
        g.setColour (down ? p.iconActive : p.btnInk);
        g.setFont (makeCompactFont (6.8f, sc, true));
        g.drawText ("PRESETS", down ? pr.translated (1, 1) : pr, juce::Justification::centred, false);
    }

    // 4) Live High-DPI Mini EQ Curve Graph (86, 17, 113x19)
    {
        const auto gr    = rm.rect (86.0f, 17.0f, 113.0f, 19.0f);
        drawDeckWell (g, gr, p.lcdBg, p, sc, true, 1);
        const auto inner = gr.reduced (2);

        // 0 dB center reference line (skin-styled via SkinCraft; explicit fallback in chroma-key mode
        // because SkinCraft::drawGridLine intentionally no-ops when isChromaKey == true)
        if (p.isChromaKey)
        {
            g.setColour (p.lcdGrid.brighter (0.24f));
            g.fillRect (inner.getX(), inner.getCentreY(), inner.getWidth(), 1);
        }
        else
        {
            PinkXP::Craft::drawGridLine (g,
                                         (float) inner.getX(), (float) inner.getCentreY(),
                                         (float) inner.getRight(), (float) inner.getCentreY(),
                                         true, p.lcdText.withAlpha (0.85f));
        }

        // Preamp horizontal reference line
        const float preNorm = juce::jlimit (0.0f, 1.0f, (state.preampDb + 12.0f) / 24.0f);
        const int preY = inner.getY() + (int) std::lround ((1.0f - preNorm) * (float) juce::jmax (1, inner.getHeight() - 1));
        g.setColour (p.lcdHot.withAlpha (0.68f));
        g.fillRect (inner.getX(), preY, inner.getWidth(), 1);

        // High-res vector EQ spline curve (with subtle translucent fill + skin-styled glow stroke)
        std::array<float, 113> curve {};
        sampleEqGraphCurve (state.preampDb, state.eqBandsDb, state.eqEnabled, curve.data(), 113);

        juce::Path eqPath;
        juce::Path fillPath;
        const float zeroY = (float) inner.getCentreY();
        for (int i = 0; i < 113; ++i)
        {
            const float px = (float) inner.getX() + ((float) i / 112.0f) * (float) inner.getWidth();
            const float py = (float) inner.getY() + (0.5f - curve[(size_t) i] * 0.46f) * (float) inner.getHeight();
            if (i == 0)
            {
                eqPath.startNewSubPath (px, py);
                fillPath.startNewSubPath (px, zeroY);
                fillPath.lineTo (px, py);
            }
            else
            {
                eqPath.lineTo (px, py);
                fillPath.lineTo (px, py);
            }
        }
        fillPath.lineTo ((float) inner.getRight(), zeroY);
        fillPath.closeSubPath();

        if (eqEffectiveOn && ! p.isGreenScreen)
        {
            g.setColour (p.lcdPrimary.withAlpha (0.16f * p.tokens.areaFillAlphaScale));
            g.fillPath (fillPath);
        }

        const auto strokeCol = eqEffectiveOn
                                   ? p.lcdPrimary
                                   : p.lcdGrid.brighter (state.eqUnavailableForSystemAudio ? 0.14f : 0.35f);
        PinkXP::Craft::drawStyledStroke (g, eqPath, strokeCol, juce::jmax (1.35f, 1.25f * sc));
        applyLcdPostFx (g, inner, p);

        if (state.eqUnavailableForSystemAudio)
        {
            const auto bannerRc = gr.reduced (1);
            g.setColour (p.lcdBg.withAlpha (0.90f));
            g.fillRect (bannerRc);
            g.setColour (p.lcdHot);
            g.drawRect (bannerRc, juce::jmax (1, (int) std::lround (1.0f * sc)));
            g.setFont (PinkXP::getNoteFont (juce::jmax (7.0f, 7.6f * sc), juce::Font::bold));
            g.drawFittedText (y2k::tr ("SYS AUDIO: EQ N/A"), bannerRc.reduced (3, 1),
                              juce::Justification::centred, 1, 0.70f);
        }
    }

    // 5) Scale labels (+12 / 0dB / -12) and frequency labels (PRE, 60..16K)
    g.setColour (p.bodyInk.withAlpha (0.74f));
    g.setFont (makeCompactFont (6.4f, sc, true));
    g.drawText ("+12", rm.rect (40.0f, 36.0f, 28.0f, 10.0f), juce::Justification::centredRight, false);
    g.drawText ("0dB", rm.rect (40.0f, 64.0f, 28.0f, 10.0f), juce::Justification::centredRight, false);
    g.drawText ("-12", rm.rect (40.0f, 92.0f, 28.0f, 10.0f), juce::Justification::centredRight, false);
    g.drawText ("PRE", rm.rect (16.0f, 102.0f, 24.0f, 11.0f), juce::Justification::centred, false);

    for (int i = 0; i < kEqBandCount; ++i)
        g.drawText (kEqBandLabels[(size_t) i],
                    rm.rect (75.0f + (float) (i * 18), 102.0f, 20.0f, 11.0f),
                    juce::Justification::centred, false);

    // 6) Preamp + 10 Frequency Sliders
    auto drawVecEqSlider = [&] (float destX, float db, HitZone zone)
    {
        const auto tr = rm.rect (destX, 38.0f, 14.0f, 63.0f);
        const bool glass = isLiquidDeck (p);
            if (glass)
            {
                const auto track = tr.toFloat().reduced (tr.getWidth() * .27f, 1.f);
                PinkXP::Liquid::drawSurface (g, track, PinkXP::Liquid::Surface::well, p.lcdBg,
                                             p.lcdPrimary, track.getWidth() * .5f);
            }
            else
                drawDeckWell (g, tr, p.lcdBg, p, sc, true, 1);

        const float norm = juce::jlimit (0.0f, 1.0f, (db + 12.0f) / 24.0f);
        const auto fillArea = tr.reduced (juce::jmax (3, (int) std::round (3.5f * sc)),
                                          juce::jmax (2, (int) std::round (2.5f * sc)));
        const int fillH = juce::jlimit (2, fillArea.getHeight(),
                                        (int) std::lround (norm * (float) fillArea.getHeight()));
        const float intensity = std::abs (norm * 2.0f - 1.0f);
        const auto barCol = p.dualAccent
                                ? PinkXP::Craft::interpolateVivid (p.lcdPrimary, p.lcdHot, intensity)
                                : p.lcdPrimary.interpolatedWith (p.lcdHot, intensity);
        g.setColour (eqEffectiveOn ? barCol.withAlpha (0.86f) : p.lcdGrid.brighter (state.eqUnavailableForSystemAudio ? 0.14f : 0.28f));
        if (glass)
                g.fillRoundedRectangle (fillArea.toFloat().withTop ((float) (fillArea.getBottom() - fillH))
                                                .reduced (fillArea.getWidth() * .26f, 0.f), 1.5f * sc);
            else
                g.fillRect (fillArea.getX(), fillArea.getBottom() - fillH, fillArea.getWidth(), fillH);

        // 0 dB center detent tick
        g.setColour (p.bodyInk.withAlpha (0.26f));
        g.fillRect (tr.getX() + 1, tr.getCentreY(), tr.getWidth() - 2, 1);

        const float thumbLogicalY = (float) eqThumbYFromDb (db);
        const auto thumbRect = rm.rect (destX + 1.5f, thumbLogicalY, 11.0f, 11.0f);
        drawSliderThumb (g, thumbRect, false,
                         state.pressedZone == zone,
                         state.hoveredZone == zone, p, sc);
    };

    drawVecEqSlider (21.0f, state.preampDb, HitZone::eqPreamp);
    for (int i = 0; i < kEqBandCount; ++i)
        drawVecEqSlider (78.0f + (float) (i * 18), state.eqBandsDb[(size_t) i], (HitZone) ((int) HitZone::eqBand0 + i));

    if (state.eqUnavailableForSystemAudio)
    {
        // Subtly dim the EQ slider bank so the unavailable state is visually unmistakable while preserving saved curve
        g.setColour (p.lcdBg.withAlpha (0.38f));
        g.fillRect (rm.rect (18.0f, 36.0f, 244.0f, 67.0f));
    }
    }

    slot.key   = eqKey;
    slot.physW = physW;
    slot.physH = physH;
    blitCachedDeckImage (outerG, slot.img, outerDeckRect);
}

void WinampVectorRenderer::paintPlaylistDeck (juce::Graphics& outerG,
                                              const RenderState& state,
                                              float outerOx, float outerOy,
                                              int logicalW, int logicalH,
                                              bool shaded,
                                              int* outClampedScrollRow)
{
    const float sc = juce::jmax (0.25f, state.scale);
    const int W = juce::jmax (kPlWidth, logicalW);
    const int H = juce::jmax (kPlMinHeight, logicalH);
    const RectMapper outerRm { outerOx, outerOy, sc };
    const auto p = makeDeckPalette (state);

    if (shaded)
    {
        if (outClampedScrollRow != nullptr)
            *outClampedScrollRow = state.playlistScrollRow;
        paintPlaylistDeckShaded (outerG, state, outerRm, p, W);
        return;
    }

    const int midBottom = H - kPlBottomHeight;
    const auto outerDeckRect = outerRm.rect (0.0f, 0.0f, (float) W, (float) H);
    const auto listRectPre   = outerRm.rect (10.0f, (float) kPlTitleHeight,
                                             (float) (W - 30),
                                             (float) juce::jmax (1, midBottom - kPlTitleHeight));
    const auto listInnerPre  = listRectPre.reduced (2);
    const int rowHPre        = juce::jmax (13, (int) std::round ((float) kPlRowHeight * sc));
    const int visRowsPre     = juce::jmax (1, listInnerPre.getHeight() / rowHPre);
    const int countPre       = (state.tracks != nullptr) ? (int) state.tracks->size() : 0;
    const int maxScrollPre   = juce::jmax (0, countPre - visRowsPre);
    const int scrollRowPre   = juce::jlimit (0, maxScrollPre, state.playlistScrollRow);
    if (outClampedScrollRow != nullptr)
        *outClampedScrollRow = scrollRowPre;

    const float dpi = resolvePhysicalDpiScale (outerG);
    const int physW = juce::jmax (1, (int) std::ceil ((float) outerDeckRect.getWidth()  * dpi));
    const int physH = juce::jmax (1, (int) std::ceil ((float) outerDeckRect.getHeight() * dpi));

    bool miniNegPre = false;
    const auto miniTimeStrPre = formatDisplayTime (state, miniNegPre);
    uint64_t plKey = hashCommonDeckKey (sc, dpi, p, false);
    plKey = hashMix64 (plKey, (uint64_t) outerDeckRect.getWidth() | ((uint64_t) outerDeckRect.getHeight() << 16));
    plKey = hashMix64 (plKey, (uint64_t) W | ((uint64_t) H << 16));
    plKey = hashMix64 (plKey, (uint64_t) state.playState
                            | ((uint64_t) (miniNegPre ? 1u : 0u) << 4)
                            | ((uint64_t) state.radioStatus << 8));
    plKey = hashMix64 (plKey, (uint64_t) (state.currentTrackIndex + 2)
                            | ((uint64_t) (state.selectedTrackIndex + 2) << 16)
                            | ((uint64_t) scrollRowPre << 32)
                            | ((uint64_t) countPre << 48));
    plKey = hashMix64 (plKey, (uint64_t) zoneForPlaylistCache (state.pressedZone)
                            | ((uint64_t) zoneForPlaylistCache (state.hoveredZone) << 16));
    plKey = hashMix64 (plKey, (uint64_t) miniTimeStrPre.hashCode64());
    plKey = hashMix64 (plKey, (uint64_t) y2k::i18n::getCurrentLanguageCode().hashCode64());
    plKey = hashMix64 (plKey, (uint64_t) (state.followSystemActive ? 1u : 0u));
    plKey = hashMix64 (plKey, (uint64_t) state.systemFollowRowLabel.hashCode64());
    if (state.currentTrack != nullptr && state.currentTrack->isStream())
    {
        plKey = hashMix64 (plKey, (uint64_t) juce::roundToInt (state.radioDownloadSpeedKBps * 10.0f));
        plKey = hashMix64 (plKey, (uint64_t) juce::roundToInt (state.radioBufferedSec * 10.0f));
        plKey = hashMix64 (plKey, (uint64_t) juce::roundToInt (state.radioBufferProgress01 * 100.0f));
        plKey = hashMix64 (plKey, (uint64_t) state.radioLiveTitle.hashCode64());
    }
    if (state.tracks != nullptr)
    {
        double totalDurAcc = 0.0;
        for (const auto& t : *state.tracks)
            if (t.durationSec > 0.0) totalDurAcc += t.durationSec;
        plKey = hashMix64 (plKey, (uint64_t) std::llround (totalDurAcc));
        const int endVis = juce::jmin (countPre, scrollRowPre + visRowsPre + 1);
        for (int idx = scrollRowPre; idx < endVis; ++idx)
        {
            const auto& t = (*state.tracks)[(size_t) idx];
            plKey = hashMix64 (plKey, (uint64_t) t.displayTitle.hashCode64());
            plKey = hashMix64 (plKey, (uint64_t) std::llround (t.durationSec) ^ (t.isStream() ? 0x55aa55aaull : 0ull));
        }
    }

    thread_local VectorDeckCacheSlot plCache[2] {};
    thread_local int plNextSlot = 0;
    for (const auto& slot : plCache)
    {
        if (slot.key == plKey && slot.physW == physW && slot.physH == physH && slot.img.isValid())
        {
            blitCachedDeckImage (outerG, slot.img, outerDeckRect);
            return;
        }
    }

    auto& slot = plCache[plNextSlot++ & 1];
    if (! slot.img.isValid() || slot.physW != physW || slot.physH != physH)
        slot.img = juce::Image (juce::Image::ARGB, physW, physH, true, juce::SoftwareImageType());
    else
        slot.img.clear ({ 0, 0, physW, physH });

    {
    juce::Graphics g (slot.img);
    g.addTransform (juce::AffineTransform::scale ((float) physW / (float) juce::jmax (1, outerDeckRect.getWidth()),
                                                  (float) physH / (float) juce::jmax (1, outerDeckRect.getHeight())));
    const RectMapper rm { 0.0f, 0.0f, sc };
    const float rx      = (float) (W - kPlWidth); // right-anchor delta (0 when W == 275)

    const auto deckRect = rm.rect (0.0f, 0.0f, (float) W, (float) H);
    const auto tbSpan   = rm.rect (0.0f, 0.0f, (float) W, (float) kPlTitleHeight);
    const auto tbRect   = makeInsetTitleBarRect (deckRect, tbSpan.getBottom());

    // 1) Outer playlist chassis (exact 2px outer border)
    drawDeckChassis (g, deckRect, p, sc, tbRect.getBottom() - deckRect.getY());

    // 2) Inset themed Playlist titlebar + centered title + expandable stripes + shade & close
    const float titleX = ((float) W - 92.0f) * 0.5f;
    {
        const auto ls = rm.rect (12.0f, 0.0f, juce::jmax (4.0f, titleX - 16.0f), (float) kPlTitleHeight);
        const auto rs = rm.rect (titleX + 96.0f, 0.0f,
                                 juce::jmax (4.0f, (float) W - 26.0f - (titleX + 96.0f)), (float) kPlTitleHeight);
        const auto hd = rm.rect (titleX, 0.0f, 92.0f, (float) kPlTitleHeight);
        const int stripeY = tbRect.getY() + juce::jmax (2, tbRect.getHeight() / 5);
        const int stripeH = juce::jmax (4, tbRect.getHeight() - juce::jmax (2, tbRect.getHeight() / 5) * 2);
        drawDeckTitleBar (g, tbRect, p, sc, true,
                          { ls.getX(), stripeY, ls.getWidth(), stripeH },
                          { rs.getX(), stripeY, rs.getWidth(), stripeH });
        drawTitleHeadingText (g, "PLAYLIST",
                              { hd.getX(), tbRect.getY() + 1, hd.getWidth(), juce::jmax (6, tbRect.getHeight() - 2) },
                              p, 8.4f, sc);
    }

    drawTitleMiniButton (g, makeTitleMiniBtnRect (rm, tbRect, (float) (W - 21), 9.0f), '=',
                         state.pressedZone == HitZone::plShade,
                         state.hoveredZone == HitZone::plShade, false, p, sc);
    drawTitleMiniButton (g, makeTitleMiniBtnRect (rm, tbRect, (float) (W - 11), 9.0f), 'X',
                         state.pressedZone == HitZone::plClose,
                         state.hoveredZone == HitZone::plClose, false, p, sc);

    // 3) Resizable Playlist track list well (follows PinkXP::content — crisp Light & Dark themes)
    const auto listRect  = rm.rect (10.0f, (float) kPlTitleHeight,
                                    (float) (W - 30),
                                    (float) juce::jmax (1, midBottom - kPlTitleHeight));
    drawDeckWell (g, listRect, p.listBg, p, sc, false, 1);
    const auto listInner = listRect.reduced (2);

    const int rowH        = juce::jmax (13, (int) std::round ((float) kPlRowHeight * sc));
    const int visibleRows = juce::jmax (1, listInner.getHeight() / rowH);
    const int count       = (state.tracks != nullptr) ? (int) state.tracks->size() : 0;
    const int maxScroll   = juce::jmax (0, count - visibleRows);
    const int scrollRow   = juce::jlimit (0, maxScroll, state.playlistScrollRow);
    if (outClampedScrollRow != nullptr)
        *outClampedScrollRow = scrollRow;

    // 4) Native-DPI Scrollbar anchored to right edge (W - 18)
    {
        const auto sbRect = rm.rect ((float) (W - 18), (float) kPlTitleHeight,
                                     12.0f, (float) juce::jmax (1, midBottom - kPlTitleHeight));
        drawDeckWell (g, sbRect, p.bodyDark, p, sc, false, 1);

        const int trackH = juce::jmax (4, sbRect.getHeight() - 2);
        const int minThumbH = juce::jmin (trackH, juce::jmax (14, (int) std::round (18.0f * sc)));
        const int propThumbH = (count > visibleRows && count > 0)
                                   ? (int) std::round (((float) visibleRows / (float) count) * (float) trackH)
                                   : minThumbH;
        const int thumbH = juce::jlimit (minThumbH, trackH, propThumbH);
        const int travel = juce::jmax (0, trackH - thumbH);
        const float ratio = (maxScroll > 0) ? ((float) scrollRow / (float) maxScroll) : 0.0f;
        const int thumbY  = sbRect.getY() + 1 + (int) std::lround (ratio * (float) travel);

        const juce::Rectangle<int> thumb (sbRect.getX() + 1, thumbY,
                                          juce::jmax (4, sbRect.getWidth() - 2), thumbH);
        drawDeckButton (g, thumb, p, sc, false,
                        state.pressedZone == HitZone::plScrollbar,
                        state.hoveredZone == HitZone::plScrollbar, true);
    }

    // 5) Track rows (native CJK-safe live-typeface font — razor-sharp at any zoom!)
    {
        juce::Graphics::ScopedSaveState clip (g);
        g.reduceClipRegion (listInner);
        const bool nonEn = ! y2k::i18n::isSourceLanguage();
        const auto rowFont     = makeLocalizedBodyFont (9.2f, sc, false);
        const auto rowBoldFont = nonEn ? rowFont : makeLocalizedBodyFont (9.2f, sc, true);
        g.setFont (rowFont);

        if (count == 0)
        {
            g.setColour (p.listInk.withAlpha (0.68f));
            const auto hint = y2k::tr ("Drop MP3 / FLAC / WAV / .wsz here\nClick EJECT or ADD to load tracks");
            juce::StringArray hintLines;
            hintLines.addLines (hint);
            hintLines.removeEmptyStrings();

            const auto box = listInner.reduced (6, 4);
            const int numLines = juce::jmax (1, hintLines.size());
            const int lineH = juce::jmax ((int) std::ceil (rowFont.getHeight() * 1.25f),
                                          juce::jmin (box.getHeight() / numLines, (int) std::round (15.0f * sc)));
            const int totalH = lineH * numLines;
            int y = box.getY() + juce::jmax (0, (box.getHeight() - totalH) / 2);

            for (const auto& line : hintLines)
            {
                // Shrink font slightly ONLY if a single line is wider than box, never horizontally squashing CJK!
                auto lf = rowFont;
                const float lw = juce::GlyphArrangement::getStringWidth (lf, line);
                if (lw > (float) box.getWidth() && lw > 1.0f)
                {
                    const float ratio = (float) box.getWidth() / lw;
                    lf = lf.withHeight (juce::jmax (nonEn ? 10.0f : 7.5f, lf.getHeight() * ratio));
                }
                g.setFont (lf);
                g.drawText (line, box.getX(), y, box.getWidth(), lineH, juce::Justification::centred, true);
                y += lineH;
            }
        }
        else
        {
            const int curIdx = state.currentTrackIndex;
            const auto durWRef = (int) std::ceil (juce::GlyphArrangement::getStringWidth (rowFont, "99:59")) + 8;
            for (int r = 0; r < visibleRows; ++r)
            {
                const int idx = scrollRow + r;
                if (idx >= count)
                    break;
                const auto& tr = (*state.tracks)[(size_t) idx];

                const juce::Rectangle<int> rowRect (listInner.getX(),
                                                    listInner.getY() + r * rowH,
                                                    listInner.getWidth(),
                                                    rowH);
                const bool isSys = tr.isSystemFollow();
                const bool isSel = (idx == state.selectedTrackIndex);
                const bool isCur = (idx == curIdx) || (isSys && state.followSystemActive);

                if (isSel)
                {
                    g.setColour (p.listSelBg);
                    if (isLiquidDeck (p))
                        PinkXP::Liquid::drawSurface (g, rowRect.toFloat(), PinkXP::Liquid::Surface::key,
                                                     p.listSelBg, p.accent2, rowRect.getHeight() * .38f);
                    else if (! p.paper() && (p.style == PinkXP::FrameStyle::modernStudio || p.style == PinkXP::FrameStyle::frostedGlass))
                        g.fillRoundedRectangle (rowRect.toFloat().reduced (1.0f, 0.5f), 2.5f);
                    else
                        g.fillRect (rowRect);
                }

                g.setColour (isSel ? p.listSelInk : (isCur ? p.listCurInk : (isSys ? PinkXP::sel : p.listInk)));
                g.setFont ((! nonEn && (isCur || isSys)) ? rowBoldFont : rowFont);

                const juce::String durStr = isSys
                                                ? y2k::tr ("[SYS]").trimCharactersAtStart ("[").trimCharactersAtEnd ("]")
                                                : (tr.isStream()
                                                       ? juce::String ("LIVE")
                                                       : ((tr.durationSec > 0.0) ? formatDurationMinSec (tr.durationSec) : juce::String()));
                const int durW = durStr.isNotEmpty() ? durWRef : 0;

                const juce::String label = isSys
                    ? (state.systemFollowRowLabel.isNotEmpty()
                           ? state.systemFollowRowLabel
                           : y2k::tr ("[SYS] Follow System Playing"))
                    : (juce::String (idx + 1) + ". " + tr.displayTitle);
                g.drawText (label, rowRect.getX() + 4, rowRect.getY(),
                            juce::jmax (1, rowRect.getWidth() - durW - 8), rowRect.getHeight(),
                            juce::Justification::centredLeft, true);

                if (durW > 0)
                {
                    g.drawText (durStr, rowRect.getRight() - durW - 2, rowRect.getY(),
                                durW, rowRect.getHeight(),
                                juce::Justification::centredRight, false);
                }
            }
        }
    }

    // 6) Classic Winamp 2.x Bottom Bar:
    //    Left-anchored: ADD / REM / SEL / MSC
    //    Center spacer (when W > 275): subtle skin-native decorative rail
    //    Right-anchored: Total-Time LCD + 6 Mini Transport + Mini Time + LST + Corner Grip
    auto drawPlActionBtn = [&] (float lx, float lw, const char* txt, HitZone z)
    {
        const auto br   = rm.rect (lx, (float) (midBottom + 8), lw, 22.0f);
        const bool down = (state.pressedZone == z);
        const bool hov  = (state.hoveredZone == z);
        drawDeckButton (g, br, p, sc, false, down, hov, false);
        g.setColour (down ? p.iconActive : p.btnInk);
        g.setFont (makeCompactFont (7.2f, sc, true));
        g.drawText (txt, down ? br.translated (1, 1) : br, juce::Justification::centred, false);
    };

    // Left-anchored action buttons
    drawPlActionBtn (10.0f, 27.0f, "ADD", HitZone::plAdd);
    drawPlActionBtn (39.0f, 27.0f, "REM", HitZone::plRem);
    drawPlActionBtn (68.0f, 27.0f, "SEL", HitZone::plSel);
    drawPlActionBtn (97.0f, 27.0f, "MSC", HitZone::plMisc);

    // Center decorative hardware fill when playlist is widened (W > 275)
    if (W > kPlWidth + 10)
    {
        const auto midSpace = rm.rect (128.0f, (float) (midBottom + 10),
                                       (float) (W - kPlWidth - 6), 18.0f);
        if (midSpace.getWidth() >= 10)
        {
            if (p.millennium)
            {
                drawDeckWell (g, midSpace, p.bodyDark, p, sc, false, 1);
                PinkXP::Millennium::drawGrip (g, midSpace.reduced (3, 2), p.bodyDark, false, false);
            }
            else if (p.style == PinkXP::FrameStyle::pixelBevel)
            {
                drawHardBevel (g, midSpace, p.bodyDark, p.bevelHi, p.bevelLo, 1, true);
                g.setColour (p.bodyInk.withAlpha (0.18f));
                for (int r = 0; r < 3; ++r)
                    g.fillRect (midSpace.getX() + 4, midSpace.getCentreY() - 3 + r * 3,
                                juce::jmax (1, midSpace.getWidth() - 8), 1);
            }
            else if (p.style == PinkXP::FrameStyle::machinedChrome)
            {
                drawDeckWell (g, midSpace, p.bodyDark, p, sc, false, 1);
                g.setColour (juce::Colours::white.withAlpha (p.isDark ? 0.14f : 0.36f));
                g.fillRect (midSpace.getX() + 4, midSpace.getCentreY(), juce::jmax (1, midSpace.getWidth() - 8), 1);
            }
            else if (p.style == PinkXP::FrameStyle::neonTube || p.style == PinkXP::FrameStyle::crtPhosphor)
            {
                g.setColour (p.accent.withAlpha (0.28f));
                g.fillRect (midSpace.getX() + 2, midSpace.getCentreY(), juce::jmax (1, midSpace.getWidth() - 4), 1);
            }
            else
            {
                g.setColour (PinkXP::skinHairlineOn (p.body, 0.14f));
                g.fillRect (midSpace.getX() + 3, midSpace.getCentreY(), juce::jmax (1, midSpace.getWidth() - 6), 1);
            }
        }
    }

    // Right-anchored LST button
    drawPlActionBtn (rx + 226.0f, 30.0f, "LST", HitZone::plListMenu);

    // Upper-right total playlist time / count LCD (rx + 130, midBottom + 7, 92x13)
    {
        const auto totRect = rm.rect (rx + 130.0f, (float) (midBottom + 7), 92.0f, 13.0f);
        drawDeckWell (g, totRect, p.lcdBg, p, sc, true, 1);

        double totalDur = 0.0;
        if (state.tracks != nullptr)
        {
            for (const auto& t : *state.tracks)
                if (t.durationSec > 0.0)
                    totalDur += t.durationSec;
        }

        juce::String summary;
        const bool isActiveStream = (state.currentTrack != nullptr && state.currentTrack->isStream());
        if (count == 0)
            summary = "0:00 / 0:00";
        else if (isActiveStream)
        {
            if (state.radioStatus == RadioStreamStatus::connecting)
                summary = "CONNECTING...";
            else if (state.radioStatus == RadioStreamStatus::buffering)
            {
                const int pct = juce::jlimit (0, 99, (int) std::lround (state.radioBufferProgress01 * 100.0f));
                if (state.radioDownloadSpeedKBps >= 0.05f)
                    summary = "BUF " + juce::String (pct) + "% " + juce::String (state.radioDownloadSpeedKBps, 1) + "K/s";
                else
                    summary = "BUFFERING " + juce::String (pct) + "%";
            }
            else if (state.radioStatus == RadioStreamStatus::error)
                summary = "STREAM ERR";
            else if (state.radioDownloadSpeedKBps >= 0.05f || state.radioBufferedSec > 0.05f)
                summary = juce::String (state.radioDownloadSpeedKBps, 1) + "KB/s  "
                        + juce::String (state.radioBufferedSec, 1) + "s";
            else
                summary = juce::String (count) + " STN  LIVE";

            // Subtle bottom cache fill meter inside the playlist LCD for live radio
            const float fillFrac = juce::jlimit (0.0f, 1.0f, state.radioBufferProgress01);
            if (fillFrac > 0.01f)
            {
                const auto inner = totRect.reduced (2, 1);
                const int barH   = juce::jmax (1, (int) std::lround (1.5f * sc));
                const int barW   = (int) std::lround (fillFrac * (float) inner.getWidth());
                if (barW > 0)
                {
                    g.setColour ((state.radioStatus == RadioStreamStatus::buffering ? p.lcdHot : p.lcdPrimary).withAlpha (0.45f));
                    g.fillRect (inner.getX(), inner.getBottom() - barH, barW, barH);
                }
            }
        }
        else if (totalDur > 0.0)
            summary = juce::String (count) + " TRK  " + formatDurationMinSec (totalDur);
        else
            summary = juce::String (count) + (count == 1 ? " TRACK" : " TRACKS");

        g.setColour (p.lcdText);
        g.setFont (makeCompactFont (7.0f, sc, true));
        g.drawText (summary, totRect.reduced (2, 0), juce::Justification::centred, true);
    }

    // Lower-right 6 Authentic Mini Transport Buttons (|< > || [] >| ^_) + Mini Elapsed Time
    {
        static constexpr HitZone kMiniZones[6] = {
            HitZone::btnPrev, HitZone::btnPlay, HitZone::btnPause,
            HitZone::btnStop, HitZone::btnNext, HitZone::btnEject
        };

        for (int i = 0; i < 6; ++i)
        {
            const auto mb = rm.rect (rx + 130.0f + (float) i * 9.333f, (float) (midBottom + 23), 9.333f, 11.0f);
            const bool down   = (state.pressedZone == kMiniZones[i]);
            const bool hov    = (state.hoveredZone == kMiniZones[i]);
            const bool active = (kMiniZones[i] == HitZone::btnPlay  && state.playState == PlayState::playing)
                             || (kMiniZones[i] == HitZone::btnPause && state.playState == PlayState::paused);

            drawDeckButton (g, mb, p, sc, active, down, hov, false);
            drawTransportKey (g, mb, p, i, down, active, hov, true);
        }

        const auto mtRect = rm.rect (rx + 189.0f, (float) (midBottom + 23), 33.0f, 11.0f);
        drawDeckWell (g, mtRect, p.lcdBg, p, sc, true, 1);
        bool miniNeg = false;
        const auto miniTimeStr = formatDisplayTime (state, miniNeg);
        g.setColour (miniNeg ? p.lcdHot : p.lcdPrimary);
        g.setFont (makeCompactFont (6.8f, sc, true));
        g.drawText (miniTimeStr, mtRect, juce::Justification::centred, false);
    }

    // Bottom-right diagonal corner resize grip (clean skin-native ridges, ZERO hover wireframe box)
    {
        const auto grip = rm.rect ((float) (W - 14), (float) (H - 13), 12.0f, 11.0f);
        const bool hot  = (state.pressedZone == HitZone::plResizeGrip || state.hoveredZone == HitZone::plResizeGrip);
        const auto hiCol = hot ? p.accent
                               : ((p.style == PinkXP::FrameStyle::neonTube || p.style == PinkXP::FrameStyle::crtPhosphor)
                                      ? p.accent.withAlpha (0.72f)
                                      : p.bevelHi);
        const auto loCol = (p.style == PinkXP::FrameStyle::modernStudio)
                               ? PinkXP::skinHairlineOn (p.body, 0.28f)
                               : p.bevelLo;

        for (int i = 0; i < 3; ++i)
        {
            const float off = (float) (i * 3 + 2) * sc;
            g.setColour (hiCol);
            g.drawLine ((float) grip.getRight() - off, (float) grip.getBottom(),
                        (float) grip.getRight(), (float) grip.getBottom() - off, juce::jmax (1.0f, 0.9f * sc));
            if (p.style != PinkXP::FrameStyle::modernStudio)
            {
                g.setColour (loCol);
                g.drawLine ((float) grip.getRight() - off + 1.0f, (float) grip.getBottom(),
                            (float) grip.getRight(), (float) grip.getBottom() - off + 1.0f, 1.0f);
            }
        }
    }
    }

    slot.key   = plKey;
    slot.physW = physW;
    slot.physH = physH;
    blitCachedDeckImage (outerG, slot.img, outerDeckRect);
}

// ============================================================================
// Cover / ART Magnetic 4th Deck (116x116 normal & 116x14 shade)
//   - Zero-alloc 48x48 pixel Spinning Vinyl LUT + crisp 1:1 Pixel Cover
//   - Works natively across all 6 built-in skins AND auto-tints for .wsz skins
// ============================================================================
namespace
{
    struct CoverVinylLutCell
    {
        uint8_t region      = 0; // 0=bg, 1=rim, 2=groove, 3=label, 4=spindle
        uint8_t grooveShade = 0;
        float   nx          = 0.0f;
        float   ny          = 0.0f;
    };

    inline constexpr int kVinylGridN = 48;

    const std::array<CoverVinylLutCell, kVinylGridN * kVinylGridN>& getCoverVinylLut() noexcept
    {
        static const auto lut = []()
        {
            std::array<CoverVinylLutCell, kVinylGridN * kVinylGridN> table {};
            const float c = ((float) kVinylGridN - 1.0f) * 0.5f;
            const float invR = 1.0f / (c - 1.0f);
            for (int y = 0; y < kVinylGridN; ++y)
            {
                for (int x = 0; x < kVinylGridN; ++x)
                {
                    const float dx = ((float) x - c) * invR;
                    const float dy = ((float) y - c) * invR;
                    const float r  = std::sqrt (dx * dx + dy * dy);
                    auto& cell = table[(size_t) (y * kVinylGridN + x)];
                    cell.nx = dx;
                    cell.ny = dy;
                    if (r > 0.99f)
                    {
                        cell.region = 0;
                    }
                    else if (r > 0.91f)
                    {
                        cell.region = 1;
                    }
                    else if (r > 0.42f)
                    {
                        cell.region = 2;
                        const int ring = (int) std::floor (r * 24.0f);
                        const float sheen = (dx * dy < -0.02f) ? 1.0f : 0.0f;
                        cell.grooveShade = (uint8_t) ((ring & 1) ? (sheen > 0.5f ? 3 : 1)
                                                                 : (sheen > 0.5f ? 2 : 0));
                    }
                    else if (r > 0.11f)
                    {
                        cell.region = 3;
                    }
                    else
                    {
                        cell.region = 4;
                    }
                }
            }
            return table;
        }();
        return lut;
    }

    DeckPalette makeCoverDeckPalette (const RenderState& state) noexcept
    {
        auto p = makeDeckPalette (state);
        if (! state.coverUseWszTint)
            return p;

        // Auto-tint Cover deck from active .wsz pledit.txt palette with crisp pixelBevel frame
        const auto& pc = state.coverWszColors;
        p.style    = PinkXP::FrameStyle::pixelBevel;
        p.lcdBg    = pc.normalBg.withAlpha (1.0f);
        p.body     = pc.normalBg.interpolatedWith (pc.selectedBg, 0.24f).brighter (0.14f);
        p.isDark   = (p.body.getPerceivedBrightness() < 0.48f);
        p.bodyDark = p.body.darker (0.28f);
        p.accent   = pc.selectedBg.getPerceivedBrightness() > 0.25f ? pc.selectedBg : pc.normal;
        p.titleBg  = pc.selectedBg.withAlpha (1.0f);
        p.titleInk = PinkXP::readableInkOn (p.titleBg);
        p.bodyInk  = PinkXP::readableInkOn (p.body);
        p.btnBg    = p.body.brighter (0.16f);
        p.btnHover = p.btnBg.interpolatedWith (p.accent, 0.25f);
        p.btnDown  = p.body.darker (0.20f);
        p.btnInk   = PinkXP::readableInkOn (p.btnBg);
        p.bevelHi  = p.body.brighter (0.45f);
        p.bevelLo  = p.body.darker (0.65f);
        p.bevelShdw = p.body.darker (0.45f);
        p.lcdPrimary = liftOnDarkLcd (pc.normal, p.lcdBg);
        p.lcdText    = liftOnDarkLcd (pc.current, p.lcdBg);
        p.lcdHot     = liftOnDarkLcd (p.accent, p.lcdBg);
        p.lcdGrid    = p.lcdBg.brighter (0.14f);
        return p;
    }

    void drawCoverFallbackEmblem (juce::Graphics& g,
                                  juce::Rectangle<int> area,
                                  const DeckPalette& p,
                                  float sc)
    {
        if (area.isEmpty())
            return;

        g.setColour (p.lcdBg);
        g.fillRect (area);

        // Subtle pixel dot matrix background
        const int step = juce::jmax (4, (int) std::round (4.0f * sc));
        g.setColour (p.lcdGrid.withAlpha (0.85f));
        for (int y = area.getY() + 2; y < area.getBottom() - 2; y += step)
            for (int x = area.getX() + 2; x < area.getRight() - 2; x += step)
                g.fillRect (x, y, 1, 1);

        // Retro pixel cassette / disc icon centered inside well
        const int s = juce::jmin (area.getWidth(), area.getHeight());
        const int cw = juce::jmax (16, (s * 7) / 10);
        const int ch = juce::jmax (12, (s * 5) / 10);
        const juce::Rectangle<int> cass (area.getCentreX() - cw / 2, area.getCentreY() - ch / 2, cw, ch);

        g.setColour (p.bodyDark);
        g.fillRect (cass);
        g.setColour (p.lcdPrimary);
        g.drawRect (cass, juce::jmax (1, (int) std::round (sc)));

        // Label stripe & twin pixel reels
        const int labelH = juce::jmax (4, ch / 3);
        g.setColour (p.accent.withAlpha (0.85f));
        g.fillRect (cass.getX() + 3, cass.getY() + 3, juce::jmax (4, cw - 6), labelH);

        const int reelSz = juce::jmax (4, ch / 4);
        const int reelY  = cass.getY() + labelH + juce::jmax (4, (ch - labelH - reelSz) / 2);
        const int r1x    = cass.getX() + cw / 4 - reelSz / 2;
        const int r2x    = cass.getRight() - cw / 4 - reelSz / 2;
        g.setColour (p.lcdBg);
        g.fillRect (r1x, reelY, reelSz, reelSz);
        g.fillRect (r2x, reelY, reelSz, reelSz);
        g.setColour (p.lcdText);
        g.drawRect (r1x, reelY, reelSz, reelSz, 1);
        g.drawRect (r2x, reelY, reelSz, reelSz, 1);
    }

    void drawCoverPixelVinyl (juce::Graphics& g,
                              juce::Rectangle<int> area,
                              const RenderState& state,
                              const DeckPalette& p,
                              float sc)
    {
        if (area.isEmpty())
            return;

        g.setColour (p.lcdBg);
        g.fillRect (area);

        // Reusable thread-local 48x48 SoftwareImageType buffer (zero per-frame heap allocation)
        thread_local juce::Image vinylBuf;
        if (! vinylBuf.isValid() || vinylBuf.getWidth() != kVinylGridN || vinylBuf.getHeight() != kVinylGridN)
            vinylBuf = juce::Image (juce::Image::ARGB, kVinylGridN, kVinylGridN, true, juce::SoftwareImageType());

        const auto& lut = getCoverVinylLut();
        const float ca = std::cos (-state.coverVinylAngleRad);
        const float sa = std::sin (-state.coverVinylAngleRad);

        const bool hasArt = state.coverArtwork.isValid()
                         && state.coverArtwork.getWidth() > 0
                         && state.coverArtwork.getHeight() > 0;
        const int artW = hasArt ? state.coverArtwork.getWidth()  : 0;
        const int artH = hasArt ? state.coverArtwork.getHeight() : 0;
        const int artSq = juce::jmin (artW, artH);
        const int artOx = (artW - artSq) / 2;
        const int artOy = (artH - artSq) / 2;

        const juce::Colour bgCol    = p.lcdBg;
        const juce::Colour rimCol   = p.bevelHi.interpolatedWith (p.lcdPrimary, 0.25f);
        const juce::Colour gCols[4] = {
            juce::Colour (0xFF101118),
            juce::Colour (0xFF1A1C26),
            juce::Colour (0xFF282B3A),
            juce::Colour (0xFF3A3E52)
        };
        const juce::Colour defLabel = p.accent;
        const juce::Colour spindle  = p.lcdText;

        {
            const juce::PixelARGB bgPx      = bgCol.getPixelARGB();
            const juce::PixelARGB rimPx     = rimCol.getPixelARGB();
            const juce::PixelARGB gPx[4]    = {
                gCols[0].getPixelARGB(),
                gCols[1].getPixelARGB(),
                gCols[2].getPixelARGB(),
                gCols[3].getPixelARGB()
            };
            const juce::PixelARGB primaryPx = p.lcdPrimary.getPixelARGB();
            const juce::PixelARGB defLblPx  = defLabel.getPixelARGB();
            const juce::PixelARGB spindlePx = spindle.getPixelARGB();

            juce::Image::BitmapData dst (vinylBuf, juce::Image::BitmapData::writeOnly);
            const bool fastDst = (dst.pixelFormat == juce::Image::ARGB && dst.pixelStride == 4);

            if (hasArt)
            {
                juce::Image::BitmapData src (state.coverArtwork, juce::Image::BitmapData::readOnly);
                const bool fastSrc = (src.pixelFormat == juce::Image::ARGB && src.pixelStride == 4);
                const int maxArtCoord = juce::jmax (0, artSq - 1);

                for (int y = 0; y < kVinylGridN; ++y)
                {
                    auto* dstRow = fastDst ? reinterpret_cast<juce::PixelARGB*> (dst.getLinePointer (y)) : nullptr;
                    for (int x = 0; x < kVinylGridN; ++x)
                    {
                        const auto& cell = lut[(size_t) (y * kVinylGridN + x)];
                        if (fastDst)
                        {
                            juce::PixelARGB outPx = bgPx;
                            if (cell.region == 1)
                            {
                                outPx = rimPx;
                            }
                            else if (cell.region == 2)
                            {
                                outPx = gPx[cell.grooveShade & 3u];
                            }
                            else if (cell.region == 3)
                            {
                                const float rx = cell.nx * ca - cell.ny * sa;
                                const float ry = cell.nx * sa + cell.ny * ca;
                                const float u  = juce::jlimit (0.0f, 0.999f, rx * (1.0f / 0.84f) + 0.5f);
                                const float v  = juce::jlimit (0.0f, 0.999f, ry * (1.0f / 0.84f) + 0.5f);
                                const int sx   = artOx + juce::jlimit (0, maxArtCoord, (int) (u * (float) artSq));
                                const int sy   = artOy + juce::jlimit (0, maxArtCoord, (int) (v * (float) artSq));
                                if (fastSrc)
                                {
                                    const auto sp = reinterpret_cast<const juce::PixelARGB*> (src.getLinePointer (sy))[sx];
                                    if (sp.getAlpha() == 255)
                                    {
                                        outPx = sp;
                                    }
                                    else
                                    {
                                        outPx = sp;
                                        outPx.unpremultiply();
                                        outPx.setAlpha ((uint8_t) 255);
                                    }
                                }
                                else
                                {
                                    outPx = src.getPixelColour (sx, sy).withAlpha (1.0f).getPixelARGB();
                                }
                            }
                            else if (cell.region == 4)
                            {
                                outPx = spindlePx;
                            }
                            dstRow[x] = outPx;
                        }
                        else
                        {
                            juce::Colour outCol = bgCol;
                            if (cell.region == 1)
                                outCol = rimCol;
                            else if (cell.region == 2)
                                outCol = gCols[cell.grooveShade & 3u];
                            else if (cell.region == 3)
                            {
                                const float rx = cell.nx * ca - cell.ny * sa;
                                const float ry = cell.nx * sa + cell.ny * ca;
                                const float u  = juce::jlimit (0.0f, 0.999f, rx * (1.0f / 0.84f) + 0.5f);
                                const float v  = juce::jlimit (0.0f, 0.999f, ry * (1.0f / 0.84f) + 0.5f);
                                const int sx   = artOx + juce::jlimit (0, maxArtCoord, (int) (u * (float) artSq));
                                const int sy   = artOy + juce::jlimit (0, maxArtCoord, (int) (v * (float) artSq));
                                outCol = src.getPixelColour (sx, sy).withAlpha (1.0f);
                            }
                            else if (cell.region == 4)
                                outCol = spindle;

                            dst.setPixelColour (x, y, outCol);
                        }
                    }
                }
            }
            else
            {
                for (int y = 0; y < kVinylGridN; ++y)
                {
                    auto* dstRow = fastDst ? reinterpret_cast<juce::PixelARGB*> (dst.getLinePointer (y)) : nullptr;
                    for (int x = 0; x < kVinylGridN; ++x)
                    {
                        const auto& cell = lut[(size_t) (y * kVinylGridN + x)];
                        if (fastDst)
                        {
                            juce::PixelARGB outPx = bgPx;
                            if (cell.region == 1)
                                outPx = rimPx;
                            else if (cell.region == 2)
                                outPx = gPx[cell.grooveShade & 3u];
                            else if (cell.region == 3)
                            {
                                const float rx = cell.nx * ca - cell.ny * sa;
                                const float ry = cell.nx * sa + cell.ny * ca;
                                outPx = (rx > 0.0f && ry > 0.0f) ? primaryPx : defLblPx;
                            }
                            else if (cell.region == 4)
                                outPx = spindlePx;

                            dstRow[x] = outPx;
                        }
                        else
                        {
                            juce::Colour outCol = bgCol;
                            if (cell.region == 1)
                                outCol = rimCol;
                            else if (cell.region == 2)
                                outCol = gCols[cell.grooveShade & 3u];
                            else if (cell.region == 3)
                            {
                                const float rx = cell.nx * ca - cell.ny * sa;
                                const float ry = cell.nx * sa + cell.ny * ca;
                                outCol = (rx > 0.0f && ry > 0.0f) ? p.lcdPrimary : defLabel;
                            }
                            else if (cell.region == 4)
                                outCol = spindle;

                            dst.setPixelColour (x, y, outCol);
                        }
                    }
                }
            }
        }

        const int pad = juce::jmax (1, (int) std::round (2.0f * sc));
        const int sz  = juce::jmax (8, juce::jmin (area.getWidth(), area.getHeight()) - pad * 2);
        const juce::Rectangle<int> discRect (area.getCentreX() - sz / 2, area.getCentreY() - sz / 2, sz, sz);

        juce::Graphics::ScopedSaveState ss (g);
        g.setImageResamplingQuality (juce::Graphics::lowResamplingQuality);
        g.drawImage (vinylBuf,
                     discRect.getX(), discRect.getY(), discRect.getWidth(), discRect.getHeight(),
                     0, 0, kVinylGridN, kVinylGridN);

        // Minimal crisp pixel tonearm in top-right corner
        const float px1 = (float) area.getRight() - 4.0f * sc;
        const float py1 = (float) area.getY()     + 4.0f * sc;
        const float px2 = state.coverPlaying
                              ? ((float) discRect.getRight() - (float) sz * 0.22f)
                              : ((float) area.getRight() - 4.5f * sc);
        const float py2 = state.coverPlaying
                              ? ((float) discRect.getCentreY() + (float) sz * 0.14f)
                              : ((float) discRect.getCentreY() + (float) sz * 0.08f);
        g.setColour (p.bevelHi);
        g.drawLine (px1, py1, px2, py2, juce::jmax (1.5f, 1.4f * sc));
        const int headSz = juce::jmax (3, (int) std::round (3.0f * sc));
        g.setColour (p.accent);
        g.fillRect ((int) std::lround (px1) - headSz / 2, (int) std::lround (py1) - headSz / 2, headSz, headSz);
        g.setColour (p.lcdText);
        g.fillRect ((int) std::lround (px2) - 1, (int) std::lround (py2) - 1, juce::jmax (2, headSz - 1), juce::jmax (2, headSz - 1));
    }
} // namespace

void WinampVectorRenderer::paintCoverDeck (juce::Graphics& g,
                                           const RenderState& state,
                                           float ox, float oy,
                                           bool shaded)
{
    const float sc = juce::jmax (0.25f, state.scale);
    const RectMapper rm { ox, oy, sc };
    const auto p = makeCoverDeckPalette (state);
    const int bw = juce::jlimit (1, 2, (int) std::lround (sc));

    if (shaded)
    {
        const auto barRect = rm.rect (0.0f, 0.0f, (float) kCoverWidth, (float) kShadeHeight);
        const auto tbRect  = barRect.reduced (kOuterFramePx);
        drawDeckChassis (g, barRect, p, sc, barRect.getHeight());
        drawDeckTitleBar (g, tbRect, p, sc, false);

        const juce::String heading = state.coverSourceBadge.isNotEmpty()
                                         ? state.coverSourceBadge.substring (0, 6)
                                         : juce::String ("ART");
        const auto hd = rm.rect (4.0f, 0.0f, 58.0f, 14.0f);
        drawTitleHeadingText (g, heading,
                              { hd.getX(), tbRect.getY() + 1, hd.getWidth(), juce::jmax (6, tbRect.getHeight() - 2) },
                              p, 7.2f, sc, juce::Justification::centredLeft);

        const auto modeRc = clampVerticallyToTitleBar (rm.rect (66.0f, 2.0f, 26.0f, 10.0f), tbRect);
        const char* modeLbl = (state.coverArtMode == CoverArtMode::spinningVinyl) ? "LP" : "PX";
        drawLedToggleButton (g, modeRc, modeLbl, state.coverArtMode == CoverArtMode::spinningVinyl,
                             state.pressedZone == HitZone::coverModeToggle,
                             state.hoveredZone == HitZone::coverModeToggle, p, sc, 6.0f);

        drawTitleMiniButton (g, makeTitleMiniBtnRect (rm, tbRect, 95.0f,  9.0f), '=',
                             state.pressedZone == HitZone::coverShade,
                             state.hoveredZone == HitZone::coverShade, true, p, sc);
        drawTitleMiniButton (g, makeTitleMiniBtnRect (rm, tbRect, 105.0f, 9.0f), 'X',
                             state.pressedZone == HitZone::coverClose,
                             state.hoveredZone == HitZone::coverClose, false, p, sc);
        return;
    }

    const auto outerDeckRect = rm.rect (0.0f, 0.0f, (float) kCoverWidth, (float) kCoverHeight);
    const float dpi = resolvePhysicalDpiScale (g);
    const int physW = juce::jmax (1, (int) std::ceil ((float) outerDeckRect.getWidth()  * dpi));
    const int physH = juce::jmax (1, (int) std::ceil ((float) outerDeckRect.getHeight() * dpi));

    juce::String caption = state.coverTitle;
    if (caption.isEmpty())
        caption = state.coverArtist;
    if (caption.isEmpty())
        caption = y2k::tr ("No Track");

    uint64_t coverKey = hashCommonDeckKey (sc, dpi, p, false);
    coverKey = hashMix64 (coverKey, hashFloatBits (ox));
    coverKey = hashMix64 (coverKey, hashFloatBits (oy));
    coverKey = hashMix64 (coverKey, (uint64_t) outerDeckRect.getWidth() | ((uint64_t) outerDeckRect.getHeight() << 16));
    coverKey = hashMix64 (coverKey, (uint64_t) state.coverArtMode
                                  | ((uint64_t) (state.coverPlaying    ? 1u : 0u) << 4)
                                  | ((uint64_t) (state.coverUseWszTint ? 1u : 0u) << 5));
    if (state.coverUseWszTint)
    {
        const auto& pc = state.coverWszColors;
        coverKey = hashMix64 (coverKey, (uint64_t) pc.normal.getARGB()   | ((uint64_t) pc.current.getARGB()    << 32));
        coverKey = hashMix64 (coverKey, (uint64_t) pc.normalBg.getARGB() | ((uint64_t) pc.selectedBg.getARGB() << 32));
    }
    coverKey = hashMix64 (coverKey, (uint64_t) zoneForCoverCache (state.pressedZone)
                                  | ((uint64_t) zoneForCoverCache (state.hoveredZone) << 16));
    coverKey = hashMix64 (coverKey, (uint64_t) (uintptr_t) state.coverArtwork.getPixelData().get());
    coverKey = hashMix64 (coverKey, (uint64_t) (uint32_t) state.coverArtwork.getWidth()
                                  | ((uint64_t) (uint32_t) state.coverArtwork.getHeight() << 32));
    if (state.coverArtMode == CoverArtMode::spinningVinyl)
        coverKey = hashMix64 (coverKey, hashFloatBits (state.coverVinylAngleRad));
    coverKey = hashMix64 (coverKey, (uint64_t) state.coverSourceBadge.hashCode64());
    coverKey = hashMix64 (coverKey, (uint64_t) caption.hashCode64());
    coverKey = hashMix64 (coverKey, (uint64_t) y2k::i18n::getCurrentLanguageCode().hashCode64());

    thread_local VectorDeckCacheSlot coverCache[2] {};
    thread_local int coverNextSlot = 0;
    for (const auto& slot : coverCache)
    {
        if (slot.key == coverKey && slot.physW == physW && slot.physH == physH && slot.img.isValid())
        {
            blitCachedDeckImage (g, slot.img, outerDeckRect);
            return;
        }
    }

    auto& slot = coverCache[coverNextSlot++ & 1];
    if (! slot.img.isValid() || slot.physW != physW || slot.physH != physH)
        slot.img = juce::Image (juce::Image::ARGB, physW, physH, true, juce::SoftwareImageType());
    else
        slot.img.clear ({ 0, 0, physW, physH });

    {
        juce::Graphics cg (slot.img);
        cg.addTransform (juce::AffineTransform::translation ((float) -outerDeckRect.getX(),
                                                             (float) -outerDeckRect.getY())
                             .scaled ((float) physW / (float) juce::jmax (1, outerDeckRect.getWidth()),
                                      (float) physH / (float) juce::jmax (1, outerDeckRect.getHeight())));

        const auto deckRect = outerDeckRect;
        const auto tbSpan   = rm.rect (0.0f, 0.0f, (float) kCoverWidth, 14.0f);
        const auto tbRect   = makeInsetTitleBarRect (deckRect, tbSpan.getBottom());

        // 1) Outer 2px hard chassis
        drawDeckChassis (cg, deckRect, p, sc, tbRect.getBottom() - deckRect.getY());

        // 2) Titlebar: "ART" + PX/LP mode toggle + shade (=) + close (X)
        {
            const auto rs = rm.rect (34.0f, 0.0f, 30.0f, 14.0f);
            const int stripeY = tbRect.getY() + juce::jmax (1, tbRect.getHeight() / 6);
            const int stripeH = juce::jmax (4, tbRect.getHeight() - juce::jmax (1, tbRect.getHeight() / 6) * 2);
            drawDeckTitleBar (cg, tbRect, p, sc, true, {}, { rs.getX(), stripeY, rs.getWidth(), stripeH });

            const auto hd = rm.rect (5.0f, 0.0f, 28.0f, 14.0f);
            drawTitleHeadingText (cg, "ART",
                                  { hd.getX(), tbRect.getY() + 1, hd.getWidth(), juce::jmax (6, tbRect.getHeight() - 2) },
                                  p, 7.6f, sc, juce::Justification::centredLeft);
        }

        {
            const auto modeRc = clampVerticallyToTitleBar (rm.rect (66.0f, 2.0f, 26.0f, 10.0f), tbRect);
            const char* modeLbl = (state.coverArtMode == CoverArtMode::spinningVinyl) ? "LP" : "PX";
            drawLedToggleButton (cg, modeRc, modeLbl, state.coverArtMode == CoverArtMode::spinningVinyl,
                                 state.pressedZone == HitZone::coverModeToggle,
                                 state.hoveredZone == HitZone::coverModeToggle, p, sc, 6.0f);
        }

        drawTitleMiniButton (cg, makeTitleMiniBtnRect (rm, tbRect, 95.0f,  9.0f), '=',
                             state.pressedZone == HitZone::coverShade,
                             state.hoveredZone == HitZone::coverShade, false, p, sc);
        drawTitleMiniButton (cg, makeTitleMiniBtnRect (rm, tbRect, 105.0f, 9.0f), 'X',
                             state.pressedZone == HitZone::coverClose,
                             state.hoveredZone == HitZone::coverClose, false, p, sc);

        // 3) Square 1:1 Cover Well (20, 17, 76x76)
        {
            const auto wellRc = rm.rect (20.0f, 17.0f, 76.0f, 76.0f);
            drawDeckWell (cg, wellRc, p.lcdBg, p, sc, true, bw);
            const auto inner = wellRc.reduced (juce::jmax (1, bw));

            if (! inner.isEmpty())
            {
                if (state.coverArtMode == CoverArtMode::spinningVinyl)
                {
                    drawCoverPixelVinyl (cg, inner, state, p, sc);
                }
                else if (state.coverArtwork.isValid()
                         && state.coverArtwork.getWidth() > 0
                         && state.coverArtwork.getHeight() > 0)
                {
                    const int aw = state.coverArtwork.getWidth();
                    const int ah = state.coverArtwork.getHeight();
                    const int sq = juce::jmin (aw, ah);
                    const int sx = (aw - sq) / 2;
                    const int sy = (ah - sq) / 2;
                    juce::Graphics::ScopedSaveState ss (cg);
                    cg.setImageResamplingQuality (juce::Graphics::lowResamplingQuality);
                    cg.drawImage (state.coverArtwork,
                                  inner.getX(), inner.getY(), inner.getWidth(), inner.getHeight(),
                                  sx, sy, sq, sq);
                }
                else
                {
                    drawCoverFallbackEmblem (cg, inner, p, sc);
                }

                if (state.hoveredZone == HitZone::coverArtArea)
                {
                    cg.setColour (p.accent.withAlpha (0.85f));
                    cg.drawRect (inner, juce::jmax (1, bw));
                }
            }
        }

        // 4) Bottom LCD Caption Strip (6, 96, 104x16): [SOURCE] badge + track/artist caption
        {
            const auto capWell = rm.rect (6.0f, 96.0f, 104.0f, 16.0f);
            drawDeckWell (cg, capWell, p.lcdBg, p, sc, true, 1);
            auto inner = capWell.reduced (juce::jmax (2, bw), 1);

            if (! inner.isEmpty())
            {
                if (state.coverSourceBadge.isNotEmpty())
                {
                    const auto badgeFont = makeCompactFont (6.0f, sc, true);
                    const auto badgeText = state.coverSourceBadge.toUpperCase();
                    const int badgeW = juce::jlimit (
                        juce::jmax (22, (int) std::round (24.0f * sc)),
                        juce::jmax (26, inner.getWidth() / 2),
                        (int) std::ceil (juce::GlyphArrangement::getStringWidth (badgeFont, badgeText))
                            + juce::jmax (4, (int) std::round (4.0f * sc)));
                    const auto badgeRc = inner.removeFromLeft (badgeW).reduced (0, 1);
                    cg.setColour (p.accent);
                    cg.fillRect (badgeRc);
                    cg.setColour (PinkXP::readableInkOn (p.accent));
                    cg.setFont (badgeFont);
                    cg.drawText (badgeText, badgeRc, juce::Justification::centred, false);
                    inner.removeFromLeft (juce::jmax (2, (int) std::round (2.5f * sc)));
                }

                cg.setColour (p.lcdText);
                cg.setFont (makeLocalizedBodyFont (7.6f, sc, true));
                cg.drawText (caption, inner, juce::Justification::centredLeft, true);
            }
        }
    }

    slot.key   = coverKey;
    slot.physW = physW;
    slot.physH = physH;
    blitCachedDeckImage (g, slot.img, outerDeckRect);
}

// ============================================================================
// Shared Logical Hit-Test & Geometry Helpers (1:1 with painted coordinates)
// ============================================================================
HitZone WinampVectorRenderer::hitTestMainLocal (juce::Point<float> pt, bool shaded) noexcept
{
    const float x = pt.x;
    const float y = pt.y;
    const float h = shaded ? (float) kShadeHeight : (float) kMainHeight;
    if (x < 0.0f || x >= (float) kMainWidth || y < 0.0f || y >= h)
        return HitZone::none;

    auto inRect = [x, y] (float rx, float ry, float rw, float rh) noexcept
    {
        return x >= rx && x < rx + rw && y >= ry && y < ry + rh;
    };

    if (shaded)
    {
        if (inRect (6.0f,   2.0f,  9.0f, 10.0f)) return HitZone::mainMenu;
        if (inRect (244.0f, 2.0f,  9.0f, 10.0f)) return HitZone::mainMin;
        if (inRect (254.0f, 2.0f,  9.0f, 10.0f)) return HitZone::mainShade;
        if (inRect (264.0f, 2.0f,  9.0f, 10.0f)) return HitZone::mainClose;

        if (inRect (127.0f, 2.0f, 38.0f, 10.0f)) return HitZone::mainTime;
        if (inRect (168.0f, 2.0f,  9.0f, 10.0f)) return HitZone::btnPrev;
        if (inRect (177.0f, 2.0f, 10.0f, 10.0f)) return HitZone::btnPlay;
        if (inRect (187.0f, 2.0f,  9.0f, 10.0f)) return HitZone::btnPause;
        if (inRect (196.0f, 2.0f, 10.0f, 10.0f)) return HitZone::btnStop;
        if (inRect (206.0f, 2.0f, 10.0f, 10.0f)) return HitZone::btnNext;
        if (inRect (216.0f, 2.0f, 10.0f, 10.0f)) return HitZone::btnEject;
        if (inRect (226.0f, 2.0f, 17.0f, 10.0f)) return HitZone::mainSeek;

        return HitZone::mainTitleBar;
    }

    // Normal Main (275x116)
    if (y < 14.0f)
    {
        if (inRect (6.0f,   2.0f,  9.0f, 11.0f)) return HitZone::mainMenu;
        if (inRect (216.0f, 2.0f, 26.0f, 11.0f)) return HitZone::mainArtToggle;
        if (inRect (244.0f, 2.0f,  9.0f, 11.0f)) return HitZone::mainMin;
        if (inRect (254.0f, 2.0f,  9.0f, 11.0f)) return HitZone::mainShade;
        if (inRect (264.0f, 2.0f,  9.0f, 11.0f)) return HitZone::mainClose;
        return HitZone::mainTitleBar;
    }

    // Clutterbar O A I D V
    if (inRect (10.0f, 22.0f, 8.0f, 9.0f))  return HitZone::clutterO;
    if (inRect (10.0f, 31.0f, 8.0f, 8.0f))  return HitZone::clutterA;
    if (inRect (10.0f, 39.0f, 8.0f, 8.0f))  return HitZone::clutterI;
    if (inRect (10.0f, 47.0f, 8.0f, 8.0f))  return HitZone::clutterD;
    if (inRect (10.0f, 55.0f, 8.0f, 10.0f)) return HitZone::clutterV;

    if (inRect (24.0f,  43.0f,  76.0f, 16.0f)) return HitZone::mainVis;
    if (inRect (36.0f,  24.0f,  66.0f, 16.0f)) return HitZone::mainTime;
    if (inRect (109.0f, 22.0f, 158.0f, 16.0f)) return HitZone::mainMarquee;

    if (inRect (107.0f, 57.0f, 68.0f, 13.0f)) return HitZone::mainVolume;
    if (inRect (177.0f, 57.0f, 38.0f, 13.0f)) return HitZone::mainBalance;
    if (inRect (219.0f, 58.0f, 23.0f, 12.0f)) return HitZone::mainEqToggle;
    if (inRect (242.0f, 58.0f, 23.0f, 12.0f)) return HitZone::mainPlToggle;

    if (inRect (16.0f,  72.0f, 248.0f, 10.0f)) return HitZone::mainSeek;

    if (inRect (16.0f,  88.0f, 23.0f, 18.0f)) return HitZone::btnPrev;
    if (inRect (39.0f,  88.0f, 23.0f, 18.0f)) return HitZone::btnPlay;
    if (inRect (62.0f,  88.0f, 23.0f, 18.0f)) return HitZone::btnPause;
    if (inRect (85.0f,  88.0f, 23.0f, 18.0f)) return HitZone::btnStop;
    if (inRect (108.0f, 88.0f, 22.0f, 18.0f)) return HitZone::btnNext;
    if (inRect (136.0f, 89.0f, 22.0f, 16.0f)) return HitZone::btnEject;

    if (inRect (164.0f, 89.0f, 47.0f, 15.0f)) return HitZone::btnShuffle;
    if (inRect (210.0f, 89.0f, 28.0f, 15.0f)) return HitZone::btnRepeat;
    if (inRect (249.0f, 87.0f, 21.0f, 21.0f)) return HitZone::btnSkinStore;

    return HitZone::none;
}

HitZone WinampVectorRenderer::hitTestEqLocal (juce::Point<float> pt, bool shaded) noexcept
{
    const float x = pt.x;
    const float y = pt.y;
    const float h = shaded ? (float) kShadeHeight : (float) kEqHeight;
    if (x < 0.0f || x >= (float) kEqWidth || y < 0.0f || y >= h)
        return HitZone::none;

    if (shaded)
    {
        if (x >= 254.0f && x < 263.0f && y >= 2.0f && y < 12.0f) return HitZone::eqShade;
        if (x >= 264.0f && x < 273.0f && y >= 2.0f && y < 12.0f) return HitZone::eqClose;
        if (x >= 61.0f  && x < 158.0f && y >= 2.0f && y < 12.0f) return HitZone::eqShadeVol;
        if (x >= 164.0f && x < 207.0f && y >= 2.0f && y < 12.0f) return HitZone::eqShadeBal;
        if (x >= 212.0f && x < 248.0f && y >= 2.0f && y < 12.0f) return HitZone::eqOn;
        return HitZone::eqTitleBar;
    }

    if (y < 14.0f)
    {
        if (x >= 254.0f && x < 263.0f && y >= 2.0f && y < 13.0f) return HitZone::eqShade;
        if (x >= 264.0f && x < 273.0f && y >= 2.0f && y < 13.0f) return HitZone::eqClose;
        return HitZone::eqTitleBar;
    }

    if (x >= 14.0f  && x < 39.0f  && y >= 18.0f && y < 30.0f) return HitZone::eqOn;
    if (x >= 39.0f  && x < 72.0f  && y >= 18.0f && y < 30.0f) return HitZone::eqAuto;
    if (x >= 217.0f && x < 261.0f && y >= 18.0f && y < 30.0f) return HitZone::eqPresets;
    if (x >= 20.0f  && x < 36.0f  && y >= 37.0f && y < 102.0f) return HitZone::eqPreamp;

    for (int i = 0; i < kEqBandCount; ++i)
    {
        const float bx = 78.0f + (float) (i * 18);
        if (x >= bx - 1.0f && x < bx + 15.0f && y >= 37.0f && y < 102.0f)
            return (HitZone) ((int) HitZone::eqBand0 + i);
    }

    return HitZone::none;
}

HitZone WinampVectorRenderer::hitTestPlaylistLocal (juce::Point<float> pt,
                                                    int logicalW, int logicalH,
                                                    bool shaded) noexcept
{
    const int W   = juce::jmax (kPlWidth, logicalW);
    const int H   = shaded ? kShadeHeight : juce::jmax (kPlMinHeight, logicalH);
    const float x = pt.x;
    const float y = pt.y;
    if (x < 0.0f || x >= (float) W || y < 0.0f || y >= (float) H)
        return HitZone::none;

    if (shaded)
    {
        if (x >= (float) (W - 11) && x < (float) (W - 2)  && y >= 2.0f && y < 12.0f) return HitZone::plClose;
        if (x >= (float) (W - 21) && x < (float) (W - 12) && y >= 2.0f && y < 12.0f) return HitZone::plShade;
        if (x >= (float) (W - 30) && x < (float) (W - 21) && y >= 2.0f && y < 12.0f) return HitZone::plResizeGrip;
        if (x >= (float) (W - 62) && x < (float) (W - 30) && y >= 2.0f && y < 12.0f) return HitZone::mainTime;
        return HitZone::plTitleBar;
    }

    // Titlebar (y = 0..20)
    if (y < (float) kPlTitleHeight)
    {
        if (x >= (float) (W - 11) && x < (float) (W - 2)  && y >= 2.0f && y < 16.0f) return HitZone::plClose;
        if (x >= (float) (W - 21) && x < (float) (W - 12) && y >= 2.0f && y < 16.0f) return HitZone::plShade;
        return HitZone::plTitleBar;
    }

    const float bottomY = (float) (H - kPlBottomHeight);
    if (y < bottomY)
    {
        if (x >= 10.0f && x < (float) (W - 20))
            return HitZone::plListArea;
        if (x >= (float) (W - 20) && x < (float) (W - 2))
            return HitZone::plScrollbar;
        return HitZone::none;
    }

    // Bottom bar (y >= bottomY)
    if (x >= (float) (W - 18) && y >= (float) (H - 18))
        return HitZone::plResizeGrip;

    // Left-anchored actions
    if (x >= 10.0f && x < 38.0f)  return HitZone::plAdd;
    if (x >= 39.0f && x < 67.0f)  return HitZone::plRem;
    if (x >= 68.0f && x < 96.0f)  return HitZone::plSel;
    if (x >= 97.0f && x < 126.0f) return HitZone::plMisc;

    // Right-anchored transport / time / LST
    const float rx = (float) (W - kPlWidth);
    if (y >= bottomY + 5.0f && y < bottomY + 21.0f && x >= rx + 130.0f && x < rx + 223.0f)
        return HitZone::mainTime;
    if (y >= bottomY + 21.0f && x >= rx + 130.0f && x < rx + 186.0f)
    {
        const int sub = juce::jlimit (0, 5, (int) ((x - (rx + 130.0f)) / 9.333f));
        switch (sub)
        {
            case 0: return HitZone::btnPrev;
            case 1: return HitZone::btnPlay;
            case 2: return HitZone::btnPause;
            case 3: return HitZone::btnStop;
            case 4: return HitZone::btnNext;
            case 5: return HitZone::btnEject;
            default: break;
        }
    }
    if (y >= bottomY + 21.0f && x >= rx + 189.0f && x < rx + 223.0f)
        return HitZone::mainTime;
    if (x >= rx + 224.0f && x < rx + 258.0f)
        return HitZone::plListMenu;

    return HitZone::none;
}

HitZone WinampVectorRenderer::hitTestCoverLocal (juce::Point<float> pt, bool shaded) noexcept
{
    const float x = pt.x;
    const float y = pt.y;
    const float h = shaded ? (float) kShadeHeight : (float) kCoverHeight;
    if (x < 0.0f || x >= (float) kCoverWidth || y < 0.0f || y >= h)
        return HitZone::none;

    if (y < 14.0f)
    {
        if (x >= 66.0f  && x < 92.0f  && y >= 2.0f && y < 13.0f) return HitZone::coverModeToggle;
        if (x >= 95.0f  && x < 104.0f && y >= 2.0f && y < 13.0f) return HitZone::coverShade;
        if (x >= 105.0f && x < 114.0f && y >= 2.0f && y < 13.0f) return HitZone::coverClose;
        return HitZone::coverTitleBar;
    }

    if (x >= 20.0f && x < 96.0f && y >= 17.0f && y < 93.0f)
        return HitZone::coverArtArea;

    return HitZone::none;
}

int WinampVectorRenderer::eqThumbYFromDb (float db) noexcept
{
    const float norm = juce::jlimit (0.0f, 1.0f, (db + 12.0f) / 24.0f);
    return 38 + (int) std::lround ((1.0f - norm) * 51.0f);
}

float WinampVectorRenderer::eqDbFromLocalY (float localY) noexcept
{
    const float norm = 1.0f - juce::jlimit (0.0f, 1.0f, (localY - 43.5f) / 51.0f);
    float db = norm * 24.0f - 12.0f;
    if (std::abs (db) < 0.6f)
        db = 0.0f;
    return juce::jlimit (-12.0f, 12.0f, db);
}

float WinampVectorRenderer::mainVolumeFromLocalX (float localX, bool eqShadeBar) noexcept
{
    if (eqShadeBar)
        return juce::jlimit (0.0f, 1.0f, (localX - 64.0f) / 91.0f);
    return juce::jlimit (0.0f, 1.0f, (localX - 114.0f) / 54.0f);
}

float WinampVectorRenderer::mainBalanceFromLocalX (float localX, bool eqShadeBar) noexcept
{
    float b = eqShadeBar
                  ? juce::jlimit (-1.0f, 1.0f, ((localX - 167.0f) / 37.0f) * 2.0f - 1.0f)
                  : juce::jlimit (-1.0f, 1.0f, ((localX - 184.0f) / 24.0f) * 2.0f - 1.0f);
    if (std::abs (b) < 0.08f)
        b = 0.0f;
    return b;
}

double WinampVectorRenderer::seekNormFromLocalX (float localX, bool mainShadeBar) noexcept
{
    if (mainShadeBar)
        return juce::jlimit (0.0, 1.0, ((double) localX - 228.0) / 14.0);
    return juce::jlimit (0.0, 1.0, ((double) localX - 30.5) / 219.0);
}

int WinampVectorRenderer::playlistVisibleRows (int logicalH, float scale) noexcept
{
    const float sc   = juce::jmax (0.25f, scale);
    const int H      = juce::jmax (kPlMinHeight, logicalH);
    const int listH  = juce::jmax (1, (int) std::lround ((float) (H - kPlTitleHeight - kPlBottomHeight) * sc) - 4);
    const int rowH   = juce::jmax (13, (int) std::round ((float) kPlRowHeight * sc));
    return juce::jmax (1, listH / rowH);
}

juce::Rectangle<float> WinampVectorRenderer::playlistActionButtonRect (HitZone zone,
                                                                       int logicalW,
                                                                       int logicalH) noexcept
{
    const int W       = juce::jmax (kPlWidth, logicalW);
    const int H       = juce::jmax (kPlMinHeight, logicalH);
    const float by    = (float) (H - kPlBottomHeight + 8);
    const float rx    = (float) (W - kPlWidth);

    switch (zone)
    {
        case HitZone::plAdd:      return { 10.0f,       by, 27.0f, 22.0f };
        case HitZone::plRem:      return { 39.0f,       by, 27.0f, 22.0f };
        case HitZone::plSel:      return { 68.0f,       by, 27.0f, 22.0f };
        case HitZone::plMisc:     return { 97.0f,       by, 27.0f, 22.0f };
        case HitZone::plListMenu: return { rx + 226.0f, by, 30.0f, 22.0f };
        default:                  return {};
    }
}

juce::Font WinampVectorRenderer::makeUiTextFont (float logicalPt, float scale, bool bold)
{
    const float targetPx = juce::jmax (6.8f, logicalPt * juce::jmax (0.25f, scale));
    if (! y2k::i18n::isSourceLanguage())
    {
        // Bind live gTypeface (ChillBitmap in PinkXP/CRT, NotoSansSC in Chrome/Modern/Glass/Neon)
        // directly via PinkXP::getAxisFont for all non-English languages (zh/ja/ko/ru/es/pt) —
        // bypasses stale <Sans-Serif> caches and avoids JUCE 8 .boldened() fallback regressions.
        auto f = PinkXP::getAxisFont (targetPx, juce::Font::plain);
        const float minLocalized = juce::jmin (14.0f, juce::jmax (11.0f, targetPx));
        if (f.getHeight() < minLocalized)
            f = f.withHeight (minLocalized);
        return f;
    }

    return PinkXP::getNoteFont (targetPx, bold ? juce::Font::bold : juce::Font::plain);
}

} // namespace y2k::winamp
