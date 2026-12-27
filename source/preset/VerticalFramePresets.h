#pragma once

// ============================================================================
// source/preset/VerticalFramePresets.h
//   P06 Phase 1: 3 套官方「9:16 竖屏工程录屏套框」定义、跨分辨率自适应几何
//   计算与便携式 Schema v1 Y2KPresetPackage 导出器（零 Steamworks 依赖）。
//
//   核心设计原则：
//     · 参考画幅锁定 1080x1920（精确 9:16 竖屏比例），在 720p / 1080p / 2K / 4K
//       显示器工作区内等比居中缩放、绝不溢出、绝不重叠；
//     · 中央完整留白 16:9 透明穿底窗（Open Center Cutout，零模块遮挡），
//       正好露出下方 FL Studio / Ableton / Logic 钢琴卷帘与工程轨道；
//     · 3 套风格覆盖主流音乐人/制作人录屏赛道：
//         1) 9:16 Cyber Beat Vertical Frame      (赛博竖屏 Beat 套框)
//         2) 9:16 CRT Underground Vertical Frame (CRT 地下复古录屏框)
//         3) 9:16 Minimal Vocal Mix Vertical Frame (极简人声混音竖屏框)
// ============================================================================

#include <JuceHeader.h>
#include "source/preset/Y2KPresetPackage.h"
#include "source/ui/ModuleWorkspace.h"
#include "source/ui/PinkXPStyle.h"

#include <vector>

namespace y2k::preset
{

enum class VerticalFramePresetId : int
{
    cyberBeat           = 0,
    crtUnderground      = 1,
    minimalVocal        = 2,
    fullBleedBeatMv     = 3,
    milkdropShortsStage = 4
};

// The menu preview, live layout and exported official frames share one tile.
// Exclusive mode is independent of a module's underlying display-mode enum.
struct LayoutTileSpec
{
    ModuleType type = ModuleType::spectrum;
    float      x0   = 0.0f;
    float      y0   = 0.0f;
    float      x1   = 1.0f;
    float      y1   = 1.0f;

    const char* k1 = nullptr; double v1 = 0.0;
    const char* k2 = nullptr; double v2 = 0.0;
    const char* k3 = nullptr; double v3 = 0.0;
    const char* k4 = nullptr; double v4 = 0.0;
    const char* k5 = nullptr; double v5 = 0.0;
    bool themeExclusive = false;
};

constexpr LayoutTileSpec themed (LayoutTileSpec tile) noexcept
{
    tile.themeExclusive = true;
    return tile;
}

using VerticalFrameTileSpec = LayoutTileSpec;

struct VerticalFramePresetMeta
{
    VerticalFramePresetId id          = VerticalFramePresetId::cyberBeat;
    const char*           slug        = "";
    const char*           titleEn     = "";
    const char*           titleZh     = "";
    const char*           shortTagKey = "";
    PinkXP::ThemeId       themeId     = PinkXP::ThemeId::blackPink;
    PinkXP::SkinId        skinId      = PinkXP::SkinId::pinkXP;
    float                 cutoutY0    = 0.30f; // 透明中窗起止归一化 Y（必须零模块交叠）
    float                 cutoutY1    = 0.66f;
    std::vector<VerticalFrameTileSpec> tiles;
};

// 查询 3 套官方 9:16 竖屏预设定义
const VerticalFramePresetMeta& getVerticalFramePresetMeta (VerticalFramePresetId id);

// 计算在任意目标显示器工作区（720p/1080p/2K/4K）内不溢出且严格保持 9:16 比例的居中窗口尺寸（含 chromeH）
juce::Rectangle<int> computeAdaptive9x16WindowBounds (juce::Rectangle<int> workArea,
                                                      int chromeHeightPx = 0,
                                                      int maxCanvasHeight = 1920) noexcept;

// 构建单套官方 9:16 竖屏便携式 Schema v1 Y2KPresetPackage（已通过全部隐私脱敏与安全校验）
PresetPackage buildOfficialVerticalPresetPackage (VerticalFramePresetId id);

// 渲染 800x450（16:9 创意工坊封面）高保真竖屏套框示意图：
//   居中按精确 9:16 比例（234x416）叠加在暗色 DAW 钢琴卷帘画布上，清晰展示开放透明中窗与模块排布
juce::Image renderVerticalFrameWorkshopPreview (VerticalFramePresetId id,
                                                const PresetPackage& pkg,
                                                int width = 800,
                                                int height = 450);

// 将全部 3 套官方 9:16 竖屏套框落盘为独立 Schema v1 包目录（含 manifest.json + payload.xml + preview.png）
bool exportAllOfficialVerticalPresetPackages (const juce::File& outputRootDir,
                                              juce::String& outError);

} // namespace y2k::preset
