#include "source/preset/VerticalFramePresets.h"

#include "source/ui/palette/ThemeSpec.h"

#include <cmath>

namespace y2k::preset
{
namespace
{
    constexpr int kRefVerticalW = 1080;
    constexpr int kRefVerticalH = 1920;
    constexpr int kGridPx       = 8;

    int snapDownGrid (int v) noexcept
    {
        return (v / kGridPx) * kGridPx;
    }

    int snapNearestGrid (int v) noexcept
    {
        return ((v + kGridPx / 2) / kGridPx) * kGridPx;
    }

    juce::String buildDefaultTrackTitleForPreset (VerticalFramePresetId id)
    {
        switch (id)
        {
            case VerticalFramePresetId::crtUnderground:      return "UNDERGROUND TAPE 1999";
            case VerticalFramePresetId::minimalVocal:        return "VOCAL SESSION // MASTER";
            case VerticalFramePresetId::fullBleedBeatMv:     return "BEAT VISUAL MV // 128BPM";
            case VerticalFramePresetId::milkdropShortsStage: return "MILKDROP SHORTS // 60FPS";
            case VerticalFramePresetId::cyberBeat:
            default:                                         return "CYBER BEAT VIP // 140BPM";
        }
    }

    ThemeSnippet buildThemeSnippetForPreset (PinkXP::ThemeId themeId, PinkXP::SkinId skinId)
    {
        ThemeSnippet ts;
        ts.present            = true;
        ts.isCustom           = false;
        ts.themeId            = (int) themeId;
        ts.skinId             = (int) skinId;
        ts.includeSkin        = true;
        ts.transparentOpacity = 1.0f;
        ts.backdropHint       = "transparent";

        const auto& allThemes = PinkXP::getAllThemes();
        for (const auto& t : allThemes)
        {
            if (t.id == themeId)
            {
                ts.themeName = t.displayName;
                break;
            }
        }

        // 同时生成便携式 Y2KT4 调色板分享码，确保任何旧版/新版工坊客户端均可无损预览与套用
        y2kpal::ThemeSpec spec;
        spec.brightness = y2kpal::Brightness::Dark;
        if (themeId == PinkXP::ThemeId::jungle)
        {
            spec.hue    = 142.0f;
            spec.vibe   = 1.25f;
            spec.bgTint = 0.80f;
            spec.neon   = 0.85f;
        }
        else if (themeId == PinkXP::ThemeId::voidGrey)
        {
            spec.hue    = 240.0f;
            spec.vibe   = 0.0f;
            spec.bgTint = 0.0f;
            spec.neon   = 0.0f;
        }
        else
        {
            spec.hue    = 330.0f;
            spec.vibe   = 1.15f;
            spec.bgTint = 0.70f;
            spec.neon   = 0.65f;
        }
        ts.shareCode = juce::String (spec.shareCode());
        return ts;
    }
} // namespace

const VerticalFramePresetMeta& getVerticalFramePresetMeta (VerticalFramePresetId id)
{
    static const VerticalFramePresetMeta kCyberBeat = []
    {
        VerticalFramePresetMeta m;
        m.id          = VerticalFramePresetId::cyberBeat;
        m.slug        = "01_cyber_beat_9x16";
        m.titleEn     = "9:16 Cyber Beat Vertical Frame";
        m.titleZh     = "9:16 赛博竖屏 Beat 套框";
        m.shortTagKey = "9:16 Cyber Beat";
        m.themeId     = PinkXP::ThemeId::blackPink;
        m.skinId      = PinkXP::SkinId::pinkXP;
        m.cutoutY0    = 0.3125f;
        m.cutoutY1    = 0.6875f;
        // 全部垂直分割点均取 k/16（在 1920px 与 1024px 下均为 8px 网格精确整数倍，杜绝缩放错位）：
        // 上区 [0..5/16]：TrackCard + 频谱；中区 [5/16..11/16]：16:9 完整透明穿底窗；
        // 下区 [11/16..1]：极光雷达 + 双针 VU 表 + 示波器 + 响度表（零桌宠、零齿音、对称视觉张力）
        m.tiles = {
            { ModuleType::trackCard,               0.0000f, 0.0000f, 1.0000f, 0.1250f, "style", 1.0, "coverStyle", 2.0 },
            themed ({ ModuleType::spectrum,        0.0000f, 0.1250f, 1.0000f, 0.3125f, "peakHold", 1.0 }),
            themed ({ ModuleType::visualStage,     0.0000f, 0.6875f, 0.5400f, 0.8750f }),
            { ModuleType::vuMeter,                 0.5400f, 0.6875f, 1.0000f, 0.8750f, "meterType", 0.0, "needleDialStyle", 2.0, "channels", 1.0 },
            { ModuleType::oscilloscope,            0.0000f, 0.8750f, 0.6400f, 1.0000f, "displayMode", 0.0 },
            { ModuleType::loudness,                0.6400f, 0.8750f, 1.0000f, 1.0000f, "style", 1.0 }
        };
        return m;
    }();

    static const VerticalFramePresetMeta kCrtUnderground = []
    {
        VerticalFramePresetMeta m;
        m.id          = VerticalFramePresetId::crtUnderground;
        m.slug        = "02_crt_underground_9x16";
        m.titleEn     = "9:16 CRT Underground Vertical Frame";
        m.titleZh     = "9:16 CRT 地下复古录屏框";
        m.shortTagKey = "9:16 CRT Underground";
        m.themeId     = PinkXP::ThemeId::jungle;
        m.skinId      = PinkXP::SkinId::crt;
        m.cutoutY0    = 0.3125f;
        m.cutoutY1    = 0.6875f;
        // 上区 [0..5/16]：CRT 铭牌 + 编织示波器；中区 [5/16..11/16]：16:9 透明窗；下区 [11/16..1]：DV 斑马语谱 + LED 频谱
        m.tiles = {
            { ModuleType::trackCard,               0.0000f, 0.0000f, 1.0000f, 0.1250f, "style", 1.0, "coverStyle", 3.0 },
            themed ({ ModuleType::wovenScope,      0.0000f, 0.1250f, 1.0000f, 0.3125f }),
            { ModuleType::spectrogram,             0.0000f, 0.6875f, 1.0000f, 0.8750f, "shaper", 2.0, "contourMode", 7.0 },
            { ModuleType::spectrum,                0.0000f, 0.8750f, 1.0000f, 1.0000f, "fillStyle", 5.0, "peakHold", 1.0 }
        };
        return m;
    }();

    static const VerticalFramePresetMeta kMinimalVocal = []
    {
        VerticalFramePresetMeta m;
        m.id          = VerticalFramePresetId::minimalVocal;
        m.slug        = "03_minimal_vocal_9x16";
        m.titleEn     = "9:16 Minimal Vocal Mix Vertical Frame";
        m.titleZh     = "9:16 极简人声混音竖屏框";
        m.shortTagKey = "9:16 Minimal Vocal";
        m.themeId     = PinkXP::ThemeId::voidGrey;
        m.skinId      = PinkXP::SkinId::pinkXP;
        m.cutoutY0    = 0.2500f;
        m.cutoutY1    = 0.7500f;
        // 上区 [0..4/16]：Compact Bar 铭牌 + 响度表；中区 [4/16..12/16]：超大极净透明窗；下区 [12/16..1]：频谱 + 响度着色波形（禁用齿音）
        m.tiles = {
            { ModuleType::trackCard,               0.0000f, 0.0000f, 1.0000f, 0.1250f, "style", 1.0 },
            { ModuleType::loudness,                0.0000f, 0.1250f, 1.0000f, 0.2500f, "style", 1.0 },
            { ModuleType::spectrum,                0.0000f, 0.7500f, 1.0000f, 0.8750f, "fillStyle", 1.0 },
            themed ({ ModuleType::waveform,        0.0000f, 0.8750f, 1.0000f, 1.0000f, "colorSource", 1.0 })
        };
        return m;
    }();

    static const VerticalFramePresetMeta kFullBleedBeatMv = []
    {
        VerticalFramePresetMeta m;
        m.id          = VerticalFramePresetId::fullBleedBeatMv;
        m.slug        = "04_full_bleed_beat_mv_9x16";
        m.titleEn     = "9:16 Full-Bleed Beat MV";
        m.titleZh     = "9:16 满屏 Beat MV 舞台";
        m.shortTagKey = "9:16 Full-Bleed Beat MV";
        m.themeId     = PinkXP::ThemeId::blackPink;
        m.skinId      = PinkXP::SkinId::pinkXP;
        m.cutoutY0    = 0.0f;
        m.cutoutY1    = 0.0f;
        // 满画幅竖屏 MV 舞台（零中空，适配 P08 9:16 Beat MV 导出与抖音/Shorts 满屏可视化）
        m.tiles = {
            { ModuleType::trackCard,               0.0000f, 0.0000f, 1.0000f, 0.1250f, "style", 1.0, "coverStyle", 2.0 },
            themed ({ ModuleType::visualStage,     0.0000f, 0.1250f, 1.0000f, 0.5625f }),
            { ModuleType::spectrum,                0.0000f, 0.5625f, 1.0000f, 0.6875f, "fillStyle", 4.0, "peakHold", 1.0 },
            { ModuleType::waveform,                0.0000f, 0.6875f, 1.0000f, 0.8125f, "colorSource", 1.0 },
            themed ({ ModuleType::stereoSpeakers,  0.0000f, 0.8125f, 0.6100f, 1.0000f, "speakerLayout", 1.0 }),
            { ModuleType::vuMeter,                 0.6100f, 0.8125f, 1.0000f, 1.0000f, "meterType", 1.0, "channels", 1.0, "barDialStyle", 1.0 }
        };
        return m;
    }();

    static const VerticalFramePresetMeta kMilkdropShortsStage = []
    {
        VerticalFramePresetMeta m;
        m.id          = VerticalFramePresetId::milkdropShortsStage;
        m.slug        = "05_milkdrop_shorts_stage_9x16";
        m.titleEn     = "9:16 MilkDrop Shorts Stage";
        m.titleZh     = "9:16 MilkDrop 竖屏舞台";
        m.shortTagKey = "9:16 MilkDrop Shorts";
        m.themeId     = PinkXP::ThemeId::blackPink;
        m.skinId      = PinkXP::SkinId::pinkXP;
        m.cutoutY0    = 0.0f;
        m.cutoutY1    = 0.0f;
        // 满画幅竖屏 MilkDrop 巨幕 + 歌曲铭牌 + 频谱 + 双针 VU
        m.tiles = {
            { ModuleType::trackCard,               0.0000f, 0.0000f, 1.0000f, 0.1250f, "style", 1.0, "coverStyle", 4.0 },
            { ModuleType::milkdrop,                0.0000f, 0.1250f, 1.0000f, 0.8125f },
            themed ({ ModuleType::spectrum,        0.0000f, 0.8125f, 0.6200f, 1.0000f }),
            { ModuleType::vuMeter,                 0.6200f, 0.8125f, 1.0000f, 1.0000f, "meterType", 0.0, "needleDialStyle", 2.0, "channels", 1.0 }
        };
        return m;
    }();

    switch (id)
    {
        case VerticalFramePresetId::crtUnderground:      return kCrtUnderground;
        case VerticalFramePresetId::minimalVocal:        return kMinimalVocal;
        case VerticalFramePresetId::fullBleedBeatMv:     return kFullBleedBeatMv;
        case VerticalFramePresetId::milkdropShortsStage: return kMilkdropShortsStage;
        case VerticalFramePresetId::cyberBeat:
        default:                                         return kCyberBeat;
    }
}

juce::Rectangle<int> computeAdaptive9x16WindowBounds (juce::Rectangle<int> workArea,
                                                      int chromeHeightPx,
                                                      int maxCanvasHeight) noexcept
{
    const auto safeWork = workArea.isEmpty()
                              ? juce::Rectangle<int> (0, 0, 1920, 1040)
                              : workArea;
    const int chromeH = juce::jmax (0, chromeHeightPx);
    const int maxAvailCanvasH = juce::jmax (320, juce::jmin (maxCanvasHeight, safeWork.getHeight() - chromeH));
    const int maxAvailCanvasW = juce::jmax (280, safeWork.getWidth());

    // 严格以 9:16 比例等比缩进目标工作区（例如 1080p workH=1040 -> 576x1024; 2K -> 768x1368; 4K -> 1080x1920）
    int canvasH = snapDownGrid (maxAvailCanvasH);
    int canvasW = snapNearestGrid ((int) std::round ((double) canvasH * 9.0 / 16.0));
    if (canvasW > maxAvailCanvasW)
    {
        canvasW = snapDownGrid (maxAvailCanvasW);
        canvasH = snapDownGrid ((int) std::round ((double) canvasW * 16.0 / 9.0));
    }

    canvasW = juce::jlimit (280, maxAvailCanvasW, juce::jmax (280, canvasW));
    canvasH = juce::jlimit (320, maxAvailCanvasH, juce::jmax (320, canvasH));

    const int winW = juce::jmin (safeWork.getWidth(),  canvasW);
    const int winH = juce::jmin (safeWork.getHeight(), canvasH + chromeH);
    const int x    = safeWork.getX() + (safeWork.getWidth()  - winW) / 2;
    const int y    = safeWork.getY() + (safeWork.getHeight() - winH) / 2;
    return { x, y, winW, winH };
}

PresetPackage buildOfficialVerticalPresetPackage (VerticalFramePresetId id)
{
    const auto& meta = getVerticalFramePresetMeta (id);

    PresetPackage pkg;
    pkg.schemaVersion  = Limits::kSchemaVersion;
    pkg.kind           = PresetKind::fullSetup;
    pkg.title          = meta.titleEn;
    pkg.appVersion     = JucePlugin_VersionString;
    pkg.refCanvasW     = kRefVerticalW;
    pkg.refCanvasH     = kRefVerticalH;
    pkg.refWorkW       = 1920;
    pkg.refWorkH       = 2160;
    pkg.windowMode     = WindowMode::verticalStrip;
    pkg.windowAnchor   = WindowAnchor::center;
    pkg.isStickLayout  = false;
    pkg.stickEdge      = 0;
    pkg.stickThickness = 0;
    pkg.chromeHidden   = true;
    pkg.theme          = buildThemeSnippetForPreset (meta.themeId, meta.skinId);

    juce::ValueTree rawLayout ("PBEQ_Layout");
    rawLayout.setProperty ("version", 1, nullptr);
    rawLayout.setProperty ("canvasW", kRefVerticalW, nullptr);
    rawLayout.setProperty ("canvasH", kRefVerticalH, nullptr);

    auto mapX = [] (float u)
    {
        return juce::jlimit (0, kRefVerticalW, snapNearestGrid ((int) std::round ((double) u * (double) kRefVerticalW)));
    };
    auto mapY = [] (float v)
    {
        return juce::jlimit (0, kRefVerticalH, snapNearestGrid ((int) std::round ((double) v * (double) kRefVerticalH)));
    };

    int nextId = 1;
    for (const auto& t : meta.tiles)
    {
        const auto typeStr = moduleTypeToString (t.type);
        const int x0 = mapX (t.x0);
        const int y0 = mapY (t.y0);
        const int x1 = mapX (t.x1);
        const int y1 = mapY (t.y1);

        juce::ValueTree mod ("Module");
        mod.setProperty ("id",       "p06_" + juce::String (nextId++), nullptr);
        mod.setProperty ("type",     typeStr,                          nullptr);
        mod.setProperty ("x",        x0,                               nullptr);
        mod.setProperty ("y",        y0,                               nullptr);
        mod.setProperty ("w",        juce::jmax (64, x1 - x0),         nullptr);
        mod.setProperty ("h",        juce::jmax (64, y1 - y0),         nullptr);
        mod.setProperty ("floating", false,                            nullptr);

        juce::ValueTree state ("state");
        if (t.type == ModuleType::trackCard)
        {
            state.setProperty ("trackTitle",        buildDefaultTrackTitleForPreset (id), nullptr);
            state.setProperty ("producerCredit",    "PROD. BY @Y2K",                      nullptr);
            state.setProperty ("customBpm",         "140",                                nullptr);
            state.setProperty ("customKey",         "F#m",                                nullptr);
            state.setProperty ("showBpmKey",        true,                                 nullptr);
            state.setProperty ("showTransportBar",  true,                                 nullptr);
            state.setProperty ("showCoverSlot",     true,                                 nullptr);
            state.setProperty ("pixelCoverFilter",  false,                                nullptr);
            state.setProperty ("followSystem",      false,                                nullptr);
        }
        if (t.type == ModuleType::milkdrop)
        {
            pkg.milkdrop.hasVisual           = true;
            pkg.milkdrop.visual.follow_theme = true;
            juce::ValueTree vis ("visual");
            vis.setProperty ("followTheme", true, nullptr);
            state.appendChild (vis, nullptr);
        }
        if (t.k1 != nullptr) state.setProperty (t.k1, t.v1, nullptr);
        if (t.k2 != nullptr) state.setProperty (t.k2, t.v2, nullptr);
        if (t.k3 != nullptr) state.setProperty (t.k3, t.v3, nullptr);
        if (t.k4 != nullptr) state.setProperty (t.k4, t.v4, nullptr);
        if (t.k5 != nullptr) state.setProperty (t.k5, t.v5, nullptr);
        if (t.themeExclusive) state.setProperty ("themeExclusive", true, nullptr);
        if (state.getNumProperties() > 0 || state.getNumChildren() > 0)
            mod.appendChild (state, nullptr);

        rawLayout.appendChild (mod, nullptr);
    }

    std::vector<BundledSticker> dummyStickers;
    pkg.layoutTree = sanitizeLayoutTreeForShare (rawLayout, false, dummyStickers, nullptr, &pkg.moduleTypes);

    juce::ValueTree emptyFloating ("PBEQ_FloatingModules");
    pkg.floatingTree = sanitizeFloatingTreeForShare (emptyFloating, &pkg.moduleTypes);
    return pkg;
}

juce::Image renderVerticalFrameWorkshopPreview (VerticalFramePresetId id,
                                                const PresetPackage& pkg,
                                                int width,
                                                int height)
{
    width  = juce::jlimit (320, 1600, width);
    height = juce::jlimit (180, 900, height);

    const auto& meta = getVerticalFramePresetMeta (id);

    juce::Colour accent   = juce::Colour (0xffff4fb5);
    juce::Colour accent2  = juce::Colour (0xff00f0ff);
    juce::Colour modFill  = juce::Colour (0xff140914);
    juce::Colour ink      = juce::Colour (0xfff6f2f8);
    juce::String subtitle = "CYBER BEAT // PINK XP";
    if (id == VerticalFramePresetId::crtUnderground)
    {
        accent   = juce::Colour (0xff2bff66);
        accent2  = juce::Colour (0xffff4fb5);
        modFill  = juce::Colour (0xff08140b);
        ink      = juce::Colour (0xffd8ffe0);
        subtitle = "CRT PHOSPHOR // UNDERGROUND";
    }
    else if (id == VerticalFramePresetId::minimalVocal)
    {
        accent   = juce::Colour (0xffe8eaf2);
        accent2  = juce::Colour (0xffff5aa5);
        modFill  = juce::Colour (0xff121318);
        ink      = juce::Colour (0xfff2f4fa);
        subtitle = "VOID GREY // MINIMAL VOCAL";
    }

    juce::Image img (juce::Image::ARGB, width, height, true, juce::SoftwareImageType {});
    juce::Graphics g (img);

    // 1) 全画幅暗色 DAW 钢琴卷帘 / 工程轨道画布（无渐变、硬直角网格）
    g.fillAll (juce::Colour (0xff0c0f17));
    g.setColour (juce::Colour (0xff181e2c));
    for (int gx = 0; gx < width; gx += 32)
        g.fillRect (gx, 0, 1, height);
    for (int gy = 0; gy < height; gy += 24)
        g.fillRect (0, gy, width, 1);

    // 工程节拍小节竖线
    g.setColour (juce::Colour (0xff252e44));
    for (int bx = 64; bx < width; bx += 128)
        g.fillRect (bx, 0, 2, height);

    // 多轨 DAW MIDI 片段（横穿中央 9:16 透明窗，直观呈现“透出下方 DAW 工程”效果）
    struct ClipBar { float x0, y0, x1; uint32_t col; };
    static constexpr ClipBar kClips[] = {
        { 0.06f, 0.34f, 0.28f, 0xff2b7a69 },
        { 0.33f, 0.36f, 0.62f, 0xff5a76d4 },
        { 0.66f, 0.35f, 0.92f, 0xff2b7a69 },
        { 0.14f, 0.43f, 0.47f, 0xff36a88a },
        { 0.52f, 0.43f, 0.84f, 0xff465ea8 },
        { 0.24f, 0.50f, 0.68f, 0xffc45a98 },
        { 0.72f, 0.50f, 0.94f, 0xff803a62 },
        { 0.10f, 0.57f, 0.41f, 0xff803a62 },
        { 0.44f, 0.57f, 0.74f, 0xff36a88a },
        { 0.26f, 0.64f, 0.58f, 0xff5a76d4 }
    };
    const int clipH = juce::jmax (10, height / 34);
    for (const auto& c : kClips)
    {
        const int rx = (int) std::round (c.x0 * width);
        const int ry = (int) std::round (c.y0 * height);
        const int rw = juce::jmax (24, (int) std::round ((c.x1 - c.x0) * width));
        g.setColour (juce::Colour (c.col));
        g.fillRect (rx, ry, rw, clipH);
        g.setColour (juce::Colour (c.col).brighter (0.35f));
        g.fillRect (rx, ry, rw, 2);
        g.setColour (juce::Colour (0xff07090e));
        g.drawRect (rx, ry, rw, clipH, 1);
    }

    // DAW 垂直青色播放指针（贯穿整个 9:16 透明中窗）
    const int playheadX = width / 2 - 8;
    g.setColour (juce::Colour (0xff00f0ff));
    g.fillRect (playheadX, 0, 2, height);

    // 2) 居中精确 9:16 竖屏套框（416px 高 -> 234px 宽，精确 234/416 = 9/16）
    const int frameH = juce::jmin (height - 28, (int) std::round (height * 0.924));
    const int frameW = juce::jmax (120, (int) std::round ((double) frameH * 9.0 / 16.0));
    const int frameX = (width  - frameW) / 2;
    const int frameY = (height - frameH) / 2;
    const juce::Rectangle<int> frameRc (frameX, frameY, frameW, frameH);

    // 绘制套框内部各个模块（完全按 k/16 真实归一化坐标落位，中央 [cutoutY0..cutoutY1] 绝对透明留白！）
    for (const auto& t : meta.tiles)
    {
        const int tx0 = frameRc.getX() + (int) std::round (t.x0 * (float) frameRc.getWidth());
        const int ty0 = frameRc.getY() + (int) std::round (t.y0 * (float) frameRc.getHeight());
        const int tx1 = frameRc.getX() + (int) std::round (t.x1 * (float) frameRc.getWidth());
        const int ty1 = frameRc.getY() + (int) std::round (t.y1 * (float) frameRc.getHeight());
        const juce::Rectangle<int> mr (tx0 + 2, ty0 + 2,
                                       juce::jmax (12, tx1 - tx0 - 4),
                                       juce::jmax (12, ty1 - ty0 - 4));

        g.setColour (modFill);
        g.fillRect (mr);
        g.setColour (accent);
        g.drawRect (mr, 1);

        auto inner = mr.reduced (4, 3);
        const auto typeStr = moduleTypeToString (t.type);
        if (t.type == ModuleType::trackCard)
        {
            // 迷你封面像素方格 + 标题条 + 底部勋章
            const int covSz = juce::jlimit (14, 34, inner.getHeight() - 2);
            const auto cov = inner.removeFromLeft (covSz).withHeight (covSz);
            g.setColour (juce::Colour (0xff261238));
            g.fillRect (cov);
            g.setColour (accent);
            g.fillRect (cov.reduced (4, covSz / 3));
            g.setColour (accent2);
            g.fillRect (cov.getX() + 2, cov.getBottom() - 6, cov.getWidth() - 4, 4);
            g.drawRect (cov, 1);

            inner.removeFromLeft (6);
            g.setColour (ink);
            g.setFont (PinkXP::getNoteFont (9.0f, juce::Font::bold));
            g.drawText (buildDefaultTrackTitleForPreset (id), inner.removeFromTop (14),
                        juce::Justification::centredLeft, true);
            g.setColour (accent);
            g.fillRect (inner.getX(), inner.getBottom() - 6, inner.getWidth() * 65 / 100, 4);
            g.setColour (accent.withAlpha (0.35f));
            g.drawRect (inner.getX(), inner.getBottom() - 6, inner.getWidth(), 4, 1);
        }
        else if (t.type == ModuleType::spectrum)
        {
            static constexpr float kSpecBars[16] = {
                0.28f, 0.55f, 0.88f, 0.72f, 0.45f, 0.92f, 0.64f, 0.38f,
                0.76f, 0.52f, 0.84f, 0.42f, 0.30f, 0.48f, 0.24f, 0.16f
            };
            const int barGap = 2;
            const int bw = juce::jmax (3, (inner.getWidth() - barGap * 15) / 16);
            for (int bi = 0; bi < 16; ++bi)
            {
                const int bh = juce::jmax (3, (int) std::round (inner.getHeight() * kSpecBars[bi]));
                const int bx = inner.getX() + bi * (bw + barGap);
                g.setColour (accent.withAlpha (0.85f));
                g.fillRect (bx, inner.getBottom() - bh, bw, bh);
                g.setColour (ink);
                g.fillRect (bx, inner.getBottom() - bh - 2, bw, 2);
            }
        }
        else if (t.type == ModuleType::loudness)
        {
            g.setColour (ink);
            g.setFont (PinkXP::getNoteFont (8.5f, juce::Font::bold));
            const juce::String lufsSample ("LUFS -12.1");
            g.drawText (lufsSample, inner.removeFromTop (12), juce::Justification::centredLeft, false);
            const int segs = 18;
            const int sw = juce::jmax (3, (inner.getWidth() - (segs - 1) * 2) / segs);
            for (int si = 0; si < segs; ++si)
            {
                g.setColour (si < 13 ? accent : accent.withAlpha (0.22f));
                g.fillRect (inner.getX() + si * (sw + 2), inner.getCentreY() - 3, sw, 6);
            }
        }
        else if (t.type == ModuleType::oscilloscope || t.type == ModuleType::wovenScope || t.type == ModuleType::waveform)
        {
            const int cy = inner.getCentreY();
            g.setColour (accent.withAlpha (0.30f));
            g.fillRect (inner.getX(), cy, inner.getWidth(), 1);
            g.setColour (accent);
            const int steps = juce::jmax (16, inner.getWidth() / 4);
            for (int si = 0; si < steps; ++si)
            {
                const float ph = (float) si * 0.55f;
                const int amp  = (int) std::round (std::sin (ph) * std::cos (ph * 0.37f) * (float) (inner.getHeight() / 2 - 3));
                const int px   = inner.getX() + si * inner.getWidth() / steps;
                g.fillRect (px, cy - std::abs (amp), 3, juce::jmax (2, std::abs (amp) * 2));
            }
        }
        else if (t.type == ModuleType::visualStage)
        {
            // 极光像素雷达同心方框
            const int side = juce::jmin (inner.getWidth(), inner.getHeight()) - 4;
            const auto sq = inner.withSizeKeepingCentre (side, side);
            g.setColour (accent.withAlpha (0.35f));
            g.drawRect (sq, 1);
            g.setColour (accent);
            g.drawRect (sq.reduced (side / 5), 2);
            g.setColour (ink);
            g.fillRect (sq.withSizeKeepingCentre (6, 6));
        }
        else if (t.type == ModuleType::virtuPet)
        {
            // 像素桌宠轮廓剪影
            const auto p = inner.withSizeKeepingCentre (24, 24);
            g.setColour (ink);
            g.fillRect (p.getX() + 4, p.getY() + 6, 16, 14);
            g.fillRect (p.getX() + 4, p.getY() + 2, 4, 4);
            g.fillRect (p.getRight() - 8, p.getY() + 2, 4, 4);
            g.setColour (accent);
            g.fillRect (p.getX() + 7, p.getY() + 10, 3, 3);
            g.fillRect (p.getRight() - 10, p.getY() + 10, 3, 3);
        }
        else
        {
            g.setColour (accent);
            g.setFont (PinkXP::getNoteFont (9.0f, juce::Font::bold));
            g.drawText (typeStr.toUpperCase(), inner, juce::Justification::centred, true);
        }
    }

    auto drawSchematicLabel = [&g] (const juce::String& label, juce::Rectangle<int> rc, juce::Justification just, bool ellipsis = true)
    {
        g.drawText (label, rc, just, ellipsis);
    };

    // 开放 16:9 透明中窗标注角标（仅开放中空套框绘制；满屏 Beat MV / MilkDrop 舞台跳过）
    if (meta.cutoutY1 > meta.cutoutY0 + 0.01f)
    {
        const int cutY0 = frameRc.getY() + (int) std::round (meta.cutoutY0 * (float) frameRc.getHeight());
        const int cutY1 = frameRc.getY() + (int) std::round (meta.cutoutY1 * (float) frameRc.getHeight());
        const juce::Rectangle<int> cutRc (frameRc.getX() + 4, cutY0 + 3, frameRc.getWidth() - 8, juce::jmax (16, cutY1 - cutY0 - 6));
        g.setColour (accent2);
        const int brk = 10;
        g.fillRect (cutRc.getX(), cutRc.getY(), brk, 2);
        g.fillRect (cutRc.getX(), cutRc.getY(), 2, brk);
        g.fillRect (cutRc.getRight() - brk, cutRc.getY(), brk, 2);
        g.fillRect (cutRc.getRight() - 2, cutRc.getY(), 2, brk);
        g.fillRect (cutRc.getX(), cutRc.getBottom() - 2, brk, 2);
        g.fillRect (cutRc.getX(), cutRc.getBottom() - brk, 2, brk);
        g.fillRect (cutRc.getRight() - brk, cutRc.getBottom() - 2, brk, 2);
        g.fillRect (cutRc.getRight() - 2, cutRc.getBottom() - brk, 2, brk);

        const juce::Rectangle<int> cutTag (cutRc.getX() + 6, cutRc.getY() + 5, juce::jmin (144, cutRc.getWidth() - 12), 16);
        g.setColour (juce::Colour (0xdd0b0d14));
        g.fillRect (cutTag);
        g.setColour (accent2);
        g.drawRect (cutTag, 1);
        g.setFont (PinkXP::getNoteFont (8.5f, juce::Font::bold));
        drawSchematicLabel ("OPEN DAW CUTOUT", cutTag.reduced (4, 0), juce::Justification::centred, false);
    }

    // 外层 2px 硬直角 9:16 主框
    g.setColour (accent);
    g.drawRect (frameRc, 2);

    // 3) 左侧与右侧 Y2K 规格铭牌（硬 2px 边框、0px 直角、绝不压住居中 9:16 主框）
    auto drawSideCard = [&] (juce::Rectangle<int> rc, const juce::String& hdr)
    {
        g.setColour (juce::Colour (0xe610121c));
        g.fillRect (rc);
        g.setColour (accent);
        g.drawRect (rc, 2);
        auto bar = rc.reduced (2).removeFromTop (22);
        g.fillRect (bar);
        g.setColour (juce::Colour (0xff0b0d14));
        g.setFont (PinkXP::getNoteFont (10.0f, juce::Font::bold));
        drawSchematicLabel (hdr, bar.reduced (6, 0), juce::Justification::centredLeft, true);
    };

    const juce::Rectangle<int> leftCard (18, 26, frameRc.getX() - 34, 244);
    if (leftCard.getWidth() >= 140)
    {
        drawSideCard (leftCard, "9:16 VERTICAL FRAME");
        auto b = leftCard.reduced (10, 8).withTrimmedTop (24);
        g.setColour (ink);
        g.setFont (PinkXP::getNoteFont (12.0f, juce::Font::bold));
        g.drawFittedText (meta.titleEn, b.removeFromTop (34), juce::Justification::topLeft, 2);

        g.setColour (accent);
        g.setFont (PinkXP::getNoteFont (9.0f, juce::Font::bold));
        drawSchematicLabel (subtitle, b.removeFromTop (18), juce::Justification::centredLeft, true);

        b.removeFromTop (6);
        g.setColour (ink.withAlpha (0.85f));
        g.setFont (PinkXP::getNoteFont (9.0f, juce::Font::plain));
        static constexpr const char* kLeftSpecs[3] = {
            "REF: 1080x1920 (ADAPTIVE)",
            "WINDOW: VERTICAL 9:16",
            "BACKDROP: TRANSPARENT"
        };
        for (const char* line : kLeftSpecs)
            drawSchematicLabel (line, b.removeFromTop (17), juce::Justification::centredLeft, true);

        b.removeFromTop (6);
        g.setColour (accent2);
        g.setFont (PinkXP::getNoteFont (9.0f, juce::Font::bold));
        drawSchematicLabel ("MODULES (" + juce::String ((int) meta.tiles.size()) + "):",
                            b.removeFromTop (16), juce::Justification::centredLeft, true);

        g.setColour (ink.withAlpha (0.82f));
        g.setFont (PinkXP::getNoteFont (8.5f, juce::Font::plain));
        for (const auto& mType : pkg.moduleTypes)
            drawSchematicLabel ("- " + mType.toUpperCase(), b.removeFromTop (14), juce::Justification::centredLeft, true);
    }

    const juce::Rectangle<int> rightCard (frameRc.getRight() + 16, height - 210,
                                          width - (frameRc.getRight() + 34), 184);
    if (rightCard.getWidth() >= 140)
    {
        drawSideCard (rightCard, "WORKSHOP 1-CLICK");
        auto b = rightCard.reduced (10, 8).withTrimmedTop (24);
        g.setColour (ink);
        g.setFont (PinkXP::getNoteFont (9.5f, juce::Font::bold));
        drawSchematicLabel ("TRANSPARENT DAW CUTOUT", b.removeFromTop (20), juce::Justification::centredLeft, true);
        g.setColour (ink.withAlpha (0.85f));
        g.setFont (PinkXP::getNoteFont (9.0f, juce::Font::plain));
        static constexpr const char* kRightBullets[4] = {
            "- 9:16 TRANSPARENT FRAME",
            "- ZERO CROP READY",
            "- TIKTOK / REELS / SHORTS",
            "- SCHEMA V1 PORTABLE"
        };
        for (const char* line : kRightBullets)
            drawSchematicLabel (line, b.removeFromTop (18), juce::Justification::centredLeft, true);

        auto badge = b.removeFromBottom (24);
        g.setColour (modFill);
        g.fillRect (badge);
        g.setColour (accent);
        g.drawRect (badge, 2);
        g.setColour (ink);
        g.setFont (PinkXP::getNoteFont (9.5f, juce::Font::bold));
        drawSchematicLabel ("Y2K METER // FREE", badge, juce::Justification::centred, false);
    }

    // 外围整体 2px 硬黑框
    g.setColour (juce::Colour (0xff05060a));
    g.drawRect (img.getBounds(), 2);
    return img;
}

bool exportAllOfficialVerticalPresetPackages (const juce::File& outputRootDir,
                                              juce::String& outError)
{
    if (! outputRootDir.createDirectory())
    {
        outError = "Failed to create preset package output directory: " + outputRootDir.getFullPathName();
        return false;
    }

    static constexpr VerticalFramePresetId kAll[5] = {
        VerticalFramePresetId::cyberBeat,
        VerticalFramePresetId::crtUnderground,
        VerticalFramePresetId::minimalVocal,
        VerticalFramePresetId::fullBleedBeatMv,
        VerticalFramePresetId::milkdropShortsStage
    };

    for (auto id : kAll)
    {
        const auto& meta = getVerticalFramePresetMeta (id);
        const auto pkg   = buildOfficialVerticalPresetPackage (id);
        const auto dir   = outputRootDir.getChildFile (meta.slug);

        juce::String err;
        if (! writePackageToDirectory (pkg, dir, err))
        {
            outError = juce::String (meta.slug) + ": " + err;
            return false;
        }

        // 生成 800x450 16:9 创意工坊封面预览（精确居中 9:16 竖屏套框 + 暗色 DAW 透明穿底窗，< 1 MB Valve 合规）
        const auto previewImg = renderVerticalFrameWorkshopPreview (id, pkg, 800, 450);
        juce::File actualPreview;
        if (! savePreviewImageUnderLimit (previewImg, dir.getChildFile ("preview.png"), actualPreview, err))
        {
            outError = juce::String (meta.slug) + " preview: " + err;
            return false;
        }
    }

    return true;
}

} // namespace y2k::preset
