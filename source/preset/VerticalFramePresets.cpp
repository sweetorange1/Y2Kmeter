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
            case VerticalFramePresetId::crtUnderground: return "UNDERGROUND TAPE 1999";
            case VerticalFramePresetId::minimalVocal:   return "VOCAL SESSION // MASTER";
            case VerticalFramePresetId::cyberBeat:
            default:                                    return "CYBER BEAT VIP // 140BPM";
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
        // 上区 [0..5/16]：TrackCard + 频谱；中区 [5/16..11/16]：16:9 完整透明穿底窗；下区 [11/16..1]：极光雷达 + 蹦迪桌宠 + 示波器
        m.tiles = {
            { ModuleType::trackCard,    0.00f, 0.0000f, 1.00f, 0.1875f, "style", 0.0, "showHardwareBadge", 1.0, "showWorkshopBadge", 1.0 },
            { ModuleType::spectrum,     0.00f, 0.1875f, 1.00f, 0.3125f, "fillStyle", 4.0, "peakHold", 1.0 },
            { ModuleType::visualStage,  0.00f, 0.6875f, 0.50f, 0.8750f, "polar_mode", 0.0, "polar_color", 0.0 },
            { ModuleType::virtuPet,     0.50f, 0.6875f, 1.00f, 0.8750f },
            { ModuleType::oscilloscope, 0.00f, 0.8750f, 1.00f, 1.0000f, "displayMode", 0.0 }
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
        // 上区 [0..5/16]：CRT 铭牌 + 编织示波器；中区 [5/16..11/16]：16:9 透明窗；下区 [11/16..1]：实时扒谱 + 荧光频谱
        m.tiles = {
            { ModuleType::trackCard,    0.00f, 0.0000f, 1.00f, 0.1875f, "style", 0.0, "showHardwareBadge", 1.0, "showWorkshopBadge", 1.0 },
            { ModuleType::wovenScope,   0.00f, 0.1875f, 1.00f, 0.3125f },
            { ModuleType::harmonicRoll, 0.00f, 0.6875f, 1.00f, 0.8750f, "itemRoll", 1.0, "itemWheel", 0.0, "itemTuner", 1.0 },
            { ModuleType::spectrum,     0.00f, 0.8750f, 1.00f, 1.0000f, "fillStyle", 3.0, "peakHold", 1.0 }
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
        // 上区 [0..4/16]：Compact Bar 铭牌 + 响度表；中区 [4/16..12/16]：超大极净透明窗；下区 [12/16..1]：齿音高亮波形 + 频谱
        m.tiles = {
            { ModuleType::trackCard, 0.00f, 0.0000f, 1.00f, 0.1250f, "style", 1.0, "showHardwareBadge", 1.0, "showWorkshopBadge", 1.0 },
            { ModuleType::loudness,  0.00f, 0.1250f, 1.00f, 0.2500f, "style", 1.0 },
            { ModuleType::waveform,  0.00f, 0.7500f, 1.00f, 0.8750f, "colorSource", 2.0 },
            { ModuleType::spectrum,  0.00f, 0.8750f, 1.00f, 1.0000f }
        };
        return m;
    }();

    switch (id)
    {
        case VerticalFramePresetId::crtUnderground: return kCrtUnderground;
        case VerticalFramePresetId::minimalVocal:   return kMinimalVocal;
        case VerticalFramePresetId::cyberBeat:
        default:                                    return kCyberBeat;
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
            state.setProperty ("showBpmKey",        true,                                 nullptr);
            state.setProperty ("showTransportBar",  true,                                 nullptr);
            state.setProperty ("showCoverSlot",     true,                                 nullptr);
            state.setProperty ("pixelCoverFilter",  true,                                 nullptr);
            state.setProperty ("showHardwareBadge", true,                                 nullptr);
            state.setProperty ("showWorkshopBadge", true,                                 nullptr);
            state.setProperty ("followSystem",      false,                                nullptr);
        }
        if (t.k1 != nullptr) state.setProperty (t.k1, t.v1, nullptr);
        if (t.k2 != nullptr) state.setProperty (t.k2, t.v2, nullptr);
        if (t.k3 != nullptr) state.setProperty (t.k3, t.v3, nullptr);
        if (t.k4 != nullptr) state.setProperty (t.k4, t.v4, nullptr);
        if (state.getNumProperties() > 0)
            mod.appendChild (state, nullptr);

        rawLayout.appendChild (mod, nullptr);
    }

    std::vector<BundledSticker> dummyStickers;
    pkg.layoutTree = sanitizeLayoutTreeForShare (rawLayout, false, dummyStickers, nullptr, &pkg.moduleTypes);

    juce::ValueTree emptyFloating ("PBEQ_FloatingModules");
    pkg.floatingTree = sanitizeFloatingTreeForShare (emptyFloating, &pkg.moduleTypes);
    return pkg;
}

bool exportAllOfficialVerticalPresetPackages (const juce::File& outputRootDir,
                                              juce::String& outError)
{
    if (! outputRootDir.createDirectory())
    {
        outError = "Failed to create preset package output directory: " + outputRootDir.getFullPathName();
        return false;
    }

    static constexpr VerticalFramePresetId kAll[3] = {
        VerticalFramePresetId::cyberBeat,
        VerticalFramePresetId::crtUnderground,
        VerticalFramePresetId::minimalVocal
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

        // 生成 800x450 16:9 创意工坊示意图预览（< 1 MB Valve 合规，纯 SoftwareImageType）
        const auto previewImg = renderLayoutSchematicPreview (pkg, 800, 450);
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
