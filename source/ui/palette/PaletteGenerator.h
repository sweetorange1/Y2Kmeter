// ==========================================================
// PaletteGenerator.h —— 主题生成器与内置预设唯一事实源（纯 C++，不依赖 JUCE UI）
//
//   Single Source of Truth：
//     内置 12 套官方预设与调色工作室共用 ThemeSpec → generate() 同一管线，
//     选中任意预设 → 打开控制台 → 保存为「我的配色」→ 再次应用，全 19+ 槽位逐像素零漂移。
//
//   核心能力：
//     · OKLCH 色域尖点吸附（findGamutCusp + maxChromaAt）：全 360° 支持高荧光（Jungle 级）
//     · Light 降序（浅交互底 → 高对比深读数 ≥4.5:1）/ Dark 升序（暗渊底 → 高燃荧光读数）
//     · 强制 face == btnFace 且与 content 同极性，wcag(ink, face) >= 4.5 纳入 Q1 护栏
// ==========================================================
#pragma once

#include "OkLchUtils.h"
#include "ThemeSpec.h"
#include <array>
#include <string>
#include <vector>

namespace y2kpal
{
    struct GeneratedTheme
    {
        // ---- 19 个既有 PinkXP 槽位（语义不变）----
        std::array<Rgb8, 8> pink;             // pink50..pink700（Light 降序，Dark 升序，= chartRamp）
        Rgb8 hl, face, shdw, dark;            // Win95 边框四色（hl > face > shdw > dark）
        Rgb8 ink, sel, selInk;
        Rgb8 desktop, desktop2;
        Rgb8 content, btnFace;

        // ---- 扩展字段 ----
        Rgb8 accent;                          // 主强调色（= sel）
        Rgb8 accent2;                         // 次强调色（和谐方式派生）
        std::array<Rgb8, 8> chartRamp;        // 图表渐变 8 阶（与 pink 同步）
        Rgb8 danger, warn, ok;                // 语义状态色

        // 各角色是否被用户手动覆盖（Q7 提示用）
        std::array<bool, kRoleCount> overridden {};

        // 护栏提示（被自动修正或手动值偏离护栏时给出轻提示）
        std::vector<std::string> notes;
    };

    // 由 ThemeSpec 生成完整主题（Recipe + Guardrails）
    GeneratedTheme generate(const ThemeSpec& spec);

    // 单一真源强调色预览计算（供 HueRing 720 阶查表与 ThemeSwatchBar 色票共用）
    Rgb8 computeAccentRgbForParams(float hue, Brightness brightness, float vibe, float neon) noexcept;
    Rgb8 computeAccentRgb(const ThemeSpec& spec) noexcept;

    // ---- 内置官方预设（Single Source of Truth：全部是标准 ThemeSpec）----
    //   themeId 与 PinkXP::ThemeId 枚举整数值严格冻结一致（0..10, 12；11 为 custom）
    struct BuiltinPresetDef
    {
        int         themeId     = 0;
        const char* displayName = "";
        const char* keywordHint = "";
        ThemeSpec   spec;
    };

    const std::vector<BuiltinPresetDef>& getBuiltinPresetSpecs();
    const BuiltinPresetDef* findBuiltinPresetSpec(int themeId);

    // 从两个关键色反推 ThemeSpec（仅用于极旧 v2.9 双色自定义存档迁移）：
    //   accent     → 色相 + vibe + 锁定 Accent
    //   background → 明暗 + 背景染色 + 锁定 Background
    bool fitSpecFromThemeColors(const Rgb8& accent, const Rgb8& background, ThemeSpec& out);

    // 精选随机配方库（≥ 20 组新版高荧光 / 亚文化 / 清爽亮色合法配方）
    struct RandomRecipe
    {
        float       hue         = 330.0f;
        Brightness  brightness  = Brightness::Dark;
        float       vibe        = 1.6f;
        float       bgTint      = 1.0f;
        float       neon        = 0.5f;
        Harmony     harmony     = Harmony::Analogous;
        PatternTint patternTint = PatternTint::Tinted;
    };
    const std::vector<RandomRecipe>& getCuratedRecipes();
}
