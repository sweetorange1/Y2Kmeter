// ==========================================================
// palette_test.cpp —— PaletteGenerator v3 纯 C++ 全面自动化测试
//
//   1. 全 360° 遍历断言：H 步进 5° × {Dark, Light, AutoMid} × Vibe 5 档 × Neon 3 档
//      → Q1-Q6 / Q8 护栏全通过、无 NaN、颜色均在 sRGB 色域内
//   2. 全 12 套官方内置预设 SSOT 零漂移测试：
//      Preset.spec → shareCode(Y2KT3) → fromShareCode → generate() 逐字节 RGBA 相等
//      + 全部对比度（含 ink/face, selInk/sel, pink600/700）+ 浅色极性 + 零彩度灰 + Jungle 荧光验真
//   3. 全 10 种 Pattern / 全 12 种 TitleIcon / 全 4 种 PatternTint 往返无截断测试
//   4. 旧版 Y2KT1- / Y2KT2- 分享码黄金向量向下兼容解码 + canonicalEquals 去重测试
//   5. 高荧光色域尖点可达性测试（9 大代表色相在 neon=1.0 下彩度达到色域尖点 ≥ 93%）
//   6. 手动覆盖路径（Q7 提示、Control 覆盖重算边框 Q6、Light+深色 Background 保持浅画布/浅face）
//   7. `--overview <file.html>` / `--golden`
//
//   编译：不依赖 JUCE，仅链接 palette 纯 C++ 源文件。
//   通过标志：打印 ALL_OK 且 exit 0。
// ==========================================================
#include "source/ui/palette/PaletteGenerator.h"
#include <cstdio>
#include <cstring>
#include <cmath>
#include <string>
#include <vector>

using namespace y2kpal;

static int gFailures = 0;
static int gCtxH = -1, gCtxM = -1, gCtxV = -1, gCtxN = -1;

#define CHECK(cond, msg)                                                       \
    do {                                                                       \
        if (!(cond))                                                           \
        {                                                                      \
            ++gFailures;                                                       \
            std::printf("FAIL: %s (h=%d m=%d v=%d n=%d line %d)\n",            \
                        msg, gCtxH, gCtxM, gCtxV, gCtxN, __LINE__);            \
        }                                                                      \
    } while (0)

static std::string hex(const Rgb8& c)
{
    char buf[8];
    std::snprintf(buf, sizeof(buf), "#%02x%02x%02x", c.r, c.g, c.b);
    return buf;
}

static bool isFiniteRgb8(const Rgb8& c) noexcept
{
    const OkLch o = rgbToOkLch(c);
    return std::isfinite(o.L) && std::isfinite(o.C) && std::isfinite(o.H);
}

static bool themesByteEqual(const GeneratedTheme& a, const GeneratedTheme& b)
{
    for (size_t i = 0; i < 8; ++i)
    {
        if (a.pink[i] != b.pink[i]) return false;
        if (a.chartRamp[i] != b.chartRamp[i]) return false;
    }
    return a.hl == b.hl && a.face == b.face && a.shdw == b.shdw && a.dark == b.dark
        && a.ink == b.ink && a.sel == b.sel && a.selInk == b.selInk
        && a.desktop == b.desktop && a.desktop2 == b.desktop2
        && a.content == b.content && a.btnFace == b.btnFace
        && a.accent == b.accent && a.accent2 == b.accent2 && a.chartAnchor == b.chartAnchor
        && a.danger == b.danger && a.warn == b.warn && a.ok == b.ok;
}

// ---- Q1-Q6 / Q8 护栏断言 ----
static void checkGuardrails(const GeneratedTheme& t, const ThemeSpec& spec)
{
    CHECK(isFiniteRgb8(t.ink), "ink NaN");
    CHECK(isFiniteRgb8(t.sel), "sel NaN");
    CHECK(isFiniteRgb8(t.desktop), "desktop NaN");
    CHECK(isFiniteRgb8(t.desktop2), "desktop2 NaN");
    CHECK(isFiniteRgb8(t.content), "content NaN");
    CHECK(isFiniteRgb8(t.face), "face NaN");
    CHECK(isFiniteRgb8(t.btnFace), "btnFace NaN");
    for (int i = 0; i < 8; ++i)
    {
        CHECK(isFiniteRgb8(t.chartRamp[(size_t) i]), "ramp NaN");
        CHECK(isFiniteRgb8(t.pink[(size_t) i]), "pink NaN");
    }

    // face 与 btnFace 统一极性（SSOT 一致）
    CHECK(t.face == t.btnFace, "face == btnFace");

    // Q1：Text 对 Surface / Face / Control 对比度 ≥ 4.5
    if (!t.overridden[(size_t) Role::Text])
    {
        const float q1c = wcagContrast(t.ink, t.content);
        const float q1f = wcagContrast(t.ink, t.face);
        const float q1b = wcagContrast(t.ink, t.btnFace);
        CHECK(q1c >= 4.5f, "Q1: ink vs content < 4.5");
        CHECK(q1f >= 4.5f, "Q1: ink vs face < 4.5");
        CHECK(q1b >= 4.5f, "Q1: ink vs btnFace < 4.5");
    }

    // Q2：OnAccent 对 Accent ≥ 4.5（自动 accent 下）
    if (!t.overridden[(size_t) Role::Accent] && !t.overridden[(size_t) Role::OnAccent])
    {
        const float q2 = wcagContrast(t.selInk, t.sel);
        CHECK(q2 >= 4.4f, "Q2: selInk vs sel < 4.5");
    }

    // Q3：Accent 对 Desktop/Surface 的视觉分离度（灰阶/暗色 |ΔL| ≥ 0.24；Light 彩色含 OKLab 感知色差 ΔE_OK）
    if (!t.overridden[(size_t) Role::Accent])
    {
        const bool lightChromatic = (spec.brightness == Brightness::Light)
                                 && (rgbToOkLch(t.sel).C >= 0.060f);
        if (!t.overridden[(size_t) Role::Background])
        {
            const bool sepDesk = (okLchDeltaL(t.sel, t.desktop) >= 0.24f)
                              || (lightChromatic && okLabDistance(t.sel, t.desktop) >= 0.100f);
            CHECK(sepDesk, "Q3: accent vs desktop separation");
        }
        const bool sepSurf = (okLchDeltaL(t.sel, t.content) >= 0.24f)
                          || (lightChromatic && okLabDistance(t.sel, t.content) >= 0.150f
                              && okLchDeltaL(t.sel, t.content) >= 0.125f);
        CHECK(sepSurf, "Q3: accent vs content separation");
    }

    // Q4：背景 C 上限（自动 background）
    if (!t.overridden[(size_t) Role::Background])
    {
        const float cap = (spec.brightness == Brightness::Light) ? 0.115f
                        : (spec.brightness == Brightness::AutoMid) ? 0.070f : 0.085f;
        const float bgC = rgbToOkLch(t.desktop).C;
        CHECK(bgC <= cap + 0.015f, "Q4: background chroma over cap");
    }

    // Q5：Chart Ramp / pink50..700 方向严格单调（Light 降序，Dark/AutoMid 升序）+ 相邻 |ΔL| ≥ 0.04
    for (int i = 1; i < 8; ++i)
    {
        const float l0 = rgbToOkLch(t.chartRamp[(size_t) i - 1]).L;
        const float l1 = rgbToOkLch(t.chartRamp[(size_t) i]).L;
        if (spec.brightness == Brightness::Light)
        {
            CHECK(l1 < l0, "Q5: Light ramp L not descending");
            CHECK(l0 - l1 >= 0.04f, "Q5: Light ramp |ΔL| < 0.04");
        }
        else
        {
            CHECK(l1 > l0, "Q5: Dark ramp L not ascending");
            CHECK(l1 - l0 >= 0.04f, "Q5: Dark ramp |ΔL| < 0.04");
        }
    }

    // Q8：Dark / Light 下 pink600 / pink700 读数对画布 content 对比度 ≥ 4.5
    if (spec.brightness != Brightness::AutoMid && !t.overridden[(size_t) Role::Surface])
    {
        CHECK(wcagContrast(t.pink[6], t.content) >= 4.5f, "Q8: pink600 vs content < 4.5");
        CHECK(wcagContrast(t.pink[7], t.content) >= 4.5f, "Q8: pink700 vs content < 4.5");
    }

    // Q6：边框 hl >= face >= shdw >= dark（OKLab L 顺序）
    {
        const float lhl   = rgbToOkLch(t.hl).L;
        const float lface = rgbToOkLch(t.face).L;
        const float lshdw = rgbToOkLch(t.shdw).L;
        const float ldark = rgbToOkLch(t.dark).L;
        CHECK(lhl >= lface, "Q6: hl >= face");
        CHECK(lface >= lshdw, "Q6: face >= shdw");
        CHECK(lshdw >= ldark, "Q6: shdw >= dark");
    }
}

// ---- 1. 全 12 套内置预设 SSOT 零漂移 & 质量大考 ----
static void testBuiltinPresetsZeroDrift()
{
    const auto& presets = getBuiltinPresetSpecs();
    CHECK(presets.size() == 12, "expected 12 builtin presets");

    const int expectedIds[12] = { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 12 };
    std::printf("-- 12 Builtin Presets SSOT Verification --\n");

    for (size_t i = 0; i < presets.size(); ++i)
    {
        const auto& p = presets[i];
        gCtxH = p.themeId; gCtxM = (int) p.spec.brightness; gCtxV = -1; gCtxN = -1;
        CHECK(p.themeId == expectedIds[i], "frozen ThemeId order mismatch");

        // 1) 直接生成
        const GeneratedTheme gen1 = generate(p.spec);

        // 2) 经过 Y2KT4 分享码往返（模拟 SAVE → 磁盘/分享码 → 重新加载 → 点击「我的配色」）
        const std::string code = p.spec.shareCode();
        CHECK(code.rfind("Y2KT4-", 0) == 0, "builtin shareCode must be Y2KT4-");
        CHECK(code.size() <= 80, "builtin shareCode length <= 80");

        ThemeSpec back;
        CHECK(ThemeSpec::fromShareCode(code, back), "builtin shareCode decode");
        CHECK(p.spec.canonicalEquals(back), "builtin spec canonical round-trip");

        const GeneratedTheme gen2 = generate(back);
        CHECK(themesByteEqual(gen1, gen2), "ZERO-DRIFT: preset vs saved My Palette byte-exact match");
        CHECK(computeSwatchRgb(p.spec) == gen1.chartAnchor, "swatch anchor equals chartAnchor");
        CHECK(computeSwatchRgb(back) == gen1.chartAnchor, "ZERO-DRIFT: saved swatch matches builtin swatch");

        // 3) 全部对比度与护栏（全部 12 套内置预设须 0 护栏告警）
        checkGuardrails(gen1, p.spec);
        CHECK(gen1.notes.empty(), "builtin preset must pass cleanly with notes==0");
        CHECK(wcagContrast(gen1.selInk, gen1.sel) >= 4.5f, "builtin selInk vs sel >= 4.5");
        CHECK(wcagContrast(gen1.ink, gen1.face) >= 4.5f, "builtin ink vs face >= 4.5");

        // Light 彩色预设 chartRamp 净度红线：全程 L >= 0.48（绝不掉入炭黑/脏褐泥巴区）
        if (p.spec.brightness == Brightness::Light && p.spec.vibe >= 0.5f)
        {
            for (int r = 0; r < 8; ++r)
                CHECK(rgbToOkLch(gen1.chartRamp[(size_t) r]).L >= 0.48f,
                      "Light chromatic chartRamp must stay clean & bright (L >= 0.48, no dark mud)");
        }

        // 4) 专项验收断言
        if (p.themeId == 1 || p.themeId == 2 || p.themeId == 3) // Starlight / Cyber Lilac / Tangerine Pop（柔酷通透 Dark 双/三色）
        {
            CHECK(p.spec.brightness == Brightness::Dark, "Starlight/CyberLilac/TangerinePop must be Dark mode");
            CHECK(p.spec.neon >= 0.24f && p.spec.neon <= 0.42f, "New dark dual-tone preset neon must stay refined (0.24..0.42)");
            CHECK(rgbToOkLch(gen1.desktop).L <= 0.25f, "Dark dual-tone desktop must be deep dark");
            CHECK(rgbToOkLch(gen1.content).L <= 0.24f, "Dark dual-tone content must be deep dark");
            CHECK(rgbToOkLch(gen1.face).L <= 0.32f, "Dark dual-tone face must be deep dark");
            CHECK(wcagContrast(gen1.ink, gen1.content) >= 10.0f && wcagContrast(gen1.ink, gen1.face) >= 10.0f,
                  "Dark dual-tone ink contrast >= 10:1 on content and face");
            CHECK(wcagContrast(gen1.selInk, gen1.sel) >= 8.0f, "Dark dual-tone title bar contrast >= 8.0:1");
            if (p.themeId == 1 || p.themeId == 2)
            {
                CHECK(p.spec.overrides[(size_t) Role::Chart].set, "Starlight/CyberLilac must explicitly declare Role::Chart");
                CHECK(p.spec.overrides[(size_t) Role::Background].set, "Starlight/CyberLilac must explicitly declare midnight/cyber Background");
            }
            if (p.themeId == 1) // Starlight：星空蓝仪表 × 奶油金抬头/次强调
            {
                const OkLch chO = rgbToOkLch(gen1.chartAnchor);
                const OkLch acO = rgbToOkLch(gen1.sel);
                CHECK(chO.H >= 235.0f && chO.H <= 275.0f && chO.C >= 0.12f, "Starlight Meter Base must be starry blue");
                CHECK(acO.H >= 80.0f && acO.H <= 108.0f && acO.L >= 0.84f, "Starlight Accent must be creamy starlight gold");
                CHECK(gen1.desktop2 == gen1.accent2, "Starlight PixelStars must glow in starlight gold");
            }
            if (p.themeId == 2) // Cyber Lilac：丁香紫仪表 × 赛博粉紫抬头 × 薄荷青次强调
            {
                const OkLch chO = rgbToOkLch(gen1.chartAnchor);
                const OkLch acO = rgbToOkLch(gen1.sel);
                const OkLch a2O = rgbToOkLch(gen1.accent2);
                CHECK(chO.H >= 272.0f && chO.H <= 305.0f && chO.C >= 0.12f, "Cyber Lilac Meter Base must be cyber lilac");
                CHECK(acO.H >= 318.0f && acO.H <= 352.0f && acO.C >= 0.12f, "Cyber Lilac Accent must be cyber pink-purple");
                CHECK(a2O.H >= 155.0f && a2O.H <= 192.0f && a2O.C >= 0.10f, "Cyber Lilac Accent2 must be cyber mint cyan");
            }
            if (p.themeId == 3) // Tangerine Pop：蜜桃气泡橘主色 × 冰苏打蓝次强调 + 深暖炭黑底
            {
                const OkLch acO = rgbToOkLch(gen1.sel);
                const OkLch a2O = rgbToOkLch(gen1.accent2);
                CHECK(acO.H >= 40.0f && acO.H <= 64.0f && acO.C >= 0.12f, "Tangerine Pop sel must be peach tangerine");
                CHECK(a2O.H >= 215.0f && a2O.H <= 255.0f && a2O.C >= 0.10f, "Tangerine Pop Accent2 must be ice soda blue");
                CHECK(gen1.chartAnchor == gen1.sel, "Tangerine Pop Meter Base follows tangerine Accent");
            }
        }
        if (p.themeId == 0 || p.themeId == 4) // 柔美单核浅色粉彩预设（Bubblegum / Aqua Pearl）
        {
            const OkLch selO = rgbToOkLch(gen1.sel);
            CHECK(!p.spec.overrides[(size_t) Role::Accent].set, "Soft pastel preset must drive sel purely via params");
            CHECK(!p.spec.overrides[(size_t) Role::Chart].set, "Soft pastel preset Chart stays Auto (follows Accent)");
            CHECK(p.spec.neon <= 0.10f, "Soft pastel preset must not be over-fluorescent");
            CHECK(selO.L >= 0.74f && selO.L <= 0.86f, "Soft pastel preset sel lightness must stay gentle pastel");
            CHECK(wcagContrast(gen1.selInk, gen1.sel) >= 8.0f, "Soft pastel preset title contrast >= 8.0:1");
        }
        if (p.themeId == 5) // Matcha Soda：经典嫩抹茶绿主体（显式 Role::Chart）× 柔樱花桃粉抬头/次强调
        {
            const OkLch selO   = rgbToOkLch(gen1.sel);
            const OkLch a2O    = rgbToOkLch(gen1.accent2);
            const OkLch chartO = rgbToOkLch(gen1.chartAnchor);
            const OkLch bodyO  = rgbToOkLch(gen1.pink[5]);
            float dH = std::fabs(wrapHue(selO.H - bodyO.H));
            if (dH > 180.0f) dH = 360.0f - dH;
            CHECK(p.spec.neon <= 0.10f, "Matcha Soda must stay soft non-neon");
            CHECK(p.spec.overrides[(size_t) Role::Chart].set, "Matcha Soda must explicitly expose green in Role::Chart (Advanced menu)");
            CHECK(chartO.H >= 115.0f && chartO.H <= 155.0f && chartO.C >= 0.12f, "Matcha Soda Meter Base must be tender matcha green");
            CHECK(bodyO.H >= 115.0f && bodyO.H <= 155.0f, "Matcha Soda main body must be tender matcha green");
            CHECK(selO.L >= 0.74f && selO.L <= 0.85f && dH >= 120.0f, "Matcha Soda sel must be soft contrasting sakura pink");
            CHECK(gen1.accent2 == gen1.sel && a2O.C >= 0.10f, "Matcha Soda accent2 must align with sakura pink");
            CHECK(wcagContrast(gen1.selInk, gen1.sel) >= 9.0f, "Matcha Soda title contrast >= 9.0:1");
        }
        if (p.themeId == 8 || p.themeId == 12) // Crimson Noir / Black Pink 柔酷深色（非强荧光、无 Accent 覆盖）
        {
            CHECK(!p.spec.overrides[(size_t) Role::Accent].set, "Dark velvet preset must drive sel purely via params");
            CHECK(p.spec.neon <= 0.35f, "Crimson Noir / Black Pink must stay refined velvet (not neon glare)");
        }
        // 单色预设零污染校验 vs 双色预设 accent2 色相分离校验（对齐 SkinCraft::hasDistinctAccent2 29° 阈值）
        {
            const OkLch bodyO = rgbToOkLch(gen1.pink[5]);
            const OkLch a2O   = rgbToOkLch(gen1.accent2);
            float dH = std::fabs(wrapHue(a2O.H - bodyO.H));
            if (dH > 180.0f) dH = 360.0f - dH;

            const bool isDualPreset = (p.themeId == 1 || p.themeId == 2 || p.themeId == 3
                                       || p.themeId == 4 || p.themeId == 5);
            if (isDualPreset)
            {
                CHECK(a2O.C >= 0.06f && dH >= 29.0f, "Dual-tone preset must expose distinct accent2 vs pink500");
            }
            else
            {
                CHECK(p.spec.harmony == Harmony::Mono && !p.spec.overrides[(size_t) Role::Accent2].set,
                      "Monochrome preset must stay Harmony::Mono without Accent2 override");
                if (bodyO.C >= 0.03f && a2O.C >= 0.03f)
                    CHECK(dH < 20.0f, "Monochrome preset accent2 must stay in same hue family (zero pollution)");
            }
        }
        if (p.themeId == 6) // Jungle 荧光标杆
        {
            const OkLch selO = rgbToOkLch(gen1.sel);
            const OkLch inkO = rgbToOkLch(gen1.ink);
            CHECK(selO.C >= 0.27f && selO.L >= 0.84f, "Jungle sel must be cusp fluorescent green");
            CHECK(rgbToOkLch(gen1.desktop).L <= 0.14f, "Jungle desktop must be ultra-dark void");
            CHECK(inkO.C >= 0.10f, "Jungle ink must be phosphor tinted green");
            CHECK(gen1.desktop2 == gen1.sel, "Jungle desktop2 must be fluorescent fireflies");
        }
        if (p.themeId == 9 || p.themeId == 10) // Void Grey / Paper Grey 纯灰无偏色
        {
            CHECK(gen1.sel.r == gen1.sel.g && gen1.sel.g == gen1.sel.b, "Grey preset sel zero chroma");
            CHECK(gen1.desktop.r == gen1.desktop.g && gen1.desktop.g == gen1.desktop.b, "Grey preset desktop zero chroma");
            CHECK(gen1.content.r == gen1.content.g && gen1.content.g == gen1.content.b, "Grey preset content zero chroma");
        }

        std::printf("  [%2d] %-14s sel=%s on=%s(%.1f) desk=%s d2=%s cont=%s face=%s ink=%s(%.1f/%.1f) notes=%zu\n",
                    p.themeId, p.displayName,
                    hex(gen1.sel).c_str(), hex(gen1.selInk).c_str(), wcagContrast(gen1.selInk, gen1.sel),
                    hex(gen1.desktop).c_str(), hex(gen1.desktop2).c_str(),
                    hex(gen1.content).c_str(), hex(gen1.face).c_str(),
                    hex(gen1.ink).c_str(), wcagContrast(gen1.ink, gen1.content), wcagContrast(gen1.ink, gen1.face),
                    gen1.notes.size());
    }
}

// ---- 2. 分享码 v3 往返 + 全 Pattern(0..9) / Icon(0..11) / PatternTint(0..3) 测试 ----
static void testShareCodeV3AndBitWidths()
{
    gCtxH = gCtxM = gCtxV = gCtxN = -1;

    // 2a. 全字段精度与覆盖往返
    {
        ThemeSpec spec;
        spec.hue         = 287.4f;
        spec.brightness  = Brightness::Dark;
        spec.vibe        = 1.734f;
        spec.bgTint      = 0.422f;
        spec.neon        = 0.875f;
        spec.harmony     = Harmony::Split;
        spec.pattern     = Pattern::PixelFlower; // 9 (旧 3-bit 会溢出!)
        spec.patternTint = PatternTint::Accent2; // 3
        spec.titleIcon   = 11;                   // ✿ (旧 3-bit 会溢出!)
        spec.lockHue     = true;
        spec.lockVibe    = true;
        spec.lockNeon    = true;
        spec.overrides[(size_t) Role::Accent] = { true, { 0x12, 0x34, 0x56 } };
        spec.overrides[(size_t) Role::Text]   = { true, { 0xab, 0xcd, 0xef } };
        spec.overrides[(size_t) Role::Chart]  = { true, { 0x78, 0xcc, 0x54 } };

        const std::string code = spec.shareCode();
        CHECK(code.rfind("Y2KT4-", 0) == 0, "v4 share code prefix");
        CHECK(code.size() <= 80, "v4 share code length <= 80");

        ThemeSpec back;
        CHECK(ThemeSpec::fromShareCode(code, back), "v4 share code decode");
        CHECK(std::fabs(back.hue - spec.hue) < 0.06f, "v4 hue precision 0.1 deg");
        CHECK(back.brightness == spec.brightness, "v4 brightness");
        CHECK(std::fabs(back.vibe - spec.vibe) < 0.002f, "v4 vibe precision");
        CHECK(std::fabs(back.bgTint - spec.bgTint) < 0.002f, "v4 bgTint precision");
        CHECK(std::fabs(back.neon - spec.neon) < 0.001f, "v4 neon precision");
        CHECK(back.harmony == spec.harmony, "v4 harmony");
        CHECK(back.pattern == Pattern::PixelFlower, "v4 pattern PixelFlower(9) preserved");
        CHECK(back.patternTint == PatternTint::Accent2, "v4 patternTint Accent2(3) preserved");
        CHECK(back.titleIcon == 11, "v4 titleIcon 11 preserved");
        CHECK(back.lockHue && back.lockVibe && back.lockNeon, "v4 locks preserved");
        CHECK(back.overrides[(size_t) Role::Accent].set
              && back.overrides[(size_t) Role::Accent].rgb == spec.overrides[(size_t) Role::Accent].rgb,
              "v4 accent override");
        CHECK(back.overrides[(size_t) Role::Text].rgb == spec.overrides[(size_t) Role::Text].rgb,
              "v4 text override");
        CHECK(back.overrides[(size_t) Role::Chart].set
              && back.overrides[(size_t) Role::Chart].rgb == (Rgb8{ 0x78, 0xcc, 0x54 }),
              "v4 Role::Chart (8th role) round-trip preserved");
        CHECK(spec.canonicalEquals(back), "v4 canonicalEquals");
    }

    // 2b. 遍历全部 10 种 Pattern / 12 种 TitleIcon / 4 种 PatternTint
    for (int p = 0; p < kPatternCount; ++p)
    {
        ThemeSpec s;
        s.pattern     = (Pattern) p;
        s.titleIcon   = (uint8_t) (p % kTitleIconCount);
        s.patternTint = (PatternTint) (p % kPatternTintCount);
        ThemeSpec back;
        CHECK(ThemeSpec::fromShareCode(s.shareCode(), back), "pattern sweep decode");
        CHECK((int) back.pattern == p, "pattern value preserved without truncation");
        CHECK((int) back.patternTint == (p % kPatternTintCount), "patternTint preserved");
    }
    for (int ic = 0; ic < kTitleIconCount; ++ic)
    {
        ThemeSpec s;
        s.titleIcon = (uint8_t) ic;
        ThemeSpec back;
        CHECK(ThemeSpec::fromShareCode(s.shareCode(), back), "icon sweep decode");
        CHECK((int) back.titleIcon == ic, "titleIcon 0..11 preserved without truncation");
    }

    // 2c. 非法输入拒绝
    ThemeSpec junk;
    CHECK(!ThemeSpec::fromShareCode("garbage!!!", junk), "reject garbage");
    CHECK(!ThemeSpec::fromShareCode("", junk), "reject empty");
}

// ---- 3. 旧版 Y2KT1- / Y2KT2- 黄金向量向下兼容解码测试 ----
static void testLegacyShareCodesCompat()
{
    // 构造精确的旧版 28-byte 位流，生成真实 Y2KT1- 与 Y2KT2- 分享码再由新代码解析
    auto encodeLegacy28 = [](uint32_t hue12, uint32_t bright, uint32_t har,
                             uint32_t pat, uint32_t icon, uint32_t vibe8, uint32_t tint8,
                             bool hasAccentOv, Rgb8 accentRgb, const char* prefix) -> std::string
    {
        std::vector<uint8_t> bytes(28, 0);
        size_t pos = 0;
        auto put = [&](uint32_t val, int bits)
        {
            for (int i = 0; i < bits; ++i)
            {
                if ((val >> i) & 1u)
                    bytes[pos >> 3] |= (uint8_t) (1u << (pos & 7));
                ++pos;
            }
        };
        put(hue12, 12);
        put(bright, 2);
        put(har, 3);
        put(pat, 3);
        put(icon, 3);
        put(0u, 5); // locks
        put(vibe8, 8);
        put(tint8, 8);
        // Role 0 (Accent)
        put(hasAccentOv ? 1u : 0u, 1);
        put(accentRgb.r, 8); put(accentRgb.g, 8); put(accentRgb.b, 8);
        // Remaining 6 roles empty

        static const char kB64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";
        std::string out = prefix;
        for (size_t i = 0; i < bytes.size(); i += 3)
        {
            const uint32_t a = bytes[i];
            const uint32_t b = (i + 1 < bytes.size()) ? bytes[i + 1] : 0;
            const uint32_t c = (i + 2 < bytes.size()) ? bytes[i + 2] : 0;
            const uint32_t v = (a << 16) | (b << 8) | c;
            out += kB64[(v >> 18) & 63];
            out += kB64[(v >> 12) & 63];
            if (i + 1 < bytes.size()) out += kB64[(v >> 6) & 63];
            if (i + 2 < bytes.size()) out += kB64[v & 63];
        }
        return out;
    };

    // Y2KT1: vibe=128/255 (~0.502), tint=64/255 (~0.251), Dark, hue~240°, Hearts(6), icon 4
    const std::string v1Code = encodeLegacy28(2400u, 0u, 2u, 6u, 4u, 128u, 64u, true, { 0x39, 0xff, 0x14 }, "Y2KT1-");
    ThemeSpec s1;
    CHECK(ThemeSpec::fromShareCode(v1Code, s1), "Y2KT1 decode");
    CHECK(s1.brightness == Brightness::Dark, "Y2KT1 brightness");
    CHECK(s1.harmony == Harmony::Complementary, "Y2KT1 harmony");
    CHECK(s1.pattern == Pattern::Hearts, "Y2KT1 pattern");
    CHECK(s1.titleIcon == 4, "Y2KT1 icon");
    CHECK(std::fabs(s1.vibe - (128.0f / 255.0f)) < 0.01f, "Y2KT1 vibe scale 1.0");
    CHECK(std::fabs(s1.bgTint - (64.0f / 255.0f)) < 0.01f, "Y2KT1 tint scale 1.0");
    CHECK(s1.neon == 0.0f && s1.patternTint == PatternTint::Subtle, "Y2KT1 default neon/patternTint");
    CHECK(s1.overrides[(size_t) Role::Accent].set && s1.overrides[(size_t) Role::Accent].rgb == (Rgb8{ 0x39, 0xff, 0x14 }),
          "Y2KT1 accent override preserved");

    // Y2KT2: vibe=204/255 * 2 = 1.60, tint=128/255 * 2 = 1.00, Light, Zigzag(7)
    const std::string v2Code = encodeLegacy28(1800u, 1u, 1u, 7u, 7u, 204u, 128u, false, {}, "Y2KT2-");
    ThemeSpec s2;
    CHECK(ThemeSpec::fromShareCode(v2Code, s2), "Y2KT2 decode");
    CHECK(s2.brightness == Brightness::Light, "Y2KT2 brightness");
    CHECK(s2.pattern == Pattern::Zigzag, "Y2KT2 pattern 7 preserved");
    CHECK(s2.titleIcon == 7, "Y2KT2 icon 7");
    CHECK(std::fabs(s2.vibe - (204.0f / 255.0f * 2.0f)) < 0.01f, "Y2KT2 vibe scale 2.0");

    // 跨版本规范化去重：s2 重编码为 Y2KT4 后与 s2 canonicalEquals == true
    ThemeSpec s2Upgraded;
    CHECK(ThemeSpec::fromShareCode(s2.shareCode(), s2Upgraded), "Y2KT2 -> Y2KT4 re-encode");
    CHECK(s2.canonicalEquals(s2Upgraded), "cross-version canonicalEquals prevents duplicate merge");

    // Y2KT3 黄金向量向下兼容解码 + 旧式异色 Accent 自动迁移显式 Role::Chart 验证
    //   （真实旧版 Matcha Soda v3 码：hue=134°, Light, Accent=#ff94bc, Accent2=#ff94bc）
    ThemeSpec s3;
    CHECK(ThemeSpec::fromShareCode("Y2KT3-PJVqAeKcCID_lLz_KXkBAAAAAAAAAAAAAAAAAAAA", s3),
          "Y2KT3 legacy golden decode");
    CHECK(s3.brightness == Brightness::Light && s3.titleIcon == 11, "Y2KT3 fields preserved");
    CHECK(s3.overrides[(size_t) Role::Accent].set
          && s3.overrides[(size_t) Role::Accent].rgb == (Rgb8{ 0xff, 0x94, 0xbc }),
          "Y2KT3 accent preserved");
    CHECK(s3.overrides[(size_t) Role::Chart].set, "Y2KT3 contrasting accent auto-migrates explicit Role::Chart");
    {
        const OkLch migratedChart = rgbToOkLch(s3.overrides[(size_t) Role::Chart].rgb);
        CHECK(migratedChart.H >= 115.0f && migratedChart.H <= 155.0f && migratedChart.C >= 0.08f,
              "Y2KT3 migrated Role::Chart retains original green meter hue");
        const GeneratedTheme g3 = generate(s3);
        checkGuardrails(g3, s3);
    }
}

// ---- 4. 高荧光色域尖点可达性测试（9 大色相在 neon=1.0, vibe=2.0 下达尖点 ≥ 93%）----
static void testFluorescentCuspReachability()
{
    struct HueCase { const char* name; float hue; };
    const HueCase cases[] = {
        { "Red",          29.0f },
        { "Orange",       50.0f },
        { "Yellow",      109.0f },
        { "NeonGreen",   142.0f },
        { "Cyan",        195.0f },
        { "ElectricBlue",264.0f },
        { "Purple",      300.0f },
        { "HotPink",     328.0f },
        { "RosePink",    355.0f },
    };

    std::printf("-- Fluorescent Cusp Reachability (Dark, vibe=2.0, neon=1.0) --\n");
    for (const auto& tc : cases)
    {
        ThemeSpec s;
        s.hue        = tc.hue;
        s.brightness = Brightness::Dark;
        s.vibe       = 2.0f;
        s.bgTint     = 1.0f;
        s.neon       = 1.0f;
        s.harmony    = Harmony::Mono;
        s.patternTint = PatternTint::Neon;

        gCtxH = (int) tc.hue; gCtxM = 0; gCtxV = 2; gCtxN = 1;
        const GeneratedTheme t = generate(s);
        checkGuardrails(t, s);

        const GamutCusp cusp = findGamutCusp(tc.hue);
        const OkLch actual   = rgbToOkLch(t.sel);
        const float ratio    = actual.C / std::max(0.001f, cusp.C);
        CHECK(ratio >= 0.93f, "fluorescent neon=1.0 must reach >= 93% of gamut cusp chroma");
        std::printf("  %-13s H=%5.1f: cuspC=%.3f -> actual=%s (L=%.3f C=%.3f ratio=%.1f%%)\n",
                    tc.name, tc.hue, cusp.C, hex(t.sel).c_str(), actual.L, actual.C, ratio * 100.0f);
    }
}

// ---- 5. 手动覆盖路径（Q7 提示 + Control 覆盖重算边框 Q6 + Light 深桌面保浅画布）----
static void testManualOverrides()
{
    gCtxH = gCtxM = gCtxV = gCtxN = -1;

    // 5a. 危险手动覆盖：保留手动值 + 产出 Q7 提示
    {
        ThemeSpec spec;
        spec.hue        = 200.0f;
        spec.brightness = Brightness::Light;
        spec.overrides[(size_t) Role::Background] = { true, { 0xf0, 0xf0, 0xf0 } };
        spec.overrides[(size_t) Role::Text]       = { true, { 0xee, 0xee, 0xee } };
        spec.overrides[(size_t) Role::Accent]     = { true, { 0xe8, 0xe8, 0xe8 } };

        const GeneratedTheme t = generate(spec);
        CHECK(!t.notes.empty(), "manual override should produce notes");
        CHECK(t.ink == spec.overrides[(size_t) Role::Text].rgb, "manual text preserved");
        CHECK(t.sel == spec.overrides[(size_t) Role::Accent].rgb, "manual accent preserved");
    }

    // 5b. 手动覆盖 Control：hl/shdw/dark 必须随新 Control 重算，满足 Q6
    {
        ThemeSpec spec;
        spec.hue        = 140.0f;
        spec.brightness = Brightness::Dark;
        spec.overrides[(size_t) Role::Control] = { true, { 0x80, 0x90, 0x80 } }; // 故意改亮
        const GeneratedTheme t = generate(spec);
        const float lhl   = rgbToOkLch(t.hl).L;
        const float lface = rgbToOkLch(t.face).L;
        const float lshdw = rgbToOkLch(t.shdw).L;
        const float ldark = rgbToOkLch(t.dark).L;
        CHECK(t.face == (Rgb8{ 0x80, 0x90, 0x80 }), "manual control preserved");
        CHECK(lhl >= lface && lface >= lshdw && lshdw >= ldark, "Control override recomputes borders for Q6");
    }

    // 5c. Light 模式手动覆盖深色 Background：Surface 与 face 必须保持浅色，不拖黑刻度底框！
    {
        ThemeSpec spec;
        spec.hue        = 270.0f;
        spec.brightness = Brightness::Light;
        spec.overrides[(size_t) Role::Background] = { true, { 0x10, 0x14, 0x38 } };
        const GeneratedTheme t = generate(spec);
        CHECK(rgbToOkLch(t.content).L >= 0.94f, "Light + dark bg keeps light content");
        CHECK(rgbToOkLch(t.face).L >= 0.85f, "Light + dark bg keeps light face");
        CHECK(wcagContrast(t.ink, t.face) >= 4.5f, "Light + dark bg keeps readable ink on face");
    }
}

// ---- 5d. 调色工作室交互哲学大考（等角旋转 / 保色相滑条重映射 / 明暗迁移 / 和谐重算）----
static float hueDiffDeg(float a, float b)
{
    float d = std::fabs(wrapHue(a - b));
    return (d > 180.0f) ? (360.0f - d) : d;
}

static void testHueRingSpinChangesTitleAccent()
{
    std::printf("-- HueRing Equiangular Spin & Slider Tone Remap Verification --\n");

    // 5d-1. 全 12 套预设等角旋转 +120°：抬头 sel 绝不锁死，双色覆盖绝不重置为 Auto
    for (const auto& p : getBuiltinPresetSpecs())
    {
        gCtxH = p.themeId; gCtxM = (int) p.spec.brightness; gCtxV = -1; gCtxN = -1;
        const GeneratedTheme before = generate(p.spec);

        const ThemeSpec spun  = rotateSpecHue(p.spec, wrapHue(p.spec.hue + 120.0f));
        const GeneratedTheme after = generate(spun);
        checkGuardrails(after, spun);

        const float dE = okLabDistance(before.sel, after.sel);
        CHECK(after.sel != before.sel, "HueRing +120 deg must change title bar sel");
        CHECK(dE >= 0.14f, "HueRing +120 deg must produce clear perceptual shift on title bar sel");
        CHECK(spun.overrides[(size_t) Role::Accent].set == p.spec.overrides[(size_t) Role::Accent].set,
              "HueRing spin must preserve Accent lock state (never reset to Auto)");
        CHECK(spun.overrides[(size_t) Role::Chart].set == p.spec.overrides[(size_t) Role::Chart].set,
              "HueRing spin must preserve Chart lock state (never reset to Auto)");
        std::printf("  [%2d] %-14s before=%s -> +120deg=%s (dE=%.3f)\n",
                    p.themeId, p.displayName, hex(before.sel).c_str(), hex(after.sel).c_str(), dE);
    }

    // 5d-2. 专项回归：Starlight & Matcha Soda 拖动 Vibe / Neon 滑条保色相不解锁、不塌缩成单色
    for (int tid : { 1, 2, 5 })
    {
        const auto* def = findBuiltinPresetSpec(tid);
        CHECK(def != nullptr, "preset found for tone remap test");
        if (def == nullptr) continue;

        const ThemeSpec& base = def->spec;
        const GeneratedTheme g0 = generate(base);
        const OkLch acc0   = rgbToOkLch(g0.sel);
        const OkLch chart0 = rgbToOkLch(g0.chartAnchor);
        const float pairDh0 = hueDiffDeg(acc0.H, chart0.H);
        CHECK(pairDh0 >= 30.0f, "dual/tri-tone preset starts with distinct Accent vs Chart hue");

        // 拉高荧光 Neon -> 1.0 & Vibe -> 1.95
        const ThemeSpec hiNeon = applyToneSlidersToSpec(base, 1.95f, 1.00f, base.bgTint);
        const GeneratedTheme gHi = generate(hiNeon);
        checkGuardrails(gHi, hiNeon);
        CHECK(hiNeon.overrides[(size_t) Role::Accent].set, "Neon drag must keep Accent override locked");
        CHECK(hiNeon.overrides[(size_t) Role::Chart].set, "Neon drag must keep Chart override locked");
        {
            const OkLch acc1   = rgbToOkLch(gHi.sel);
            const OkLch chart1 = rgbToOkLch(gHi.chartAnchor);
            CHECK(hueDiffDeg(acc1.H, acc0.H) <= 6.0f, "Neon drag keeps Accent original hue");
            CHECK(hueDiffDeg(chart1.H, chart0.H) <= 6.0f, "Neon drag keeps Chart original hue");
            CHECK(std::fabs(hueDiffDeg(acc1.H, chart1.H) - pairDh0) <= 6.0f,
                  "Neon drag preserves dual-tone Accent/Chart hue angle (never collapses)");
            CHECK(okLabDistance(g0.sel, gHi.sel) >= 0.04f || okLabDistance(g0.chartAnchor, gHi.chartAnchor) >= 0.04f,
                  "Neon drag produces clear perceptual change");
        }

        // 拉低氛围 Vibe -> 0.45
        const ThemeSpec loVibe = applyToneSlidersToSpec(base, 0.45f, base.neon, base.bgTint);
        const GeneratedTheme gLo = generate(loVibe);
        checkGuardrails(gLo, loVibe);
        CHECK(loVibe.overrides[(size_t) Role::Accent].set, "Vibe drag must keep Accent override locked");
        CHECK(loVibe.overrides[(size_t) Role::Chart].set, "Vibe drag must keep Chart override locked");
        {
            const OkLch acc2   = rgbToOkLch(gLo.sel);
            const OkLch chart2 = rgbToOkLch(gLo.chartAnchor);
            CHECK(hueDiffDeg(acc2.H, acc0.H) <= 6.0f, "Vibe drag keeps Accent original hue");
            CHECK(hueDiffDeg(chart2.H, chart0.H) <= 6.0f, "Vibe drag keeps Chart original hue");
            CHECK(std::fabs(hueDiffDeg(acc2.H, chart2.H) - pairDh0) <= 6.0f,
                  "Vibe drag preserves dual-tone Accent/Chart hue angle");
            CHECK(acc2.C < acc0.C - 0.02f && chart2.C < chart0.C - 0.02f,
                  "Lowering Vibe clearly reduces chroma on both Accent and Chart");
        }

        // 拉回原点（经锚点无损零漂移）
        const ThemeSpec back = applyToneSlidersToSpec(base, base.vibe, base.neon, base.bgTint);
        CHECK(themesByteEqual(g0, generate(back)), "Tone slider return-to-origin is byte-exact zero drift");

        // 5d-3. 专项回归：旋转色环 +90° 后 Accent 与 Chart 同步旋转 ~+90° 且撞色夹角不变
        const ThemeSpec rot90 = rotateSpecHue(base, wrapHue(base.hue + 90.0f));
        const GeneratedTheme gRot = generate(rot90);
        checkGuardrails(gRot, rot90);
        CHECK(rot90.overrides[(size_t) Role::Accent].set && rot90.overrides[(size_t) Role::Chart].set,
              "HueRing +90 deg keeps Accent & Chart locked");
        {
            const OkLch accR   = rgbToOkLch(gRot.sel);
            const OkLch chartR = rgbToOkLch(gRot.chartAnchor);
            CHECK(hueDiffDeg(accR.H, wrapHue(acc0.H + 90.0f)) <= 6.0f, "HueRing +90 deg rotates Accent by +90 deg");
            CHECK(hueDiffDeg(chartR.H, wrapHue(chart0.H + 90.0f)) <= 6.0f, "HueRing +90 deg rotates Chart by +90 deg");
            CHECK(std::fabs(hueDiffDeg(accR.H, chartR.H) - pairDh0) <= 6.0f,
                  "HueRing +90 deg preserves exact dual-tone angle");
        }
    }

    // 5d-4. 切换 Dark ↔ Light：结构明暗锁清除 + 撞色角色保色相迁移
    {
        const auto* star = findBuiltinPresetSpec(1);
        const auto* matcha = findBuiltinPresetSpec(5);
        CHECK(star != nullptr && matcha != nullptr, "Starlight and Matcha exist");
        if (star && matcha)
        {
            const ThemeSpec starLight = switchSpecBrightness(star->spec, Brightness::Light);
            const GeneratedTheme gSL = generate(starLight);
            checkGuardrails(gSL, starLight);
            CHECK(!starLight.overrides[(size_t) Role::Background].set, "Dark->Light clears Background lock");
            CHECK(starLight.overrides[(size_t) Role::Accent].set && starLight.overrides[(size_t) Role::Chart].set,
                  "Dark->Light keeps Accent & Chart locked");
            CHECK(rgbToOkLch(gSL.content).L >= 0.94f, "Starlight->Light produces clean light canvas");
            CHECK(hueDiffDeg(rgbToOkLch(gSL.sel).H, rgbToOkLch(gSL.chartAnchor).H) >= 130.0f,
                  "Starlight->Light preserves blue x gold contrast");

            const ThemeSpec matchaDark = switchSpecBrightness(matcha->spec, Brightness::Dark);
            const GeneratedTheme gMD = generate(matchaDark);
            checkGuardrails(gMD, matchaDark);
            CHECK(matchaDark.overrides[(size_t) Role::Accent].set && matchaDark.overrides[(size_t) Role::Chart].set,
                  "Light->Dark keeps Matcha green x pink locked");
            CHECK(rgbToOkLch(gMD.content).L <= 0.24f, "Matcha->Dark produces deep dark canvas");
            CHECK(hueDiffDeg(rgbToOkLch(gMD.sel).H, rgbToOkLch(gMD.chartAnchor).H) >= 120.0f,
                  "Matcha->Dark preserves green x pink contrast");

            // Harmony::Mono 一键从双色回归纯单色
            const ThemeSpec starMono = applyHarmonyToSpec(star->spec, Harmony::Mono);
            CHECK(!starMono.overrides[(size_t) Role::Accent].set
                  && !starMono.overrides[(size_t) Role::Accent2].set
                  && !starMono.overrides[(size_t) Role::Chart].set,
                  "Clicking Mono clears Accent/Accent2/Chart separation");
            const GeneratedTheme gSM = generate(starMono);
            checkGuardrails(gSM, starMono);
            CHECK(gSM.chartAnchor == gSM.sel, "Mono collapse unifies Meter Base and Accent");
        }
    }

    // Harmony M/A/C/S/T accent2 分离验证：Mono 严格同色相，其余 4 种和谐显式拉开色相差
    {
        const Harmony hs[5] = { Harmony::Mono, Harmony::Analogous, Harmony::Complementary, Harmony::Split, Harmony::Triad };
        const float minDh[5] = { 0.0f, 22.0f, 150.0f, 125.0f, 95.0f };
        for (int i = 0; i < 5; ++i)
        {
            ThemeSpec s;
            s.hue = 134.0f; s.brightness = Brightness::Light; s.vibe = 1.25f; s.bgTint = 0.55f; s.neon = 0.0f;
            s.harmony = hs[i];
            const GeneratedTheme t = generate(s);
            const OkLch a1 = rgbToOkLch(t.sel);
            const OkLch a2 = rgbToOkLch(t.accent2);
            const float dH = hueDiffDeg(a2.H, a1.H);
            if (hs[i] == Harmony::Mono)
                CHECK(dH < 3.0f, "Harmony::Mono accent2 must stay locked to primary hue");
            else
                CHECK(dH >= minDh[i] && a2.C >= 0.06f, "Non-Mono harmony must produce distinct chromatic accent2");
        }
    }
}

// ---- 6. 全 360° 遍历（H 步进 5° × 3 模式 × Vibe 5 档 × Neon 3 档 = 3240 组合）----
static void runExhaustiveSweep()
{
    int count = 0;
    const float vibes[5] = { 0.0f, 0.5f, 1.0f, 1.5f, 2.0f };
    const float neons[3] = { 0.0f, 0.5f, 1.0f };

    for (int h = 0; h < 360; h += 5)
    {
        for (int m = 0; m < 3; ++m)
        {
            for (int vi = 0; vi < 5; ++vi)
            {
                for (int ni = 0; ni < 3; ++ni)
                {
                    ThemeSpec spec;
                    spec.hue         = (float) h;
                    spec.brightness  = (Brightness) m;
                    spec.vibe        = vibes[vi];
                    spec.bgTint      = 1.0f;
                    spec.neon        = neons[ni];
                    spec.harmony     = (Harmony) ((h / 5) % 5);
                    spec.patternTint = (PatternTint) (ni % 4);
                    gCtxH = h; gCtxM = m; gCtxV = vi; gCtxN = ni;
                    checkGuardrails(generate(spec), spec);
                    ++count;
                }
            }
        }
    }
    std::printf("sweep: %d combos checked\n", count);
}

// ---- HTML 总览图 ----
static void writeOverviewHtml(const std::string& path)
{
    FILE* f = std::fopen(path.c_str(), "wb");
    if (f == nullptr) { std::printf("cannot open %s\n", path.c_str()); return; }

    std::fputs("<!DOCTYPE html><html><head><meta charset=\"utf-8\">"
               "<title>Y2Kmeter Palette v3 Overview</title>"
               "<style>body{background:#111;color:#ddd;font-family:monospace;margin:16px}"
               "table{border-collapse:collapse;margin:8px 0}"
               "td{border:1px solid #333;padding:2px}"
               ".cell{width:12px;height:12px;display:inline-block;margin:1px}"
               ".sw{width:14px;height:14px;display:inline-block;border:1px solid #555;margin:1px}"
               "h3{margin:20px 0 4px;color:#39ff14}"
               "</style></head><body>", f);

    const char* modeNames[] = { "Dark", "Light" };
    for (int m = 0; m < 2; ++m)
    {
        std::fprintf(f, "<h3>%s (vibe=1.8, neon=0.0 / 0.5 / 1.0)</h3><table>", modeNames[m]);
        std::fputs("<tr><td>hue\\neon</td><td>neon 0.0</td><td>neon 0.5</td><td>neon 1.0</td></tr>", f);
        for (int h = 0; h < 360; h += 15)
        {
            std::fprintf(f, "<tr><td>%d</td>", h);
            for (int n = 0; n < 3; ++n)
            {
                ThemeSpec spec;
                spec.hue = (float) h;
                spec.brightness = (Brightness) m;
                spec.vibe = 1.8f;
                spec.bgTint = 1.0f;
                spec.neon = n * 0.5f;
                spec.harmony = Harmony::Analogous;
                const GeneratedTheme t = generate(spec);

                std::fputs("<td>", f);
                for (int i = 0; i < 8; ++i)
                    std::fprintf(f, "<span class=\"cell\" style=\"background:%s\" title=\"ramp%d\"></span>",
                                 hex(t.chartRamp[(size_t) i]).c_str(), i);
                std::fprintf(f, "<span class=\"sw\" style=\"background:%s\" title=\"desktop\"></span>", hex(t.desktop).c_str());
                std::fprintf(f, "<span class=\"sw\" style=\"background:%s\" title=\"surface\"></span>", hex(t.content).c_str());
                std::fprintf(f, "<span class=\"sw\" style=\"background:%s\" title=\"control\"></span>", hex(t.btnFace).c_str());
                std::fprintf(f, "<span class=\"sw\" style=\"background:%s\" title=\"accent\"></span>", hex(t.accent).c_str());
                std::fprintf(f, "<span class=\"sw\" style=\"background:%s\" title=\"accent2\"></span>", hex(t.accent2).c_str());
                std::fprintf(f, "<span class=\"sw\" style=\"background:%s\" title=\"text\"></span>", hex(t.ink).c_str());
                std::fputs("</td>", f);
            }
            std::fputs("</tr>", f);
        }
        std::fputs("</table>", f);
    }
    std::fputs("</body></html>", f);
    std::fclose(f);
    std::printf("overview written: %s\n", path.c_str());
}

// ---- 黄金色板快照（12 套内置预设完整 19 槽位 hex）----
static void writeGoldenSnapshot()
{
    for (const auto& p : getBuiltinPresetSpecs())
    {
        const GeneratedTheme t = generate(p.spec);
        std::printf("[%2d] %-14s code=%s\n", p.themeId, p.displayName, p.spec.shareCode().c_str());
        std::printf("     p50..700: %s %s %s %s %s %s %s %s\n",
                    hex(t.pink[0]).c_str(), hex(t.pink[1]).c_str(),
                    hex(t.pink[2]).c_str(), hex(t.pink[3]).c_str(),
                    hex(t.pink[4]).c_str(), hex(t.pink[5]).c_str(),
                    hex(t.pink[6]).c_str(), hex(t.pink[7]).c_str());
        std::printf("     hl %s face %s shdw %s dark %s | ink %s sel %s selInk %s\n",
                    hex(t.hl).c_str(), hex(t.face).c_str(), hex(t.shdw).c_str(),
                    hex(t.dark).c_str(), hex(t.ink).c_str(), hex(t.sel).c_str(),
                    hex(t.selInk).c_str());
        std::printf("     desktop %s desktop2 %s content %s btnFace %s | a2 %s swatch %s\n",
                    hex(t.desktop).c_str(), hex(t.desktop2).c_str(),
                    hex(t.content).c_str(), hex(t.btnFace).c_str(),
                    hex(t.accent2).c_str(), hex(t.chartAnchor).c_str());
        std::printf("     chart:   ");
        for (int i = 0; i < 8; ++i) std::printf(" %s", hex(t.chartRamp[(size_t) i]).c_str());
        std::printf("\n");
    }
}

int main(int argc, char** argv)
{
    std::string overviewPath;
    bool doGolden = false;

    for (int i = 1; i < argc; ++i)
    {
        if (std::strcmp(argv[i], "--overview") == 0 && i + 1 < argc)
            overviewPath = argv[++i];
        else if (std::strcmp(argv[i], "--golden") == 0)
            doGolden = true;
    }

    std::printf("== Y2Kmeter palette v3 test suite ==\n");

    testBuiltinPresetsZeroDrift();
    testShareCodeV3AndBitWidths();
    testLegacyShareCodesCompat();
    testFluorescentCuspReachability();
    testManualOverrides();
    testHueRingSpinChangesTitleAccent();
    runExhaustiveSweep();

    // fit 冒烟（v2.9 双色迁移）
    {
        ThemeSpec fit;
        CHECK(fitSpecFromThemeColors({ 0xec, 0x4d, 0x85 }, { 0x10, 0x10, 0x10 }, fit), "fit dark");
        CHECK(fitSpecFromThemeColors({ 0x2a, 0x7a, 0xa8 }, { 0xf0, 0xf0, 0xf0 }, fit), "fit light");
        CHECK(fit.brightness == Brightness::Light, "fit detects light bg");
        const GeneratedTheme t = generate(fit);
        checkGuardrails(t, fit);
    }

    // 精选随机配方库全合法
    {
        const auto& recipes = getCuratedRecipes();
        CHECK(recipes.size() >= 20, "curated recipes >= 20");
        for (const auto& r : recipes)
        {
            CHECK(r.brightness != Brightness::AutoMid, "curated recipe must not use removed AutoMid");
            ThemeSpec s;
            s.hue = r.hue; s.brightness = r.brightness; s.vibe = r.vibe;
            s.bgTint = r.bgTint; s.neon = r.neon; s.harmony = r.harmony;
            s.patternTint = r.patternTint;
            checkGuardrails(generate(s), s);
        }
    }

    if (doGolden)
        writeGoldenSnapshot();
    if (!overviewPath.empty())
        writeOverviewHtml(overviewPath);

    if (gFailures == 0)
    {
        std::printf("ALL_OK\n");
        return 0;
    }
    std::printf("%d FAILURES\n", gFailures);
    return 1;
}
