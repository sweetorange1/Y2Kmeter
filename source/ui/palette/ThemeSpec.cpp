// ==========================================================
// ThemeSpec.cpp —— 序列化实现（纯 C++，不依赖 JUCE）
// ==========================================================
#include "source/ui/palette/ThemeSpec.h"
#include <vector>
#include <cstring>

namespace y2kpal
{
    namespace
    {
        // ---- 位流读写 ----
        class BitWriter
        {
        public:
            explicit BitWriter(size_t bytes) : data_(bytes, 0) {}

            void put(uint32_t value, int bits)
            {
                for (int i = 0; i < bits; ++i)
                {
                    if ((value >> i) & 1u)
                        data_[bitPos_ >> 3] |= (uint8_t) (1u << (bitPos_ & 7));
                    ++bitPos_;
                }
            }

            std::string finish() const { return std::string(data_.begin(), data_.end()); }

        private:
            std::vector<uint8_t> data_;
            size_t bitPos_ = 0;
        };

        class BitReader
        {
        public:
            explicit BitReader(const std::string& bin) : data_(bin.begin(), bin.end()) {}

            uint32_t get(int bits)
            {
                uint32_t v = 0;
                for (int i = 0; i < bits; ++i)
                {
                    const size_t byte = bitPos_ >> 3;
                    if (byte >= data_.size())
                        break;
                    if ((data_[byte] >> (bitPos_ & 7)) & 1u)
                        v |= (1u << i);
                    ++bitPos_;
                }
                return v;
            }

        private:
            std::vector<uint8_t> data_;
            size_t bitPos_ = 0;
        };

        // ---- Base64url（无 padding）----
        const char kBase64Table[] =
            "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";

        std::string base64Encode(const std::string& bin)
        {
            std::string out;
            out.reserve((bin.size() + 2) / 3 * 4);
            for (size_t i = 0; i < bin.size(); i += 3)
            {
                const uint32_t a = (uint8_t) bin[i];
                const uint32_t b = (i + 1 < bin.size()) ? (uint8_t) bin[i + 1] : 0;
                const uint32_t c = (i + 2 < bin.size()) ? (uint8_t) bin[i + 2] : 0;
                const uint32_t v = (a << 16) | (b << 8) | c;
                out += kBase64Table[(v >> 18) & 63];
                out += kBase64Table[(v >> 12) & 63];
                if (i + 1 < bin.size()) out += kBase64Table[(v >> 6) & 63];
                if (i + 2 < bin.size()) out += kBase64Table[v & 63];
            }
            return out;
        }

        int base64Value(char ch)
        {
            if (ch >= 'A' && ch <= 'Z') return ch - 'A';
            if (ch >= 'a' && ch <= 'z') return ch - 'a' + 26;
            if (ch >= '0' && ch <= '9') return ch - '0' + 52;
            if (ch == '-') return 62;
            if (ch == '_') return 63;
            return -1;
        }

        bool base64Decode(const std::string& text, std::string& out)
        {
            out.clear();
            uint32_t acc = 0;
            int      nbits = 0;
            for (char ch : text)
            {
                const int v = base64Value(ch);
                if (v < 0)
                    return false;
                acc = (acc << 6) | (uint32_t) v;
                nbits += 6;
                if (nbits >= 8)
                {
                    nbits -= 8;
                    out += (char) ((acc >> nbits) & 0xff);
                }
            }
            return true;
        }

        // ============================================================
        // 二进制布局版本：
        //   v1/v2（28 字节定长，历史兼容）：
        //     12 hue | 2 brightness | 3 harmony | 3 pattern | 3 icon | 5 locks
        //     | 8 vibe | 8 tint | 7 x (1 set + 24 rgb) | 5 保留
        //     （v1: vibe/tint ∈ [0,1]；v2: vibe/tint ∈ [0,2]）
        //
        //   v3（30 字节定长 = 240 bits，Y2KT3-）：
        //     12 hue (0..3599, 0.1° 精确)
        //     | 2 brightness (0..2)
        //     | 3 harmony (0..4)
        //     | 4 pattern (0..15，完整容纳 10 种纹理)
        //     | 4 titleIcon (0..15，完整容纳 12 种图标)
        //     | 2 patternTint (0..3)
        //     | 6 locks (hue/brightness/vibe/harmony/bgTint/neon)
        //     | 10 vibe (0..1000 = vibe*500，0.002 精确)
        //     | 10 bgTint (0..1000 = bgTint*500，0.002 精确)
        //     | 10 neon (0..1000 = neon*1000，0.001 精确)
        //     | 7 x (1 set + 24 rgb) = 175 bits
        //     | 2 保留位
        //     总计 238 + 2 = 240 bits = 30 bytes → Base64url 40 字符，含前缀 46 字符。
        // ============================================================
        constexpr size_t kBinarySizeV2 = 28;
        constexpr size_t kBinarySizeV3 = 30;

        bool fromBinaryV2Impl(const std::string& bin, ThemeSpec& out, float vibeScale)
        {
            if (bin.size() < kBinarySizeV2)
                return false;

            BitReader r(bin);
            out = ThemeSpec{};

            out.hue        = (float) r.get(12) * (360.0f / 3599.0f);
            out.brightness = (Brightness) std::min<uint32_t>(r.get(2), 2);
            out.harmony    = (Harmony)    std::min<uint32_t>(r.get(3), 4);
            // 旧 3-bit pattern 容忍 0..7（不截断 Zigzag=7），超过范围钳制到 kPatternCount-1
            out.pattern    = (Pattern)    std::min<uint32_t>(r.get(3), (uint32_t) (kPatternCount - 1));
            out.titleIcon  = (uint8_t)    std::min<uint32_t>(r.get(3), (uint32_t) (kTitleIconCount - 1));

            out.lockHue        = r.get(1) != 0;
            out.lockBrightness = r.get(1) != 0;
            out.lockVibe       = r.get(1) != 0;
            out.lockHarmony    = r.get(1) != 0;
            out.lockBgTint     = r.get(1) != 0;
            out.lockNeon       = false;

            const float rawVibe = (float) r.get(8) / 255.0f * vibeScale;
            const float rawTint = (float) r.get(8) / 255.0f * vibeScale;

            // 旧格式 vibe=0 曾映射为最低彩度 0.06（v2 公式 0.06+0.11*v），
            // 为保证老存档视觉平稳过渡，保留数值区间 [0,2] 并设 neon=0、patternTint=Subtle。
            out.vibe        = clamp02(rawVibe);
            out.bgTint      = clamp02(rawTint);
            out.neon        = 0.0f;
            out.patternTint = PatternTint::Subtle;

            for (auto& ov : out.overrides)
            {
                ov.set   = r.get(1) != 0;
                ov.rgb.r = (uint8_t) r.get(8);
                ov.rgb.g = (uint8_t) r.get(8);
                ov.rgb.b = (uint8_t) r.get(8);
            }
            return true;
        }

        bool fromBinaryV3Impl(const std::string& bin, ThemeSpec& out)
        {
            if (bin.size() < kBinarySizeV3)
                return false;

            BitReader r(bin);
            out = ThemeSpec{};

            const uint32_t hue10 = std::min<uint32_t>(r.get(12), 3599u);
            out.hue         = (float) hue10 * 0.1f;
            out.brightness  = (Brightness)  std::min<uint32_t>(r.get(2), 2u);
            out.harmony     = (Harmony)     std::min<uint32_t>(r.get(3), 4u);
            out.pattern     = (Pattern)     std::min<uint32_t>(r.get(4), (uint32_t) (kPatternCount - 1));
            out.titleIcon   = (uint8_t)     std::min<uint32_t>(r.get(4), (uint32_t) (kTitleIconCount - 1));
            out.patternTint = (PatternTint) std::min<uint32_t>(r.get(2), (uint32_t) (kPatternTintCount - 1));

            out.lockHue        = r.get(1) != 0;
            out.lockBrightness = r.get(1) != 0;
            out.lockVibe       = r.get(1) != 0;
            out.lockHarmony    = r.get(1) != 0;
            out.lockBgTint     = r.get(1) != 0;
            out.lockNeon       = r.get(1) != 0;

            const uint32_t vibeQ = std::min<uint32_t>(r.get(10), 1000u);
            const uint32_t tintQ = std::min<uint32_t>(r.get(10), 1000u);
            const uint32_t neonQ = std::min<uint32_t>(r.get(10), 1000u);
            out.vibe   = (float) vibeQ * 0.002f;
            out.bgTint = (float) tintQ * 0.002f;
            out.neon   = (float) neonQ * 0.001f;

            for (auto& ov : out.overrides)
            {
                ov.set   = r.get(1) != 0;
                ov.rgb.r = (uint8_t) r.get(8);
                ov.rgb.g = (uint8_t) r.get(8);
                ov.rgb.b = (uint8_t) r.get(8);
            }
            return true;
        }
    }

    ThemeSpec ThemeSpec::quantized() const
    {
        ThemeSpec out;
        if (!fromBinaryV3Impl(toBinary(), out))
            return *this;
        return out;
    }

    bool ThemeSpec::canonicalEquals(const ThemeSpec& other) const
    {
        const ThemeSpec a = quantized();
        const ThemeSpec b = other.quantized();

        // 忽略随机锁状态：两个视觉完全一致的主题视为同一主题
        if (std::fabs(a.hue - b.hue) > 0.05f) return false;
        if (a.brightness != b.brightness)     return false;
        if (std::fabs(a.vibe - b.vibe) > 0.0015f)     return false;
        if (std::fabs(a.bgTint - b.bgTint) > 0.0015f) return false;
        if (std::fabs(a.neon - b.neon) > 0.0008f)     return false;
        if (a.harmony != b.harmony)           return false;
        if (a.pattern != b.pattern)           return false;
        if (a.patternTint != b.patternTint)   return false;
        if (a.titleIcon != b.titleIcon)       return false;

        for (size_t i = 0; i < (size_t) kRoleCount; ++i)
        {
            if (a.overrides[i].set != b.overrides[i].set)
                return false;
            if (a.overrides[i].set && a.overrides[i].rgb != b.overrides[i].rgb)
                return false;
        }
        return true;
    }

    std::string ThemeSpec::toBinary() const
    {
        BitWriter w(kBinarySizeV3);

        const uint32_t hue10 = ((uint32_t) std::lroundf(wrapHue(hue) * 10.0f)) % 3600u;
        const uint32_t pat   = std::min<uint32_t>((uint32_t) pattern, (uint32_t) (kPatternCount - 1));
        const uint32_t icon  = std::min<uint32_t>((uint32_t) titleIcon, (uint32_t) (kTitleIconCount - 1));
        const uint32_t ptint = std::min<uint32_t>((uint32_t) patternTint, (uint32_t) (kPatternTintCount - 1));

        w.put(hue10, 12);
        w.put(std::min<uint32_t>((uint32_t) brightness, 2u), 2);
        w.put(std::min<uint32_t>((uint32_t) harmony, 4u), 3);
        w.put(pat, 4);
        w.put(icon, 4);
        w.put(ptint, 2);

        w.put(lockHue        ? 1u : 0u, 1);
        w.put(lockBrightness ? 1u : 0u, 1);
        w.put(lockVibe       ? 1u : 0u, 1);
        w.put(lockHarmony    ? 1u : 0u, 1);
        w.put(lockBgTint     ? 1u : 0u, 1);
        w.put(lockNeon       ? 1u : 0u, 1);

        const uint32_t vibeQ = std::min<uint32_t>(1000u, (uint32_t) std::lroundf(clamp02(vibe) * 500.0f));
        const uint32_t tintQ = std::min<uint32_t>(1000u, (uint32_t) std::lroundf(clamp02(bgTint) * 500.0f));
        const uint32_t neonQ = std::min<uint32_t>(1000u, (uint32_t) std::lroundf(clamp01(neon) * 1000.0f));
        w.put(vibeQ, 10);
        w.put(tintQ, 10);
        w.put(neonQ, 10);

        for (const auto& ov : overrides)
        {
            w.put(ov.set ? 1u : 0u, 1);
            w.put(ov.set ? (uint32_t) ov.rgb.r : 0u, 8);
            w.put(ov.set ? (uint32_t) ov.rgb.g : 0u, 8);
            w.put(ov.set ? (uint32_t) ov.rgb.b : 0u, 8);
        }
        return w.finish();
    }

    bool ThemeSpec::fromBinary(const std::string& bin, ThemeSpec& out)
    {
        if (bin.size() >= kBinarySizeV3)
            return fromBinaryV3Impl(bin, out);
        if (bin.size() >= kBinarySizeV2)
            return fromBinaryV2Impl(bin, out, 2.0f);
        return false;
    }

    std::string ThemeSpec::shareCode() const
    {
        return "Y2KT3-" + base64Encode(toBinary());
    }

    bool ThemeSpec::fromShareCode(const std::string& code, ThemeSpec& out)
    {
        // 前缀版本：
        //   Y2KT3（v3：30 字节，含 neon / patternTint / 4-bit pattern & icon）
        //   Y2KT2（v2：28 字节，vibe/tint ∈ [0,2]）
        //   Y2KT1（v1：28 字节，vibe/tint ∈ [0,1]）
        //   无前缀裸 base64：按解码字节长度自动识别 v3(30B) / v2(28B)
        std::string body = code;
        // 清理首尾空白
        while (!body.empty() && (body.front() == ' ' || body.front() == '\t' || body.front() == '\r' || body.front() == '\n'))
            body.erase(body.begin());
        while (!body.empty() && (body.back() == ' ' || body.back() == '\t' || body.back() == '\r' || body.back() == '\n'))
            body.pop_back();

        int version = 0; // 0 = auto
        if (body.rfind("Y2KT3-", 0) == 0 || body.rfind("Y2KT3:", 0) == 0)
        {
            body = body.substr(6);
            version = 3;
        }
        else if (body.rfind("Y2KT2-", 0) == 0 || body.rfind("Y2KT2:", 0) == 0)
        {
            body = body.substr(6);
            version = 2;
        }
        else if (body.rfind("Y2KT1-", 0) == 0 || body.rfind("Y2KT1:", 0) == 0)
        {
            body = body.substr(6);
            version = 1;
        }

        std::string bin;
        if (!base64Decode(body, bin))
            return false;

        if (version == 3)
            return fromBinaryV3Impl(bin, out);
        if (version == 2)
            return fromBinaryV2Impl(bin, out, 2.0f);
        if (version == 1)
            return fromBinaryV2Impl(bin, out, 1.0f);

        return fromBinary(bin, out);
    }

    const char* roleName(Role r)
    {
        switch (r)
        {
            case Role::Accent:     return "Accent";
            case Role::Accent2:    return "Accent 2";
            case Role::Background: return "Background";
            case Role::Surface:    return "Surface";
            case Role::Control:    return "Control";
            case Role::Text:       return "Text";
            case Role::OnAccent:   return "On Accent";
            default:               return "?";
        }
    }

    const char* patternTintName(PatternTint t)
    {
        switch (t)
        {
            case PatternTint::Subtle:  return "Subtle";
            case PatternTint::Tinted:  return "Tinted";
            case PatternTint::Neon:    return "Neon";
            case PatternTint::Accent2: return "Dual";
            default:                   return "Subtle";
        }
    }
}
