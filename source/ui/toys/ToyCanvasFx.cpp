#include "source/ui/LiquidGlass.h"
#include "source/ui/toys/ToyKit.h"
#include "source/ui/toys/ToySkinRig.h"

// ==========================================================
// ToyCanvasFx —— 画布"表情喷泉"（§8.1）
//   主题池选择 + 喷发参数 + 桌面纹理"人格"参数表。
//   全部通过 ToyDirector 挂到 Editor 叠加层（自由 actor）。
// ==========================================================

namespace
{
    // 桌面纹理人格参数（§8.1）——同一引擎，不同参数表。
    struct Personality
    {
        float gravity  = 1100.0f;
        float damping  = 0.15f;
        float vyBias   = 0.0f;   // 额外上抛（Float/Love）
        float swayX    = 0.0f;   // 横向摇摆强度
        float swayFreq = 0.0f;   // 摇摆频率
        float quantize = 0.0f;   // 位置量化步长（Glitch）
        float alphaFlicker = 0.0f; // 透明度闪烁强度（Twinkle）
        bool  fall      = true;  // 下落 or 上浮
    };

    Personality personalityFor (PinkXP::DesktopPattern pat)
    {
        using DP = PinkXP::DesktopPattern;
        Personality p;
        switch (pat)
        {
            case DP::pixelStars:  p.gravity = 500.0f;  p.alphaFlicker = 0.5f; break;
            case DP::scanGrid:    p.quantize = 2.0f; break;
            case DP::bubbles:     p.fall = false; p.vyBias = -180.0f; p.swayX = 60.0f; p.swayFreq = 1.8f; break;
            case DP::hearts:      p.fall = false; p.vyBias = -140.0f; break;
            case DP::diagStripes: p.gravity = 900.0f; p.damping = 0.6f; break;
            case DP::zigzag:      p.swayX = 40.0f; p.swayFreq = 9.0f; break;
            case DP::crossHatch:  p.gravity = 1500.0f; break;
            default: break;
        }
        return p;
    }

    struct EmojiPoolView
    {
        const EmojiId* data = nullptr;
        int             num  = 0;

        bool    isEmpty() const noexcept { return num <= 0; }
        int     size() const noexcept    { return num; }
        EmojiId operator[] (int i) const noexcept { return data[i]; }
    };

    // 主题 → 画布喷泉池（附录 A.2，零堆分配静态常量表）
    EmojiPoolView poolFor (PinkXP::ThemeId id) noexcept
    {
        if (const auto* set = millenniumToyObjects (PinkXP::getCurrentSkin()))
            return { set->data(), (int) set->size() };

        using T = PinkXP::ThemeId;
        static constexpr EmojiId kBlackPink[] = {
            EmojiId::Heart, EmojiId::SparklingHeart, EmojiId::Star,
            EmojiId::Butterfly, EmojiId::Bolt, EmojiId::Cherry,
            EmojiId::Vhs, EmojiId::Sparkles, EmojiId::Cd, EmojiId::BlackHeart
        };
        static constexpr EmojiId kBubblegum[] = {
            EmojiId::SparklingHeart, EmojiId::Strawberry, EmojiId::Ribbon,
            EmojiId::Lollipop, EmojiId::Candy, EmojiId::Blossom, EmojiId::Star
        };
        static constexpr EmojiId kStarlight[] = {
            EmojiId::Star, EmojiId::Moon, EmojiId::Earth, EmojiId::Sparkles,
            EmojiId::Dizzy, EmojiId::Comet, EmojiId::ShootingStar
        };
        static constexpr EmojiId kCyberLilac[] = {
            EmojiId::Alien, EmojiId::Bolt, EmojiId::Cd, EmojiId::CrystalBall,
            EmojiId::Headphone, EmojiId::Joystick, EmojiId::SpaceInvader
        };
        static constexpr EmojiId kTangerinePop[] = {
            EmojiId::Orange, EmojiId::Sun, EmojiId::IceCream,
            EmojiId::Sunglasses, EmojiId::Cocktail, EmojiId::Umbrella
        };
        static constexpr EmojiId kAquaPearl[] = {
            EmojiId::Shell, EmojiId::Drop, EmojiId::Fish, EmojiId::OceanWave,
            EmojiId::Dolphin, EmojiId::Crab
        };
        static constexpr EmojiId kMatchaSoda[] = {
            EmojiId::CupWithStraw, EmojiId::Leaf, EmojiId::GreenApple,
            EmojiId::Tea, EmojiId::Herb, EmojiId::Clover
        };
        static constexpr EmojiId kJungle[] = {
            EmojiId::Leaf, EmojiId::Frog, EmojiId::Butterfly,
            EmojiId::Mushroom, EmojiId::PalmTree, EmojiId::Lizard
        };
        static constexpr EmojiId kWinXP[] = {
            EmojiId::Floppy, EmojiId::Cd, EmojiId::Mouse, EmojiId::Hourglass,
            EmojiId::Folder, EmojiId::Desktop, EmojiId::Laptop
        };
        static constexpr EmojiId kCrimsonNoir[] = {
            EmojiId::Skull, EmojiId::Bat, EmojiId::Rose,
            EmojiId::WiltedRose, EmojiId::Spider, EmojiId::BlackHeart
        };
        static constexpr EmojiId kMonoGrey[] = {
            EmojiId::BlackSquare, EmojiId::WhiteSquare, EmojiId::ButtonSquare,
            EmojiId::FrameSquare, EmojiId::Plus, EmojiId::Check
        };
        static constexpr EmojiId kDefaultPool[] = {
            EmojiId::Heart, EmojiId::SparklingHeart, EmojiId::Star, EmojiId::GlowStar,
            EmojiId::Sparkles, EmojiId::Note, EmojiId::Notes, EmojiId::Sunglasses,
            EmojiId::HeartEyes, EmojiId::Dizzy, EmojiId::Fire, EmojiId::PartyPopper, EmojiId::Gem
        };

        auto makeView = [] (const auto& arr) noexcept -> EmojiPoolView
        {
            return { arr, (int) (sizeof (arr) / sizeof (arr[0])) };
        };

        switch (id)
        {
            case T::blackPink:    return makeView (kBlackPink);
            case T::bubblegum:    return makeView (kBubblegum);
            case T::starlight:    return makeView (kStarlight);
            case T::cyberLilac:   return makeView (kCyberLilac);
            case T::tangerinePop: return makeView (kTangerinePop);
            case T::aquaPearl:    return makeView (kAquaPearl);
            case T::matchaSoda:   return makeView (kMatchaSoda);
            case T::jungle:       return makeView (kJungle);
            case T::winXP:        return makeView (kWinXP);
            case T::crimsonNoir:  return makeView (kCrimsonNoir);
            case T::voidGrey:
            case T::paperGrey:    return makeView (kMonoGrey);
            default:              break;
        }
        return makeView (kDefaultPool);
    }
}

// Canvas feedback is deliberately separate from module readouts. It only
// observes a press that already passed isEmptyCanvasPoint and the Toybox gate.
ToyDirector::DesktopSelection::DesktopSelection()
{
    setInterceptsMouseClicks (false, false);
    setWantsKeyboardFocus (false);
    setAccessible (false);
}

void ToyDirector::stepDesktopSelection (float dt)
{
    if (! desktopSelection_) return;
    auto& s = *desktopSelection_;
    const auto canvas = editor.getLocalArea (&workspace, workspace.getCanvasArea());
    s.age += dt;
    if (! spraying_)
        s.released += dt;
    if (canvas.isEmpty() || s.released >= .30f || ! y2ktoy::isWindowsDesktopToy())
    {
        desktopSelection_.reset();
        return;
    }

    const auto p = canvas.getConstrainedPoint (sprayPos_.roundToInt());
    const auto delta = p - s.origin;
    const bool dragged = delta.getDistanceFromOrigin() >= PinkXP::ui (4);
    const float t = juce::jlimit (0.f, 1.f, (s.released - .07f) / .23f);
    const float close = t * t * (3.f - 2.f * t);
    const float grow = juce::jmin (1.f, .28f + 7.f * s.age);
    const auto size = [=] (int dist, int initial, int limit)
    {
        const int span = dragged ? juce::jlimit (PinkXP::ui (6), PinkXP::ui (limit), std::abs (dist))
                                 : juce::roundToInt (grow * PinkXP::ui (initial));
        return juce::jmax (2, juce::roundToInt ((1.f - close) * span));
    };
    const int w = size (delta.x, 38, 112), h = size (delta.y, 23, 68);
    const int x = dragged ? (delta.x >= 0 ? p.x - w : p.x) : p.x - w / 2;
    const int y = dragged ? (delta.y >= 0 ? p.y - h : p.y) : p.y - h / 2;
    const auto box = canvas.getIntersection ({ x, y, w, h });
    juce::Rectangle<int> hint;
    const int hw = PinkXP::ui (92), hh = PinkXP::ui (19), gap = PinkXP::ui (8);
    if ((dragged || s.age - s.released > .28f) && canvas.getWidth() >= hw + 4 && canvas.getHeight() >= hh + gap * 2)
    {
        const int top = box.getY() - gap - hh;
        const int hy = top >= canvas.getY() ? top : box.getBottom() + gap;
        hint = juce::Rectangle<int> (p.x + gap, hy, hw, hh).constrainedWithin (canvas.reduced (2));
        if (hint.intersects (box) || hint.expanded (gap / 2).contains (p))
            hint = {};
    }
    const float opacity = 1.f - close;
    if (s.box == box && s.hint == hint && s.opacity == opacity && s.isShowing())
        return;
    s.box = box;
    s.hint = hint;
    s.opacity = opacity;
    if (! hint.isEmpty())
        s.label = dragged ? juce::String (std::abs (delta.x)) + " x " + juce::String (std::abs (delta.y))
                          : juce::String (p.x - canvas.getX()) + ", " + juce::String (p.y - canvas.getY());
    collectExclusionRects (s.exclusions);
    s.setBounds (box.getUnion (hint).expanded (2).getIntersection (canvas));
    s.repaint();
}

void ToyDirector::DesktopSelection::paint (juce::Graphics& g)
{
    // Work in editor coordinates so the dotted edge and its shadow always
    // land on whole pixels, even when we flip the hint below the selection.
    g.setOrigin (-getX(), -getY());
    for (const auto& r : exclusions)
        g.excludeClipRegion (r);
    const auto blue = PinkXP::sel.interpolatedWith (juce::Colour (0xff1258da), .37f);
    y2ktoy::drawDesktopSelection (g, box, blue, opacity, .14f);
    if (released > .07f && box.getHeight() > 4)
    {
        g.setColour (blue.withAlpha (opacity));
        g.fillRect (box.withHeight (juce::jmin (PinkXP::ui (4), box.getHeight())));
    }
    if (hint.isEmpty()) return;

    g.setColour (juce::Colours::black.withAlpha (.26f * opacity));
    g.fillRect (hint.translated (2, 2));
    g.setColour (juce::Colour (0xffffffdf).withAlpha (opacity));
    g.fillRect (hint);
    g.setColour (juce::Colour (0xff22211b).withAlpha (opacity));
    g.drawRect (hint);
    auto text = hint.reduced (PinkXP::ui (4), 1);
    const int side = PinkXP::ui (11);
    const auto info = text.removeFromLeft (side).withSizeKeepingCentre (side, side);
    g.setColour (juce::Colour (0xff082292).withAlpha (opacity));
    g.fillRect (info);
    g.setColour (juce::Colours::white.withAlpha (opacity));
    const int stem = juce::jmax (1, side / 7);
    g.fillRect (info.getCentreX(), info.getY() + side / 5, stem, stem);
    g.fillRect (info.getCentreX(), info.getCentreY(), stem, side / 3);
    g.setColour (juce::Colour (0xff181810).withAlpha (opacity));
    g.setFont (y2ktoy::desktopReadoutFont());
    g.drawFittedText (label, text, juce::Justification::centred, 1, .8f);
}

// ==========================================================
// EmojiParticle —— 自由 emoji 粒子（§7.2 自由 actor）
// ==========================================================
struct EmojiParticle : public ToyActor
{
    juce::Point<float>    pos;
    juce::Point<float>    vel;
    float spin     = 0.0f;
    float spinVel  = 0.0f;
    float alpha    = 1.0f;
    float hue      = 0.0f;
    float gravity  = 1100.0f;
    float damping  = 0.15f;
    float swayX    = 0.0f;
    float swayFreq = 0.0f;
    float swayPhase = 0.0f;
    float quantize = 0.0f;
    float alphaFlicker = 0.0f;
    juce::Rectangle<int> rainClipBounds;
    bool  fall     = true;
    bool  platformEnabled = true;
    int   maxBounces = 2;
    int   bounces = 0;
    bool  rainbow = false;
    bool  desktopItem = false;
    bool  performanceSimplified = false;

    EmojiId id = EmojiId::Sparkles;
    int     sizeTier = 1;
    int     drawSize = 24;
    int     wallBounces = 0;   // C-5：左右墙各反弹一次
    float   squash = 0.0f;     // C-7：落地挤压（1→0 回弹）
    int     lastRotBucket_ = -1;  // P14：旋转分桶缓存（bucket 不变则零调用）

    explicit EmojiParticle (EmojiId i) : id (i) { ttl = 8.0f; }

    // Same area and time base for software drawing and batched GL sprites.
    float dropletScale() const noexcept
    {
        const float base = 1.f - squash * .35f;
        if (! PinkXP::Liquid::enabled()) return base;
        const float settle = std::sin (age * 19.f) * .11f * std::exp (-5.f * age);
        const float stretch = juce::jmin (.10f, std::abs (vel.y) * .00018f);
        return juce::jlimit (.62f, 1.18f, base + (settle + stretch) * (1.f - squash));
    }


    bool isPoppable() const override { return true; }
    bool isHighDetailForPerformance() const override { return ! performanceSimplified; }
    bool simplifyForPerformance() override
    {
        if (performanceSimplified)
            return false;
        performanceSimplified = true;
        return true;
    }
    bool restoreDetailForPerformance() override
    {
        if (! performanceSimplified)
            return false;
        performanceSimplified = false;
        return true;
    }
    bool extractGlSprite (y2ktoy::GlToySprite& out, const ToyDirector& dir) const override
    {
        out = {};
        out.cx       = pos.x;
        out.cy       = pos.y;
        out.drawSize = (float) drawSize;
        out.angleRad = spin;
        out.scaleY   = dropletScale();
        out.alpha    = alpha;

        if (! rainClipBounds.isEmpty())
        {
            out.hasClip = 1;
            out.clipX0  = (float) rainClipBounds.getX();
            out.clipY0  = (float) rainClipBounds.getY();
            out.clipX1  = (float) rainClipBounds.getRight();
            out.clipY1  = (float) rainClipBounds.getBottom();
        }

        if (performanceSimplified)
        {
            out.isDot   = 1;
            out.dotSize = 4.0f + (float) juce::jmin (sizeTier, 2);
            const auto c = rainbow ? juce::Colour::fromHSV (hue, 0.7f, 1.0f, 1.0f)
                                   : (sizeTier == 0 ? ToyPalette::accent() : ToyPalette::accent2());
            out.dotR = c.getFloatRed();
            out.dotG = c.getFloatGreen();
            out.dotB = c.getFloatBlue();
            return true;
        }

        y2ktoy::AtlasSlot slot;
        if (dir.atlas == nullptr || ! dir.atlas->resolveGlSlot (id, (EmojiAtlas::Size) sizeTier, slot))
        {
            out.alpha = 0.0f;
            return true;
        }

        out.u0 = slot.u0;
        out.v0 = slot.v0;
        out.u1 = slot.u1;
        out.v1 = slot.v1;

        if (rainbow)
        {
            const auto hc = juce::Colour::fromHSV (hue, 0.7f, 1.0f, 1.0f);
            out.haloR = hc.getFloatRed();
            out.haloG = hc.getFloatGreen();
            out.haloB = hc.getFloatBlue();
            out.haloA = 0.25f * alpha;
        }
        return true;
    }
    void impulse (juce::Point<float> from, float strength) override
    {
        auto d = pos - from;
        const float dist = d.getDistanceFromOrigin();
        if (dist > 0.001f)
            vel += d / dist * strength;
    }

    void step (float dt, ToyDirector& dir) override
    {
        age += dt;
        if (age >= ttl) { alive = false; return; }
        if (desktopItem && ! y2ktoy::isWindowsDesktopToy()) { alive = false; return; }

        const float prevY = pos.y;

        const bool liquid = PinkXP::Liquid::enabled();
        const float g = (fall ? gravity : -gravity) * (liquid ? .84f : 1.f);
        float vx = vel.x, vy = vel.y;
        y2ktoy::integrate (pos.x, pos.y, vx, vy, dt, g, damping, 0.05f);

        // 横向摇摆（Bubble Float 等）
        if (swayFreq > 0.0f)
        {
            swayPhase += swayFreq * dt;
            pos.x += swayX * std::sin (swayPhase) * dt;
        }
        if (liquid)
        {
            const float phase = (float) (int) id * 1.71f + age * 6.4f;
            pos.x += (float) drawSize * .65f * std::sin (phase) * dt;
            vx *= std::exp (-.65f * dt);
        }
        vel.x = vx;
        vel.y = vy;

        // 位置量化（Glitch）
        if (quantize > 0.0f)
        {
            pos.x = std::round (pos.x / quantize) * quantize;
            pos.y = std::round (pos.y / quantize) * quantize;
        }

        spin += spinVel * dt;
        squash = juce::jmax (0.0f, squash - 5.0f * dt);   // C-7：约 0.2 秒回弹
        if (rainbow)
            hue = std::fmod (hue + 1.2f * dt, 1.0f);

        // GL 批渲染路径：零 CPU 旋转图烘焙，仅确保 (id, size) 槽位已烘焙进单图集；
        // CPU 回退路径：按物理像素尺寸预热旋转分桶缓存，避免 paint 内重采样。
        if (dir.isGlToyActive())
        {
            if (! performanceSimplified && dir.atlas != nullptr)
                dir.atlas->ensureBakedForGl (id, (EmojiAtlas::Size) sizeTier);
        }
        else if (std::abs (spin) > 0.02f || dir.atlas->fitsDrawSize())
        {
            const int b = EmojiAtlas::bucketOf (spin);
            if (b != lastRotBucket_
                && dir.atlas->ensureRotated (id, (EmojiAtlas::Size) sizeTier, spin))
                lastRotBucket_ = b;
        }

        // 平台碰撞（模块标题栏上沿，仅下落时，带 x 范围）
        if (platformEnabled && fall && bounces < maxBounces && prevY < pos.y)
        {
            for (const auto& pf : dir.platformTops)
            {
                if (y2ktoy::platformHitX (pos.x, pf.x0, pf.x1, prevY, pos.y, pf.y, vel.y))
                {
                    pos.y = pf.y;
                    vel.y = -vel.y * (liquid ? .54f : .45f);   // 弹性 0.45
                    squash = 1.0f;            // C-7：落地挤压回弹
                    ++bounces;
                    break;
                }
            }
        }

        // 出窗口判定（C-5）：左右墙各反弹一次（贴墙即反弹，不留越界余量），底部销毁，顶部不限制
        const int w = dir.editor.getWidth();
        const int h = dir.editor.getHeight();
        const float margin = (float) drawSize;
        if (pos.x < 0.0f || pos.x > (float) w)
        {
            if (wallBounces < 1)
            {
                ++wallBounces;
                pos.x = juce::jlimit (0.0f, (float) w, pos.x);
                vel.x = -vel.x * 0.6f;   // 弹性 0.6
            }
            else
            {
                alive = false;
            }
        }
        if (pos.y > h + margin)
            alive = false;
        if (! rainClipBounds.isEmpty() && pos.y - margin >= (float) rainClipBounds.getBottom())
            alive = false;

        // 透明闪烁（Twinkle）
        if (liquid || desktopItem)
        {
            const auto fade = juce::jlimit (0.f, 1.f, (ttl - age) * (desktopItem ? 6.f : 4.f));
            alpha = fade * fade * (3.f - 2.f * fade);
        }
        else if (alphaFlicker > 0.0f)
            alpha = 0.55f + 0.45f * std::sin (age * 6.0f);
    }

    void paint (juce::Graphics& g, ToyDirector& dir) override
    {
        g.setOpacity (1.0f);
        if (rainClipBounds.isEmpty())
        {
            paintContent (g, dir);
            return;
        }

        juce::Graphics::ScopedSaveState state (g);
        g.reduceClipRegion (rainClipBounds);
        paintContent (g, dir);
    }

    void paintContent (juce::Graphics& g, ToyDirector& dir)
    {
        if (performanceSimplified)
        {
            const float dotSize = 4.0f + (float) juce::jmin (sizeTier, 2);
            g.setColour ((rainbow ? juce::Colour::fromHSV (hue, 0.7f, 1.0f, 1.0f)
                                  : (sizeTier == 0 ? ToyPalette::accent() : ToyPalette::accent2()))
                         .withAlpha (alpha * 0.85f));
            const int pixelSize = juce::roundToInt (dotSize);
            g.fillRect (juce::roundToInt (pos.x - dotSize * 0.5f),
                        juce::roundToInt (pos.y - dotSize * 0.5f),
                        pixelSize, pixelSize);
            g.setOpacity (1.0f);
            return;
        }

        const float s = (float) drawSize;

        // 彩虹着色（Y2K MODE）：CPU 回退路径用预烘焙径向光晕贴图替代逐粒子 fillEllipse
        if (rainbow)
        {
            const auto& glow = dir.atlas->partyGlowSprite();
            if (glow.isValid())
            {
                g.setColour (juce::Colour::fromHSV (hue, 0.7f, 1.0f, 0.25f * alpha));
                const int gs = juce::jmax (2, juce::roundToInt (s * 1.2f));
                g.drawImage (glow,
                             juce::roundToInt (pos.x - s * 0.6f),
                             juce::roundToInt (pos.y - s * 0.6f),
                             gs, gs, 0, 0, glow.getWidth(), glow.getHeight(), true);
            }
            else
            {
                g.setColour (juce::Colour::fromHSV (hue, 0.7f, 1.0f, 0.25f * alpha));
                g.fillEllipse (pos.x - s * 0.6f, pos.y - s * 0.6f, s * 1.2f, s * 1.2f);
            }
        }

        const float scaleY = dropletScale();

        // 性能优化 P1：旋转且无挤压 → 查预烘焙角度分桶图（paint 内零烘焙、零风险），
        //   命中则按物理像素 1:1 整数坐标 blit；未命中走慢路径（step 阶段已预热，最多首帧 miss 一次）
        if (std::abs (scaleY - 1.f) < .01f && (std::abs (spin) > 0.02f || dir.atlas->fitsDrawSize()))
        {
            const juce::Image rimg = dir.atlas->rotatedCached (id, (EmojiAtlas::Size) sizeTier, spin);
            if (rimg.isValid())
            {
                g.setOpacity (alpha);
                const float physScale = dir.atlas->physicalScale();
                const int expectedPhys = juce::roundToInt (s * physScale);
                if (std::abs (physScale - 1.0f) < 0.01f && juce::roundToInt (s) == rimg.getWidth())
                {
                    g.drawImageAt (rimg,
                                   juce::roundToInt (pos.x - s * 0.5f),
                                   juce::roundToInt (pos.y - s * 0.5f), false);
                }
                else if (std::abs (expectedPhys - rimg.getWidth()) <= 1 && physScale > 0.1f)
                {
                    juce::Graphics::ScopedSaveState ss (g);
                    g.addTransform (juce::AffineTransform::scale (1.0f / physScale));
                    g.drawImageAt (rimg,
                                   juce::roundToInt ((pos.x - s * 0.5f) * physScale),
                                   juce::roundToInt ((pos.y - s * 0.5f) * physScale), false);
                }
                else
                {
                    g.drawImage (rimg,
                                 juce::roundToInt (pos.x - s * 0.5f),
                                 juce::roundToInt (pos.y - s * 0.5f),
                                 (int) s, (int) s,
                                 0, 0, rimg.getWidth(), rimg.getHeight(), false);
                }
                g.setOpacity (1.0f);
                return;
            }
        }

        // 慢路径：落地挤压 / 无旋转 → 统一绘制入口（FIX-1）
        //   未烘焙完成时跳过本帧（绝不触发 bakeOne 的 D2D 渲染）
        if (dir.atlas->isBaked (id, (EmojiAtlas::Size) sizeTier))
        {
            const auto& image = dir.atlas->themedImage (id, (EmojiAtlas::Size) sizeTier);
            if (std::abs (spin) <= 0.02f && std::abs (scaleY - 1.f) < .01f
                && juce::roundToInt (s) == image.getWidth()
                && image.getWidth() == image.getHeight())
            {
                g.setOpacity (alpha);
                g.drawImageAt (image, juce::roundToInt (pos.x - s * 0.5f),
                               juce::roundToInt (pos.y - s * 0.5f), false);
                g.setOpacity (1.0f);
                return;
            }

            drawEmoji (g, image, pos, s, spin, alpha, scaleY);
        }
    }

    juce::Rectangle<float> getBounds() const override
    {
        return juce::Rectangle<float> (pos.x - drawSize, pos.y - drawSize,
                                       drawSize * 2.0f, drawSize * 2.0f);
    }
};

// ==========================================================
// 喷发实现（挂到 ToyDirector）
// ==========================================================
namespace
{
    constexpr std::array<EmojiId, 5> desktopObjects {
        EmojiId::Paperclip, EmojiId::Floppy, EmojiId::Folder, EmojiId::Hourglass, EmojiId::Desktop
    };

    // A short, ordered fan of upright shell icons. Use exactly the same
    // physics for both Windows styles, irrespective of the desktop pattern.
    void emitDesktopItems (ToyDirector& dir, juce::Point<float> at, int& cursor,
                           bool held, float boost)
    {
        const auto scale = dir.uiScale();
        const int count = held ? 1 : (int) dir.getLevel() + 1;
        const auto canvas = dir.editor.getLocalArea (&dir.workspace, dir.workspace.getCanvasArea());
        const bool nearTop = canvas.contains (at.roundToInt()) && at.y - canvas.getY() < 40.f * scale;
        const auto kick = (nearTop ? 45.f : 190.f + 48.f * dir.audioEnergy())
                        * scale * juce::jlimit (.8f, 1.25f, boost);
        for (int i = 0; i < count; ++i)
        {
            if (dir.clock->freeActors.size() >= 20) break;
            const float u = held ? ((cursor % 2 == 0) ? -.45f : .45f)
                                 : (2.f * (float) i / (float) (count - 1) - 1.f);
            auto p = std::make_unique<EmojiParticle> (desktopObjects[(size_t) cursor]);
            cursor = (cursor + 1) % (int) desktopObjects.size();
            p->desktopItem = true;
            p->pos = at;
            p->vel = { u * scale * (82.f + 14.f * (float) count), -kick * (1.f - .14f * u * u) };
            p->gravity = (nearTop ? 350.f : 615.f) * scale;
            p->maxBounces = 1;
            p->ttl = held ? .74f : .91f;
            p->sizeTier = ! held && i == 0 ? 1 : 0;
            p->drawSize = dir.atlas->drawSize ((EmojiAtlas::Size) p->sizeTier);
            if (canvas.contains (at.roundToInt()))
                p->rainClipBounds = canvas;
            dir.clock->freeActors.push_back (std::move (p));
        }
    }
}

static void spawnFountain (ToyDirector& dir, juce::Point<float> at, float charge, bool rainbow)
{
    using DP = PinkXP::DesktopPattern;
    const PinkXP::Theme& theme = PinkXP::getCurrentTheme();
    const Personality pers = personalityFor (theme.desktopPattern);
    const EmojiPoolView pool = poolFor (theme.id);

    if (pool.isEmpty())
        return;

    // 数量按档位 + 音频能量 + 蓄力缩放（§8.1）
    int minN = 7, maxN = 14;
    switch (dir.getLevel())
    {
        case ToyLevel::Chill:  minN = 5;  maxN = 8;  break;
        case ToyLevel::Normal: minN = 7;  maxN = 14; break;
        case ToyLevel::Party:  minN = 10; maxN = 20; break;
        case ToyLevel::Off:    return;
    }

    const float energy = dir.audioEnergy();
    const float chargeBoost = 1.0f + charge;   // 0..1 → 1..2
    int count = juce::roundToInt ((minN + (maxN - minN) * energy) * chargeBoost);
    count = juce::jlimit (minN, maxN, count);
    // 反馈修订：删除 P4 软上限——每次点击喷发量恒定（不再"越点越少"），
    //   堆积控制统一由 onFrame 的 FIFO 硬上限淘汰最老粒子完成。

    // 初速按窗口高度换算（反馈 A5：降低初速与重力，峰值高度 12%..24%、重力 ×0.75）
    const float h = (float) juce::jmax (1, dir.editor.getHeight());
    const float peakFrac = 0.12f + 0.12f * energy;
    const float g = pers.gravity * dir.uiScale() * 0.75f;
    const float v0 = std::sqrt (2.0f * g * h * peakFrac);

    // C-6：连击喷口形态（5+ 宽扇形 / 10+ 双向对喷 / 20+ 360° 环形）
    const int combo = dir.comboCountForFx();

    for (int i = 0; i < count; ++i)
    {
        const EmojiId id = pool[juce::Random::getSystemRandom().nextInt (pool.size())];
        auto p = std::make_unique<EmojiParticle> (id);

        float ang;
        if (combo >= 20)          ang = juce::Random::getSystemRandom().nextFloat() * 6.28318f;
        else if (combo >= 10)     ang = (i % 2 == 0 ? 0.0f : 3.14159f) + juce::Random::getSystemRandom().nextFloat() * 1.22f - 0.61f;
        else if (combo >= 5)      ang = juce::Random::getSystemRandom().nextFloat() * 2.44f - 1.22f;   // ±70°
        else                      ang = juce::Random::getSystemRandom().nextFloat() * 1.22f - 0.61f;   // ±35°

        const float speed = v0 * (0.75f + 0.5f * juce::Random::getSystemRandom().nextFloat());
        p->vel = { std::sin (ang) * speed, -std::cos (ang) * speed + pers.vyBias * dir.uiScale() };

        p->pos = at;
        p->gravity  = pers.gravity * dir.uiScale() * 0.75f;   // 反馈 A5：重力降低
        p->damping  = pers.damping;
        p->swayX    = pers.swayX * dir.uiScale();
        p->swayFreq = pers.swayFreq;
        p->quantize = pers.quantize;
        // Normal/Party 保持常亮，关闭呼吸式透明闪烁。
        const auto level = dir.getLevel();
        p->alphaFlicker = (level == ToyLevel::Normal || level == ToyLevel::Party) ? 0.0f : pers.alphaFlicker;
        // 喷泉统一向下落（桌面纹理"上浮"人格仅用于桌面，不用于喷泉）
        p->fall     = true;
        p->rainbow  = rainbow;
        p->spinVel  = 0.0f;
        p->sizeTier = juce::Random::getSystemRandom().nextInt (3);
        p->drawSize = dir.atlas->drawSize ((EmojiAtlas::Size) p->sizeTier);

        dir.clock->freeActors.push_back (std::move (p));
    }
}

// 小爆发（C-2 持续喷，1~2 个），向上小角度
void ToyDirector::spawnSmallBurst (juce::Point<float> at, float speedBoost)
{
    if (y2ktoy::isWindowsDesktopToy())
    {
        emitDesktopItems (*this, at, desktopItemIndex_, true, speedBoost);
        if (isGlToyActive()) requestGlToyFrame();
        else ensureOverlay();
        return;
    }
    const PinkXP::Theme& theme = PinkXP::getCurrentTheme();
    const EmojiPoolView pool = poolFor (theme.id);
    if (pool.isEmpty()) return;

    const Personality pers = personalityFor (theme.desktopPattern);
    const float g = pers.gravity * uiScale() * 0.75f;   // 反馈 A5：重力降低
    const float h = (float) juce::jmax (1, editor.getHeight());
    const float v0 = std::sqrt (2.0f * g * h * 0.14f) * speedBoost;

    const int n = 1 + juce::Random::getSystemRandom().nextInt (2);
    for (int i = 0; i < n; ++i)
    {
        auto p = std::make_unique<EmojiParticle> (pool[juce::Random::getSystemRandom().nextInt (pool.size())]);
        const float ang = juce::Random::getSystemRandom().nextFloat() * 0.7f - 0.35f;
        const float speed = v0 * (0.8f + 0.4f * juce::Random::getSystemRandom().nextFloat());
        p->vel = { std::sin (ang) * speed, -std::cos (ang) * speed };
        p->pos = at;
        p->gravity  = pers.gravity * uiScale() * 0.75f;   // 反馈 A5
        p->damping  = pers.damping;
        p->fall     = true;   // 喷泉统一向下
        p->sizeTier = 0;
        p->drawSize = atlas->drawSize (EmojiAtlas::Size::S);
        clock->freeActors.push_back (std::move (p));
    }
    if (isGlToyActive())
        requestGlToyFrame();
    else
        ensureOverlay();
}

void ToyDirector::spawnCanvasFountain (juce::Point<float> editorPos, float charge)
{
    const bool rainbow = (level_ == ToyLevel::Party);
    if (y2ktoy::isWindowsDesktopToy())
        emitDesktopItems (*this, editorPos, desktopItemIndex_, false, 1.f + charge);
    else
        spawnFountain (*this, editorPos, charge, rainbow);
    ++totalPokes_;

    // 性能日志（节流：粒子堆积时每秒最多一条，供持续点击场景比对）
    if ((int) clock->freeActors.size() > 80)
    {
        static double lastLog = 0.0;
        const double nowT = juce::Time::getMillisecondCounterHiRes() * 0.001;
        if (nowT - lastLog > 1.0)
        {
            lastLog = nowT;
            TOYPERF_LOG ("fountain active: freeActors=" + juce::String ((int) clock->freeActors.size()));
        }
    }

    // 画布一次喷发 ≥ 8 精灵 → 宠物 startled（冷却 8 秒，§8.4）
    if (level_ == ToyLevel::Normal || level_ == ToyLevel::Party)
    {
        const double now = juce::Time::getMillisecondCounterHiRes() * 0.001;
        if (now - lastStartledTime_ >= 8.0)
        {
            lastStartledTime_ = now;
            notifyPetReaction (33);   // startled
        }
    }
}

// ==========================================================
// 通用兜底（§8.5）
// ==========================================================
void ToyDirector::spawnGenericFallback (ModulePanel& panel, juce::Point<float> panelPos)
{
    ToyContext ctx;
    ctx.director = this;
    ctx.panel    = &panel;
    ctx.state    = panel.toyState.get();
    ctx.hit.pos  = panelPos;
    ctx.addModuleActor (std::make_unique<SparkBurstActor> (panelPos, 5, 1.0f));
}

// ==========================================================
// 工厂：自由 emoji 粒子
// ==========================================================
std::unique_ptr<ToyActor> makeEmojiParticle (EmojiId id, juce::Point<float> at,
                                             juce::Point<float> v, int sizeTier,
                                             ToyDirector& dir, float ttl, float gravity)
{
    auto p = std::make_unique<EmojiParticle> (id);
    p->pos = at;
    p->vel = v;
    p->ttl = ttl;
    p->gravity = gravity;
    p->sizeTier = juce::jlimit (0, 2, sizeTier);
    p->drawSize = dir.atlas->drawSize ((EmojiAtlas::Size) p->sizeTier);
    return p;
}

std::unique_ptr<ToyActor> makeConfettiRainParticle (juce::Point<float> at,
                                                    juce::Point<float> velocity,
                                                    ToyDirector& dir, bool rainbow,
                                                    juce::Rectangle<int> clipBounds)
{
    const bool desktop = y2ktoy::isWindowsDesktopToy();
    auto p = std::make_unique<EmojiParticle> (desktop
        ? desktopObjects[(size_t) juce::Random::getSystemRandom().nextInt ((int) desktopObjects.size())]
        : EmojiId::PartyPopper);
    p->desktopItem = desktop;
    p->pos = at;
    p->vel = velocity;
    p->ttl = 4.0f;
    p->gravity = 1500.0f * dir.uiScale();
    p->damping = 0.05f;
    p->platformEnabled = false;
    p->rainbow = rainbow && ! desktop;
    p->rainClipBounds = clipBounds;
    p->sizeTier = desktop ? 0 : juce::Random::getSystemRandom().nextInt (2);
    p->drawSize = dir.atlas->drawSize ((EmojiAtlas::Size) p->sizeTier);
    return p;
}
