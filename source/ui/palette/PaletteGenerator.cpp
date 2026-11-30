// ==========================================================
// PaletteGenerator.cpp —— v3 统一色域尖点荧光引擎 + 内置预设 SSOT 实现
//
//   所有颜色在 OKLCH 空间生成，转 sRGB 前统一 gamutClamp。
//   护栏顺序：
//     Q4 背景饱和度上限 → Q1 文字对 Surface/Control/Face 对比度 ≥ 4.5
//     → Q3 强调色可见度 → Q2 强调色上文字 ≥ 4.5
//     → Q5/Q8 图表色阶单调（Dark 升序 / Light 降序）且 pink600/700 ≥ 4.5
//     → Q6 边框明度顺序（hl > face > shdw > dark）
//   用户手动覆盖的角色只提示、不强制修改（Q7）。
// ==========================================================
#include "source/ui/palette/PaletteGenerator.h"
#include <cmath>

namespace y2kpal
{
    namespace
    {
        inline float clampRange(float x, float lo, float hi) noexcept
        {
            return std::max(lo, std::min(hi, x));
        }

        // ---- 和谐方式 → accent2 色相偏移 ----
        //   Mono 严格归零（0°），避免单色高荧光主题被硬掰偏色
        float harmonyOffset(Harmony h) noexcept
        {
            switch (h)
            {
                case Harmony::Mono:          return 0.0f;
                case Harmony::Analogous:     return 30.0f;
                case Harmony::Complementary: return 180.0f;
                case Harmony::Split:         return 150.0f;
                case Harmony::Triad:         return 120.0f;
                default:                     return 30.0f;
            }
        }

        // ---- 背景 C 上限（Q4）----
        //   Dark 高荧光适当放宽至 0.08 保留暗毒液绿/暗霓虹紫质感；Light 0.11 兼顾经典蓝底
        float backgroundChromaCap(Brightness b, float neonEff) noexcept
        {
            switch (b)
            {
                case Brightness::Light:   return 0.110f;
                case Brightness::AutoMid: return 0.065f;
                case Brightness::Dark:
                default:                  return lerpFloat(0.055f, 0.080f, neonEff);
            }
        }

        // ---- 强调色 OKLCH 核心公式（色域尖点荧光引擎，HueRing / 色票 / 生成器唯一真源）----
        OkLch computeAccentOkLch(float hue, Brightness brightness, float vibe, float neon) noexcept
        {
            hue  = wrapHue(hue);
            vibe = clamp02(vibe);
            neon = clamp01(neon);

            const float vNorm     = clamp01(vibe * 0.5f);
            const float colorGate = clamp01(vibe / 0.15f);   // vibe == 0 时真正归零（纯灰无偏色）
            const float neonEff   = neon * colorGate;
            const GamutCusp cusp  = findGamutCusp(hue);

            if (brightness == Brightness::Dark)
            {
                // 纯灰(vibe=0) L=0.46（深灰标题栏，对暗底 ΔL ≥ 0.25）；
                // 常规低荧光(neon≈0..0.3) 走耐看丝绒深色（L 贴合色相尖点 [0.60,0.72]，红不发粉、粉柔酷）；
                // 高荧光(neon→1) 沿曲线吸附到色域尖点 L_cusp(H)（绿 0.865、黄 0.96、青 0.905、洋红 0.70）
                const float velvetL = clampRange(cusp.L + 0.025f, 0.60f, 0.72f);
                const float baseL   = lerpFloat(0.46f, velvetL, clamp01(vibe * 1.1f));
                const float targetL = lerpFloat(baseL, cusp.L, neonEff * 0.96f);
                const float maxC    = maxChromaAt(targetL, hue);
                const float baseC   = std::min(0.118f * vibe, maxC * 0.84f);
                const float targetC = lerpFloat(baseC, maxC * 0.995f, neonEff) * colorGate;
                return { targetL, targetC, hue };
            }
            if (brightness == Brightness::Light)
            {
                // Light 柔美粉彩优先 + 按需拉升电光霓虹：
                //   · vibe == 0（Paper Grey 纯灰）：L=0.50 保持清晰中灰标题栏；
                //   · neon == 0（日常粉彩）：按色相自然落入温柔奶甜粉彩明度 [0.76, 0.845] + 柔和彩度
                //     （如泡泡糖 #FC92C2、橘子汽水 #FCA86A、珍珠水蓝 #7AD8F0、抹茶苏打 #9FE17E），
                //     搭配深墨字实现 9~13:1 极高可读性且久看不刺眼；
                //   · neon → 1.0：用户需要高荧光时平滑释放至色域尖点（上限 0.835，99.5% 满彩度）！
                const float pastelL   = clampRange(lerpFloat(0.760f, 0.845f, clamp01((cusp.L - 0.58f) / 0.34f)),
                                                   0.760f, 0.845f);
                const float baseL     = lerpFloat(0.50f, pastelL, clamp01(vibe / 0.80f));
                const float neonCuspL = clampRange(cusp.L, 0.52f, 0.835f);
                const float targetL   = lerpFloat(baseL, neonCuspL, neonEff);
                const float maxC      = maxChromaAt(targetL, hue);
                const float baseC     = std::min(0.116f * vibe, maxC * 0.94f);
                const float targetC   = lerpFloat(baseC, maxC * 0.995f, neonEff) * colorGate;
                return { targetL, targetC, hue };
            }

            // AutoMid（旧 Y2KT1/Y2KT2 存档兼容）
            const float baseL   = 0.75f;
            const float targetL = lerpFloat(baseL, clampRange(cusp.L, 0.76f, 0.90f), neonEff * 0.75f);
            const float maxC    = maxChromaAt(targetL, hue);
            const float baseC   = std::min(0.14f * vibe, maxC * 0.90f);
            const float targetC = lerpFloat(baseC, maxC * 0.98f, neonEff) * colorGate;
            return { targetL, targetC, hue };
        }

        // ---- 在 [0.02, 0.98] 上采样 L，满足对两个背景的 WCAG 对比度，
        //      取最接近 preferredL 的值（Q1 文字修复）----
        float findLForContrast(const Rgb8& bgA, const Rgb8& bgB, float preferredL,
                               float minContrast, float hue, float chroma, bool& found)
        {
            float best = preferredL;
            float bestErr = 1e9f;
            found = false;

            for (int i = 0; i <= 48; ++i)
            {
                const float L = 0.02f + 0.96f * (float) i / 48.0f;
                const Rgb8 c = okLchToRgb8(gamutClamp({ L, chroma, hue }));
                if (wcagContrast(c, bgA) >= minContrast &&
                    wcagContrast(c, bgB) >= minContrast)
                {
                    const float err = std::fabs(L - preferredL);
                    if (err < bestErr) { bestErr = err; best = L; found = true; }
                }
            }
            return best;
        }

        // ---- 采样 L 满足对两个背景的 OKLab 明度差 ≥ minDelta（Q3 强调色修复）----
        float findLForDeltaL(float bgL1, bool checkBg1, float bgL2, float preferredL,
                             float minDelta, bool& found)
        {
            float best = preferredL;
            float bestErr = 1e9f;
            found = false;

            for (int i = 0; i <= 96; ++i)
            {
                const float L = 0.02f + 0.96f * (float) i / 96.0f;
                if ((!checkBg1 || std::fabs(L - bgL1) >= minDelta) &&
                    std::fabs(L - bgL2) >= minDelta)
                {
                    const float err = std::fabs(L - preferredL);
                    if (err < bestErr) { bestErr = err; best = L; found = true; }
                }
            }
            return best;
        }

        // 构造无损量化的内置预设 Spec 辅助函数
        ThemeSpec makePresetSpec(float hue, Brightness brightness,
                                 float vibe, float bgTint, float neon,
                                 Harmony harmony, Pattern pattern,
                                 PatternTint patternTint, uint8_t titleIcon)
        {
            ThemeSpec s;
            s.hue         = hue;
            s.brightness  = brightness;
            s.vibe        = vibe;
            s.bgTint      = bgTint;
            s.neon        = neon;
            s.harmony     = harmony;
            s.pattern     = pattern;
            s.patternTint = patternTint;
            s.titleIcon   = titleIcon;
            return s;
        }

        constexpr float kWcagTarget   = 4.5f;   // Q1/Q2/Q8 对比度目标（WCAG AA）
        constexpr float kDeltaLTarget = 0.25f;  // Q3 强调色可见度目标
    }

    Rgb8 computeAccentRgbForParams(float hue, Brightness brightness, float vibe, float neon) noexcept
    {
        return okLchToRgb8(gamutClamp(computeAccentOkLch(hue, brightness, vibe, neon)));
    }

    Rgb8 computeAccentRgb(const ThemeSpec& spec) noexcept
    {
        if (spec.overrides[(size_t) Role::Accent].set)
            return spec.overrides[(size_t) Role::Accent].rgb;
        return computeAccentRgbForParams(spec.hue, spec.brightness, spec.vibe, spec.neon);
    }

    GeneratedTheme generate(const ThemeSpec& spec)
    {
        const float hue  = wrapHue(spec.hue);
        const float vibe = clamp02(spec.vibe);
        const float tint = clamp02(spec.bgTint);
        const float neon = clamp01(spec.neon);
        const bool  dark  = (spec.brightness == Brightness::Dark);
        const bool  light = (spec.brightness == Brightness::Light);

        const float vNorm     = clamp01(vibe * 0.5f);
        const float tNorm     = clamp01(tint * 0.5f);
        const float colorGate = clamp01(vibe / 0.15f);
        const float neonEff   = neon * colorGate;

        GeneratedTheme out;
        for (int i = 0; i < kRoleCount; ++i)
            out.overridden[(size_t) i] = spec.overrides[(size_t) i].set;

        // ==================================================
        // 1. Recipe：生成各角色 OKLCH 起步值
        // ==================================================
        const float a2H   = wrapHue(hue + harmonyOffset(spec.harmony));
        const float bgCap = backgroundChromaCap(spec.brightness, neonEff);

        OkLch desktopO, surfaceO, controlO, hlO, shdwO, darkO;
        OkLch accentO, accent2O, textO;

        if (dark)
        {
            const float deskC = (bgCap * 0.92f) * tNorm;
            desktopO = { lerpFloat(0.155f, 0.105f, neonEff), deskC, hue };
            surfaceO = { desktopO.L + lerpFloat(0.032f, 0.028f, neonEff), deskC * 0.85f, hue };
            controlO = { surfaceO.L + lerpFloat(0.058f, 0.065f, neonEff), std::min(bgCap, deskC * 1.15f), hue };
            accentO  = computeAccentOkLch(hue, Brightness::Dark, vibe, neon);

            const GamutCusp a2Cusp = findGamutCusp(a2H);
            const float a2L    = lerpFloat(0.66f, a2Cusp.L, neonEff * 0.85f);
            const float a2MaxC = maxChromaAt(a2L, a2H);
            const float a2C    = lerpFloat(std::min(accentO.C * 0.85f, a2MaxC * 0.88f),
                                           a2MaxC * 0.96f, neonEff) * colorGate;
            accent2O = { a2L, a2C, a2H };
            textO    = { 0.94f, lerpFloat(0.014f, 0.135f, neonEff) * colorGate, hue };
        }
        else if (light)
        {
            const float deskC = (bgCap * 0.90f) * tNorm;
            desktopO = { lerpFloat(0.950f, 0.895f, tNorm), deskC, hue };
            surfaceO = { lerpFloat(0.995f, 0.982f, tNorm), deskC * 0.18f, hue };
            controlO = { lerpFloat(0.956f, 0.932f, tNorm), deskC * 0.38f, hue };
            accentO  = computeAccentOkLch(hue, Brightness::Light, vibe, neon);

            const GamutCusp a2Cusp = findGamutCusp(a2H);
            const float a2PastelL = clampRange(lerpFloat(0.74f, 0.82f, clamp01((a2Cusp.L - 0.58f) / 0.34f)),
                                               0.74f, 0.82f);
            const float a2L    = lerpFloat(a2PastelL, clampRange(a2Cusp.L, 0.52f, 0.82f), neonEff * 0.85f);
            const float a2MaxC = maxChromaAt(a2L, a2H);
            const float a2C    = lerpFloat(std::min(accentO.C * 0.92f, a2MaxC * 0.88f),
                                           a2MaxC * 0.96f, neonEff) * colorGate;
            accent2O = { a2L, a2C, a2H };
            textO    = { 0.20f, lerpFloat(0.015f, 0.055f, vNorm) * colorGate, hue };
        }
        else // AutoMid（历史存档兼容）
        {
            const float deskC = (bgCap * 0.92f) * tNorm;
            desktopO = { 0.50f, deskC, hue };
            surfaceO = { 0.53f, deskC * 0.80f, hue };
            controlO = { 0.54f, deskC * 0.80f, hue };
            accentO  = computeAccentOkLch(hue, Brightness::AutoMid, vibe, neon);
            accent2O = { 0.66f, accentO.C * 0.85f, a2H };
            textO    = { 0.97f, 0.015f * colorGate, hue };
        }

        // ---- 手动覆盖（覆盖的角色先替换，护栏再处理）----
        auto applyOverride = [&](OkLch& target, const Rgb8& rgb)
        {
            target = rgbToOkLch(rgb);
        };
        if (spec.overrides[(size_t) Role::Accent].set)
            applyOverride(accentO, spec.overrides[(size_t) Role::Accent].rgb);
        if (spec.overrides[(size_t) Role::Accent2].set)
            applyOverride(accent2O, spec.overrides[(size_t) Role::Accent2].rgb);
        if (spec.overrides[(size_t) Role::Background].set)
            applyOverride(desktopO, spec.overrides[(size_t) Role::Background].rgb);
        if (spec.overrides[(size_t) Role::Surface].set)
            applyOverride(surfaceO, spec.overrides[(size_t) Role::Surface].rgb);
        if (spec.overrides[(size_t) Role::Control].set)
            applyOverride(controlO, spec.overrides[(size_t) Role::Control].rgb);
        if (spec.overrides[(size_t) Role::Text].set)
            applyOverride(textO, spec.overrides[(size_t) Role::Text].rgb);

        // ==================================================
        // 2. Guardrails（质量护栏）
        // ==================================================

        // ---- Q4：背景 C 上限（自动收敛；手动覆盖只提示）----
        if (desktopO.C > bgCap + 1e-4f)
        {
            if (out.overridden[(size_t) Role::Background])
                out.notes.push_back("Background chroma over cap (manual value kept)");
            else
            {
                desktopO.C = bgCap;
                out.notes.push_back("Background chroma clamped to cap");
            }
        }

        // 手动覆盖 Background 时：Surface / Control 吸取其色相做轻度染色，
        // 但严格遵守 spec.brightness 的明暗极性（例如 Starlight/Cyber Lilac 在 Light 模式下
        // 拥有深星空桌面 + 清澈浅色画布/浅色面板 face，绝不拖黑模块底框！）
        if (out.overridden[(size_t) Role::Background] && !out.overridden[(size_t) Role::Surface])
        {
            surfaceO.H = desktopO.H;
            if (light)
            {
                surfaceO.L = 0.978f;
                surfaceO.C = std::min(desktopO.C * 0.26f, 0.030f);
            }
            else if (dark)
            {
                surfaceO.L = clampRange(desktopO.L + 0.030f, 0.11f, 0.22f);
                surfaceO.C = std::min(desktopO.C * 0.85f, bgCap);
            }
            else
            {
                surfaceO.L = 0.53f;
                surfaceO.C = std::min(desktopO.C * 0.65f, bgCap);
            }
        }

        if ((out.overridden[(size_t) Role::Background] || out.overridden[(size_t) Role::Surface])
            && !out.overridden[(size_t) Role::Control])
        {
            controlO.H = surfaceO.H;
            if (light)
            {
                controlO.L = clampRange(surfaceO.L - 0.056f, 0.86f, 0.95f);
                controlO.C = std::min(std::max(surfaceO.C * 1.8f, desktopO.C * 0.44f), 0.055f);
            }
            else if (dark)
            {
                controlO.L = clampRange(surfaceO.L + 0.060f, 0.17f, 0.30f);
                controlO.C = std::min(surfaceO.C * 1.15f, bgCap);
            }
            else
            {
                controlO.L = clampRange(surfaceO.L + 0.01f, 0.46f, 0.55f);
                controlO.C = surfaceO.C;
            }
        }

        // 无论 Role::Control 是否被手动覆盖，始终基于最终 controlO 派生 Win95 边框四色，
        // 彻底修复手动覆盖 Control 后 hl/shdw/dark 停留在旧配方值的问题（保证 Q6）
        {
            const bool ctrlDark = (controlO.L < 0.48f);
            hlO.H = shdwO.H = darkO.H = controlO.H;
            if (ctrlDark)
            {
                hlO.L   = clamp01(controlO.L + lerpFloat(0.13f, 0.16f, neonEff));
                hlO.C   = std::min(0.12f, controlO.C * lerpFloat(0.95f, 1.50f, neonEff));
                shdwO.L = clamp01(controlO.L - 0.09f);
                shdwO.C = controlO.C * 0.65f;
                darkO.L = clamp01(controlO.L - 0.16f);
                darkO.C = controlO.C * 0.50f;
            }
            else
            {
                hlO.L   = clamp01(controlO.L + 0.075f);
                hlO.C   = controlO.C * 0.40f;
                shdwO.L = clamp01(controlO.L - 0.14f);
                shdwO.C = std::min(0.12f, controlO.C * 1.10f);
                darkO.L = clamp01(controlO.L - 0.28f);
                darkO.C = std::min(0.12f, controlO.C * 1.20f);
            }
        }

        const Rgb8 desktopRgb = out.overridden[(size_t) Role::Background]
                                  ? spec.overrides[(size_t) Role::Background].rgb
                                  : okLchToRgb8(gamutClamp(desktopO));
        const Rgb8 surfaceRgb = out.overridden[(size_t) Role::Surface]
                                  ? spec.overrides[(size_t) Role::Surface].rgb
                                  : okLchToRgb8(gamutClamp(surfaceO));
        const Rgb8 controlRgb = out.overridden[(size_t) Role::Control]
                                  ? spec.overrides[(size_t) Role::Control].rgb
                                  : okLchToRgb8(gamutClamp(controlO));

        // ---- Q1：Text 对 Surface / Control(=face=btnFace) 对比度 ≥ 4.5 ----
        {
            const Rgb8 textRgb = out.overridden[(size_t) Role::Text]
                                   ? spec.overrides[(size_t) Role::Text].rgb
                                   : okLchToRgb8(gamutClamp(textO));
            const float c1 = wcagContrast(textRgb, surfaceRgb);
            const float c2 = wcagContrast(textRgb, controlRgb);

            if (c1 < kWcagTarget || c2 < kWcagTarget)
            {
                if (out.overridden[(size_t) Role::Text])
                    out.notes.push_back("Text contrast low (manual value kept)");
                else
                {
                    bool ok = false;
                    const float newL = findLForContrast(surfaceRgb, controlRgb,
                                                        textO.L, kWcagTarget,
                                                        textO.H, textO.C, ok);
                    if (ok)
                    {
                        textO.L = newL;
                        out.notes.push_back(newL > 0.5f ? "Text lightened for readability"
                                                        : "Text darkened for readability");
                    }
                    else
                    {
                        const Rgb8 w = okLchToRgb8(gamutClamp({ 0.98f, 0.005f, hue }));
                        const Rgb8 b = okLchToRgb8(gamutClamp({ 0.05f, 0.005f, hue }));
                        const bool wOk = wcagContrast(w, surfaceRgb) >= kWcagTarget
                                      && wcagContrast(w, controlRgb) >= kWcagTarget;
                        const bool bOk = wcagContrast(b, surfaceRgb) >= kWcagTarget
                                      && wcagContrast(b, controlRgb) >= kWcagTarget;
                        if (wOk || bOk)
                        {
                            textO = wOk ? OkLch{ 0.98f, 0.005f, hue }
                                        : OkLch{ 0.05f, 0.005f, hue };
                            out.notes.push_back(wOk ? "Text lightened for readability"
                                                    : "Text darkened for readability");
                        }
                        else
                            out.notes.push_back("Text contrast target unreachable");
                    }
                }
            }
        }

        // ---- Q3：Accent 对 Desktop / Surface 的视觉分离度 ----
        //   · 灰阶/暗色模式要求 |ΔL| ≥ 0.25；
        //   · Light 彩色（柔粉彩与高荧光亮色）同时考量 OKLab 3D 感知色差 ΔE_OK，
        //     允许泡泡糖粉/奶油橘/珍珠水蓝/抹茶绿等温柔浅粉彩标题栏自然呈色（不强行压暗成深玫红/深草绿）。
        const float bgL1 = rgbToOkLch(desktopRgb).L;
        const float bgL2 = rgbToOkLch(surfaceRgb).L;
        {
            const bool checkDesk = !out.overridden[(size_t) Role::Background];
            const Rgb8 accPreview = out.overridden[(size_t) Role::Accent]
                                      ? spec.overrides[(size_t) Role::Accent].rgb
                                      : okLchToRgb8(gamutClamp(accentO));
            const float d1  = std::fabs(accentO.L - bgL1);
            const float d2  = std::fabs(accentO.L - bgL2);
            const float dE1 = okLabDistance(accPreview, desktopRgb);
            const float dE2 = okLabDistance(accPreview, surfaceRgb);

            const bool lightChromatic = light && (accentO.C >= 0.065f);
            const bool sepDesk = !checkDesk || (d1 >= kDeltaLTarget) || (lightChromatic && dE1 >= 0.105f);
            const bool sepSurf = (d2 >= kDeltaLTarget) || (lightChromatic && dE2 >= 0.155f && d2 >= 0.130f);

            if (out.overridden[(size_t) Role::Accent])
            {
                const bool visibleOnSome = (d1 >= kDeltaLTarget || d2 >= kDeltaLTarget
                                            || dE1 >= 0.16f || dE2 >= 0.16f);
                if (!visibleOnSome || (checkDesk && (!sepDesk || !sepSurf)))
                    out.notes.push_back("Accent too close to background (manual value kept)");
            }
            else if (!sepDesk || !sepSurf)
            {
                bool ok = false;
                const float newL = findLForDeltaL(bgL1, checkDesk, bgL2,
                                                  accentO.L, kDeltaLTarget, ok);
                if (ok)
                {
                    accentO.L = newL;
                    out.notes.push_back("Accent lightness adjusted for visibility");
                }
            }
        }

        // ---- Q2：OnAccent 对 Accent 对比度 ≥ 4.5（色相深墨/近白选优）----
        Rgb8 accentRgb = out.overridden[(size_t) Role::Accent]
                           ? spec.overrides[(size_t) Role::Accent].rgb
                           : okLchToRgb8(gamutClamp(accentO));
        {
            const OkLch nearBlack { 0.12f, std::min(0.038f, accentO.C * 0.24f), accentO.H };
            const OkLch nearWhite { 0.99f, std::min(0.008f, accentO.C * 0.04f), accentO.H };
            const Rgb8 blackRgb = okLchToRgb8(gamutClamp(nearBlack));
            const Rgb8 whiteRgb = okLchToRgb8(gamutClamp(nearWhite));

            const float cb0 = wcagContrast(blackRgb, accentRgb);
            const float cw0 = wcagContrast(whiteRgb, accentRgb);

            if (spec.overrides[(size_t) Role::OnAccent].set)
            {
                out.selInk = spec.overrides[(size_t) Role::OnAccent].rgb;
                if (wcagContrast(out.selInk, accentRgb) < kWcagTarget)
                    out.notes.push_back("OnAccent contrast low (manual value kept)");
            }
            else if (cb0 >= kWcagTarget || cw0 >= kWcagTarget)
            {
                out.selInk = (cb0 >= cw0) ? blackRgb : whiteRgb;
            }
            else if (!out.overridden[(size_t) Role::Accent])
            {
                const bool checkDesk = !out.overridden[(size_t) Role::Background];
                float bestL = accentO.L;
                float bestErr = 1e9f;
                bool any = false;

                for (int i = 0; i <= 96; ++i)
                {
                    const float L = 0.02f + 0.96f * (float) i / 96.0f;
                    if ((checkDesk && std::fabs(L - bgL1) < kDeltaLTarget) ||
                        std::fabs(L - bgL2) < kDeltaLTarget)
                        continue;

                    const Rgb8 c = okLchToRgb8(gamutClamp({ L, accentO.C, accentO.H }));
                    const float cb = wcagContrast(blackRgb, c);
                    const float cw = wcagContrast(whiteRgb, c);
                    if (cb >= kWcagTarget || cw >= kWcagTarget)
                    {
                        const float err = std::fabs(L - accentO.L);
                        if (err < bestErr) { bestErr = err; bestL = L; any = true; }
                    }
                }

                if (any)
                {
                    accentO.L = bestL;
                    accentRgb = okLchToRgb8(gamutClamp(accentO));
                    out.notes.push_back("Accent lightness nudged for label readability");
                }

                const float cb = wcagContrast(blackRgb, accentRgb);
                const float cw = wcagContrast(whiteRgb, accentRgb);
                out.selInk = (cb >= cw) ? blackRgb : whiteRgb;
                if (cb < kWcagTarget && cw < kWcagTarget)
                    out.notes.push_back("OnAccent: best-of near-black/white chosen");
            }
            else
            {
                out.selInk = (cb0 >= cw0) ? blackRgb : whiteRgb;
                out.notes.push_back("OnAccent: best-of near-black/white chosen");
            }
        }

        // ==================================================
        // 3. Chart Ramp & pink50..700：8 阶（对齐渲染端契约）
        //    · Dark（含 AutoMid）：严格升序（暗底 pink50 → 高亮荧光读数 pink700）
        //    · Light：严格降序（极浅交互底 pink50/100/200 → 高对比深读数 pink600/700 ≥ 4.5）
        //    · 色相锚点策略：
        //        - Accent 未覆盖，或手动覆盖与 spec.hue 接近（≤35°）：锚定 accentO（改强调色全图联动）；
        //        - 手动覆盖为异色撞色（>35°，如 Starlight 蓝基调 + 黄标题、Cyber Lilac 紫基调 + 粉标题）：
        //          锚定 spec.hue 保持主波形纯净，而 sel/标题/高电平峰值承载撞色！
        // ==================================================
        {
            float accentHueDiff = wrapHue(accentO.H - hue);
            if (accentHueDiff > 180.0f) accentHueDiff -= 360.0f;
            const bool contrastingManualAccent = out.overridden[(size_t) Role::Accent]
                                              && std::fabs(accentHueDiff) > 35.0f;

            const float rampH0 = contrastingManualAccent ? hue : accentO.H;
            const float rampRefC = contrastingManualAccent
                                     ? computeAccentOkLch(hue, spec.brightness, vibe, neon).C
                                     : accentO.C;

            // 控制色相漂移范围：防止互补/分裂互补(150°~180°)在频谱中间经过泥巴绿
            float rawDH = wrapHue(accent2O.H - rampH0);
            if (rawDH > 180.0f) rawDH -= 360.0f;

            float rampDH = 0.0f;
            if (spec.harmony == Harmony::Mono && !out.overridden[(size_t) Role::Accent2])
                rampDH = 0.0f;
            else if (std::fabs(rawDH) <= 45.0f)
                rampDH = rawDH;
            else
            {
                // 宽跨度撞色和谐：主色阶保真于主色相，仅做克制微漂移
                //   · 橙色系(30°~60°) 微向朱红(-)转避开暗土棕
                //   · 抹茶/翠绿系(128°~155°) 仅做极轻微偏移，保持纯正清新绿不滑向蓝绿
                float sign = (rawDH >= 0.0f ? 1.0f : -1.0f);
                float amp  = 12.0f;
                if (rampH0 >= 30.0f && rampH0 <= 60.0f)
                    sign = -1.0f;
                else if (rampH0 >= 128.0f && rampH0 <= 155.0f)
                {
                    sign = (rampH0 > 140.0f) ? -1.0f : 1.0f;
                    amp  = 5.0f;
                }
                rampDH = sign * amp * (1.0f - 0.50f * neonEff);
            }

            const bool rampHasColor = (rampRefC > 0.008f);
            const float refL        = contrastingManualAccent
                                        ? computeAccentOkLch(hue, spec.brightness, vibe, neon).L
                                        : accentO.L;
            const float refMaxC     = std::max(0.03f, maxChromaAt(refL, rampH0));
            const float accentRelC  = clamp01(rampRefC / refMaxC);
            // 温和幂次抬升：避免水蓝/抹茶等高彩尖点色相在柔粉彩 vibe 下色阶发灰发脏，同时保持零彩度灰阶归零
            const float cScale      = rampHasColor ? lerpFloat(0.20f, 1.0f, std::pow(accentRelC, 0.55f)) : 0.0f;

            if (!light) // Dark & AutoMid：暗 → 亮（升序）
            {
                static constexpr float kLStd[8]  = { 0.24f, 0.34f, 0.44f, 0.54f, 0.64f, 0.74f, 0.83f, 0.92f };
                static constexpr float kLNeon[8] = { 0.17f, 0.26f, 0.36f, 0.48f, 0.68f, 0.80f, 0.87f, 0.93f };
                static constexpr float kCStd[8]  = { 0.36f, 0.58f, 0.76f, 0.84f, 0.86f, 0.82f, 0.74f, 0.48f };
                static constexpr float kCNeon[8] = { 0.55f, 0.72f, 0.86f, 0.95f, 1.00f, 0.99f, 0.92f, 0.72f };

                for (int i = 0; i < 8; ++i)
                {
                    const float t  = (float) i / 7.0f;
                    const float L  = lerpFloat(kLStd[i], kLNeon[i], neonEff);
                    const float bb = (spec.harmony != Harmony::Mono || out.overridden[(size_t) Role::Accent2])
                                       ? (10.0f * (1.0f - neonEff) * (t - 0.5f))
                                       : 0.0f;
                    const float h    = wrapHue(rampH0 + rampDH * t + bb);
                    const float maxC = maxChromaAt(L, h);
                    const float cRat = lerpFloat(kCStd[i], kCNeon[i], neonEff) * cScale;

                    out.chartRamp[(size_t) i] = okLchToRgb8(gamutClamp({ L, maxC * cRat, h }));
                    out.pink[(size_t) i]      = out.chartRamp[(size_t) i];
                }
            }
            else // Light：浅 → 深（降序：pink50/100/200 清甜粉彩交互底，pink600/700 清晰深读数 ≥ 4.5）
            {
                static constexpr float kLStd[8]  = { 0.962f, 0.912f, 0.854f, 0.776f, 0.684f, 0.584f, 0.480f, 0.360f };
                static constexpr float kLNeon[8] = { 0.960f, 0.906f, 0.840f, 0.768f, 0.692f, 0.610f, 0.505f, 0.380f };
                static constexpr float kCStd[8]  = { 0.46f,  0.66f,  0.84f,  0.84f,  0.82f,  0.82f,  0.78f,  0.70f  };
                static constexpr float kCNeon[8] = { 0.48f,  0.68f,  0.92f,  0.97f,  0.995f, 0.995f, 0.96f,  0.86f  };

                // 暖橘色系抗土棕色相曲线：浅端微向阳光杏橘(+18°)、深端滑向清透珊瑚朱红(-24°)，
                // 无论柔粉彩还是高荧光模式都彻底根除暗土棕
                float distOrange = wrapHue(rampH0 - 56.0f);
                if (distOrange > 180.0f) distOrange = 360.0f - distOrange;
                const float orangeW = clamp01(1.0f - distOrange / 26.0f);

                for (int i = 0; i < 8; ++i)
                {
                    const float t  = (float) i / 7.0f;
                    const float L  = lerpFloat(kLStd[i], kLNeon[i], neonEff);
                    const float bb = (spec.harmony != Harmony::Mono || out.overridden[(size_t) Role::Accent2])
                                       ? (8.0f * (1.0f - neonEff) * (0.5f - t))
                                       : 0.0f;
                    const float orangeShift = orangeW * lerpFloat(18.0f, -24.0f, t) * (0.65f + 0.35f * neonEff);
                    const float h    = wrapHue(rampH0 + rampDH * t + bb + orangeShift);
                    const float maxC = maxChromaAt(L, h);
                    const float cRat = lerpFloat(kCStd[i], kCNeon[i], neonEff) * cScale;

                    out.chartRamp[(size_t) i] = okLchToRgb8(gamutClamp({ L, maxC * cRat, h }));
                    out.pink[(size_t) i]      = out.chartRamp[(size_t) i];
                }
            }

            // Q5 步距自检
            for (int i = 1; i < 8; ++i)
            {
                const float dL = okLchDeltaL(out.chartRamp[(size_t) i - 1],
                                             out.chartRamp[(size_t) i]);
                if (dL < 0.045f)
                {
                    out.notes.push_back("Chart ramp lightness step below target");
                    break;
                }
            }
        }

        // ==================================================
        // 4. 边框四色（Q6：hl > face > shdw > dark）
        // ==================================================
        out.hl   = okLchToRgb8(gamutClamp(hlO));
        out.face = controlRgb;
        out.shdw = okLchToRgb8(gamutClamp(shdwO));
        out.dark = okLchToRgb8(gamutClamp(darkO));

        {
            const float lhl   = rgbToOkLch(out.hl).L;
            const float lface = rgbToOkLch(out.face).L;
            const float lshdw = rgbToOkLch(out.shdw).L;
            const float ldark = rgbToOkLch(out.dark).L;
            if (!(lhl >= lface + 0.01f && lface >= lshdw + 0.01f && lshdw >= ldark))
                out.notes.push_back("Border lightness order off (recipe reapplied)");
        }

        // ==================================================
        // 5. 填充其余槽位
        // ==================================================
        out.accent  = accentRgb;
        out.accent2 = out.overridden[(size_t) Role::Accent2]
                        ? spec.overrides[(size_t) Role::Accent2].rgb
                        : okLchToRgb8(gamutClamp(accent2O));
        out.sel     = out.accent;
        out.ink     = out.overridden[(size_t) Role::Text]
                        ? spec.overrides[(size_t) Role::Text].rgb
                        : okLchToRgb8(gamutClamp(textO));
        if (spec.overrides[(size_t) Role::OnAccent].set)
            out.selInk = spec.overrides[(size_t) Role::OnAccent].rgb;

        out.desktop = desktopRgb;

        // ---- desktop2：由 patternTint 四档驱动 ----
        {
            const bool deskIsDark = (rgbToOkLch(desktopRgb).L < 0.45f);
            switch (spec.patternTint)
            {
                case PatternTint::Tinted:
                {
                    OkLch d2 = accentO;
                    if (deskIsDark)
                    {
                        d2.L = clampRange(desktopO.L + lerpFloat(0.12f, 0.20f, neonEff), 0.18f, 0.38f);
                        d2.C = std::min(accentO.C * 0.55f, lerpFloat(0.08f, 0.12f, neonEff));
                    }
                    else
                    {
                        d2.L = clampRange(desktopO.L - lerpFloat(0.06f, 0.11f, neonEff), 0.68f, 0.86f);
                        d2.C = std::min(accentO.C * 0.55f, lerpFloat(0.08f, 0.13f, neonEff));
                    }
                    out.desktop2 = okLchToRgb8(gamutClamp(d2));
                    break;
                }

                case PatternTint::Neon:
                    out.desktop2 = out.accent;
                    break;

                case PatternTint::Accent2:
                    out.desktop2 = out.accent2;
                    break;

                case PatternTint::Subtle:
                default:
                {
                    OkLch d2 = desktopO;
                    if (deskIsDark)
                    {
                        // 极黑桌面(L<0.14，如 Void Grey)略提亮以显出网格，避免压黑成一整块
                        d2.L = clamp01(d2.L + (d2.L < 0.14f ? 0.060f : -0.032f));
                        d2.C = std::min(bgCap + 0.02f, d2.C * 1.45f + (d2.C > 0.005f ? 0.012f : 0.0f));
                    }
                    else
                    {
                        d2.L = clamp01(d2.L - 0.055f);
                        d2.C = std::min(bgCap + 0.02f, d2.C * 1.35f + (d2.C > 0.005f ? 0.012f : 0.0f));
                    }
                    out.desktop2 = okLchToRgb8(gamutClamp(d2));
                    break;
                }
            }
        }

        out.content = surfaceRgb;
        out.btnFace = controlRgb;

        // ---- 语义状态色 ----
        if (dark)
        {
            out.danger = okLchToRgb8(gamutClamp({ 0.64f, 0.21f, 25.0f }));
            out.warn   = okLchToRgb8(gamutClamp({ 0.76f, 0.17f, 85.0f }));
            out.ok     = okLchToRgb8(gamutClamp({ 0.74f, 0.19f, 145.0f }));
        }
        else
        {
            out.danger = okLchToRgb8(gamutClamp({ 0.52f, 0.19f, 25.0f }));
            out.warn   = okLchToRgb8(gamutClamp({ 0.52f, 0.15f, 80.0f }));
            out.ok     = okLchToRgb8(gamutClamp({ 0.48f, 0.15f, 148.0f }));
        }

        return out;
    }

    // ==================================================
    // 12 套官方内置预设（Single Source of Truth：全部是纯 ThemeSpec）
    //   ThemeId 枚举整数值严格冻结（0..10, 12；11 为 custom），绝不破坏旧存档！
    //   图标索引（0..11）：
    //     0:♡ 1:★ 2:◆ 3:● 4:✦ 5:⌁ 6:♥ 7:▲ 8:◎ 9:■ 10:○ 11:✿
    // ==================================================
    const std::vector<BuiltinPresetDef>& getBuiltinPresetSpecs()
    {
        static const std::vector<BuiltinPresetDef> presets = []()
        {
            std::vector<BuiltinPresetDef> v;
            v.reserve(12);

            // 0: Bubblegum（泡泡糖 · 柔美基准 — 甜美草莓奶昔浅粉 #FB8FC1 + 深莓果墨字 9.5:1 + 纯正樱花奶粉画布，零荧光感）
            {
                ThemeSpec s = makePresetSpec(350.0f, Brightness::Light,
                                             1.30f, 0.85f, 0.00f,
                                             Harmony::Mono, Pattern::Checker,
                                             PatternTint::Subtle, 0); // ♡
                v.push_back({ 0, "Bubblegum", "Sweet / Girly / Y2K Pink", s.quantized() });
            }

            // 1: Starlight（星光 — 午夜星空深蓝底 + 温柔奶油星光黄标题/黄星 + 星空蓝紫波形 + 清透浅月光蓝画布/face）
            {
                ThemeSpec s = makePresetSpec(262.0f, Brightness::Light,
                                             1.25f, 1.00f, 0.20f,
                                             Harmony::Complementary, Pattern::PixelStars,
                                             PatternTint::Neon, 1); // ★
                s.overrides[(size_t) Role::Accent]     = { true, { 0xF6, 0xDC, 0x64 } }; // 温柔奶油星光黄
                s.overrides[(size_t) Role::Background] = { true, { 0x12, 0x18, 0x3C } }; // 午夜星空深蓝桌面
                v.push_back({ 1, "Starlight", "Midnight / Wish / Stars", s.quantized() });
            }

            // 2: Cyber Lilac（赛博丁香 — 深赛博紫桌面 + 柔和薄荷青网格 + 甜酷赛博浅粉紫标题 + 清透浅丁香画布/face）
            {
                ThemeSpec s = makePresetSpec(296.0f, Brightness::Light,
                                             1.35f, 1.00f, 0.22f,
                                             Harmony::Split, Pattern::ScanGrid,
                                             PatternTint::Accent2, 5); // ⌁
                s.overrides[(size_t) Role::Accent]     = { true, { 0xF5, 0x7E, 0xD2 } }; // 柔和甜酷赛博浅粉紫
                s.overrides[(size_t) Role::Accent2]    = { true, { 0x76, 0xEC, 0xCF } }; // 柔和薄荷青扫描网格
                s.overrides[(size_t) Role::Background] = { true, { 0x1E, 0x14, 0x4A } }; // 深赛博紫桌面
                v.push_back({ 2, "Cyber Lilac", "Cyber / e-Pet / DVD menu", s.quantized() });
            }

            // 3: Tangerine Pop（橘子汽水 — 柔美蜜桃橘汽水/奶油甜橙 + 深可可墨字 10.5:1 + 清透去土棕杏橘色阶，零荧光）
            {
                ThemeSpec s = makePresetSpec(56.0f, Brightness::Light,
                                             1.25f, 0.45f, 0.00f,
                                             Harmony::Complementary, Pattern::BigDots,
                                             PatternTint::Tinted, 3); // ●
                v.push_back({ 3, "Tangerine Pop", "Peach Citrus / Cream Soda / Y2K", s.quantized() });
            }

            // 4: Aqua Pearl（珍珠水蓝 — 温柔珍珠海盐水蓝/冰水蓝 + 深海靛墨字 12:1 + 清透珠光水白画布，零荧光、不发灰）
            {
                ThemeSpec s = makePresetSpec(216.0f, Brightness::Light,
                                             0.82f, 0.55f, 0.00f,
                                             Harmony::Split, Pattern::Bubbles,
                                             PatternTint::Tinted, 8); // ◎
                v.push_back({ 4, "Aqua Pearl", "Sea Salt Pearl / Soft Aqua / Y2K", s.quantized() });
            }

            // 5: Matcha Soda（抹茶苏打 — 日式清抹茶/嫩薄荷汽水绿 + 深抹茶墨字 12.7:1 + 奶白薄荷画布 + ✿ 像素小花，零荧光）
            {
                ThemeSpec s = makePresetSpec(134.0f, Brightness::Light,
                                             1.25f, 0.55f, 0.00f,
                                             Harmony::Complementary, Pattern::DiagStripes,
                                             PatternTint::Tinted, 11); // ✿
                v.push_back({ 5, "Matcha Soda", "Soft Matcha / Mint Fizz / K-Y2K", s.quantized() });
            }

            // 6: Jungle（丛林 — 唯一官方超高荧光王牌标杆：漆黑暗绿底 + #35FD08 荧光毒绿 + 磷光字 + 荧光星点）
            {
                ThemeSpec s = makePresetSpec(141.5f, Brightness::Dark,
                                             2.00f, 1.15f, 1.00f,
                                             Harmony::Mono, Pattern::PixelStars,
                                             PatternTint::Neon, 4); // ✦
                v.push_back({ 6, "Jungle", "Neon / Rainforest / Fluorescent", s.quantized() });
            }

            // 7: Win XP Luna（经典怀旧蓝白：保留 Luna 经典蓝底白字高对比风格）
            {
                ThemeSpec s = makePresetSpec(252.0f, Brightness::Light,
                                             1.35f, 1.00f, 0.10f,
                                             Harmony::Analogous, Pattern::BigDots,
                                             PatternTint::Subtle, 9); // ■
                s.overrides[(size_t) Role::Accent]     = { true, { 0x1E, 0x74, 0xC6 } }; // 经典 Luna 蓝白字标题
                s.overrides[(size_t) Role::Background] = { true, { 0x3A, 0x64, 0x9C } }; // 经典 Bliss 蓝桌面
                v.push_back({ 7, "Win XP Luna", "Bliss / taskbar / Clearlooks", s.quantized() });
            }

            // 8: Crimson Noir（绯红夜色 — 暗夜红宝石/复古丝绒绯红：温润哥特暗红，不荧光刺眼也不灰白）
            {
                ThemeSpec s = makePresetSpec(22.0f, Brightness::Dark,
                                             1.50f, 0.90f, 0.25f,
                                             Harmony::Mono, Pattern::DiagStripes,
                                             PatternTint::Tinted, 2); // ◆
                v.push_back({ 8, "Crimson Noir", "Gothic / Velvet Ruby / Late-night", s.quantized() });
            }

            // 9: Void Grey（虚空灰 — 纯零彩度 OLED 暗黑极简，进调色台绝不变黄）
            {
                ThemeSpec s = makePresetSpec(0.0f, Brightness::Dark,
                                             0.00f, 0.00f, 0.00f,
                                             Harmony::Mono, Pattern::ScanGrid,
                                             PatternTint::Subtle, 3); // ●
                v.push_back({ 9, "Void Grey", "Pure dark / OLED / minimal", s.quantized() });
            }

            // 10: Paper Grey（纸张灰 — 纯零彩度纸面极简亮色，高对比深灰标题栏）
            {
                ThemeSpec s = makePresetSpec(0.0f, Brightness::Light,
                                             0.00f, 0.00f, 0.00f,
                                             Harmony::Mono, Pattern::Checker,
                                             PatternTint::Subtle, 10); // ○
                v.push_back({ 10, "Paper Grey", "Pure light / paper / minimal", s.quantized() });
            }

            // 12: Black Pink（黑粉旗舰默认 — 深炭黑底 + 柔酷甜美粉 #ED599D + 纯粉波形曲线 + 暗粉爱心，久看不炸眼）
            {
                ThemeSpec s = makePresetSpec(354.0f, Brightness::Dark,
                                             1.50f, 0.00f, 0.22f,
                                             Harmony::Mono, Pattern::Hearts,
                                             PatternTint::Tinted, 6); // ♥
                v.push_back({ 12, "Black Pink", "K-pop / Y2K / Dark + Soft Pink", s.quantized() });
            }

            return v;
        }();
        return presets;
    }

    const BuiltinPresetDef* findBuiltinPresetSpec(int themeId)
    {
        for (const auto& p : getBuiltinPresetSpecs())
            if (p.themeId == themeId)
                return &p;
        return nullptr;
    }

    // ==================================================
    // fit：仅用于极旧 v2.9 双色自定义存档迁移（锁定双色保真）
    // ==================================================
    bool fitSpecFromThemeColors(const Rgb8& accent, const Rgb8& background, ThemeSpec& out)
    {
        const OkLch a  = rgbToOkLch(accent);
        const OkLch bg = rgbToOkLch(background);

        out = ThemeSpec{};
        out.hue = (a.C < 0.01f) ? 0.0f : a.H;

        if (bg.L < 0.35f)
            out.brightness = Brightness::Dark;
        else if (bg.L > 0.65f)
            out.brightness = Brightness::Light;
        else
            out.brightness = Brightness::AutoMid;

        const GamutCusp cusp = findGamutCusp(out.hue);
        const float relC     = (cusp.C > 0.02f) ? clamp01(a.C / cusp.C) : 0.0f;
        out.vibe        = clamp02(relC * 2.0f);
        out.neon        = (out.brightness == Brightness::Dark && relC > 0.75f)
                            ? clamp01((relC - 0.75f) * 4.0f)
                            : 0.0f;
        out.bgTint      = clamp02((bg.C / 0.055f) * 2.0f);
        out.harmony     = Harmony::Analogous;
        out.patternTint = PatternTint::Subtle;

        out.overrides[(size_t) Role::Accent]     = { true, accent };
        out.overrides[(size_t) Role::Background] = { true, background };
        return true;
    }

    // ==================================================
    // 精选随机配方库（20 组：15 组柔美耐看粉彩/丝绒深色 + 5 组高荧光彩蛋，不含已删 AutoMid）
    // ==================================================
    const std::vector<RandomRecipe>& getCuratedRecipes()
    {
        static const std::vector<RandomRecipe> recipes =
        {
            // ---- 柔美耐看浅色粉彩（9 组）----
            // { hue,   brightness,        vibe,  bgTint, neon,  harmony,                patternTint }
            { 350.0f, Brightness::Light, 1.28f, 0.85f, 0.00f, Harmony::Analogous,     PatternTint::Subtle  }, // 草莓奶昔粉
            {  54.0f, Brightness::Light, 1.22f, 0.45f, 0.00f, Harmony::Complementary, PatternTint::Tinted  }, // 奶油蜜桃橘
            { 216.0f, Brightness::Light, 0.85f, 0.55f, 0.00f, Harmony::Split,         PatternTint::Tinted  }, // 海盐珍珠水蓝
            { 136.0f, Brightness::Light, 1.22f, 0.55f, 0.00f, Harmony::Complementary, PatternTint::Tinted  }, // 日式清抹茶
            { 292.0f, Brightness::Light, 1.18f, 0.70f, 0.00f, Harmony::Analogous,     PatternTint::Subtle  }, // 芋泥柔丁香
            {  92.0f, Brightness::Light, 1.05f, 0.45f, 0.00f, Harmony::Split,         PatternTint::Subtle  }, // 奶油柠檬苏打
            { 178.0f, Brightness::Light, 0.92f, 0.55f, 0.00f, Harmony::Analogous,     PatternTint::Tinted  }, // 薄荷冰沙
            { 246.0f, Brightness::Light, 1.12f, 0.65f, 0.00f, Harmony::Analogous,     PatternTint::Subtle  }, // 晴空棉花蓝
            {  16.0f, Brightness::Light, 1.22f, 0.50f, 0.05f, Harmony::Triad,         PatternTint::Tinted  }, // 白桃西柚
            // ---- 耐看丝绒 / 柔酷深色（6 组）----
            { 356.0f, Brightness::Dark,  1.50f, 0.00f, 0.22f, Harmony::Analogous,     PatternTint::Tinted  }, // 柔酷黑粉
            {  22.0f, Brightness::Dark,  1.50f, 0.90f, 0.25f, Harmony::Mono,          PatternTint::Tinted  }, // 丝绒暗红宝石
            { 252.0f, Brightness::Dark,  1.45f, 1.10f, 0.20f, Harmony::Analogous,     PatternTint::Tinted  }, // 午夜牛仔蓝
            { 294.0f, Brightness::Dark,  1.45f, 1.00f, 0.25f, Harmony::Split,         PatternTint::Tinted  }, // 暮色薰衣草紫
            { 182.0f, Brightness::Dark,  1.35f, 0.95f, 0.22f, Harmony::Analogous,     PatternTint::Tinted  }, // 深海雾青
            {  44.0f, Brightness::Dark,  1.40f, 0.75f, 0.28f, Harmony::Analogous,     PatternTint::Tinted  }, // 复古暖琥珀
            // ---- 高荧光霓虹彩蛋（5 组）----
            { 141.5f, Brightness::Dark,  2.00f, 1.15f, 1.00f, Harmony::Mono,          PatternTint::Neon    }, // 荧光丛林绿
            { 195.0f, Brightness::Dark,  2.00f, 1.00f, 0.96f, Harmony::Complementary, PatternTint::Neon    }, // 赛博电光青
            { 328.0f, Brightness::Dark,  2.00f, 0.80f, 0.94f, Harmony::Analogous,     PatternTint::Neon    }, // 霓虹电洋红
            { 109.0f, Brightness::Dark,  2.00f, 0.55f, 0.98f, Harmony::Mono,          PatternTint::Neon    }, // 核能荧光黄
            { 268.0f, Brightness::Dark,  2.00f, 1.10f, 0.92f, Harmony::Split,         PatternTint::Accent2 }, // 紫外电蓝
        };
        return recipes;
    }
}
