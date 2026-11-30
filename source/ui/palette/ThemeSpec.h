// ==========================================================
// ThemeSpec.h —— 主题意图参数 + 手动覆盖（纯 C++，可序列化）
//
//   Single Source of Truth（唯一事实源）：
//     内置预设与调色控制台完全共用同一套 ThemeSpec 结构与生成管线，
//     选中任意官方预设 → 打开控制台 → 保存为「我的配色」逐像素零漂移。
//
//   三层结构的"用户意图层"：
//     色相 / 明暗 / 氛围(Vibe) / 荧光度(Neon) / 背景染色 / 和谐方式 / 随机锁定
//     + 8 个原子语义角色的手动覆盖（自动/手动开关，零隐藏魔法颜色！）
//     + 桌面纹理 / 纹理染色(PatternTint) / 标题图标
//
//   可序列化为：
//     · 二进制 blob（toBinary / fromBinary，v4 = 33 字节定长；兼容旧 30B v3 / 28B v1-v2）
//     · 分享码（shareCode / fromShareCode：`Y2KT4-` + Base64url，50 字符 ≤ 80；
//       完整向下兼容 `Y2KT1-` / `Y2KT2-` / `Y2KT3-` 旧存档分享码）
// ==========================================================
#pragma once

#include "OkLchUtils.h"
#include <cstdint>
#include <string>
#include <array>

namespace y2kpal
{
    // 明暗策略（Dark / Light 为主；AutoMid 仅保留以向下兼容 Y2KT1/Y2KT2 老存档）
    enum class Brightness : uint8_t
    {
        Dark    = 0,   // 暗色
        Light   = 1,   // 亮色
        AutoMid = 2    // 中间调（历史兼容保留）
    };

    // 和谐方式：决定 accent2 相对主色相的偏移
    enum class Harmony : uint8_t
    {
        Mono          = 0,   // 纯单色（0° 偏移）
        Analogous     = 1,   // 邻近 +30°
        Complementary = 2,   // 互补 +180°
        Split         = 3,   // 分裂互补 +150°
        Triad         = 4    // 三合 +120°
    };

    // 桌面纹理（10 种；v3 二进制用 4 bits 存储，支持 0..15）
    enum class Pattern : uint8_t
    {
        Checker     = 0,
        PixelStars  = 1,
        ScanGrid    = 2,
        BigDots     = 3,
        Bubbles     = 4,
        DiagStripes = 5,
        Hearts      = 6,
        Zigzag      = 7,     // 锯齿波纹
        CrossHatch  = 8,     // 交叉斜线网
        PixelFlower = 9      // 像素小花（中心+四花瓣）
    };

    constexpr int kPatternCount = 10;

    // 桌面纹理染色模式（2 bits：0..3）
    enum class PatternTint : uint8_t
    {
        Subtle  = 0,   // 柔和同底纹（低反差）
        Tinted  = 1,   // 强调色暗/柔染（如 Black Pink 暗粉爱心、Crimson 血红斜纹）
        Neon    = 2,   // 高燃荧光主色（如 Jungle 荧光绿萤火虫）
        Accent2 = 3    // 次强调撞色（如 Starlight 亮金星、Cyber Lilac 薄荷青网格）
    };

    constexpr int kPatternTintCount = 4;

    // 标题图标数量（前 8 个 0..7 顺序冻结兼容旧存档，8..11 补全全部内置预设图标）
    constexpr int kTitleIconCount = 12;

    // 语义角色（8 个原子可编辑角色：覆盖软件 100% 核心可见颜色，0..6 顺序严格冻结兼容旧存档）
    enum class Role : uint8_t
    {
        Accent     = 0,   // 主强调色 → 抬头 sel
        Accent2    = 1,   // 次强调色 → 撞色点缀 / 峰值 / 纹理撞色
        Background = 2,   // 桌面背景 → desktop
        Surface    = 3,   // 模块画布 → content
        Control    = 4,   // 控件与面板面 → btnFace / face / hl / shdw / dark
        Text       = 5,   // 正文文字 → ink
        OnAccent   = 6,   // 强调色上的文字 → selInk
        Chart      = 7,   // 仪表主色（Meter Base）→ chartRamp / pink50..700 / 色票核心锚点
        COUNT      = 8
    };

    constexpr int kRoleCount = (int) Role::COUNT;

    struct ThemeSpec
    {
        float       hue         = 330.0f;             // 主色相 [0, 360)（0.1° 精度）
        Brightness  brightness  = Brightness::Dark;
        float       vibe        = 1.0f;               // 彩度/氛围 [0,2]（0 = 纯无彩度黑白灰）
        float       bgTint      = 1.0f;               // 背景染色 [0,2]（0 = 纯无彩度中性底）
        float       neon        = 0.0f;               // 荧光度 [0,1]（0 = 常规，1 = 色域尖点高荧光 + 暗渊放大）
        Harmony     harmony     = Harmony::Analogous;
        Pattern     pattern     = Pattern::Checker;   // 桌面纹理（0..9）
        PatternTint patternTint = PatternTint::Subtle;// 桌面纹理染色（0..3）
        uint8_t     titleIcon   = 0;                  // 标题图标索引（0..11）

        // 随机锁定
        bool lockHue        = false;
        bool lockBrightness = false;
        bool lockVibe       = false;
        bool lockHarmony    = false;
        bool lockBgTint     = false;
        bool lockNeon       = false;

        // 角色手动覆盖（set=true 表示用户手动锁定该角色）
        struct Override
        {
            bool  set = false;
            Rgb8  rgb {};
        };
        std::array<Override, kRoleCount> overrides {};

        // 量化到分享码无损网格（与 toBinary/fromBinary 往返逐位一致）
        ThemeSpec quantized() const;

        // 规范化等价比较（用于 ThemeLibrary 合并去重，跨 Y2KT1/Y2KT2/Y2KT3/Y2KT4 准确识别同一配色）
        bool canonicalEquals(const ThemeSpec& other) const;

        // ---- 二进制序列化（v4 = 33 字节定长；fromBinary 兼容旧 30B v3 / 28B v1-v2）----
        std::string toBinary() const;
        static bool fromBinary(const std::string& bin, ThemeSpec& out);

        // ---- 分享码：`Y2KT4-` + Base64url（向下兼容 Y2KT1- / Y2KT2- / Y2KT3-）----
        std::string shareCode() const;
        static bool fromShareCode(const std::string& code, ThemeSpec& out);
    };

    // 角色显示名（UI 用，纯 ASCII 便于单元测试环境）
    const char* roleName(Role r);
    const char* patternTintName(PatternTint t);
}
