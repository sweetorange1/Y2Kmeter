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
        std::array<Rgb8, 8> pink;             // pink50..pink700（Light 降序：浅交互底 → 高对比深读数 ≥4.5；Dark 升序）
        Rgb8 hl, face, shdw, dark;            // Win95 边框四色（hl > face > shdw > dark）
        Rgb8 ink, sel, selInk;
        Rgb8 desktop, desktop2;
        Rgb8 content, btnFace;

        // ---- 扩展字段 ----
        Rgb8 accent;                          // 主强调色（= sel）
        Rgb8 accent2;                         // 次强调色（和谐方式派生）
        Rgb8 chartAnchor;                     // 仪表主色锚点（Role::Chart 显式覆盖或跟随 accent，亦为底栏单色色票核心色）
        std::array<Rgb8, 8> chartRamp;        // 仪表图形渐变 8 阶（Light 下全程高净度清透色阶，杜绝暗灰泥巴）
        Rgb8 danger, warn, ok;                // 语义状态色

        // 各角色是否被用户手动覆盖（Q7 提示用）
        std::array<bool, kRoleCount> overridden {};

        // 护栏提示（被自动修正或手动值偏离护栏时给出轻提示）
        std::vector<std::string> notes;
    };

    // 由 ThemeSpec 生成完整主题（Recipe + Guardrails）
    GeneratedTheme generate(const ThemeSpec& spec);

    // 单一真源强调色与核心色票预览计算（供 HueRing 查表与 ThemeSwatchBar 单色核心色票共用）
    Rgb8 computeAccentRgbForParams(float hue, Brightness brightness, float vibe, float neon) noexcept;
    Rgb8 computeAccentRgb(const ThemeSpec& spec) noexcept;
    Rgb8 computeSwatchRgb(const ThemeSpec& spec) noexcept;

    // ---- 调色工作室交互变换原语（保色相重映射 / 等角全局色相旋转 / 明暗迁移 / 和谐重算）----
    //   · 拖动 Vibe/Neon/Tint：绝不清除已锁定彩色覆盖，保持各自色相并重映射 (L, C)；
    //   · 旋转 HueRing：同步等角旋转 spec.hue 与全部已锁定彩色覆盖（保留撞色夹角）；
    //   · 切换 Dark/Light：清除明暗结构锁，保留 Accent/Accent2/Chart 色相并按目标明暗重映射；
    //   · 切换 Harmony：清除 Accent2 按新和谐角派生；点 Mono 时解除 Accent/Chart 分离回归纯单色。
    ThemeSpec applyToneSlidersToSpec(const ThemeSpec& baseSpec,
                                     float newVibe, float newNeon, float newBgTint) noexcept;
    ThemeSpec rotateSpecHue(const ThemeSpec& baseSpec, float newHue) noexcept;
    ThemeSpec switchSpecBrightness(const ThemeSpec& baseSpec, Brightness targetBrightness) noexcept;
    ThemeSpec applyHarmonyToSpec(const ThemeSpec& baseSpec, Harmony targetHarmony) noexcept;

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
