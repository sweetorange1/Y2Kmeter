#include "source/ui/modules/ExclusiveFaces.h"
#include "source/ui/modules/SystemMonitorModule.h"
#include "source/ui/modules/MillenniumReadout.h"
#include "source/ui/LiquidGlass.h"

#include "source/i18n/Localisation.h"
#include "source/ui/PinkXPStyle.h"
#include "source/ui/SkinCraft.h"
#include "source/ui/palette/ModulePalette.h"
#include "source/ui/HoverHelp.h"
#include "source/ui/toys/ToyKit.h"

#include <algorithm>
#include <cmath>
#include <type_traits>
#include <unordered_map>

using y2k::sys::Metric;
using y2k::sys::Snapshot;

// ==========================================================
// SystemMonitorModule（电脑状态模块）
// ==========================================================

namespace
{
    namespace detail_sysmon
    {
        template <typename T, typename = void>
        struct HasMaskedSubscribe : std::false_type {};

        template <typename T>
        struct HasMaskedSubscribe<T, std::void_t<decltype (
            std::declval<T&>().subscribe ((const void*) nullptr, 1.0, (juce::uint32) 0))>> : std::true_type {};

        template <typename SamplerT>
        inline void subscribeSampler (SamplerT& s, const void* who, double intervalSec, juce::uint32 mask)
        {
            if constexpr (HasMaskedSubscribe<SamplerT>::value)
                s.subscribe (who, intervalSec, mask);
            else
                s.subscribe (who, intervalSec);
        }
    }

    struct ItemMeta
    {
        const char* id;          // 参数 id = 存档键
        const char* label;       // 模块内短标签（翻译键）
        const char* paramLabel;  // 控制面板里的名字（翻译键）
        const char* tip;         // 控制面板悬停提示（翻译键）
        bool        defaultOn;
        Metric      metric;
    };

    const ItemMeta kItems[] =
    {
        { "itemCpu",     "CPU",      "CPU usage",       "Total processor load, the same number Task Manager / Activity Monitor shows.", true,  Metric::cpu },
        { "itemCpuTemp", "CPU TEMP", "CPU temperature", "Processor temperature. On Windows it is read from HWiNFO or LibreHardwareMonitor when they are running.", true,  Metric::cpuTemp },
        { "itemGpu",     "GPU",      "GPU usage",       "Load of the busiest engine on the main graphics card.", true,  Metric::gpu },
        { "itemGpuTemp", "GPU TEMP", "GPU temperature", "Graphics card temperature (Windows driver data, NVIDIA NVML or a running monitoring tool).", true,  Metric::gpuTemp },
        { "itemRam",     "RAM",      "Memory",          "System memory in use.", true,  Metric::ram },
        { "itemVram",    "VRAM",     "Video memory",    "Graphics memory in use on the main graphics card.", true,  Metric::vram },
        { "itemDisk",    "DISK",     "Disk activity",   "How busy the disks are, plus read / write speed.", false, Metric::disk },
        { "itemNet",     "NET",      "Network",         "Download speed (big number) and upload speed, all network adapters combined.", true,  Metric::netDown },
        { "itemBattery", "BATTERY",  "Battery",         "Battery charge. Hidden automatically on computers without a battery.", true,  Metric::battery },
    };

    static_assert (sizeof (kItems) / sizeof (kItems[0]) == 9, "kItems must match SystemMonitorModule::Item");

    constexpr float kTempLo = 20.0f;
    constexpr float kTempHi = 100.0f;

    // 返回传给 getAxisFont 的字号（逐次缩小直到放得下，最多 5 轮）
    float fitHeightUncached (const juce::String& text, float maxW, float maxH, float minH, int flags)
    {
        float h = juce::jmax (minH, maxH);

        for (int pass = 0; pass < 5; ++pass)
        {
            const float w = juce::GlyphArrangement::getStringWidth (PinkXP::getAxisFont (h, flags), text);

            if (w <= maxW || h <= minH)
                return h;

            h = juce::jmax (minH, h * maxW / w * 0.97f);
        }

        return h;
    }

    // 将数字字符归一化为 '8'，防止实时跳动数值（如 42% / 79% / Uptime）冲垮 fitFont 缓存
    juce::String makeWidthStableKey (const juce::String& text)
    {
        juce::String out;
        out.preallocateBytes ((size_t) text.getNumBytesAsUTF8() + 4);
        for (auto ptr = text.getCharPointer(); ! ptr.isEmpty(); ++ptr)
        {
            const auto ch = *ptr;
            out += (ch >= '0' && ch <= '9') ? juce::juce_wchar ('8') : ch;
        }
        return out;
    }

    // 自适应字号结果缓存（性能）：按数字归一化模板键缓存字号，避免每帧塑形与缓存抖动。
    juce::Font fitFont (const juce::String& text, float maxW, float maxH, float minH, int flags)
    {
        static std::unordered_map<juce::String, float> cache;
        static juce::uint32 cacheGeneration = 0;

        const auto gen = PinkXP::getFontGeneration();
        if (gen != cacheGeneration || cache.size() > 512)
        {
            cache.clear();
            cacheGeneration = gen;
        }

        const auto stableText = makeWidthStableKey (text);
        juce::String key;
        key.preallocateBytes ((size_t) stableText.getNumBytesAsUTF8() + 48);
        key << stableText << '\x1f' << juce::roundToInt (maxW) << '\x1f' << juce::roundToInt (maxH * 2.0f)
            << '\x1f' << juce::roundToInt (minH * 2.0f) << '\x1f' << flags << '\x1f' << PinkXP::uiScale();

        auto it = cache.find (key);
        if (it == cache.end())
            it = cache.emplace (std::move (key), fitHeightUncached (stableText, maxW, maxH, minH, flags)).first;

        return PinkXP::getAxisFont (it->second, flags);
    }

    void drawFitted (juce::Graphics& g, const juce::String& text, juce::Rectangle<int> r,
                     juce::Justification j, float maxH, float minH, int flags)
    {
        if (r.isEmpty() || text.isEmpty())
            return;

        g.setFont (PinkXP::fitFontToHeight (fitFont (text, (float) r.getWidth() - 2.0f, maxH, minH, flags),
                                            (float) juce::jmax (1, r.getHeight())));
        g.drawText (text, r, j, true);
    }

    float quantiseDeviceScale (juce::Graphics& g) noexcept
    {
        const float raw = (float) g.getInternalContext().getPhysicalPixelScaleFactor();
        return juce::jlimit (0.5f, 4.0f, std::round (raw * 100.0f) * 0.01f);
    }

    void blitScaledImage (juce::Graphics& g, const juce::Image& img,
                          int x, int y, float scale)
    {
        if (! img.isValid())
            return;
        juce::Graphics::ScopedSaveState ss (g);
        g.setImageResamplingQuality (juce::Graphics::lowResamplingQuality);
        if (std::abs (scale - 1.0f) < 1.0e-3f)
        {
            g.drawImageAt (img, x, y, false);
            return;
        }
        const float sx = std::round ((float) x * scale) / scale;
        const float sy = std::round ((float) y * scale) / scale;
        g.drawImageTransformed (img,
                                juce::AffineTransform::scale (1.0f / scale).translated (sx, sy),
                                false);
    }

    // Static and live layers use identical silhouettes, segment centres and
    // angular coverage. Only the last cell of a partial reading changes alpha.
    void drawDeviceRing (juce::Graphics& g, juce::Point<float> centre, float radius, float thickness,
                         int segments, float fraction, juce::Colour colour)
    {
        const auto skin = PinkXP::getCurrentSkin();
        const float step = juce::MathConstants<float>::pi * 1.5f / segments;
        const float halfWidth = radius * step * (skin == PinkXP::SkinId::purikura ? .43f : .36f);
        const float filled = juce::jlimit (0.f, 1.f, fraction) * segments;
        juce::Path whole, last;
        const int cells = juce::jmin (segments, (int) std::ceil (filled));
        for (int i = 0; i < cells; ++i)
            PinkXP::Millennium::Readout::indexMark (i + 1 > filled ? last : whole, skin, centre, radius,
                step * (i + .5f - .5f * segments), halfWidth, thickness * .5f);
        g.setColour (colour);
        g.fillPath (whole);
        if (! last.isEmpty())
        {
            g.setColour (colour.withMultipliedAlpha (filled - std::floor (filled)));
            g.fillPath (last);
        }
    }

    // Preserve the label layout across backing-image and resize passes.
    void drawMonitorLabel (juce::Graphics& g, juce::Rectangle<int> row, const juce::String& name,
                           juce::Colour ink, float alpha)
    {
        const bool device = PinkXP::Millennium::enabled();
        if (device && ! PinkXP::shouldHideModuleBackplate() && row.getWidth() >= 58 && row.getHeight() >= 10)
        {
            const int size = juce::jmin (9, row.getHeight() - 1);
            const auto chip = row.removeFromLeft (size + 4).withSizeKeepingCentre (size, size);
            // This layer is cached between load samples. Keep the chip independent of the load colour.
            PinkXP::Millennium::drawSwatch (g, chip, PinkXP::Millennium::edgeInk (PinkXP::content), false, false);
        }
        g.setColour (ink.withAlpha (device ? .86f : alpha));
        drawFitted (g, y2k::tr (name), row, juce::Justification::centredLeft,
                    (float) row.getHeight(), 6.0f, juce::Font::bold);
    }

    // 分段环形表静态底槽层（凹槽 / 金属切边 / CRT 校准刻度 / 未亮轨道弧）
    void drawSegmentRingStatic (juce::Graphics& g, juce::Point<float> c, float radius,
                                float thickness, int segments)
    {
        const auto& tokens = PinkXP::getSkinTokens();
        if (tokens.isChromaKey && ! PinkXP::Liquid::keepsBackplate())
            return;

        if (PinkXP::Millennium::enabled())
            return drawDeviceRing (g, c, radius, thickness, segments, 1.f,
                                   PinkXP::readableInkOn (PinkXP::content).withAlpha (.15f));

        const float start      = -juce::MathConstants<float>::pi * 0.75f;
        const float sweep      =  juce::MathConstants<float>::pi * 1.5f;
        const float seg        = sweep / (float) segments;
        const bool  isChrome   = (tokens.dialFinish == PinkXP::DialFinish::brushedMetal);
        const bool  isGlass    = (tokens.dialFinish == PinkXP::DialFinish::glassDome);
        const bool  isNeon     = (tokens.dialFinish == PinkXP::DialFinish::neonRings);
        const bool  isCrt      = (tokens.dialFinish == PinkXP::DialFinish::crtVector);
        const bool  isDark     = PinkXP::content.getPerceivedBrightness() < 0.45f;
        const bool  roundedCap = (tokens.frameStyle == PinkXP::FrameStyle::modernStudio || isGlass);
        const float gap        = roundedCap ? juce::jmin (seg * 0.34f, 0.085f)
                                            : juce::jmin (seg * 0.28f, 0.06f);
        const auto  capStyle   = roundedCap ? juce::PathStrokeType::rounded
                                            : juce::PathStrokeType::butt;
        const juce::PathStrokeType stroke (thickness, juce::PathStrokeType::mitered, capStyle);

        juce::Path track;
        for (int i = 0; i < segments; ++i)
        {
            const float a0 = start + seg * (float) i + gap * 0.5f;
            const float a1 = a0 + seg - gap;
            track.addCentredArc (c.x, c.y, radius, radius, 0.0f, a0, a1, true);
        }

        if (isChrome)
        {
            juce::Path groove, outerRim, innerRim;
            groove.addCentredArc   (c.x, c.y, radius, radius, 0.0f, start, start + sweep, true);
            outerRim.addCentredArc (c.x, c.y, radius + thickness * 0.5f + 0.55f, radius + thickness * 0.5f + 0.55f,
                                    0.0f, start, start + sweep, true);
            innerRim.addCentredArc (c.x, c.y, juce::jmax (1.0f, radius - thickness * 0.5f - 0.55f),
                                    juce::jmax (1.0f, radius - thickness * 0.5f - 0.55f),
                                    0.0f, start, start + sweep, true);

            g.setColour (PinkXP::dark.withAlpha (isDark ? 0.32f : 0.13f));
            g.strokePath (groove, juce::PathStrokeType (thickness + 0.8f, juce::PathStrokeType::mitered, juce::PathStrokeType::butt));
            g.setColour (PinkXP::dark.withAlpha (isDark ? 0.52f : 0.34f));
            g.strokePath (outerRim, juce::PathStrokeType (1.0f));
            g.setColour (PinkXP::hl.interpolatedWith (juce::Colours::white, 0.55f)
                                   .withAlpha (isDark ? 0.28f : 0.65f));
            g.strokePath (innerRim, juce::PathStrokeType (0.9f));
        }
        else if (isGlass)
        {
            juce::Path groove, outerRim;
            groove.addCentredArc   (c.x, c.y, radius, radius, 0.0f, start, start + sweep, true);
            outerRim.addCentredArc (c.x, c.y, radius + thickness * 0.5f + 0.7f, radius + thickness * 0.5f + 0.7f,
                                    0.0f, start, start + sweep, true);
            g.setColour (isDark ? juce::Colours::white.withAlpha (0.09f)
                                : juce::Colours::black.withAlpha (0.075f));
            g.strokePath (groove, juce::PathStrokeType (thickness + 1.4f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            g.setColour (juce::Colours::white.withAlpha (isDark ? 0.18f : 0.56f));
            g.strokePath (outerRim, juce::PathStrokeType (0.85f));
        }
        else if (isNeon)
        {
            juce::Path groove, outerRim;
            groove.addCentredArc   (c.x, c.y, radius, radius, 0.0f, start, start + sweep, true);
            outerRim.addCentredArc (c.x, c.y, radius + thickness * 0.5f + 0.7f, radius + thickness * 0.5f + 0.7f,
                                    0.0f, start, start + sweep, true);
            g.setColour (juce::Colours::black.withAlpha (0.38f));
            g.strokePath (groove, juce::PathStrokeType (thickness + 1.2f, juce::PathStrokeType::mitered, juce::PathStrokeType::butt));
            g.setColour (PinkXP::sel.withAlpha (0.26f));
            g.strokePath (outerRim, juce::PathStrokeType (0.85f));
        }
        else if (isCrt)
        {
            juce::Path refArc;
            refArc.addCentredArc (c.x, c.y, radius, radius, 0.0f, start, start + sweep, true);
            g.setColour (PinkXP::sel.withAlpha (0.32f));
            g.strokePath (refArc, juce::PathStrokeType (0.85f));

            const float tickR0 = radius + thickness * 0.5f + 0.5f;
            const float tickR1 = tickR0 + juce::jlimit (2.0f, 3.8f, radius * 0.11f);
            g.setColour (PinkXP::sel.withAlpha (0.58f));
            for (int k = 0; k <= 4; ++k)
            {
                const float a = start + sweep * (float) k * 0.25f;
                const float sx = std::sin (a), cyCos = std::cos (a);
                g.drawLine (c.x + sx * tickR0, c.y - cyCos * tickR0,
                            c.x + sx * tickR1, c.y - cyCos * tickR1, 0.9f);
            }
        }

        if (! track.isEmpty())
        {
            const float trackAlpha = isChrome                                               ? (isDark ? 0.17f : 0.13f)
                                   : isGlass                                                ? (isDark ? 0.14f : 0.11f)
                                   : (isNeon || isCrt)                                      ? 0.15f
                                   : (tokens.frameStyle == PinkXP::FrameStyle::modernStudio) ? 0.11f
                                                                                              : 0.10f;
            g.setColour ((isNeon || isCrt) ? PinkXP::sel.withAlpha (trackAlpha) : PinkXP::ink.withAlpha (trackAlpha));
            g.strokePath (track, stroke);
        }
    }

    // 分段环形表动态弧层（skipStaticTrack=true 时跳过已烘焙底槽/未亮轨，仅绘点亮弧）
    void drawSegmentRing (juce::Graphics& g, juce::Point<float> c, float radius, float thickness,
                          float frac, juce::Colour colour, int segments, bool skipStaticTrack = false)
    {
        if (! skipStaticTrack)
            drawSegmentRingStatic (g, c, radius, thickness, segments);

        if (frac < 0.0f)
            return;

        if (PinkXP::Millennium::enabled())
            return drawDeviceRing (g, c, radius, thickness, segments, frac,
                                   PinkXP::Craft::readableAccentOn (colour, PinkXP::content, 3.4f));

        const auto& tokens      = PinkXP::getSkinTokens();
        const float start       = -juce::MathConstants<float>::pi * 0.75f;
        const float sweep       =  juce::MathConstants<float>::pi * 1.5f;
        const float seg         = sweep / (float) segments;
        const bool  isChrome    = (tokens.dialFinish == PinkXP::DialFinish::brushedMetal);
        const bool  isGlass     = (tokens.dialFinish == PinkXP::DialFinish::glassDome);
        const bool  isNeon      = (tokens.dialFinish == PinkXP::DialFinish::neonRings);
        const bool  isCrt       = (tokens.dialFinish == PinkXP::DialFinish::crtVector);
        const bool  greenScreen = PinkXP::isGreenScreenBackdrop();
        const bool  roundedCap  = (tokens.frameStyle == PinkXP::FrameStyle::modernStudio || isGlass);
        const float gap         = roundedCap ? juce::jmin (seg * 0.34f, 0.085f)
                                             : juce::jmin (seg * 0.28f, 0.06f);
        const float filled      = juce::jlimit (0.0f, 1.0f, frac) * (float) segments;

        const auto capStyle = roundedCap ? juce::PathStrokeType::rounded
                                         : juce::PathStrokeType::butt;
        const juce::PathStrokeType stroke (thickness, juce::PathStrokeType::mitered, capStyle);

        juce::Path lit, partial, litSpec, partialSpec;
        const bool  needSpec = (isChrome || isGlass);
        const float specR    = radius + thickness * (isGlass ? 0.22f : 0.16f);
        float partialCover = 0.0f;

        for (int i = 0; i < segments; ++i)
        {
            const float cover = juce::jlimit (0.0f, 1.0f, filled - (float) i);
            if (cover <= 0.0f)
                break;

            const float a0 = start + seg * (float) i + gap * 0.5f;
            const float a1 = a0 + seg - gap;

            if (cover >= 1.0f)
            {
                lit.addCentredArc (c.x, c.y, radius, radius, 0.0f, a0, a1, true);
                if (needSpec)
                    litSpec.addCentredArc (c.x, c.y, specR, specR, 0.0f, a0, a1, true);
            }
            else
            {
                partial.addCentredArc (c.x, c.y, radius, radius, 0.0f, a0, a1, true);
                if (needSpec)
                    partialSpec.addCentredArc (c.x, c.y, specR, specR, 0.0f, a0, a1, true);
                partialCover = cover;
            }
        }

        if (! lit.isEmpty())
        {
            if (isNeon && ! greenScreen)
            {
                g.setColour (colour.withMultipliedAlpha (0.28f));
                g.strokePath (lit, juce::PathStrokeType (thickness * 2.0f,
                                                         juce::PathStrokeType::curved,
                                                         juce::PathStrokeType::rounded));
            }
            else if (isCrt && ! greenScreen)
            {
                g.setColour (colour.withMultipliedAlpha (0.22f));
                g.strokePath (lit, juce::PathStrokeType (thickness * 1.65f,
                                                         juce::PathStrokeType::curved,
                                                         juce::PathStrokeType::rounded));
            }
            else if (isGlass && ! greenScreen)
            {
                g.setColour (colour.withMultipliedAlpha (0.18f));
                g.strokePath (lit, juce::PathStrokeType (thickness * 1.45f,
                                                         juce::PathStrokeType::curved,
                                                         juce::PathStrokeType::rounded));
            }
            if (isChrome && ! greenScreen)
            {
                g.setColour (colour.darker (0.34f).withMultipliedAlpha (0.62f));
                g.strokePath (lit, juce::PathStrokeType (thickness + 0.6f, juce::PathStrokeType::mitered, juce::PathStrokeType::butt));
            }
            g.setColour (colour);
            g.strokePath (lit, stroke);

            if (isNeon)
            {
                g.setColour (colour.interpolatedWith (juce::Colours::white, 0.65f).withAlpha (0.92f));
                g.strokePath (lit, juce::PathStrokeType (juce::jmax (0.95f, thickness * 0.34f),
                                                         juce::PathStrokeType::mitered, juce::PathStrokeType::butt));
            }
            else if (isCrt)
            {
                g.setColour (colour.interpolatedWith (juce::Colours::white, 0.45f).withAlpha (0.85f));
                g.strokePath (lit, juce::PathStrokeType (juce::jmax (0.85f, thickness * 0.28f),
                                                         juce::PathStrokeType::mitered, juce::PathStrokeType::butt));
            }
            else if (needSpec && ! litSpec.isEmpty())
            {
                g.setColour ((isGlass ? juce::Colours::white : colour.interpolatedWith (juce::Colours::white, 0.58f))
                                   .withMultipliedAlpha (greenScreen ? (isGlass ? 0.42f : 0.68f)
                                                                     : (isGlass ? 0.56f : 0.78f)));
                g.strokePath (litSpec, juce::PathStrokeType (juce::jmax (0.85f, thickness * 0.24f),
                                                             juce::PathStrokeType::mitered,
                                                             capStyle));
            }
        }

        if (! partial.isEmpty())
        {
            const float pa = 0.35f + 0.65f * partialCover;
            g.setColour (colour.withMultipliedAlpha (pa));
            g.strokePath (partial, stroke);
            if (isNeon)
            {
                g.setColour (colour.interpolatedWith (juce::Colours::white, 0.65f).withMultipliedAlpha (pa * 0.90f));
                g.strokePath (partial, juce::PathStrokeType (juce::jmax (0.95f, thickness * 0.34f),
                                                             juce::PathStrokeType::mitered, juce::PathStrokeType::butt));
            }
            else if (isCrt)
            {
                g.setColour (colour.interpolatedWith (juce::Colours::white, 0.45f).withMultipliedAlpha (pa * 0.85f));
                g.strokePath (partial, juce::PathStrokeType (juce::jmax (0.85f, thickness * 0.28f),
                                                             juce::PathStrokeType::mitered, juce::PathStrokeType::butt));
            }
            else if (needSpec && ! partialSpec.isEmpty())
            {
                g.setColour ((isGlass ? juce::Colours::white : colour.interpolatedWith (juce::Colours::white, 0.58f))
                                   .withMultipliedAlpha (pa * (greenScreen ? (isGlass ? 0.42f : 0.68f)
                                                                           : (isGlass ? 0.56f : 0.78f))));
                g.strokePath (partialSpec, juce::PathStrokeType (juce::jmax (0.85f, thickness * 0.24f),
                                                                 juce::PathStrokeType::mitered,
                                                                 capStyle));
            }
        }
    }

    struct MonitorBarRow
    {
        juce::Rectangle<int> bounds, label, value, bar, sub, cores;
    };

    // Static troughs, live readings, dirty regions and hit targets all use the same slots.
    template <typename Views, typename CpuItem, typename Draw>
    void forEachMonitorBar (juce::Rectangle<int> area, const Views& views,
                            CpuItem cpu, int coreCount, Draw draw)
    {
        if (views.empty() || area.isEmpty()) return;

        // buildViews emits items in enum order, with CPU first when present.
        const bool cores = coreCount > 0 && views.front().item == cpu;
        const int slots = (int) views.size() + (cores ? 1 : 0);
        const int capacity = juce::jmax (cores ? 2 : 1, (area.getHeight() + 3) / 14);
        const int columns = juce::jmin (juce::jmax (1, (area.getWidth() + 6) / 90),
                                        (slots + capacity - 1) / capacity);
        int slot = 0;
        size_t index = 0;
        for (int col = 0; col < columns; ++col)
        {
            const int left = columns - col;
            auto column = area.removeFromLeft ((area.getWidth() - 6 * (left - 1)) / left);
            area.removeFromLeft (6);
            const int rows = (slots - slot + left - 1) / left;
            const int gap = juce::jlimit (0, 3, column.getHeight() / rows - 10);
            const int rowH = (column.getHeight() - gap * (rows - 1)) / rows;
            auto takeSlot = [&]
            {
                ++slot;
                auto r = column.removeFromTop (rowH);
                column.removeFromTop (gap);
                return r;
            };

            const int end = slot + rows;
            while (slot < end)
            {
                const auto& v = views[index++];
                MonitorBarRow r;
                r.bounds = takeSlot();
                auto body = r.bounds;
                const int w = body.getWidth();
                if (rowH >= 20 && (w < 132 || (rowH > 40 && w < area.getHeight())))
                {
                    auto heading = body.removeFromTop (juce::jmin (18, rowH / 2));
                    r.label = heading.removeFromLeft (w / 2);
                    r.value = heading;
                }
                else
                {
                    r.label = body.removeFromLeft (juce::jmin (w / 3, juce::jlimit (30, 84, w / 5)));
                    r.value = body.removeFromRight (juce::jmin (w / 3, juce::jlimit (36, 96, w / 5)));
                    body.removeFromRight (w < 100 ? 2 : 6);
                }
                if (v.sub.isNotEmpty() && body.getHeight() >= 24)
                {
                    r.sub = body.removeFromBottom (juce::jlimit (8, 11, body.getHeight() / 3));
                    body.removeFromBottom (1);
                }
                const int barH = juce::jmin (body.getHeight(), juce::jlimit (4, rowH > 40 ? 34 : 14,
                                                                             body.getHeight() * 3 / 5));
                r.bar = body.withSizeKeepingCentre (body.getWidth(), barH);
                if (cores && v.item == cpu)
                {
                    r.cores = takeSlot();
                    if (body.getWidth() >= coreCount + 4)
                        r.cores = r.cores.withX (body.getX()).withWidth (body.getWidth());
                }
                draw (v, r);
            }
        }
    }

    struct SegmentBarLayout
    {
        juce::Rectangle<int> inner;
        int  blockW    = 4;
        int  gap       = 1;
        int  count     = 0;
        bool hasTrough = false;
    };

    SegmentBarLayout computeSegmentBarLayout (juce::Rectangle<int> r)
    {
        SegmentBarLayout out;
        if (r.getWidth() < 4 || r.getHeight() < 2)
            return out;

        const auto& tokens = PinkXP::getSkinTokens();
        if ((PinkXP::Millennium::enabled() || tokens.frameStyle == PinkXP::FrameStyle::machinedChrome
             || tokens.frameStyle == PinkXP::FrameStyle::frostedGlass
             || tokens.frameStyle == PinkXP::FrameStyle::neonTube
             || tokens.frameStyle == PinkXP::FrameStyle::crtPhosphor)
            && (! tokens.isChromaKey || PinkXP::Liquid::keepsBackplate()) && r.getHeight() >= 7 && r.getWidth() >= 10)
        {
            out.hasTrough = true;
            r = r.reduced (2);
            if (r.getWidth() < 4 || r.getHeight() < 2)
                return out;
        }

        const int gap = (r.getWidth() >= 48) ? juce::jlimit (1, 2, tokens.defaultCellGapPx) : 1;
        int blockW    = juce::jlimit (3, 6, r.getHeight() / 2 + 1);
        constexpr int kMaxSegments = 64;
        if ((r.getWidth() + gap) / (blockW + gap) > kMaxSegments)
            blockW = juce::jmax (blockW, (r.getWidth() + gap) / kMaxSegments - gap);

        out.inner  = r;
        out.blockW = blockW;
        out.gap    = gap;
        out.count  = juce::jmax (1, (r.getWidth() + gap) / (blockW + gap));
        return out;
    }

    void drawSegmentBarStatic (juce::Graphics& g, juce::Rectangle<int> r)
    {
        const auto lay = computeSegmentBarLayout (r);
        if (lay.count <= 0)
            return;

        if (lay.hasTrough)
            PinkXP::Craft::drawPanelWell (g, r, PinkXP::content.darker (0.06f), PinkXP::WellKind::trough);

        int x = lay.inner.getX();
        for (int i = 0; i < lay.count; ++i)
        {
            PinkXP::Craft::drawMeterCell (g, juce::Rectangle<int> (x, lay.inner.getY(), lay.blockW, lay.inner.getHeight()),
                                          PinkXP::ink.withAlpha (0.65f), false);
            x += lay.blockW + lay.gap;
        }
    }

    // LED 分段横条：colourAt(pos) 给出每一格的颜色（pos = 该格在条上的位置 0..1）
    template <typename ColourFn>
    void drawSegmentBar (juce::Graphics& g, juce::Rectangle<int> r, float frac, ColourFn colourAt,
                         bool skipStaticBase = false)
    {
        const auto lay = computeSegmentBarLayout (r);
        if (lay.count <= 0)
            return;

        if (! skipStaticBase && lay.hasTrough)
            PinkXP::Craft::drawPanelWell (g, r, PinkXP::content.darker (0.06f), PinkXP::WellKind::trough);

        const float filled    = juce::jlimit (0.0f, 1.0f, frac) * (float) lay.count;
        const bool  skipUnlit = skipStaticBase || (PinkXP::isChromaKeySkin() && ! PinkXP::Liquid::keepsBackplate());

        int x = lay.inner.getX();
        for (int i = 0; i < lay.count; ++i)
        {
            const float cover = juce::jlimit (0.0f, 1.0f, filled - (float) i);
            const bool  lit   = (frac >= 0.0f && cover > 0.0f);

            if (lit)
            {
                const juce::Rectangle<int> b (x, lay.inner.getY(), lay.blockW, lay.inner.getHeight());
                const auto c = colourAt (((float) i + 0.5f) / (float) lay.count).withMultipliedAlpha (0.35f + 0.65f * cover);
                PinkXP::Craft::drawMeterCell (g, b, c, true);
            }
            else if (! skipUnlit)
            {
                const juce::Rectangle<int> b (x, lay.inner.getY(), lay.blockW, lay.inner.getHeight());
                PinkXP::Craft::drawMeterCell (g, b, PinkXP::ink.withAlpha (0.65f), false);
            }
            else
            {
                break;
            }

            x += lay.blockW + lay.gap;
        }
    }

    float tempToFrac (float c) noexcept
    {
        return juce::jlimit (0.0f, 1.0f, (c - kTempLo) / (kTempHi - kTempLo));
    }
}

// ----------------------------------------------------------
// 构造 / 析构
// ----------------------------------------------------------
SystemMonitorModule::SystemMonitorModule()
    : ModulePanel (ModuleType::systemMonitor)
{
    setMinSize (96, 64);
    setDefaultSize (384, 240);
    setTitleText ("System Monitor");
    setControlPanelEnabled (true);

    for (int i = 0; i < numItems; ++i)
    {
        enabled[(size_t) i]    = kItems[i].defaultOn;
        shownFrac[(size_t) i]  = 0.0f;
        targetFrac[(size_t) i] = -1.0f;
    }

    // 5 Hz 轻量轮询采样序号（仅 1 次原子读，serial 未变直接 0 开销返回；
    //   硬件实际默认 1 Hz 更新，消除无意义的中间缓动重绘帧）。
    //   订阅本身等到真正显示在屏幕上才发生（添加菜单的悬停预览会临时构造本模块，不应启动采集线程）
    startTimerHz (5);

    // 禁用整组件 GlSafeComponentImageCache：本模块已有 GPU 常驻分层缓存，
    //   直接走 OpenGLContext::CachedImage FBO 脏区合成，杜绝 4K 全屏下 32MB 整图上传。
    syncBackdropMode();

    themeSubToken = PinkXP::subscribeThemeChanged ([this]()
    {
        syncBackdropMode();
        repaint();
    });

    chromaRevealToken = PinkXP::subscribeChromaRevealChanged ([this] (juce::Component* prev, juce::Component* next)
    {
        if (prev == this || next == this || next == nullptr)
        {
            syncBackdropMode();
            repaint();
        }
    });
}

SystemMonitorModule::~SystemMonitorModule()
{
    if (chromaRevealToken >= 0)
    {
        PinkXP::unsubscribeChromaRevealChanged (chromaRevealToken);
        chromaRevealToken = -1;
    }

    if (themeSubToken >= 0)
    {
        PinkXP::unsubscribeThemeChanged (themeSubToken);
        themeSubToken = -1;
    }

    stopTimer();

    if (subscribed)
        sampler->unsubscribe (this);
}

void SystemMonitorModule::syncBackdropMode()
{
    // ModulePanel owns opacity, including during preview, dragging and focus mode.
    y2k::ui::setGlSafeImageCache (*this, false);
    invalidateCaches();
}

void SystemMonitorModule::invalidateCaches() noexcept
{
    staticBackdropImage_         = {};
    staticBackdropBounds_        = {};
    staticBackdropScale_         = 0.0f;
    staticBackdropAppearanceGen_ = 0;
    staticBackdropFontGen_       = 0;
    staticBackdropStyle_         = -1;
    for (auto& r : ringCache_)      r.reset();
    for (auto& h : historyCache_)   h.reset();
    coreStripCache_.reset();
    for (auto& t : valueTextCache_) t.reset();
    for (auto& t : subTextCache_)   t.reset();
    infoBarTextCache_.reset();
    compactLayoutCache_.valid = false;
    hasPaintedDirtyBaseline_  = false;
    cardTileRect_.fill ({});
    cardRingRect_.fill ({});
    cardHistoryRect_.fill ({});
    cardHistoryCoresOnly_.fill (false);
    lastCoreRowRect_ = {};
    lastInfoBarRect_ = {};
    lastInfoBarText_.clear();
    lastCoreHash_ = 0;
    for (auto& s : lastItemVisual_)
        s = ItemVisualState{};
}

juce::uint32 SystemMonitorModule::enabledBitmask() const noexcept
{
    juce::uint32 mask = 0;
    for (int i = 0; i < numItems; ++i)
        if (itemShown ((Item) i))
            mask |= (1u << (unsigned) i);
    return mask;
}

juce::uint32 SystemMonitorModule::subBitmask (const std::vector<View>& views) const noexcept
{
    juce::uint32 mask = 0;
    for (const auto& v : views)
        if (v.sub.isNotEmpty())
            mask |= (1u << (unsigned) v.item);
    return mask;
}

juce::uint32 SystemMonitorModule::wantedMetricsMask() const noexcept
{
    juce::uint32 mask = 0;
    for (int i = 0; i < numItems; ++i)
    {
        if (! enabled[(size_t) i])
            continue;
        mask |= (1u << static_cast<juce::uint32> (kItems[i].metric));
        if (i == itemNet)
            mask |= (1u << static_cast<juce::uint32> (Metric::netUp));
    }
    return mask != 0 ? mask : 0xFFFFFFFFu;
}

void SystemMonitorModule::updateSubscription()
{
    const bool want = isVisuallyActiveInWorkspace();
    const juce::uint32 wantMask = wantedMetricsMask();

    if (want)
    {
        if (! subscribed || subscribedMask_ != wantMask || std::abs (subscribedInterval_ - intervalSec) > 1.0e-4)
        {
            detail_sysmon::subscribeSampler (*sampler, this, intervalSec, wantMask);
            subscribed          = true;
            subscribedMask_     = wantMask;
            subscribedInterval_ = intervalSec;
        }
    }
    else if (subscribed)
    {
        sampler->unsubscribe (this);
        subscribed      = false;
        subscribedMask_ = 0;
    }
}

bool SystemMonitorModule::itemShown (Item i) const noexcept
{
    if (! enabled[(size_t) i])
        return false;

    // 电池：采到数据且确认没有电池时自动隐藏
    if (i == itemBattery && snap.serial > 0 && ! snap.hasBattery)
        return false;

    return true;
}

int SystemMonitorModule::historySamples() const
{
    const double interval = juce::jmax (0.5, sampler->getIntervalSec());
    return juce::jlimit (2, y2k::sys::kHistoryLen, (int) std::lround (historySec / interval));
}

juce::String SystemMonitorModule::buildInfoBarText() const
{
    juce::StringArray parts;

    const auto cpu = shortHardwareName (snap.cpuName);
    const auto gpu = shortHardwareName (snap.gpuName);

    if (cpu.isNotEmpty()) parts.add (cpu);
    if (gpu.isNotEmpty()) parts.add (gpu);
    if (Snapshot::isValid (snap.uptimeSec))
        parts.add (y2k::trf ("Uptime {0}", y2k::sys::formatUptime (snap.uptimeSec)));

    if (parts.isEmpty())
        parts.add (y2k::tr ("Collecting system info..."));

    return parts.joinIntoString ("  |  ");
}

juce::uint64 SystemMonitorModule::computeCoreLoadHash() const noexcept
{
    const int n = juce::jlimit (0, y2k::sys::kMaxCores, snap.numCores);
    juce::uint64 h = 14695981039346656037ull;
    auto mix = [&] (juce::uint64 v) noexcept
    {
        h ^= v;
        h *= 1099511628211ull;
    };
    mix ((juce::uint64) n);
    mix ((juce::uint64) (colourByLoad ? 1u : 0u));
    for (int i = 0; i < n; ++i)
    {
        const float f = juce::jlimit (0.0f, 1.0f, snap.coreLoad[(size_t) i] / 100.0f);
        mix ((juce::uint64) juce::roundToInt (f * 200.0f));
    }
    return h;
}

// ----------------------------------------------------------
// 定时器：严格按硬件采样 serial 同步（1Hz，无中间缓动帧 + 独立分卡局部脏区重绘）
// ----------------------------------------------------------
void SystemMonitorModule::timerCallback()
{
    updateSubscription();

    if (! subscribed)
        return;

    const auto serial = sampler->getSerial();
    if (serial == lastSerial)
        return;

    const bool firstSampleArrived = (lastSerial == 0);
    lastSerial = serial;
    snap = sampler->getLatest();

    // 网络曲线量程：最近历史峰值 × 1.15，上涨立即跟随、回落缓慢
    if (enabled[itemNet])
    {
        const int n = historySamples();
        sampler->copyHistory (Metric::netDown, histA, n);
        sampler->copyHistory (Metric::netUp,   histB, n);

        float peak = 0.0f;
        for (float v : histA) if (std::isfinite (v)) peak = juce::jmax (peak, v);
        for (float v : histB) if (std::isfinite (v)) peak = juce::jmax (peak, v);

        const float target = juce::jmax (64.0f * 1024.0f, peak * 1.15f);
        netScale = target > netScale ? target : netScale + (target - netScale) * 0.15f;
    }

    const auto views = buildViews();
    for (int i = 0; i < numItems; ++i)
    {
        targetFrac[(size_t) i] = -1.0f;
        shownFrac[(size_t) i]  = 0.0f;
    }
    for (const auto& v : views)
    {
        targetFrac[(size_t) v.item] = v.frac;
        shownFrac[(size_t) v.item]  = (v.frac >= 0.0f) ? v.frac : 0.0f;
    }

    const auto newInfoText = (infoBar && (isThemeExclusive() || style != Style::compact)) ? buildInfoBarText() : juce::String();
    const auto newCoreHash = (perCore && snap.numCores > 0) ? computeCoreLoadHash() : (juce::uint64) 0;

    std::array<ItemVisualState, numItems> nextVisual {};
    for (const auto& v : views)
    {
        auto& st = nextVisual[(size_t) v.item];
        st.available = v.available;
        st.quantFrac = (v.available && v.frac >= 0.0f)
                           ? juce::roundToInt (juce::jlimit (0.0f, 1.0f, v.frac) * 512.0f)
                           : -1;
        st.value     = v.value;
        st.sub       = v.sub;
        st.colour    = v.colour;
    }

    if (! isVisuallyActiveInWorkspace())
    {
        lastItemVisual_          = std::move (nextVisual);
        lastInfoBarText_         = newInfoText;
        lastCoreHash_            = newCoreHash;
        hasPaintedDirtyBaseline_ = false;
        return;
    }

    const auto contentClip = getContentBounds();
    const auto enMask      = enabledBitmask();
    const auto sMask       = subBitmask (views);
    const bool hasCoresNow = (snap.numCores > 0);
    const bool hasBatNow   = (snap.serial > 0 && snap.hasBattery);

    const bool canPartialRepaint = ! isThemeExclusive()
                                && ! firstSampleArrived
                                && hasPaintedDirtyBaseline_
                                && ! hitTiles.empty()
                                && lastPaintedBounds_      == contentClip
                                && lastPaintedStyle_       == style
                                && lastPaintedEnabledMask_ == enMask
                                && lastPaintedSubMask_     == sMask
                                && lastPaintedHasCores_    == hasCoresNow
                                && lastPaintedHasBattery_  == hasBatNow
                                && lastPaintedInfoBar_     == infoBar
                                && lastPaintedPerCore_     == perCore;

    if (! canPartialRepaint)
    {
        lastItemVisual_          = std::move (nextVisual);
        lastInfoBarText_         = newInfoText;
        lastCoreHash_            = newCoreHash;
        hasPaintedDirtyBaseline_ = false;
        repaintFrameContent();
        return;
    }

    // Compact 样式若某项字符宽度模板变化（如 9% → 10%），行排布可能平移 → 走整区重绘
    if (style == Style::compact)
    {
        bool widthShifted = false;
        for (const auto& v : views)
        {
            const auto& prev = lastItemVisual_[(size_t) v.item];
            if (makeWidthStableKey (v.value) != makeWidthStableKey (prev.value))
            {
                widthShifted = true;
                break;
            }
        }
        if (widthShifted)
        {
            lastItemVisual_          = std::move (nextVisual);
            lastInfoBarText_         = newInfoText;
            lastCoreHash_            = newCoreHash;
            hasPaintedDirtyBaseline_ = false;
            repaintFrameContent();
            return;
        }
    }

    // 独立逐区 repaint(r)：不合并大包围盒，让 OpenGLContext::CachedImage 保持分散小脏矩形
    auto enqueueRepaint = [&] (juce::Rectangle<int> r)
    {
        r = r.getIntersection (contentClip);
        if (! r.isEmpty())
            repaint (r);
    };

    if (infoBar && style != Style::compact && ! lastInfoBarRect_.isEmpty() && newInfoText != lastInfoBarText_)
        enqueueRepaint (lastInfoBarRect_.expanded (1));

    const int cardPad = (PinkXP::getSkinTokens().dialFinish == PinkXP::DialFinish::neonRings) ? 4 : 1;

    for (const auto& v : views)
    {
        const size_t idx = (size_t) v.item;
        const auto& prev = lastItemVisual_[idx];
        const auto& next = nextVisual[idx];

        const bool primaryChanged = (prev.available != next.available)
                                 || (prev.quantFrac != next.quantFrac)
                                 || (prev.value     != next.value)
                                 || (prev.sub       != next.sub)
                                 || (prev.colour    != next.colour);

        if (style == Style::cards)
        {
            if (primaryChanged)
            {
                auto dirty = cardTileRect_[idx];
                if (! cardRingRect_[idx].isEmpty())
                    dirty = dirty.isEmpty() ? cardRingRect_[idx] : dirty.getUnion (cardRingRect_[idx]);
                if (! dirty.isEmpty())
                    enqueueRepaint (dirty.expanded (cardPad));
            }
            else if (! cardHistoryRect_[idx].isEmpty())
            {
                // 环与数值未变：仅局部刷新底部 ≤22px 迷你历史条或每核条
                if (cardHistoryCoresOnly_[idx])
                {
                    if (newCoreHash != lastCoreHash_)
                        enqueueRepaint (cardHistoryRect_[idx].expanded (1));
                }
                else if (v.available || (v.item == itemCpu && perCore && hasCoresNow && newCoreHash != lastCoreHash_))
                {
                    enqueueRepaint (cardHistoryRect_[idx].expanded (1));
                }
            }
        }
        else if (style == Style::bars)
        {
            if (primaryChanged && ! cardTileRect_[idx].isEmpty())
                enqueueRepaint (cardTileRect_[idx].expanded (1));

            if (v.item == itemCpu && perCore && hasCoresNow
                && ! lastCoreRowRect_.isEmpty() && newCoreHash != lastCoreHash_)
            {
                enqueueRepaint (lastCoreRowRect_.expanded (1));
            }
        }
        else if (style == Style::graphs)
        {
            if ((v.available || primaryChanged) && ! cardTileRect_[idx].isEmpty())
                enqueueRepaint (cardTileRect_[idx].expanded (1));
        }
        else // Style::compact
        {
            if (primaryChanged && ! cardTileRect_[idx].isEmpty())
                enqueueRepaint (cardTileRect_[idx].expanded (1));
        }
    }

    lastItemVisual_  = std::move (nextVisual);
    lastInfoBarText_ = newInfoText;
    lastCoreHash_    = newCoreHash;
}

// ----------------------------------------------------------
// 读数 → 视图
// ----------------------------------------------------------
juce::String SystemMonitorModule::formatTemp (float c) const
{
    if (! Snapshot::hasTemp (c))
        return "N/A";

    if (fahrenheit)
        return juce::String (juce::roundToInt (c * 9.0f / 5.0f + 32.0f)) + juce::String::fromUTF8 ("\xc2\xb0" "F");

    return juce::String (juce::roundToInt (c)) + juce::String::fromUTF8 ("\xc2\xb0" "C");
}

juce::Colour SystemMonitorModule::levelColour (Item item, float frac, float raw) const
{
    const auto accent = moduleAccent (PinkXP::pink500, .38f + .5f * (std::isfinite (frac) ? frac : 0.f));

    if (! colourByLoad)
        return accent;

    switch (item)
    {
        case itemCpuTemp:
        case itemGpuTemp:
            if (! std::isfinite (raw)) return accent;
            return raw >= 85.0f ? PinkXP::danger : raw >= 70.0f ? PinkXP::warn : accent;

        case itemBattery:
            if (snap.charging) return PinkXP::ok;
            return raw <= 15.0f ? PinkXP::danger : raw <= 30.0f ? PinkXP::warn : accent;

        case itemNet:
            return accent;

        default:
            return frac >= 0.85f ? PinkXP::danger : frac >= 0.60f ? PinkXP::warn : accent;
    }
}

std::vector<SystemMonitorModule::View> SystemMonitorModule::buildViews() const
{
    std::vector<View> out;
    out.reserve (numItems);

    const auto& s = snap;

    auto pctText = [] (float p) { return juce::String (juce::roundToInt (p)) + "%"; };

    for (int i = 0; i < numItems; ++i)
    {
        const auto item = (Item) i;
        if (! itemShown (item))
            continue;

        View v;
        v.item   = item;
        v.label  = kItems[i].label;
        v.metric = kItems[i].metric;
        v.value  = "--";

        float raw = std::numeric_limits<float>::quiet_NaN();

        switch (item)
        {
            case itemCpu:
                if (Snapshot::isValid (s.cpuLoad))
                {
                    raw = s.cpuLoad;
                    v.value = pctText (raw);
                    v.frac  = raw / 100.0f;
                    v.available = true;
                }
                if (s.cpuMHz > 0.0f)
                    v.sub = juce::String (s.cpuMHz / 1000.0f, 2) + " GHz";
                else if (s.numCores > 0)
                    v.sub = y2k::trf ("{0} threads", s.numCores);
                break;

            case itemCpuTemp:
            case itemGpuTemp:
            {
                const bool cpu = item == itemCpuTemp;
                const float c  = cpu ? s.cpuTempC : s.gpuTempC;
                const auto& src = cpu ? s.cpuTempSource : s.gpuTempSource;

                if (Snapshot::hasTemp (c))
                {
                    raw = c;
                    v.value = formatTemp (c);
                    v.frac  = tempToFrac (c);
                    v.available = true;
                    v.sub = y2k::trf ("via {0}", src);
                }
                else
                {
                    v.value = s.serial > 0 ? "N/A" : "--";
                    if (s.serial > 0)
                        v.sub = y2k::tr ("no sensor");
                }
                break;
            }

            case itemGpu:
                if (Snapshot::isValid (s.gpuLoad))
                {
                    raw = s.gpuLoad;
                    v.value = pctText (raw);
                    v.frac  = raw / 100.0f;
                    v.available = true;
                }
                v.sub = shortHardwareName (s.gpuName);
                break;

            case itemRam:
            {
                const float p = s.metricValue (Metric::ram);
                if (std::isfinite (p))
                {
                    raw = p;
                    v.value = pctText (p);
                    v.frac  = p / 100.0f;
                    v.available = true;
                    v.sub = y2k::sys::formatBytesShort (s.ramUsed) + " / " + y2k::sys::formatBytesShort (s.ramTotal);
                }
                break;
            }

            case itemVram:
            {
                const float p = s.metricValue (Metric::vram);
                if (std::isfinite (p))
                {
                    raw = p;
                    v.value = pctText (p);
                    v.frac  = p / 100.0f;
                    v.available = true;
                    v.sub = y2k::sys::formatBytesShort (s.vramUsed) + " / " + y2k::sys::formatBytesShort (s.vramTotal);
                }
                else if (Snapshot::isValid (s.vramUsed))
                {
                    // 统一内存（Apple Silicon）：只有占用量，没有独立总量
                    v.value = y2k::sys::formatBytesShort (s.vramUsed);
                    v.available = true;
                    v.sub = y2k::tr ("shared memory");
                }
                else if (s.serial > 0)
                {
                    v.value = "N/A";
                }
                break;
            }

            case itemDisk:
                if (Snapshot::isValid (s.diskActive))
                {
                    raw = s.diskActive;
                    v.value = pctText (raw);
                    v.frac  = raw / 100.0f;
                    v.available = true;
                }
                if (Snapshot::isValid (s.diskReadBps))
                    v.sub = "R " + y2k::sys::formatBytesShort (s.diskReadBps)
                          + "  W " + y2k::sys::formatBytesShort (s.diskWriteBps);
                break;

            case itemNet:
                v.dualSeries = true;
                if (Snapshot::isValid (s.netDownBps))
                {
                    raw = (float) s.netDownBps;
                    v.value = y2k::sys::formatBytesShort (s.netDownBps) + "/s";
                    v.frac  = juce::jlimit (0.0f, 1.0f, raw / juce::jmax (1.0f, netScale));
                    v.available = true;
                    v.sub = y2k::trf ("UP {0}/s", y2k::sys::formatBytesShort (s.netUpBps));
                }
                break;

            case itemBattery:
                if (s.hasBattery && Snapshot::isValid (s.batteryPct))
                {
                    raw = s.batteryPct;
                    v.value = pctText (raw);
                    v.frac  = raw / 100.0f;
                    v.available = true;
                    v.sub = y2k::tr (s.charging ? "Charging" : (s.onAcPower ? "Plugged in" : "On battery"));
                }
                break;

            case numItems:
                break;
        }

        v.colour = levelColour (item, v.frac, raw);
        out.push_back (v);
    }

    return out;
}

float SystemMonitorModule::historyLo (const View& v) const
{
    return v.metric == Metric::cpuTemp || v.metric == Metric::gpuTemp ? kTempLo : 0.0f;
}

float SystemMonitorModule::historyHi (const View& v) const
{
    if (v.metric == Metric::cpuTemp || v.metric == Metric::gpuTemp) return kTempHi;
    if (v.metric == Metric::netDown || v.metric == Metric::netUp)   return juce::jmax (1.0f, netScale);
    return 100.0f;
}

juce::String SystemMonitorModule::shortHardwareName (const juce::String& name)
{
    auto s = name;

    for (auto* junk : { "(R)", "(TM)", "(tm)", "(r)", "Processor", "CPU", "Graphics Adapter" })
        s = s.replace (junk, "");

    if (s.contains ("@"))
        s = s.upToFirstOccurrenceOf ("@", false, false);

    s = s.replace ("NVIDIA ", "").replace ("GeForce ", "").replace ("AMD Radeon", "Radeon")
         .replace ("-Core", "-core").replace ("  ", " ").trim();

    // "AMD Ryzen 7 5800X 8-core" → 去掉 "N-core" 尾巴
    const auto lastWord = s.fromLastOccurrenceOf (" ", false, false);
    if (lastWord.endsWithIgnoreCase ("-core"))
        s = s.upToLastOccurrenceOf (" ", false, false).trim();

    return s;
}

// ----------------------------------------------------------
// 网格切分：在给定区域里放 count 块，选"每块最大且接近 4:3"的列数
// ----------------------------------------------------------
std::vector<juce::Rectangle<int>> SystemMonitorModule::gridTiles (juce::Rectangle<int> area, int count, int gap)
{
    std::vector<juce::Rectangle<int>> out;
    if (count <= 0 || area.isEmpty())
        return out;

    int bestCols = 1;
    float bestScore = -1.0f;

    for (int cols = 1; cols <= count; ++cols)
    {
        const int rows = (count + cols - 1) / cols;
        const float w = ((float) area.getWidth()  - (float) (gap * (cols - 1))) / (float) cols;
        const float h = ((float) area.getHeight() - (float) (gap * (rows - 1))) / (float) rows;
        if (w < 8.0f || h < 8.0f)
            continue;

        const float score = juce::jmin (w, h * 1.35f) - (float) (rows * cols - count) * 2.0f;
        if (score > bestScore)
        {
            bestScore = score;
            bestCols = cols;
        }
    }

    const int rows = (count + bestCols - 1) / bestCols;
    const int rowH = (area.getHeight() - gap * (rows - 1)) / rows;

    int index = 0;
    for (int r = 0; r < rows; ++r)
    {
        const int inRow = juce::jmin (bestCols, count - index);
        const int y = area.getY() + r * (rowH + gap);
        const int colW = (area.getWidth() - gap * (inRow - 1)) / inRow;

        for (int c = 0; c < inRow; ++c)
        {
            const int x = area.getX() + c * (colW + gap);
            const int w = (c == inRow - 1) ? area.getRight() - x : colW;
            const int h = (r == rows - 1) ? area.getBottom() - y : rowH;
            out.emplace_back (x, y, w, h);
            ++index;
        }
    }

    return out;
}

// ----------------------------------------------------------
// Layer C：本地文本位图缓存（SoftwareImageType，紧凑实测宽度，1Hz 变化才重光栅化）
// ----------------------------------------------------------
void SystemMonitorModule::drawCachedFittedText (juce::Graphics& g, CachedTextBox& slot,
                                                const juce::String& text, juce::Rectangle<int> r,
                                                juce::Justification j, float maxH, float minH, int flags,
                                                juce::Colour colour, const juce::String& widthTemplate)
{
    if (r.isEmpty() || text.isEmpty())
        return;

    const float scale   = quantiseDeviceScale (g);
    const auto  fontGen = PinkXP::getFontGeneration();
    const int   justBits = j.getFlags();
    const juce::Rectangle<int> sizeKey (0, 0, r.getWidth(), r.getHeight());

    const bool hit = slot.image.isValid()
                  && slot.logicalW > 0
                  && slot.text     == text
                  && slot.sizeKey  == sizeKey
                  && std::abs (slot.scale - scale) < 1.0e-3f
                  && std::abs (slot.maxH  - maxH)  < 0.15f
                  && std::abs (slot.minH  - minH)  < 0.15f
                  && slot.flags    == flags
                  && slot.justBits == justBits
                  && slot.colour   == colour
                  && slot.fontGen  == fontGen;

    if (! hit)
    {
        const auto& measureStr = widthTemplate.isNotEmpty() ? widthTemplate : text;
        const auto  font       = PinkXP::fitFontToHeight (
            fitFont (measureStr, (float) r.getWidth() - 2.0f, maxH, minH, flags),
            (float) juce::jmax (1, r.getHeight()));

        // 按文本实测宽度裁剪缓存宽度（<= r.getWidth()），避免全屏 4K infoBar（~3800px）触发 >2048 退化
        const float textW  = juce::GlyphArrangement::getStringWidth (font, text);
        const int   tightW = juce::jlimit (1, r.getWidth(), (int) std::ceil (textW) + 6);
        const int   pw     = juce::jmax (1, (int) std::ceil ((float) tightW        * scale));
        const int   ph     = juce::jmax (1, (int) std::ceil ((float) r.getHeight() * scale));

        if (pw > 2048 || ph > 512)
        {
            g.setColour (colour);
            g.setFont (font);
            g.drawText (text, r, j, true);
            return;
        }

        juce::Image img (juce::Image::ARGB, pw, ph, true, juce::SoftwareImageType());
        {
            juce::Graphics tg (img);
            if (scale != 1.0f)
                tg.addTransform (juce::AffineTransform::scale (scale));
            tg.setColour (colour);
            tg.setFont (font);
            tg.drawText (text, 0, 0, tightW, r.getHeight(), j, true);
        }
        slot.image    = std::move (img);
        slot.text     = text;
        slot.sizeKey  = sizeKey;
        slot.logicalW = tightW;
        slot.scale    = scale;
        slot.maxH     = maxH;
        slot.minH     = minH;
        slot.flags    = flags;
        slot.justBits = justBits;
        slot.colour   = colour;
        slot.fontGen  = fontGen;
    }

    int drawX = r.getX();
    if (j.testFlags (juce::Justification::right))
        drawX = r.getRight() - slot.logicalW;
    else if (j.testFlags (juce::Justification::horizontallyCentred))
        drawX = r.getX() + (r.getWidth() - slot.logicalW) / 2;

    blitScaledImage (g, slot.image, drawX, r.getY(), scale);
}

// ----------------------------------------------------------
// Layer B：每卡动态分段环形表位图缓存（SoftwareImageType，GPU 常驻，零 60Hz strokePath 网格化）
// ----------------------------------------------------------
void SystemMonitorModule::drawCachedRing (juce::Graphics& g, CachedRingImg& slot,
                                          juce::Point<float> c, float radius, float thickness,
                                          float frac, bool available, juce::Colour colour,
                                          int segments, bool skipStaticTrack)
{
    const int quantFrac = (available && frac >= 0.0f)
                              ? juce::roundToInt (juce::jlimit (0.0f, 1.0f, frac) * 512.0f)
                              : -1;

    // 已烘焙静态底槽且当前无点亮弧段 → 零绘制、不占贴图
    if (skipStaticTrack && quantFrac <= 0)
    {
        if (slot.image.isValid())
            slot.reset();
        return;
    }

    const float ext  = radius + thickness + 2.0f; // 完整覆盖 Neon thickness*2.0 外辉光 + 2px AA 余量
    const int   boxX = (int) std::floor (c.x - ext);
    const int   boxY = (int) std::floor (c.y - ext);
    const int   boxW = juce::jmax (1, (int) std::ceil (c.x + ext) - boxX);
    const int   boxH = juce::jmax (1, (int) std::ceil (c.y + ext) - boxY);

    const float scale  = quantiseDeviceScale (g);
    const int   pw     = juce::jmax (1, (int) std::ceil ((float) boxW * scale));
    const int   ph     = juce::jmax (1, (int) std::ceil ((float) boxH * scale));
    if (pw > 2560 || ph > 2560)
    {
        drawSegmentRing (g, c, radius, thickness, available ? frac : -1.0f, colour, segments, skipStaticTrack);
        return;
    }

    const float localCx = c.x - (float) boxX;
    const float localCy = c.y - (float) boxY;
    const auto  appGen  = PinkXP::getAppearanceGeneration();

    const bool hit = slot.image.isValid()
                  && slot.boxW            == boxW
                  && slot.boxH            == boxH
                  && std::abs (slot.localCx   - localCx)   < 0.05f
                  && std::abs (slot.localCy   - localCy)   < 0.05f
                  && std::abs (slot.radius    - radius)    < 0.05f
                  && std::abs (slot.thickness - thickness) < 0.05f
                  && std::abs (slot.scale     - scale)     < 1.0e-3f
                  && slot.appearanceGen   == appGen
                  && slot.segments        == segments
                  && slot.quantFrac       == quantFrac
                  && slot.colour          == colour
                  && slot.available       == available
                  && slot.skipStaticTrack == skipStaticTrack;

    if (! hit)
    {
        juce::Image img (juce::Image::ARGB, pw, ph, true, juce::SoftwareImageType());
        {
            juce::Graphics rg (img);
            if (scale != 1.0f)
                rg.addTransform (juce::AffineTransform::scale (scale));
            drawSegmentRing (rg, { localCx, localCy }, radius, thickness,
                             available ? frac : -1.0f, colour, segments, skipStaticTrack);
        }
        slot.image           = std::move (img);
        slot.boxW            = boxW;
        slot.boxH            = boxH;
        slot.localCx         = localCx;
        slot.localCy         = localCy;
        slot.radius          = radius;
        slot.thickness       = thickness;
        slot.scale           = scale;
        slot.appearanceGen   = appGen;
        slot.segments        = segments;
        slot.quantFrac       = quantFrac;
        slot.colour          = colour;
        slot.available       = available;
        slot.skipStaticTrack = skipStaticTrack;
    }

    blitScaledImage (g, slot.image, boxX, boxY, scale);
}

// ----------------------------------------------------------
// Layer A：整块静态底图层（面板底 + 外框 + 信息条分割线 + 卡片外壳/标题/分割线/未亮轨道/玻璃穹顶）
// ----------------------------------------------------------
void SystemMonitorModule::rebuildStaticBackdropIfNeeded (juce::Rectangle<int> contentBounds, float scale,
                                                         const std::vector<View>& views)
{
    if (contentBounds.isEmpty() || (PinkXP::isChromaKeySkin() && ! PinkXP::Liquid::keepsBackplate()))
    {
        staticBackdropImage_ = {};
        return;
    }

    const auto appGen      = PinkXP::getAppearanceGeneration();
    const auto fontGen     = PinkXP::getFontGeneration();
    const auto enMask      = enabledBitmask();
    const auto sMask       = subBitmask (views);
    const int  styleInt    = (int) style;
    const bool hasCoresNow = (snap.numCores > 0);
    const bool hasBatNow   = (snap.serial > 0 && snap.hasBattery);

    if (staticBackdropImage_.isValid()
        && staticBackdropBounds_        == contentBounds
        && std::abs (staticBackdropScale_ - scale) < 1.0e-3f
        && staticBackdropAppearanceGen_ == appGen
        && staticBackdropFontGen_       == fontGen
        && staticBackdropStyle_         == styleInt
        && staticBackdropEnabledMask_   == enMask
        && staticBackdropSubMask_       == sMask
        && staticBackdropInfoBar_       == infoBar
        && staticBackdropPerCore_       == perCore
        && staticBackdropHasCores_      == hasCoresNow
        && staticBackdropHasBattery_    == hasBatNow)
    {
        return;
    }

    const int pw = juce::jmax (1, (int) std::ceil ((float) contentBounds.getWidth()  * scale));
    const int ph = juce::jmax (1, (int) std::ceil ((float) contentBounds.getHeight() * scale));
    const auto fmt = PinkXP::isTransparentBackdrop() ? juce::Image::ARGB : juce::Image::RGB;
    juce::Image img (fmt, pw, ph, fmt == juce::Image::ARGB, juce::SoftwareImageType());

    {
        juce::Graphics sg (img);
        if (fmt == juce::Image::RGB)
            sg.fillAll (PinkXP::content);
        sg.addTransform (juce::AffineTransform::translation ((float) -contentBounds.getX(),
                                                             (float) -contentBounds.getY())
                             .scaled (scale));

        const auto& tokens = PinkXP::getSkinTokens();
        PinkXP::Craft::drawPanelWell (sg, contentBounds, PinkXP::content, PinkXP::WellKind::canvas);

        auto area = contentBounds.reduced (4);
        if (area.getWidth() >= 24 && area.getHeight() >= 16)
        {

            if (infoBar && style != Style::compact && area.getHeight() >= 96)
            {
                const int barH = juce::jlimit (10, 14, area.getHeight() / 14);
                const auto infoArea = area.removeFromTop (barH);
                area.removeFromTop (3);

                // 信息条底部分割线（静态）
                if (PinkXP::Millennium::enabled())
                    PinkXP::Millennium::drawDivider (sg, { infoArea.getX(), infoArea.getBottom() + 1,
                                                          infoArea.getWidth(), 2 }, PinkXP::content);
                else if (tokens.frameStyle == PinkXP::FrameStyle::machinedChrome)
                {
                    const bool isDark = PinkXP::content.getPerceivedBrightness() < 0.45f;
                    const int y = infoArea.getBottom() + 1;
                    sg.setColour (PinkXP::dark.withAlpha (isDark ? 0.52f : 0.30f));
                    sg.fillRect (infoArea.getX(), y, infoArea.getWidth(), 1);
                    sg.setColour (PinkXP::hl.interpolatedWith (juce::Colours::white, 0.55f)
                                            .withAlpha (isDark ? 0.22f : 0.62f));
                    sg.fillRect (infoArea.getX(), y + 1, infoArea.getWidth(), 1);
                }
                else if (tokens.frameStyle == PinkXP::FrameStyle::frostedGlass)
                {
                    const bool isDark = PinkXP::content.getPerceivedBrightness() < 0.45f;
                    const int y = infoArea.getBottom() + 1;
                    sg.setColour (isDark ? juce::Colours::white.withAlpha (0.16f)
                                         : juce::Colours::black.withAlpha (0.11f));
                    sg.fillRect (infoArea.getX(), y, infoArea.getWidth(), 1);
                }
                else if (tokens.frameStyle == PinkXP::FrameStyle::neonTube)
                {
                    const int y = infoArea.getBottom() + 1;
                    sg.setColour (PinkXP::sel.withAlpha (0.18f));
                    sg.fillRect (infoArea.getX(), y - 1, infoArea.getWidth(), 3);
                    sg.setColour (PinkXP::sel.withAlpha (0.58f));
                    sg.fillRect (infoArea.getX(), y, infoArea.getWidth(), 1);
                }
                else if (tokens.frameStyle == PinkXP::FrameStyle::crtPhosphor)
                {
                    const int y = infoArea.getBottom() + 1;
                    sg.setColour (PinkXP::sel.withAlpha (0.46f));
                    sg.fillRect (infoArea.getX(), y, infoArea.getWidth(), 1);
                }
                else
                {
                    PinkXP::Craft::drawGridLine (sg, (float) infoArea.getX(), (float) (infoArea.getBottom() + 1),
                                                 (float) infoArea.getRight(), (float) (infoArea.getBottom() + 1),
                                                 false, PinkXP::ink);
                }
            }

            if (! views.empty())
            {
                const bool isChromeTile  = (tokens.frameStyle == PinkXP::FrameStyle::machinedChrome);
                const bool isGlassTile   = (tokens.frameStyle == PinkXP::FrameStyle::frostedGlass);
                const bool isNeonTile    = (tokens.frameStyle == PinkXP::FrameStyle::neonTube);
                const bool isCrtTile     = (tokens.frameStyle == PinkXP::FrameStyle::crtPhosphor);
                const bool isDarkContent = PinkXP::content.getPerceivedBrightness() < 0.48f;
                const auto panelSurf     = PinkXP::Craft::panelSurfaceColour();

                if (style == Style::cards)
                {
                    const auto tiles = gridTiles (area, (int) views.size(), 4);
                    const auto cardFill = isChromeTile
                                              ? PinkXP::content.interpolatedWith (panelSurf, 0.42f)
                                          : isNeonTile
                                              ? (isDarkContent ? PinkXP::content.interpolatedWith (juce::Colours::black, 0.14f)
                                                               : PinkXP::content.interpolatedWith (panelSurf, 0.25f))
                                          : isCrtTile
                                              ? PinkXP::content
                                          : (tokens.frameStyle == PinkXP::FrameStyle::modernStudio || isGlassTile)
                                              ? PinkXP::content.interpolatedWith (panelSurf, 0.36f)
                                              : PinkXP::content.interpolatedWith (panelSurf, 0.25f);
                    const auto cardInk = PinkXP::readableInkOn (cardFill);

                    for (size_t i = 0; i < tiles.size() && i < views.size(); ++i)
                    {
                        const auto& v    = views[i];
                        const auto  tile = tiles[i];
                        PinkXP::Millennium::Readout::panel (sg, tile, cardFill);

                        auto inner = tile.reduced (5, 4);
                        if (inner.getWidth() < 16 || inner.getHeight() < 16)
                            continue;

                        const int labelH = juce::jlimit (8, 13, inner.getHeight() / 6);
                        auto labelRow = inner.removeFromTop (labelH);
                        drawMonitorLabel (sg, labelRow, v.label, cardInk,
                                          (isChromeTile || isNeonTile || isCrtTile) ? .80f : .68f);

                        if (inner.getHeight() >= 54)
                        {
                            const int ruleY = labelRow.getBottom();
                            if (PinkXP::Millennium::enabled())
                                PinkXP::Millennium::drawDivider (sg, { inner.getX(), ruleY, inner.getWidth(), 2 }, cardFill);
                            else if (isChromeTile)
                            {
                                const bool isDark = cardFill.getPerceivedBrightness() < 0.45f;
                                sg.setColour (PinkXP::dark.withAlpha (isDark ? 0.42f : 0.24f));
                                sg.fillRect (inner.getX(), ruleY, inner.getWidth(), 1);
                                sg.setColour (PinkXP::hl.interpolatedWith (juce::Colours::white, 0.55f)
                                                        .withAlpha (isDark ? 0.18f : 0.52f));
                                sg.fillRect (inner.getX(), ruleY + 1, inner.getWidth(), 1);
                            }
                            else if (isNeonTile)
                            {
                                sg.setColour (PinkXP::Craft::readableAccentOn (PinkXP::sel, cardFill, 2.5f).withAlpha (0.48f));
                                sg.fillRect (inner.getX(), ruleY, inner.getWidth(), 1);
                            }
                            else if (isCrtTile)
                            {
                                sg.setColour (PinkXP::Craft::readableAccentOn (PinkXP::sel, cardFill, 2.5f).withAlpha (0.40f));
                                sg.fillRect (inner.getX(), ruleY, inner.getWidth(), 1);
                            }
                        }
                        inner.removeFromTop (2);

                        const bool wide = inner.getWidth() > (int) ((float) inner.getHeight() * 1.7f);
                        juce::Rectangle<int> ringArea;
                        if (wide)
                        {
                            ringArea = inner.removeFromLeft (inner.getHeight());
                        }
                        else
                        {
                            if (inner.getHeight() >= 100)
                                inner.removeFromBottom (juce::jlimit (12, 22, inner.getHeight() / 6));
                            const int subH = (v.sub.isNotEmpty() && inner.getHeight() >= 46)
                                                 ? juce::jlimit (8, 11, inner.getHeight() / 7)
                                                 : 0;
                            inner.removeFromBottom (subH);
                            ringArea = inner;
                        }

                        const float d = (float) juce::jmin (ringArea.getWidth(), ringArea.getHeight());
                        if (d >= 14.0f)
                        {
                            const auto  c         = ringArea.toFloat().getCentre().translated (0.0f, d * 0.04f);
                            const float thickness = juce::jmax (2.5f, d * 0.10f);
                            const float radius    = d * 0.5f - thickness * 0.5f - 1.0f;
                            const int   segments  = d >= 70.0f ? 28 : (d >= 40.0f ? 20 : 14);

                            drawSegmentRingStatic (sg, c, radius, thickness, segments);

                            const float inner2 = radius - thickness * 0.5f;
                            if (d >= 34.0f && inner2 > 6.0f)
                            {
                                if (isChromeTile && d >= 38.0f)
                                {
                                    const bool isDark = cardFill.getPerceivedBrightness() < 0.45f;
                                    const float rInner = inner2 - 1.5f;
                                    sg.setColour (PinkXP::hl.interpolatedWith (juce::Colours::white, 0.50f)
                                                            .withAlpha (isDark ? 0.16f : 0.42f));
                                    sg.drawEllipse (c.x - rInner, c.y - rInner, rInner * 2.0f, rInner * 2.0f, 0.75f);
                                }
                                else if (isGlassTile)
                                {
                                    PinkXP::Liquid::drawDialLight (sg, c, inner2 - 1.5f);
                                }
                            }
                        }
                    }
                }
                else if (style == Style::bars)
                {
                    const auto barInk = PinkXP::readableInkOn (PinkXP::content);
                    forEachMonitorBar (area, views, itemCpu, perCore ? snap.numCores : 0,
                                       [&] (const View& v, const MonitorBarRow& r)
                    {
                        sg.setColour (barInk.withAlpha (0.72f));
                        drawFitted (sg, y2k::tr (v.label), r.label, juce::Justification::centredLeft,
                                    juce::jlimit (6.f, 12.f, r.bounds.getHeight() * .7f), 6.f, juce::Font::bold);
                        drawSegmentBarStatic (sg, r.bar);
                    });
                }
                else if (style == Style::graphs)
                {
                    const auto tiles = gridTiles (area, (int) views.size(), 4);
                    const auto cardFill = isChromeTile
                                              ? PinkXP::content.interpolatedWith (panelSurf, 0.40f)
                                          : isNeonTile
                                              ? (isDarkContent ? PinkXP::content.interpolatedWith (juce::Colours::black, 0.14f)
                                                               : PinkXP::content.interpolatedWith (panelSurf, 0.22f))
                                          : isCrtTile
                                              ? PinkXP::content
                                          : (tokens.frameStyle == PinkXP::FrameStyle::modernStudio || isGlassTile)
                                              ? PinkXP::content.interpolatedWith (panelSurf, 0.30f)
                                              : PinkXP::content.interpolatedWith (panelSurf, 0.16f);
                    const auto cardInk = PinkXP::readableInkOn (cardFill);

                    for (size_t i = 0; i < tiles.size() && i < views.size(); ++i)
                    {
                        const auto& v    = views[i];
                        const auto  tile = tiles[i];
                        PinkXP::Millennium::Readout::panel (sg, tile, cardFill);

                        auto inner = tile.reduced (4, 3);
                        if (inner.getHeight() < 14)
                            continue;
                        const int headH = juce::jlimit (8, 14, inner.getHeight() / 5);
                        auto head = inner.removeFromTop (headH);
                        const int valueW = juce::jmax (head.getWidth() / 2, 24);
                        head.removeFromRight (valueW);

                        drawMonitorLabel (sg, head, v.label, cardInk, .68f);
                    }
                }
            }
        }
    }

    staticBackdropImage_         = std::move (img);
    staticBackdropBounds_        = contentBounds;
    staticBackdropScale_         = scale;
    staticBackdropAppearanceGen_ = appGen;
    staticBackdropFontGen_       = fontGen;
    staticBackdropStyle_         = styleInt;
    staticBackdropEnabledMask_   = enMask;
    staticBackdropSubMask_       = sMask;
    staticBackdropInfoBar_       = infoBar;
    staticBackdropPerCore_       = perCore;
    staticBackdropHasCores_      = hasCoresNow;
    staticBackdropHasBattery_    = hasBatNow;
}

// ----------------------------------------------------------
// 绘制
// ----------------------------------------------------------
void SystemMonitorModule::paintContent (juce::Graphics& g, juce::Rectangle<int> contentBounds)
{
    const auto& tokens    = PinkXP::getSkinTokens();
    const bool  chromaKey = tokens.isChromaKey && ! PinkXP::Liquid::keepsBackplate();
    const auto  views     = buildViews();
    const float scale     = quantiseDeviceScale (g);

    bool hasStatic = false;
    if (! isThemeExclusive() && ! chromaKey && ! PinkXP::isInteractiveWindowResizeActive())
    {
        rebuildStaticBackdropIfNeeded (contentBounds, scale, views);
        if (staticBackdropImage_.isValid())
        {
            hasStatic = true;
            blitScaledImage (g, staticBackdropImage_, contentBounds.getX(), contentBounds.getY(), scale);
        }
    }

    if (! hasStatic)
    {
        if (PinkXP::isGreenScreenBackdrop())
        {
            g.setColour (PinkXP::chromaKeyGreen());
            g.fillRect (contentBounds);
        }
        else if (! PinkXP::shouldHideModuleBackplate())
        {
            PinkXP::Craft::drawPanelWell (g, contentBounds, PinkXP::content, PinkXP::WellKind::canvas);
        }
    }

    const auto canvasInner = contentBounds.reduced (2);
    auto area = contentBounds.reduced (4);
    if (area.getWidth() < 24 || area.getHeight() < 16)
        return;

    hitTiles.clear();
    cardTileRect_.fill ({});
    cardRingRect_.fill ({});
    cardHistoryRect_.fill ({});
    cardHistoryCoresOnly_.fill (false);
    lastCoreRowRect_ = {};
    lastInfoBarRect_ = {};

    if (infoBar && (isThemeExclusive() || style != Style::compact) && area.getHeight() >= 96)
    {
        const int barH = juce::jlimit (10, 14, area.getHeight() / 14);
        lastInfoBarRect_ = area.removeFromTop (barH);
        if (g.getClipBounds().intersects (lastInfoBarRect_.expanded (2)))
            paintInfoBar (g, lastInfoBarRect_, hasStatic);
        area.removeFromTop (3);
    }

    if (views.empty())
    {
        g.setColour (PinkXP::readableInkOn (PinkXP::content).withAlpha (0.50f));
        drawFitted (g, y2k::tr ("Nothing selected - open the gear menu"), area,
                    juce::Justification::centred, 11.0f, 7.0f, juce::Font::plain);
        PinkXP::Craft::drawCanvasFinishOverlay (g, canvasInner);
        hasPaintedDirtyBaseline_ = false;
        return;
    }

    if (isThemeExclusive())
    {
        auto tiles=gridTiles(area,(int)views.size(),4);
        for (size_t i=0; i<views.size() && i<tiles.size(); ++i)
        {
            const auto& v=views[i]; auto tile=tiles[i].reduced(1);
            const auto ink=PinkXP::readableInkOn(PinkXP::content);
            const auto color=y2k::exclusive::pigment(v.available?v.colour:ink.withAlpha(.55f));
            if (tile.isEmpty()) continue;
            // Register every tile before clipping so partial repaints keep hover and toy targets.
            hitTiles.emplace_back (v.item, tile);
            cardTileRect_[(size_t) v.item] = tile;
            juce::Graphics::ScopedSaveState scoped(g);
            if(!g.reduceClipRegion(tile))continue;
            if (!PinkXP::shouldHideModuleBackplate())
            {
                g.setColour(PinkXP::content.interpolatedWith(color,.06f));
                g.fillRect(tile);
                g.setColour(color.withAlpha(.55f));
                g.fillRect(tile.removeFromLeft(2));
            }
            tile.reduce(3,1);
            auto line=tile.removeFromTop(juce::jmin(17,tile.getHeight()/3));
            const int theme = y2k::exclusive::index();
            if (line.getHeight() > 10 && line.getWidth() > 64)
            {
                // The device name and its silhouette are static. Temperatures
                // share the scale of their load readout but not its glyph.
                const auto mark = line.removeFromRight (16).getCentre().toFloat();
                const float x = mark.x, y = mark.y;
                g.setColour (color);
                if (v.item == itemCpuTemp || v.item == itemGpuTemp)
                {
                    g.drawRoundedRectangle (x-1.5f,y-5.f,3.f,8.f,1.5f,1.f);
                    g.fillEllipse (x-3.f,y,6.f,6.f);
                    if (v.available) g.fillRect (x-.65f,y-4.f*v.frac,1.3f,4.f*v.frac+1);
                }
                else if (v.item == itemCpu || v.item == itemGpu)
                {
                    g.drawRect (x-4,y-4,8.f,8.f,1.f);
                    for (int j : { -2, 0, 2 })
                    {
                        g.fillRect (x-6,y+j,2.f,1.f);
                        g.fillRect (x+4,y+j,2.f,1.f);
                    }
                    if (v.item == itemCpu) g.fillRect (x-2,y-2,4.f,4.f);
                    else g.drawEllipse (x-2,y-2,4.f,4.f,1.f);
                }
                else if (v.item == itemNet)
                {
                    for (int direction : { -1, 1 })
                    {
                        const auto a = x + direction*3.f;
                        g.fillRect (a-.6f,y-4,1.2f,8.f);
                        y2k::exclusive::wedge (g,a-3,y+direction,a+3,y+direction,a,y+direction*5);
                    }
                }
                else if (v.item == itemRam || v.item == itemVram || v.item == itemBattery)
                {
                    g.drawRect (x-6,y-3,12.f,6.f,1.f);
                    if (v.available) g.fillRect (x-4,y-1,8.f*v.frac,2.f);
                    if (v.item == itemBattery) g.fillRect (x+6,y-1,2.f,2.f);
                    else for (int j : { -4,-2,0,2,4 }) g.fillRect (x+j,y+3,1.f,2.f);
                }
                else
                {
                    g.drawEllipse (x-5,y-5,10.f,10.f,1.5f);
                    g.fillEllipse (x-1.5f,y-1.5f,3.f,3.f);
                }
            }
            g.setColour(ink);
            drawFitted(g,y2k::tr(v.label),line,juce::Justification::centredLeft,12.f,6.f,juce::Font::bold);
            if(tile.getHeight()>32 && v.sub.isNotEmpty())
                drawFitted(g,v.sub,tile.removeFromBottom(14),juce::Justification::centredLeft,10.f,6.f,juce::Font::plain);
            if (v.available && v.frac >= 0.f)
            {
                const bool round = theme == 2 || theme == 4 || theme == 6 || theme == 9
                                || theme == 12 || theme == 15 || theme == 17;
                if (round && tile.getWidth() >= 80 && tile.getHeight() >= 30)
                {
                    auto face = tile.removeFromRight (juce::jmin (tile.getWidth()/3, tile.getHeight()));
                    y2k::exclusive::movement (g, face.toFloat(), v.frac, color, false);
                }
                else if (tile.getHeight() > 26)
                    y2k::exclusive::levelTrack (g, tile.removeFromBottom (juce::jmin (19, tile.getHeight()/3)).toFloat(), v.frac, color);
                else if (tile.getHeight() >= 16)
                    y2k::exclusive::levelTrack (g, tile.removeFromBottom (2).toFloat(), v.frac, color);
            }
            g.setColour(v.available?y2k::exclusive::pigment(color,4.8f):ink);
            drawFitted(g,v.value,tile,juce::Justification::centredLeft,24.f,6.f,juce::Font::bold);
        }
        hasPaintedDirtyBaseline_=false;
        return;
    }
    switch (style)
    {
        case Style::cards:   paintCards   (g, area, views, hasStatic); break;
        case Style::bars:    paintBars    (g, area, views, hasStatic); break;
        case Style::graphs:  paintGraphs  (g, area, views, hasStatic); break;
        case Style::compact: paintCompact (g, area, views);            break;
    }

    PinkXP::Craft::drawCanvasFinishOverlay (g, canvasInner);

    lastPaintedBounds_       = contentBounds;
    lastPaintedStyle_        = style;
    lastPaintedEnabledMask_  = enabledBitmask();
    lastPaintedSubMask_      = subBitmask (views);
    lastPaintedHasCores_     = (snap.numCores > 0);
    lastPaintedHasBattery_   = (snap.serial > 0 && snap.hasBattery);
    lastPaintedInfoBar_      = infoBar;
    lastPaintedPerCore_      = perCore;
    hasPaintedDirtyBaseline_ = true;
}

void SystemMonitorModule::paintInfoBar (juce::Graphics& g, juce::Rectangle<int> area, bool hasStaticBackdrop)
{
    const auto col = PinkXP::readableInkOn (PinkXP::content).withAlpha (PinkXP::Millennium::enabled() ? .76f : .58f);
    drawCachedFittedText (g, infoBarTextCache_, buildInfoBarText(), area,
                          juce::Justification::centredLeft,
                          (float) area.getHeight() - 1.0f, 6.5f, juce::Font::plain, col);

    if (hasStaticBackdrop)
        return;

    const auto& infoTokens = PinkXP::getSkinTokens();
    if (PinkXP::Millennium::enabled() && ! infoTokens.isChromaKey)
        PinkXP::Millennium::drawDivider (g, { area.getX(), area.getBottom() + 1, area.getWidth(), 2 }, PinkXP::content);
    else if (! infoTokens.isChromaKey && infoTokens.frameStyle == PinkXP::FrameStyle::machinedChrome)
    {
        const bool isDark = PinkXP::content.getPerceivedBrightness() < 0.45f;
        const int y = area.getBottom() + 1;
        g.setColour (PinkXP::dark.withAlpha (isDark ? 0.52f : 0.30f));
        g.fillRect (area.getX(), y, area.getWidth(), 1);
        g.setColour (PinkXP::hl.interpolatedWith (juce::Colours::white, 0.55f)
                               .withAlpha (isDark ? 0.22f : 0.62f));
        g.fillRect (area.getX(), y + 1, area.getWidth(), 1);
    }
    else if ((! infoTokens.isChromaKey || PinkXP::Liquid::keepsBackplate()) && infoTokens.frameStyle == PinkXP::FrameStyle::frostedGlass)
    {
        const bool isDark = PinkXP::content.getPerceivedBrightness() < 0.45f;
        const int y = area.getBottom() + 1;
        g.setColour (isDark ? juce::Colours::white.withAlpha (0.16f)
                            : juce::Colours::black.withAlpha (0.11f));
        g.fillRect (area.getX(), y, area.getWidth(), 1);
    }
    else if (! infoTokens.isChromaKey && infoTokens.frameStyle == PinkXP::FrameStyle::neonTube)
    {
        const int y = area.getBottom() + 1;
        if (! PinkXP::isGreenScreenBackdrop())
        {
            g.setColour (PinkXP::sel.withAlpha (0.18f));
            g.fillRect (area.getX(), y - 1, area.getWidth(), 3);
        }
        g.setColour (PinkXP::sel.withAlpha (0.58f));
        g.fillRect (area.getX(), y, area.getWidth(), 1);
    }
    else if (! infoTokens.isChromaKey && infoTokens.frameStyle == PinkXP::FrameStyle::crtPhosphor)
    {
        const int y = area.getBottom() + 1;
        g.setColour (PinkXP::sel.withAlpha (0.46f));
        g.fillRect (area.getX(), y, area.getWidth(), 1);
    }
    else
    {
        PinkXP::Craft::drawGridLine (g, (float) area.getX(), (float) (area.getBottom() + 1),
                                     (float) area.getRight(), (float) (area.getBottom() + 1),
                                     false, PinkXP::ink);
    }
}

void SystemMonitorModule::paintCoreStrip (juce::Graphics& g, juce::Rectangle<int> area, juce::Colour colour)
{
    const int n = juce::jlimit (0, y2k::sys::kMaxCores, snap.numCores);
    if (n <= 0 || area.getWidth() < n || area.getHeight() < 4)
        return;

    const float scale = quantiseDeviceScale (g);
    const auto  appGen = PinkXP::getAppearanceGeneration();
    const juce::Rectangle<int> sizeKey (0, 0, area.getWidth(), area.getHeight());

    const bool hit = coreStripCache_.image.isValid()
                  && coreStripCache_.sizeKey       == sizeKey
                  && std::abs (coreStripCache_.scale - scale) < 1.0e-3f
                  && coreStripCache_.serial        == snap.serial
                  && coreStripCache_.appearanceGen == appGen
                  && coreStripCache_.colour        == colour
                  && coreStripCache_.colourByLoad  == colourByLoad;

    if (! hit)
    {
        const int pw = juce::jmax (1, (int) std::ceil ((float) area.getWidth()  * scale));
        const int ph = juce::jmax (1, (int) std::ceil ((float) area.getHeight() * scale));
        juce::Image img (juce::Image::ARGB, pw, ph, true, juce::SoftwareImageType());
        {
            juce::Graphics cg (img);
            if (scale != 1.0f)
                cg.addTransform (juce::AffineTransform::scale (scale));

            juce::Rectangle<int> localArea (0, 0, area.getWidth(), area.getHeight());
            const auto& tokens = PinkXP::getSkinTokens();
            if ((PinkXP::Millennium::enabled() || tokens.frameStyle == PinkXP::FrameStyle::machinedChrome
                 || tokens.frameStyle == PinkXP::FrameStyle::frostedGlass
                 || tokens.frameStyle == PinkXP::FrameStyle::neonTube
                 || tokens.frameStyle == PinkXP::FrameStyle::crtPhosphor)
                && (! tokens.isChromaKey || PinkXP::Liquid::keepsBackplate()) && localArea.getHeight() >= 10 && localArea.getWidth() >= 16)
            {
                PinkXP::Craft::drawPanelWell (cg, localArea, PinkXP::content.darker (0.06f), PinkXP::WellKind::trough);
                localArea = localArea.reduced (2);
            }

            if (localArea.getWidth() >= n && localArea.getHeight() >= 2)
            {
                const int gap = (localArea.getWidth() >= n * 4) ? 1 : 0;
                const float w = ((float) localArea.getWidth() - (float) (gap * (n - 1))) / (float) n;

                for (int i = 0; i < n; ++i)
                {
                    const float x = (float) localArea.getX() + (float) i * (w + (float) gap);
                    const juce::Rectangle<float> col (x, (float) localArea.getY(), juce::jmax (1.0f, w), (float) localArea.getHeight());

                    PinkXP::Craft::drawMeterCell (cg, col, PinkXP::ink.withAlpha (0.55f), false);

                    const float f = juce::jlimit (0.0f, 1.0f, snap.coreLoad[(size_t) i] / 100.0f);
                    if (f > 0.0f)
                    {
                        const float lvl = colourByLoad ? f : 0.0f;
                        const auto c = lvl >= 0.85f ? PinkXP::danger : lvl >= 0.60f ? PinkXP::warn : colour;
                        const auto litCol = col.withTop (col.getBottom() - juce::jmax (1.0f, col.getHeight() * f));
                        PinkXP::Craft::drawMeterCell (cg, litCol, c.withAlpha (0.90f), true);
                    }
                }
            }
        }
        coreStripCache_.image         = std::move (img);
        coreStripCache_.sizeKey       = sizeKey;
        coreStripCache_.scale         = scale;
        coreStripCache_.serial        = snap.serial;
        coreStripCache_.appearanceGen = appGen;
        coreStripCache_.colour        = colour;
        coreStripCache_.colourByLoad  = colourByLoad;
    }

    blitScaledImage (g, coreStripCache_.image, area.getX(), area.getY(), scale);
}

void SystemMonitorModule::paintHistory (juce::Graphics& g, juce::Rectangle<int> area, const View& v, bool withGrid)
{
    if (area.getWidth() < 8 || area.getHeight() < 6)
        return;

    const float scale  = quantiseDeviceScale (g);
    const auto  appGen = PinkXP::getAppearanceGeneration();
    const juce::Rectangle<int> sizeKey (0, 0, area.getWidth(), area.getHeight());
    auto& slot = historyCache_[(size_t) v.item];

    const bool hit = slot.image.isValid()
                  && slot.sizeKey       == sizeKey
                  && std::abs (slot.scale - scale) < 1.0e-3f
                  && slot.serial        == snap.serial
                  && slot.appearanceGen == appGen
                  && slot.historySec    == historySec
                  && slot.colour        == v.colour
                  && slot.withGrid      == withGrid
                  && slot.dualSeries    == v.dualSeries
                  && (! v.dualSeries || std::abs (slot.netScale - netScale) < 1.0f);

    if (! hit)
    {
        const int pw = juce::jmax (1, (int) std::ceil ((float) area.getWidth()  * scale));
        const int ph = juce::jmax (1, (int) std::ceil ((float) area.getHeight() * scale));
        juce::Image img (juce::Image::ARGB, pw, ph, true, juce::SoftwareImageType());
        {
            juce::Graphics hg (img);
            if (scale != 1.0f)
                hg.addTransform (juce::AffineTransform::scale (scale));

            juce::Rectangle<int> localArea (0, 0, area.getWidth(), area.getHeight());
            const auto& tokens   = PinkXP::getSkinTokens();
            const bool  isChrome = (tokens.frameStyle == PinkXP::FrameStyle::machinedChrome);
            const bool  isGlass  = (tokens.frameStyle == PinkXP::FrameStyle::frostedGlass);
            const bool  isNeon   = (tokens.frameStyle == PinkXP::FrameStyle::neonTube);
            const bool  isCrt    = (tokens.frameStyle == PinkXP::FrameStyle::crtPhosphor);

            if ((PinkXP::Millennium::enabled() || isChrome || isGlass || isNeon || isCrt)
                && (! tokens.isChromaKey || PinkXP::Liquid::keepsBackplate()) && localArea.getWidth() >= 18 && localArea.getHeight() >= 12)
            {
                const bool isDark = PinkXP::content.getPerceivedBrightness() < 0.45f;
                const auto bayFill = isNeon   ? PinkXP::content.interpolatedWith (juce::Colours::black, isDark ? 0.22f : 0.10f)
                                   : isChrome ? PinkXP::content.darker (isDark ? 0.12f : 0.05f)
                                              : PinkXP::content.darker (isDark ? 0.08f : 0.03f);
                PinkXP::Craft::drawPanelWell (hg, localArea, bayFill, PinkXP::WellKind::trough);
                localArea = localArea.reduced (2);
            }

            if (localArea.getWidth() >= 6 && localArea.getHeight() >= 4)
            {
                const auto r = localArea.toFloat();

                if (withGrid)
                {
                    const auto gridCol = (isNeon || isCrt) ? PinkXP::sel : PinkXP::ink;
                    for (int k = 1; k < 4; ++k)
                    {
                        const float gy = r.getY() + r.getHeight() * (float) k / 4.0f;
                        PinkXP::Craft::drawGridLine (hg, r.getX(), gy, r.getRight(), gy, (k == 2), gridCol);
                    }
                }

                const int n = historySamples();
                const float lo = historyLo (v), hi = historyHi (v);

                auto drawSeries = [&] (Metric m, std::vector<float>& buf, juce::Colour colour, bool fill, float thickness)
                {
                    sampler->copyHistory (m, buf, n);
                    if (buf.size() < 2)
                        return;

                    const float step = r.getWidth() / (float) juce::jmax (1, n - 1);
                    const float x0   = r.getRight() - step * (float) (buf.size() - 1);

                    auto yOf = [&] (float val)
                    {
                        const float t = juce::jlimit (0.0f, 1.0f, (val - lo) / juce::jmax (1.0e-6f, hi - lo));
                        return r.getBottom() - t * (r.getHeight() - 1.0f);
                    };

                    juce::Path line, area2;
                    bool open = false;
                    float segStartX = 0.0f, lastX = 0.0f;

                    auto closeFill = [&]
                    {
                        if (! open || ! fill) return;
                        area2.lineTo (lastX, r.getBottom());
                        area2.lineTo (segStartX, r.getBottom());
                        area2.closeSubPath();
                    };

                    for (size_t i = 0; i < buf.size(); ++i)
                    {
                        const float x = juce::jmax (r.getX(), x0 + step * (float) i);
                        const float val = buf[i];

                        if (! std::isfinite (val))
                        {
                            closeFill();
                            open = false;
                            continue;
                        }

                        const float y = yOf (val);

                        if (! open)
                        {
                            line.startNewSubPath (x, y);
                            if (fill) { area2.startNewSubPath (x, r.getBottom()); area2.lineTo (x, y); }
                            segStartX = x;
                            open = true;
                        }
                        else
                        {
                            line.lineTo (x, y);
                            if (fill) area2.lineTo (x, y);
                        }
                        lastX = x;
                    }
                    closeFill();

                    if (fill)
                    {
                        if (! PinkXP::isGreenScreenBackdrop()
                            && (tokens.frameStyle == PinkXP::FrameStyle::modernStudio
                                || isGlass || isChrome || isNeon || isCrt))
                        {
                            const float topA = isNeon   ? 0.30f
                                             : isGlass  ? 0.28f
                                             : isChrome ? 0.28f
                                             : isCrt    ? 0.22f
                                                        : 0.24f;
                            juce::ColourGradient grad (colour.withMultipliedAlpha (topA * tokens.areaFillAlphaScale),
                                                       0.0f, r.getY(),
                                                       colour.withMultipliedAlpha (0.02f * tokens.areaFillAlphaScale),
                                                       0.0f, r.getBottom(), false);
                            if (isChrome || isGlass)
                                grad.addColour (0.48, colour.withMultipliedAlpha (0.14f * tokens.areaFillAlphaScale));
                            else if (isNeon)
                                grad.addColour (0.45, colour.withMultipliedAlpha (0.10f * tokens.areaFillAlphaScale));
                            hg.setGradientFill (grad);
                        }
                        else
                        {
                            hg.setColour (colour.withMultipliedAlpha (0.18f * tokens.areaFillAlphaScale));
                        }
                        hg.fillPath (area2);
                    }

                    PinkXP::Craft::drawStyledStroke (hg, line, colour, thickness);
                    if (isChrome || (isGlass && ! PinkXP::isGreenScreenBackdrop()))
                    {
                        juce::Graphics::ScopedSaveState ss (hg);
                        hg.reduceClipRegion (localArea);
                        hg.setColour (colour.interpolatedWith (juce::Colours::white, isGlass ? 0.65f : 0.56f)
                                            .withMultipliedAlpha (PinkXP::isGreenScreenBackdrop() ? 0.55f : 0.42f));
                        hg.strokePath (line, juce::PathStrokeType (0.75f,
                                                                   juce::PathStrokeType::curved,
                                                                   juce::PathStrokeType::rounded),
                                       juce::AffineTransform::translation (0.0f, -0.65f));
                    }
                };

                drawSeries (v.metric, histA, v.colour, true, 1.5f);

                if (v.dualSeries)
                    drawSeries (Metric::netUp, histB,
                                moduleAccent (y2k::palette::meterSecondaryOn (PinkXP::content, true, PinkXP::pink500, 2.5f), .86f).withAlpha (0.9f),
                                false, 1.2f);
            }
        }

        slot.image         = std::move (img);
        slot.sizeKey       = sizeKey;
        slot.scale         = scale;
        slot.serial        = snap.serial;
        slot.appearanceGen = appGen;
        slot.historySec    = historySec;
        slot.netScale      = netScale;
        slot.colour        = v.colour;
        slot.withGrid      = withGrid;
        slot.dualSeries    = v.dualSeries;
    }

    blitScaledImage (g, slot.image, area.getX(), area.getY(), scale);
}

// ---------------- Cards ----------------
void SystemMonitorModule::paintCards (juce::Graphics& g, juce::Rectangle<int> area,
                                      const std::vector<View>& views, bool hasStaticBackdrop)
{
    const auto tiles = gridTiles (area, (int) views.size(), 4);
    const auto clip  = g.getClipBounds();

    const auto& tileTokens    = PinkXP::getSkinTokens();
    const bool  isChromeTile  = (tileTokens.frameStyle == PinkXP::FrameStyle::machinedChrome);
    const bool  isGlassTile   = (tileTokens.frameStyle == PinkXP::FrameStyle::frostedGlass);
    const bool  isNeonTile    = (tileTokens.frameStyle == PinkXP::FrameStyle::neonTube);
    const bool  isCrtTile     = (tileTokens.frameStyle == PinkXP::FrameStyle::crtPhosphor);
    const bool  isDarkContent = PinkXP::content.getPerceivedBrightness() < 0.48f;
    const auto  panelSurf     = PinkXP::Craft::panelSurfaceColour();
    const auto  cardFill      = isChromeTile
                                    ? PinkXP::content.interpolatedWith (panelSurf, 0.42f)
                                : isNeonTile
                                    ? (isDarkContent ? PinkXP::content.interpolatedWith (juce::Colours::black, 0.14f)
                                                     : PinkXP::content.interpolatedWith (panelSurf, 0.25f))
                                : isCrtTile
                                    ? PinkXP::content
                                : (tileTokens.frameStyle == PinkXP::FrameStyle::modernStudio || isGlassTile)
                                    ? PinkXP::content.interpolatedWith (panelSurf, 0.36f)
                                    : PinkXP::content.interpolatedWith (panelSurf, 0.25f);
    const auto cardInk = PinkXP::readableInkOn (cardFill);

    for (size_t i = 0; i < tiles.size() && i < views.size(); ++i)
    {
        const auto& v    = views[i];
        const auto  tile = tiles[i];
        hitTiles.emplace_back (v.item, tile);
        cardTileRect_[(size_t) v.item] = tile;

        auto inner = tile.reduced (5, 4);
        if (inner.getWidth() < 16 || inner.getHeight() < 16)
            continue;

        const int labelH = juce::jlimit (8, 13, inner.getHeight() / 6);
        auto labelRow = inner.removeFromTop (labelH);
        auto body = inner;
        body.removeFromTop (2);

        const bool wide      = body.getWidth() > (int) ((float) body.getHeight() * 1.7f);
        const bool showCores = v.item == itemCpu && perCore && snap.numCores > 0;

        juce::Rectangle<int> ringArea, side, bottom, subRow;
        if (wide)
        {
            ringArea = body.removeFromLeft (body.getHeight());
            body.removeFromLeft (6);
            side = body;
            // 宽卡片右侧的曲线/每核区域（用于 1Hz 局部脏区映射）
            if (side.getWidth() > 20)
            {
                auto histSide = side;
                const int subH = v.sub.isNotEmpty() ? juce::jlimit (8, 12, histSide.getHeight() / 4) : 0;
                if (subH > 0)
                {
                    histSide.removeFromTop (subH);
                    histSide.removeFromTop (3);
                }
                if (! histSide.isEmpty())
                {
                    cardHistoryRect_[(size_t) v.item]      = histSide;
                    cardHistoryCoresOnly_[(size_t) v.item] = (showCores && histSide.getHeight() < 24);
                }
            }
        }
        else
        {
            if (body.getHeight() >= 100)
                bottom = body.removeFromBottom (juce::jlimit (12, 22, body.getHeight() / 6));

            const int subH = (v.sub.isNotEmpty() && body.getHeight() >= 46) ? juce::jlimit (8, 11, body.getHeight() / 7) : 0;
            subRow   = body.removeFromBottom (subH);
            ringArea = body;

            if (! bottom.isEmpty())
            {
                cardHistoryRect_[(size_t) v.item]      = bottom.withTrimmedTop (2);
                cardHistoryCoresOnly_[(size_t) v.item] = showCores;
            }
        }

        const float d = (float) juce::jmin (ringArea.getWidth(), ringArea.getHeight());
        juce::Point<float> c {};
        float thickness = 0.0f, radius = 0.0f;
        int   segments  = 14;
        juce::Rectangle<int> ringBox;
        if (d >= 14.0f)
        {
            c         = ringArea.toFloat().getCentre().translated (0.0f, d * 0.04f);
            thickness = juce::jmax (2.5f, d * 0.10f);
            radius    = d * 0.5f - thickness * 0.5f - 1.0f;
            segments  = d >= 70.0f ? 28 : (d >= 40.0f ? 20 : 14);
            const float ext = radius + thickness + 2.0f;
            const int   bx  = (int) std::floor (c.x - ext);
            const int   by  = (int) std::floor (c.y - ext);
            ringBox = juce::Rectangle<int> (bx, by,
                                            juce::jmax (1, (int) std::ceil (c.x + ext) - bx),
                                            juce::jmax (1, (int) std::ceil (c.y + ext) - by));
            cardRingRect_[(size_t) v.item] = ringBox;
        }

        const auto cardBounds = ringBox.isEmpty() ? tile : tile.getUnion (ringBox);
        if (! clip.intersects (cardBounds.expanded (1)))
            continue;

        if (! hasStaticBackdrop)
            PinkXP::Millennium::Readout::panel (g, tile, cardFill);

        if (! hasStaticBackdrop && clip.intersects (labelRow.expanded (2)))
        {
            drawMonitorLabel (g, labelRow, v.label, cardInk,
                              (isChromeTile || isNeonTile || isCrtTile) ? .80f : .68f);
            if ((! tileTokens.isChromaKey || PinkXP::Liquid::keepsBackplate()) && inner.getHeight() >= 54)
            {
                const int ruleY = labelRow.getBottom();
                if (PinkXP::Millennium::enabled())
                    PinkXP::Millennium::drawDivider (g, { inner.getX(), ruleY, inner.getWidth(), 2 }, cardFill);
                else if (isChromeTile)
                {
                    const bool isDark = cardFill.getPerceivedBrightness() < 0.45f;
                    g.setColour (PinkXP::dark.withAlpha (isDark ? 0.42f : 0.24f));
                    g.fillRect (inner.getX(), ruleY, inner.getWidth(), 1);
                    g.setColour (PinkXP::hl.interpolatedWith (juce::Colours::white, 0.55f)
                                           .withAlpha (isDark ? 0.18f : 0.52f));
                    g.fillRect (inner.getX(), ruleY + 1, inner.getWidth(), 1);
                }
                else if (isNeonTile)
                {
                    g.setColour (PinkXP::Craft::readableAccentOn (PinkXP::sel, cardFill, 2.5f).withAlpha (0.48f));
                    g.fillRect (inner.getX(), ruleY, inner.getWidth(), 1);
                }
                else if (isCrtTile)
                {
                    g.setColour (PinkXP::Craft::readableAccentOn (PinkXP::sel, cardFill, 2.5f).withAlpha (0.40f));
                    g.fillRect (inner.getX(), ruleY, inner.getWidth(), 1);
                }
            }
        }

        if (! wide)
        {
            if (! subRow.isEmpty() && clip.intersects (subRow.expanded (1)))
            {
                drawCachedFittedText (g, subTextCache_[(size_t) v.item], v.sub, subRow,
                                      juce::Justification::centred, (float) subRow.getHeight(), 6.0f, juce::Font::plain,
                                      cardInk.withAlpha (0.55f));
            }

            if (! bottom.isEmpty())
            {
                bottom.removeFromTop (2);
                if (clip.intersects (bottom.expanded (1)))
                {
                    if (showCores) paintCoreStrip (g, bottom, v.colour);
                    else           paintHistory (g, bottom, v, false);
                }
            }
        }

        // ---- 环形表 + 中心读数 ----
        if (d >= 14.0f)
        {
            if (clip.intersects (ringBox.expanded (1)))
            {
                drawCachedRing (g, ringCache_[(size_t) v.item], c, radius, thickness,
                                v.available ? shownFrac[(size_t) v.item] : -1.0f,
                                v.available, v.colour, segments, hasStaticBackdrop);
            }

            const float inner2 = radius - thickness * 0.5f;
            if (! hasStaticBackdrop && (! tileTokens.isChromaKey || (isGlassTile && PinkXP::Liquid::enabled())) && d >= 34.0f && inner2 > 6.0f
                && clip.intersects (ringBox.expanded (1)))
            {
                if (isChromeTile && d >= 38.0f)
                {
                    const bool isDark = cardFill.getPerceivedBrightness() < 0.45f;
                    const float rInner = inner2 - 1.5f;
                    g.setColour (PinkXP::hl.interpolatedWith (juce::Colours::white, 0.50f)
                                           .withAlpha (isDark ? 0.16f : 0.42f));
                    g.drawEllipse (c.x - rInner, c.y - rInner, rInner * 2.0f, rInner * 2.0f, 0.75f);
                }
                else if (isGlassTile && ! PinkXP::isGreenScreenBackdrop())
                {
                    PinkXP::Liquid::drawDialLight (g, c, inner2 - 1.5f);
                }
            }
            const juce::Rectangle<int> valueRect ((int) (c.x - inner2 * 0.82f), (int) (c.y - inner2 * 0.42f),
                                                  (int) (inner2 * 1.64f), (int) (inner2 * 0.84f));

            if (clip.intersects (valueRect.expanded (1)))
            {
                drawCachedFittedText (g, valueTextCache_[(size_t) v.item], v.value, valueRect,
                                      juce::Justification::centred, inner2 * 0.62f, 6.0f, juce::Font::bold,
                                      v.available ? cardInk : cardInk.withAlpha (0.38f));
            }
        }

        // ---- 宽卡片右侧：副读数 + 曲线 / 每核 ----
        if (wide && side.getWidth() > 20 && clip.intersects (side.expanded (1)))
        {
            const int subH = v.sub.isNotEmpty() ? juce::jlimit (8, 12, side.getHeight() / 4) : 0;
            if (subH > 0)
            {
                auto sideSub = side.removeFromTop (subH);
                if (clip.intersects (sideSub.expanded (1)))
                {
                    drawCachedFittedText (g, subTextCache_[(size_t) v.item], v.sub, sideSub,
                                          juce::Justification::centredLeft, (float) subH, 6.0f, juce::Font::plain,
                                          cardInk.withAlpha (0.58f));
                }
                side.removeFromTop (3);
            }

            if (showCores && side.getHeight() >= 24)
            {
                auto cores = side.removeFromBottom (side.getHeight() * 2 / 5);
                side.removeFromBottom (3);
                if (clip.intersects (cores.expanded (1)))
                    paintCoreStrip (g, cores, v.colour);
            }
            else if (showCores)
            {
                if (clip.intersects (side.expanded (1)))
                    paintCoreStrip (g, side, v.colour);
                continue;
            }

            if (clip.intersects (side.expanded (1)))
                paintHistory (g, side, v, false);
        }
    }
}

// ---------------- Bars ----------------
void SystemMonitorModule::paintBars (juce::Graphics& g, juce::Rectangle<int> area,
                                     const std::vector<View>& views, bool hasStaticBackdrop)
{
    const auto clip = g.getClipBounds();
    const auto barInk = PinkXP::readableInkOn (PinkXP::content);
    forEachMonitorBar (area, views, itemCpu, perCore ? snap.numCores : 0,
                       [&] (const View& v, const MonitorBarRow& r)
    {
        hitTiles.emplace_back (v.item, r.bounds.getUnion (r.cores));
        cardTileRect_[(size_t) v.item] = r.bounds;
        if (! r.cores.isEmpty())
            lastCoreRowRect_ = r.cores;

        if (clip.intersects (r.bounds))
        {
            const int rowH = r.bounds.getHeight();
            if (! hasStaticBackdrop)
            {
                g.setColour (barInk.withAlpha (0.72f));
                drawFitted (g, y2k::tr (v.label), r.label, juce::Justification::centredLeft,
                            juce::jlimit (6.f, 12.f, rowH * .7f), 6.f, juce::Font::bold);
            }

            drawCachedFittedText (g, valueTextCache_[(size_t) v.item], v.value, r.value,
                                  juce::Justification::centredRight,
                                  juce::jlimit (6.f, 14.f, rowH * .8f), 6.f, juce::Font::bold,
                                  v.available ? barInk : barInk.withAlpha (0.38f));
            const auto bar = r.bar;
            const bool loadLike = v.item != itemNet && v.item != itemBattery
                               && v.item != itemCpuTemp && v.item != itemGpuTemp;

            drawSegmentBar (g, bar, v.available ? shownFrac[(size_t) v.item] : -1.0f,
                            [&] (float pos)
                            {
                                if (! colourByLoad || ! loadLike) return v.colour;
                                return pos >= 0.85f ? PinkXP::danger : pos >= 0.60f ? PinkXP::warn : moduleAccent (PinkXP::pink500, .38f+.5f*pos);
                            },
                            hasStaticBackdrop);

            if (! v.available && bar.getHeight() >= 6)
            {
                g.setColour (barInk.withAlpha (0.42f));
                drawFitted (g, y2k::tr ("not available"), bar, juce::Justification::centred,
                            (float) juce::jmin (14, bar.getHeight()), 6.0f, juce::Font::plain);
            }

            if (! r.sub.isEmpty())
            {
                drawCachedFittedText (g, subTextCache_[(size_t) v.item], v.sub, r.sub,
                                      juce::Justification::centredLeft, (float) r.sub.getHeight(), 6.0f,
                                      juce::Font::plain, barInk.withAlpha (0.54f));
            }
        }

        if (! r.cores.isEmpty() && clip.intersects (r.cores))
            paintCoreStrip (g, r.cores, v.colour);
    });
}

// ---------------- Graphs ----------------
void SystemMonitorModule::paintGraphs (juce::Graphics& g, juce::Rectangle<int> area,
                                       const std::vector<View>& views, bool hasStaticBackdrop)
{
    const auto tiles = gridTiles (area, (int) views.size(), 4);
    const auto clip  = g.getClipBounds();

    const auto& tileTokens    = PinkXP::getSkinTokens();
    const bool  isDarkContent = PinkXP::content.getPerceivedBrightness() < 0.48f;
    const auto  panelSurf     = PinkXP::Craft::panelSurfaceColour();
    const auto  cardFill      = (tileTokens.frameStyle == PinkXP::FrameStyle::machinedChrome)
                                    ? PinkXP::content.interpolatedWith (panelSurf, 0.40f)
                                : (tileTokens.frameStyle == PinkXP::FrameStyle::neonTube)
                                    ? (isDarkContent ? PinkXP::content.interpolatedWith (juce::Colours::black, 0.14f)
                                                     : PinkXP::content.interpolatedWith (panelSurf, 0.22f))
                                : (tileTokens.frameStyle == PinkXP::FrameStyle::crtPhosphor)
                                    ? PinkXP::content
                                : (tileTokens.frameStyle == PinkXP::FrameStyle::modernStudio
                                   || tileTokens.frameStyle == PinkXP::FrameStyle::frostedGlass)
                                    ? PinkXP::content.interpolatedWith (panelSurf, 0.30f)
                                    : PinkXP::content.interpolatedWith (panelSurf, 0.16f);
    const auto cardInk = PinkXP::readableInkOn (cardFill);

    for (size_t i = 0; i < tiles.size() && i < views.size(); ++i)
    {
        const auto& v    = views[i];
        const auto  tile = tiles[i];
        hitTiles.emplace_back (v.item, tile);
        cardTileRect_[(size_t) v.item] = tile;

        if (! clip.intersects (tile))
            continue;

        if (! hasStaticBackdrop)
            PinkXP::Millennium::Readout::panel (g, tile, cardFill);

        auto inner = tile.reduced (4, 3);
        if (inner.getHeight() < 14)
            continue;

        const int headH = juce::jlimit (8, 14, inner.getHeight() / 5);
        auto head = inner.removeFromTop (headH);
        inner.removeFromTop (2);

        const int valueW = juce::jmax (head.getWidth() / 2, 24);
        drawCachedFittedText (g, valueTextCache_[(size_t) v.item], v.value, head.removeFromRight (valueW),
                              juce::Justification::centredRight, (float) headH, 6.0f, juce::Font::bold,
                              v.available ? cardInk : cardInk.withAlpha (0.38f));

        if (! hasStaticBackdrop)
        {
            drawMonitorLabel (g, head, v.label, cardInk, .68f);
        }

        paintHistory (g, inner, v, true);

        if (v.sub.isNotEmpty() && inner.getHeight() >= 40)
        {
            const int subH = juce::jlimit (7, 10, inner.getHeight() / 6);
            auto subArea = inner.removeFromBottom (subH + 2).reduced (2, 1);
            drawCachedFittedText (g, subTextCache_[(size_t) v.item], v.sub, subArea,
                                  juce::Justification::centredLeft, (float) subH, 6.0f, juce::Font::plain,
                                  cardInk.withAlpha (0.54f));
        }
    }
}

// ---------------- Compact ----------------
void SystemMonitorModule::paintCompact (juce::Graphics& g, juce::Rectangle<int> area, const std::vector<View>& views)
{
    const int gapX = 10, gapY = 4, barH = 2;
    const auto fontGen = PinkXP::getFontGeneration();
    const auto enMask  = enabledBitmask();

    juce::String widthSig;
    widthSig.preallocateBytes (views.size() * 12);
    for (const auto& v : views)
    {
        widthSig << makeWidthStableKey (v.value) << '\x1f';
    }

    auto& cl = compactLayoutCache_;
    const bool layoutHit = cl.valid
                        && cl.areaW          == area.getWidth()
                        && cl.areaH          == area.getHeight()
                        && cl.widthSignature == widthSig
                        && cl.fontGen        == fontGen
                        && cl.enabledMask    == enMask
                        && cl.widths.size()  == views.size();

    if (! layoutHit)
    {
        float fh = juce::jlimit (8.0f, 18.0f, (float) area.getHeight() * 0.5f);
        cl.widths.clear();
        cl.labelWidths.clear();
        cl.lineOf.clear();
        cl.labels.clear();
        int lines = 1;

        for (int attempt = 0; attempt < 12; ++attempt)
        {
            const auto fLabel = PinkXP::getAxisFont (fh * 0.8f, juce::Font::plain);
            const auto fValue = PinkXP::getAxisFont (fh, juce::Font::bold);

            cl.widths.clear();
            cl.labelWidths.clear();
            cl.lineOf.clear();
            cl.labels.clear();
            lines = 1;
            int x = 0;

            for (const auto& v : views)
            {
                const auto label = y2k::tr (v.label);
                const int lw = (int) std::ceil (juce::GlyphArrangement::getStringWidth (fLabel, label + " "));
                const int vw = (int) std::ceil (juce::GlyphArrangement::getStringWidth (fValue, makeWidthStableKey (v.value)));
                const int w  = lw + vw;
                if (x > 0 && x + w > area.getWidth())
                {
                    ++lines;
                    x = 0;
                }
                cl.labels.push_back (label);
                cl.labelWidths.push_back (lw);
                cl.widths.push_back (w);
                cl.lineOf.push_back (lines - 1);
                x += w + gapX;
            }

            const int needH = lines * ((int) fh + barH + 2) + (lines - 1) * gapY;
            if (needH <= area.getHeight() || fh <= 7.0f)
                break;

            fh = juce::jmax (7.0f, fh * 0.88f);
        }

        cl.fh             = fh;
        cl.lines          = lines;
        cl.areaW          = area.getWidth();
        cl.areaH          = area.getHeight();
        cl.widthSignature = widthSig;
        cl.fontGen        = fontGen;
        cl.enabledMask    = enMask;
        cl.valid          = true;
    }

    const float fh = cl.fh;
    const int lines = cl.lines;
    const auto fLabel = PinkXP::fitFontToHeight (PinkXP::getAxisFont (fh * 0.8f, juce::Font::plain), fh);
    const auto fValue = PinkXP::fitFontToHeight (PinkXP::getAxisFont (fh, juce::Font::bold), fh);
    const int lineH = (int) fh + barH + 2;
    const int totalH = lines * lineH + (lines - 1) * gapY;
    int y = area.getY() + juce::jmax (0, (area.getHeight() - totalH) / 2);

    const auto compactInk   = PinkXP::readableInkOn (PinkXP::content);
    const bool isDarkCanvas = PinkXP::content.getPerceivedBrightness() < 0.48f;
    const auto& barTokens   = PinkXP::getSkinTokens();
    const auto clip         = g.getClipBounds();

    for (int ln = 0; ln < lines; ++ln)
    {
        int x = area.getX();

        for (size_t i = 0; i < views.size(); ++i)
        {
            if (cl.lineOf[i] != ln)
                continue;

            const auto& v  = views[i];
            const int   tw = cl.widths[i];
            const int   lw = cl.labelWidths[i];
            const juce::Rectangle<int> cell (x, y, juce::jmin (tw, area.getRight() - x), lineH);
            hitTiles.emplace_back (v.item, cell);
            cardTileRect_[(size_t) v.item] = cell;

            if (clip.intersects (cell))
            {
                g.setFont (fLabel);
                g.setColour (compactInk.withAlpha (0.58f));
                g.drawText (cl.labels[i], cell.withWidth (lw).withHeight ((int) fh), juce::Justification::centredLeft, false);

                g.setFont (fValue);
                g.setColour (v.available ? compactInk : compactInk.withAlpha (0.38f));
                g.drawText (v.value, cell.withTrimmedLeft (lw).withHeight ((int) fh), juce::Justification::centredLeft, false);

                const auto bar = juce::Rectangle<int> (cell.getX(), cell.getY() + (int) fh + 1, cell.getWidth(), barH);
                if (PinkXP::Millennium::enabled())
                {
                    PinkXP::Millennium::Readout::strip (g, bar, v.available ? shownFrac[(size_t) v.item] : 0.f,
                                                       v.colour, PinkXP::content);
                    x += tw + gapX;
                    continue;
                }
                if (! barTokens.isChromaKey || PinkXP::Liquid::keepsBackplate())
                {
                    if (barTokens.frameStyle == PinkXP::FrameStyle::machinedChrome)
                    {
                        g.setColour (PinkXP::dark.withAlpha (isDarkCanvas ? 0.46f : 0.22f));
                        g.fillRect (bar);
                    }
                    else if (barTokens.frameStyle == PinkXP::FrameStyle::neonTube)
                    {
                        g.setColour (isDarkCanvas ? juce::Colours::black.withAlpha (0.40f)
                                                  : compactInk.withAlpha (0.14f));
                        g.fillRect (bar);
                    }
                    else if (barTokens.frameStyle == PinkXP::FrameStyle::crtPhosphor)
                    {
                        g.setColour (PinkXP::Craft::readableAccentOn (PinkXP::sel, PinkXP::content, 2.5f).withAlpha (0.22f));
                        g.fillRect (bar);
                    }
                    else
                    {
                        g.setColour (compactInk.withAlpha (0.12f));
                        const float rad = juce::jmin (barTokens.barCellRadius, (float) barH * 0.45f);
                        if (rad > 0.5f) g.fillRoundedRectangle (bar.toFloat(), rad);
                        else            g.fillRect (bar);
                    }
                }
                if (v.available)
                {
                    const float fillW = (float) bar.getWidth() * juce::jlimit (0.0f, 1.0f, shownFrac[(size_t) v.item]);
                    PinkXP::Craft::drawContinuousBar (g, bar.toFloat(),
                                                      bar.toFloat().withWidth (fillW),
                                                      v.colour, false, false);
                }
            }

            x += tw + gapX;
        }

        y += lineH + gapY;
    }
}

// ----------------------------------------------------------
// 悬停说明：温度格显示数据来源 / 读不到时的解决办法；CPU / GPU 格显示完整型号
// ----------------------------------------------------------
ModulePanel::HoverHelp SystemMonitorModule::getHoverHelp (juce::Point<int> localPos) const
{
    for (const auto& [item, rect] : hitTiles)
    {
        if (! rect.contains (localPos))
            continue;

        if (item == itemCpuTemp || item == itemGpuTemp)
        {
            const bool cpu = item == itemCpuTemp;
            const float c  = cpu ? snap.cpuTempC : snap.gpuTempC;
            const auto& src = cpu ? snap.cpuTempSource : snap.gpuTempSource;
            const auto title = y2k::tr (cpu ? "CPU temperature" : "GPU temperature");

            juce::String body;

            if (Snapshot::hasTemp (c))
            {
                body = y2k::trf ("Source: {0}", src);
                if (src == "ACPI")
                    body << "\n" << y2k::tr ("ACPI thermal zone: a motherboard sensor, it can differ from the real CPU temperature.");
                else if (src == "Windows")
                    body << "\n" << y2k::tr ("Reported by the graphics driver (same data as Task Manager).");
            }
            else
            {
               #if JUCE_WINDOWS
                body = y2k::tr ("No temperature sensor could be read.") + "\n"
                     + y2k::tr ("Windows has no driver-free way to read CPU temperature.") + "\n"
                     + y2k::tr ("Run HWiNFO (enable Settings > Shared Memory Support) or LibreHardwareMonitor in the background - Y2Kmeter picks it up automatically.");
               #else
                body = y2k::tr ("No temperature sensor could be read.") + "\n"
                     + y2k::tr ("macOS does not offer a public API for temperature sensors.");
               #endif
            }

            return { y2k::help::make (title, body), true };
        }

        if (item == itemCpu && snap.cpuName.isNotEmpty())
        {
            juce::String body = snap.cpuName;
            if (snap.numCores > 0)
                body << "\n" << y2k::trf ("{0} logical processors", snap.numCores);
            if (snap.cpuMHz > 0.0f)
                body << "\n" << y2k::trf ("Clock: {0} GHz", juce::String (snap.cpuMHz / 1000.0f, 2));
            return { y2k::help::make (y2k::tr ("CPU usage"), body), true };
        }

        if (item == itemGpu && snap.gpuName.isNotEmpty())
            return { y2k::help::make (y2k::tr ("GPU usage"), snap.gpuName), true };

        if (item == itemDisk && Snapshot::isValid (snap.sysDriveTotal))
        {
            const auto body = y2k::trf ("System drive: {0} free of {1}",
                                        y2k::sys::formatBytes (snap.sysDriveFree),
                                        y2k::sys::formatBytes (snap.sysDriveTotal));
            return { y2k::help::make (y2k::tr ("Disk activity"), body), true };
        }

        break;
    }

    return ModulePanel::getHoverHelp (localPos);
}

// ----------------------------------------------------------
// 控制面板 / 存档
// ----------------------------------------------------------
void SystemMonitorModule::buildParamDefs (std::vector<ParamDef>& out) const
{
    out.push_back (ParamDef::choice ("style", "Style",
        { "Cards", "Bars", "Graphs", "Compact" },
        "Cards: ring gauges with a mini history. Bars: Task Manager style list. "
        "Graphs: a history chart per item. Compact: one-line readouts for small strips.").in ("Style"));

    for (const auto& m : kItems)
        out.push_back (ParamDef::toggle (m.id, m.paramLabel, m.tip).in ("Show"));

    out.push_back (ParamDef::toggle ("perCore", "Per-core CPU bars",
        "Small bars for every logical processor under the CPU reading.")
        .in ("Options").when ([this] { return ! isThemeExclusive() && enabled[itemCpu] && (style == Style::cards || style == Style::bars); }));

    out.push_back (ParamDef::toggle ("infoBar", "Info bar",
        "A line at the top with the CPU and GPU model and the system uptime.")
        .in ("Options").when ([this] { return isThemeExclusive() || style != Style::compact; }));

    out.push_back (ParamDef::toggle ("colourByLoad", "Colour by load",
        "Turn readings amber when busy / warm and red when maxed out / hot. Off = theme colour only.")
        .in ("Options"));

    out.push_back (ParamDef::choice ("tempUnit", "Temperature unit", { "Celsius", "Fahrenheit" },
        "Unit used for CPU and GPU temperatures.")
        .in ("Options").when ([this] { return enabled[itemCpuTemp] || enabled[itemGpuTemp]; }));

    out.push_back (ParamDef::slider ("interval", "Refresh interval", 0.5, 5.0, 0.5, " s",
        "How often the system is sampled. Longer = even lighter on the CPU.")
        .in ("Options"));

    out.push_back (ParamDef::slider ("histSpan", "History span", 15.0, 600.0, 15.0, " s",
        "Time covered by the history curves.", 120.0)
        .in ("Options").when ([this] { return ! isThemeExclusive() && (style == Style::cards || style == Style::graphs); }));
}

double SystemMonitorModule::getParamValue (const juce::String& id) const
{
    for (int i = 0; i < numItems; ++i)
        if (id == kItems[i].id)
            return enabled[(size_t) i] ? 1.0 : 0.0;

    if (id == "style")        return (double) (int) style;
    if (id == "perCore")      return perCore ? 1.0 : 0.0;
    if (id == "infoBar")      return infoBar ? 1.0 : 0.0;
    if (id == "colourByLoad") return colourByLoad ? 1.0 : 0.0;
    if (id == "tempUnit")     return fahrenheit ? 1.0 : 0.0;
    if (id == "interval")     return intervalSec;
    if (id == "histSpan")     return historySec;
    return 0.0;
}

void SystemMonitorModule::setParamValue (const juce::String& id, double v)
{
    const bool on = v >= 0.5;

    for (int i = 0; i < numItems; ++i)
    {
        if (id == kItems[i].id)
        {
            if (! on)
            {
                int count = 0;
                for (bool e : enabled) count += e ? 1 : 0;
                if (count <= 1 && enabled[(size_t) i])
                    return;   // 至少保留一项，避免空白模块
            }

            enabled[(size_t) i] = on;
            if (subscribed)
                updateSubscription();
            for (const auto& view : buildViews())
            {
                targetFrac[(size_t) view.item] = view.frac;
                shownFrac[(size_t) view.item]  = (view.frac >= 0.0f) ? view.frac : 0.0f;
            }
            invalidateCaches();
            repaint();
            return;
        }
    }

    if (id == "style")             style = (Style) juce::jlimit (0, 3, juce::roundToInt (v));
    else if (id == "perCore")      perCore = on;
    else if (id == "infoBar")      infoBar = on;
    else if (id == "colourByLoad") colourByLoad = on;
    else if (id == "tempUnit")     fahrenheit = on;
    else if (id == "interval")
    {
        intervalSec = juce::jlimit (0.5, 5.0, v);
        if (subscribed)
            updateSubscription();   // 同一订阅者：更新间隔与指标掩码
    }
    else if (id == "histSpan")     historySec = juce::jlimit (15.0, 600.0, v);
    else return;

    invalidateCaches();
    repaint();
}

juce::ValueTree SystemMonitorModule::saveModuleSpecificState() const
{
    juce::ValueTree s ("state");

    for (int i = 0; i < numItems; ++i)
        s.setProperty (kItems[i].id, enabled[(size_t) i], nullptr);

    s.setProperty ("style",        (int) style,  nullptr);
    s.setProperty ("perCore",      perCore,      nullptr);
    s.setProperty ("infoBar",      infoBar,      nullptr);
    s.setProperty ("colourByLoad", colourByLoad, nullptr);
    s.setProperty ("tempUnit",     fahrenheit ? 1 : 0, nullptr);
    s.setProperty ("interval",     intervalSec,  nullptr);
    s.setProperty ("histSpan",     historySec,   nullptr);
    return s;
}

void SystemMonitorModule::restoreModuleSpecificState (const juce::ValueTree& state)
{
    // 缺键 = 保持当前值
    auto en = enabled;
    for (int i = 0; i < numItems; ++i)
        if (state.hasProperty (kItems[i].id))
            en[(size_t) i] = (bool) state.getProperty (kItems[i].id);

    if (std::any_of (en.begin(), en.end(), [] (bool b) { return b; }))
        enabled = en;

    if (state.hasProperty ("style"))        style = (Style) juce::jlimit (0, 3, (int) state.getProperty ("style"));
    if (state.hasProperty ("perCore"))      perCore      = (bool) state.getProperty ("perCore");
    if (state.hasProperty ("infoBar"))      infoBar      = (bool) state.getProperty ("infoBar");
    if (state.hasProperty ("colourByLoad")) colourByLoad = (bool) state.getProperty ("colourByLoad");
    if (state.hasProperty ("tempUnit"))     fahrenheit   = (int) state.getProperty ("tempUnit") == 1;
    if (state.hasProperty ("interval"))     intervalSec  = juce::jlimit (0.5, 5.0, (double) state.getProperty ("interval"));
    if (state.hasProperty ("histSpan"))     historySec   = juce::jlimit (15.0, 600.0, (double) state.getProperty ("histSpan"));

    if (subscribed)
        updateSubscription();

    for (const auto& view : buildViews())
    {
        targetFrac[(size_t) view.item] = view.frac;
        shownFrac[(size_t) view.item]  = (view.frac >= 0.0f) ? view.frac : 0.0f;
    }

    invalidateCaches();
    refreshControlPanel();
    repaint();
}

bool SystemMonitorModule::toyHitTest (juce::Point<int> panelPos, ToyHit& out) const
{
    for (const auto& [item, rect] : hitTiles)
    {
        if (rect.contains (panelPos))
        {
            out.kind = (int) item + 1;
            out.rect = rect.toFloat();
            out.pos  = panelPos.toFloat();
            return true;
        }
    }

    const auto area = getContentBounds().reduced (4);
    if (! area.contains (panelPos))
        return false;
    out.kind = 0;
    out.rect = area.toFloat();
    out.pos  = panelPos.toFloat();
    return true;
}

void SystemMonitorModule::toyPoke (const ToyHit& hit, ToyContext& ctx)
{
    juce::Colour col = PinkXP::sel;
    if (hit.kind >= 1 && hit.kind <= (int) numItems)
    {
        const auto item = (Item) (hit.kind - 1);
        const float frac = shownFrac[(size_t) item];
        if (frac >= 0.0f)
        {
            const float raw = (item == itemCpuTemp) ? snap.cpuTempC
                            : (item == itemGpuTemp) ? snap.gpuTempC
                                                    : 0.0f;
            col = levelColour (item, frac, raw);
        }
    }

    ctx.addModuleActorCapped (
        makeSysCircuitPulseActor (hit.pos, hit.rect.toNearestInt(), col),
        6);
}
