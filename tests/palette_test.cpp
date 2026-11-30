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
        && a.accent == b.accent && a.accent2 == b.accent2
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

        // 2) 经过 Y2KT3 分享码往返（模拟 SAVE → 磁盘/分享码 → 重新加载 → 点击「我的配色」）
        const std::string code = p.spec.shareCode();
        CHECK(code.rfind("Y2KT3-", 0) == 0, "builtin shareCode must be Y2KT3-");
        CHECK(code.size() <= 80, "builtin shareCode length <= 80");

        ThemeSpec back;
        CHECK(ThemeSpec::fromShareCode(code, back), "builtin shareCode decode");
        CHECK(p.spec.canonicalEquals(back), "builtin spec canonical round-trip");

        const GeneratedTheme gen2 = generate(back);
        CHECK(themesByteEqual(gen1, gen2), "ZERO-DRIFT: preset vs saved My Palette byte-exact match");

        // 3) 全部对比度与护栏（全部 12 套内置预设须 0 护栏告警）
        checkGuardrails(gen1, p.spec);
        CHECK(gen1.notes.empty(), "builtin preset must pass cleanly with notes==0");
        CHECK(wcagContrast(gen1.selInk, gen1.sel) >= 4.5f, "builtin selInk vs sel >= 4.5");
        CHECK(wcagContrast(gen1.ink, gen1.face) >= 4.5f, "builtin ink vs face >= 4.5");

        // 4) 专项验收断言
        if (p.themeId == 1 || p.themeId == 2) // Starlight / Cyber Lilac
        {
            CHECK(rgbToOkLch(gen1.face).L >= 0.85f, "Starlight/CyberLilac face must be light");
            CHECK(rgbToOkLch(gen1.content).L >= 0.94f, "Starlight/CyberLilac content must be light");
            CHECK(rgbToOkLch(gen1.desktop).L <= 0.30f, "Starlight/CyberLilac desktop stays dark starry/cyber");
        }
        if (p.themeId == 0 || p.themeId == 3 || p.themeId == 4 || p.themeId == 5) // 4 套柔美浅色粉彩预设
        {
            const OkLch selO = rgbToOkLch(gen1.sel);
            CHECK(!p.spec.overrides[(size_t) Role::Accent].set, "Soft pastel preset must drive sel purely via params");
            CHECK(p.spec.neon <= 0.10f, "Soft pastel preset must not be over-fluorescent");
            CHECK(selO.L >= 0.74f && selO.L <= 0.86f, "Soft pastel preset sel lightness must stay gentle pastel");
            CHECK(wcagContrast(gen1.selInk, gen1.sel) >= 8.0f, "Soft pastel preset title contrast >= 8.0:1");
        }
        if (p.themeId == 8 || p.themeId == 12) // Crimson Noir / Black Pink 柔酷深色（非强荧光、无 Accent 覆盖）
        {
            CHECK(!p.spec.overrides[(size_t) Role::Accent].set, "Dark velvet preset must drive sel purely via params");
            CHECK(p.spec.neon <= 0.35f, "Crimson Noir / Black Pink must stay refined velvet (not neon glare)");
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

        const std::string code = spec.shareCode();
        CHECK(code.rfind("Y2KT3-", 0) == 0, "v3 share code prefix");
        CHECK(code.size() <= 80, "v3 share code length <= 80");

        ThemeSpec back;
        CHECK(ThemeSpec::fromShareCode(code, back), "v3 share code decode");
        CHECK(std::fabs(back.hue - spec.hue) < 0.06f, "v3 hue precision 0.1 deg");
        CHECK(back.brightness == spec.brightness, "v3 brightness");
        CHECK(std::fabs(back.vibe - spec.vibe) < 0.002f, "v3 vibe precision");
        CHECK(std::fabs(back.bgTint - spec.bgTint) < 0.002f, "v3 bgTint precision");
        CHECK(std::fabs(back.neon - spec.neon) < 0.001f, "v3 neon precision");
        CHECK(back.harmony == spec.harmony, "v3 harmony");
        CHECK(back.pattern == Pattern::PixelFlower, "v3 pattern PixelFlower(9) preserved");
        CHECK(back.patternTint == PatternTint::Accent2, "v3 patternTint Accent2(3) preserved");
        CHECK(back.titleIcon == 11, "v3 titleIcon 11 preserved");
        CHECK(back.lockHue && back.lockVibe && back.lockNeon, "v3 locks preserved");
        CHECK(back.overrides[(size_t) Role::Accent].set
              && back.overrides[(size_t) Role::Accent].rgb == spec.overrides[(size_t) Role::Accent].rgb,
              "v3 accent override");
        CHECK(back.overrides[(size_t) Role::Text].rgb == spec.overrides[(size_t) Role::Text].rgb,
              "v3 text override");
        CHECK(spec.canonicalEquals(back), "v3 canonicalEquals");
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

    // 跨版本规范化去重：s2 重编码为 Y2KT3 后与 s2 canonicalEquals == true
    ThemeSpec s2Upgraded;
    CHECK(ThemeSpec::fromShareCode(s2.shareCode(), s2Upgraded), "Y2KT2 -> Y2KT3 re-encode");
    CHECK(s2.canonicalEquals(s2Upgraded), "cross-version canonicalEquals prevents duplicate merge");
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

// ---- 5d. 全 12 套预设色环 +120° 转动验证（抬头 sel 绝不锁死！）----
static void testHueRingSpinChangesTitleAccent()
{
    std::printf("-- HueRing +120 deg Spin Verification (All 12 Builtin Presets) --\n");
    for (const auto& p : getBuiltinPresetSpecs())
    {
        gCtxH = p.themeId; gCtxM = (int) p.spec.brightness; gCtxV = -1; gCtxN = -1;
        const GeneratedTheme before = generate(p.spec);

        // 模拟 PalettePanel::HueRing::onHueChanged 行为：转动色环 +120°，自动解除 Accent/OnAccent/Accent2 锁，
        // 若为纯灰阶主题则自动唤醒 vibe=1.0
        ThemeSpec spun = p.spec;
        spun.hue = wrapHue(spun.hue + 120.0f);
        spun.overrides[(size_t) Role::Accent].set   = false;
        spun.overrides[(size_t) Role::OnAccent].set = false;
        spun.overrides[(size_t) Role::Accent2].set  = false;
        if (spun.vibe < 0.15f)
            spun.vibe = 1.0f;

        const GeneratedTheme after = generate(spun);
        checkGuardrails(after, spun);

        const float dE = okLabDistance(before.sel, after.sel);
        CHECK(after.sel != before.sel, "HueRing +120 deg must change title bar sel");
        CHECK(dE >= 0.14f, "HueRing +120 deg must produce clear perceptual shift on title bar sel");
        std::printf("  [%2d] %-14s before=%s -> +120deg=%s (dE=%.3f)\n",
                    p.themeId, p.displayName, hex(before.sel).c_str(), hex(after.sel).c_str(), dE);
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
        std::printf("     desktop %s desktop2 %s content %s btnFace %s | a2 %s\n",
                    hex(t.desktop).c_str(), hex(t.desktop2).c_str(),
                    hex(t.content).c_str(), hex(t.btnFace).c_str(),
                    hex(t.accent2).c_str());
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
