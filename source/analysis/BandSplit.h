#pragma once

#include <algorithm>
#include <cmath>
#include <vector>

#if defined(_M_X64) || defined(_M_AMD64) || defined(__x86_64__) || defined(__SSE2__) || (defined(_M_IX86_FP) && _M_IX86_FP >= 2)
    #include <emmintrin.h>
    #define Y2K_BANDSPLIT_SSE2 1
#elif defined(_M_ARM64) || defined(__aarch64__)
    #include <arm_neon.h>
    #define Y2K_BANDSPLIT_NEON 1
#endif

// ==========================================================
// BandSplit —— 时域三频段分离（低 / 中 / 高）
//
//   用途：示波器 X-Y / 李萨如、立体声场的"频段染色"。
//   做法参考 MiniMeters Stereometer 的 Multiband 模式：把 L / R 各自滤成
//   三路独立信号，三路各自画一层纯色点云叠在一起（颜色不混）。
//
//   实现（纯 C++，不依赖 JUCE，可单测）：
//     · 两个 Linkwitz-Riley 4 阶分频点（每点 2 级同参 Butterworth 级联）：
//         低 = LP(f1)
//         中 = HP(f1) → LP(f2)
//         高 = HP(f2)
//       三路互斥，相位在分频点处对齐（LR 特性）。
//     · 默认 200 Hz / 2000 Hz（与 MiniMeters 一致；面板上可调）。
//
//   线程 / 状态：窗口式无状态调用（每帧对整窗样本从零状态跑一遍），
//   窗口最早的约 100 个样本带滤波器起振瞬态，肉眼不可辨。
//   成本：4 通道打包 SIMD（[L_lp, R_lp, L_hp, R_hp]），每样本仅 4 次向量 biquad。
// ==========================================================
namespace y2k::bands
{
    class BandSplitter
    {
    public:
        static constexpr float kDefaultLowCross  = 200.0f;
        static constexpr float kDefaultHighCross = 2000.0f;

        BandSplitter() noexcept { design(); }

        void prepare (double sampleRate,
                      float lowCrossHz  = kDefaultLowCross,
                      float highCrossHz = kDefaultHighCross) noexcept
        {
            fs = (std::isfinite (sampleRate) && sampleRate > 100.0) ? sampleRate : 48000.0;
            setCrossover (lowCrossHz, highCrossHz);
        }

        void setCrossover (float lowCrossHz, float highCrossHz) noexcept
        {
            const float inLo = std::isfinite (lowCrossHz)  ? lowCrossHz  : kDefaultLowCross;
            const float inHi = std::isfinite (highCrossHz) ? highCrossHz : kDefaultHighCross;
            const float lo = std::clamp (inLo, 40.0f, 2000.0f);
            const float hi = std::clamp (inHi, lo * 2.0f, 16000.0f);
            f1 = lo;
            f2 = hi;
            design();
        }

        float getLowCross()  const noexcept { return f1; }
        float getHighCross() const noexcept { return f2; }

        // L / R：n 个样本（时间从旧到新）。
        // 输出三路互斥的立体声信号，长度均为 n；调用方负责分配（可复用缓冲）。
        void split (const float* L, const float* R, int n,
                    float* lowL,  float* lowR,
                    float* midL,  float* midR,
                    float* highL, float* highR) const noexcept
        {
            if (n <= 0 || L == nullptr || R == nullptr
                || lowL == nullptr || lowR == nullptr
                || midL == nullptr || midR == nullptr
                || highL == nullptr || highR == nullptr)
                return;

#if defined(Y2K_BANDSPLIT_SSE2)
            struct ScopedFtzGuard
            {
                unsigned int prev;
                ScopedFtzGuard() noexcept : prev (_mm_getcsr()) { _mm_setcsr (prev | 0x8040u); }
                ~ScopedFtzGuard() noexcept { _mm_setcsr (prev); }
            } ftzGuard;

            const __m128 s1B0 = _mm_loadu_ps (s1_b0);
            const __m128 s1B1 = _mm_loadu_ps (s1_b1);
            const __m128 s1B2 = _mm_loadu_ps (s1_b2);
            const __m128 s1A1 = _mm_loadu_ps (s1_a1);
            const __m128 s1A2 = _mm_loadu_ps (s1_a2);

            const __m128 s2B0 = _mm_loadu_ps (s2_b0);
            const __m128 s2B1 = _mm_loadu_ps (s2_b1);
            const __m128 s2B2 = _mm_loadu_ps (s2_b2);
            const __m128 s2A1 = _mm_loadu_ps (s2_a1);
            const __m128 s2A2 = _mm_loadu_ps (s2_a2);

            __m128 z1_1a = _mm_setzero_ps(), z2_1a = _mm_setzero_ps();
            __m128 z1_1b = _mm_setzero_ps(), z2_1b = _mm_setzero_ps();
            __m128 z1_2a = _mm_setzero_ps(), z2_2a = _mm_setzero_ps();
            __m128 z1_2b = _mm_setzero_ps(), z2_2b = _mm_setzero_ps();

            alignas(16) float out1[4];
            alignas(16) float out2[4];

            for (int i = 0; i < n; ++i)
            {
                const float rawL = L[i];
                const float rawR = R[i];
                const float l = std::isfinite (rawL) ? std::clamp (rawL, -1.0e12f, 1.0e12f) : 0.0f;
                const float r = std::isfinite (rawR) ? std::clamp (rawR, -1.0e12f, 1.0e12f) : 0.0f;

                // Stage 1: [L_lp1, R_lp1, L_hp1, R_hp1]
                const __m128 x1  = _mm_setr_ps (l, r, l, r);
                const __m128 y1a = _mm_add_ps (_mm_mul_ps (s1B0, x1), z1_1a);
                z1_1a = _mm_add_ps (_mm_sub_ps (_mm_mul_ps (s1B1, x1), _mm_mul_ps (s1A1, y1a)), z2_1a);
                z2_1a = _mm_sub_ps (_mm_mul_ps (s1B2, x1), _mm_mul_ps (s1A2, y1a));

                const __m128 y1b = _mm_add_ps (_mm_mul_ps (s1B0, y1a), z1_1b);
                z1_1b = _mm_add_ps (_mm_sub_ps (_mm_mul_ps (s1B1, y1a), _mm_mul_ps (s1A1, y1b)), z2_1b);
                z2_1b = _mm_sub_ps (_mm_mul_ps (s1B2, y1a), _mm_mul_ps (s1A2, y1b));

                _mm_storeu_ps (out1, y1b);
                lowL[(size_t) i] = out1[0];
                lowR[(size_t) i] = out1[1];

                // Stage 2: [L_lp2, R_lp2, L_hp2, R_hp2] driven by [restL, restR, restL, restR]
                const __m128 x2  = _mm_shuffle_ps (y1b, y1b, _MM_SHUFFLE (3, 2, 3, 2));
                const __m128 y2a = _mm_add_ps (_mm_mul_ps (s2B0, x2), z1_2a);
                z1_2a = _mm_add_ps (_mm_sub_ps (_mm_mul_ps (s2B1, x2), _mm_mul_ps (s2A1, y2a)), z2_2a);
                z2_2a = _mm_sub_ps (_mm_mul_ps (s2B2, x2), _mm_mul_ps (s2A2, y2a));

                const __m128 y2b = _mm_add_ps (_mm_mul_ps (s2B0, y2a), z1_2b);
                z1_2b = _mm_add_ps (_mm_sub_ps (_mm_mul_ps (s2B1, y2a), _mm_mul_ps (s2A1, y2b)), z2_2b);
                z2_2b = _mm_sub_ps (_mm_mul_ps (s2B2, y2a), _mm_mul_ps (s2A2, y2b));

                _mm_storeu_ps (out2, y2b);
                midL [(size_t) i] = out2[0];
                midR [(size_t) i] = out2[1];
                highL[(size_t) i] = out2[2];
                highR[(size_t) i] = out2[3];
            }
#elif defined(Y2K_BANDSPLIT_NEON)
            const float32x4_t s1B0 = vld1q_f32 (s1_b0);
            const float32x4_t s1B1 = vld1q_f32 (s1_b1);
            const float32x4_t s1B2 = vld1q_f32 (s1_b2);
            const float32x4_t s1A1 = vld1q_f32 (s1_a1);
            const float32x4_t s1A2 = vld1q_f32 (s1_a2);

            const float32x4_t s2B0 = vld1q_f32 (s2_b0);
            const float32x4_t s2B1 = vld1q_f32 (s2_b1);
            const float32x4_t s2B2 = vld1q_f32 (s2_b2);
            const float32x4_t s2A1 = vld1q_f32 (s2_a1);
            const float32x4_t s2A2 = vld1q_f32 (s2_a2);

            float32x4_t z1_1a = vdupq_n_f32 (0.0f), z2_1a = vdupq_n_f32 (0.0f);
            float32x4_t z1_1b = vdupq_n_f32 (0.0f), z2_1b = vdupq_n_f32 (0.0f);
            float32x4_t z1_2a = vdupq_n_f32 (0.0f), z2_2a = vdupq_n_f32 (0.0f);
            float32x4_t z1_2b = vdupq_n_f32 (0.0f), z2_2b = vdupq_n_f32 (0.0f);

            alignas(16) float in1[4];
            alignas(16) float out1[4];
            alignas(16) float out2[4];

            for (int i = 0; i < n; ++i)
            {
                const float rawL = L[i];
                const float rawR = R[i];
                const float l = std::isfinite (rawL) ? std::clamp (rawL, -1.0e12f, 1.0e12f) : 0.0f;
                const float r = std::isfinite (rawR) ? std::clamp (rawR, -1.0e12f, 1.0e12f) : 0.0f;

                in1[0] = l; in1[1] = r; in1[2] = l; in1[3] = r;
                const float32x4_t x1  = vld1q_f32 (in1);
                const float32x4_t y1a = vaddq_f32 (vmulq_f32 (s1B0, x1), z1_1a);
                z1_1a = vaddq_f32 (vsubq_f32 (vmulq_f32 (s1B1, x1), vmulq_f32 (s1A1, y1a)), z2_1a);
                z2_1a = vsubq_f32 (vmulq_f32 (s1B2, x1), vmulq_f32 (s1A2, y1a));

                const float32x4_t y1b = vaddq_f32 (vmulq_f32 (s1B0, y1a), z1_1b);
                z1_1b = vaddq_f32 (vsubq_f32 (vmulq_f32 (s1B1, y1a), vmulq_f32 (s1A1, y1b)), z2_1b);
                z2_1b = vsubq_f32 (vmulq_f32 (s1B2, y1a), vmulq_f32 (s1A2, y1b));

                vst1q_f32 (out1, y1b);
                lowL[(size_t) i] = out1[0];
                lowR[(size_t) i] = out1[1];

                const float32x2_t restPair = vget_high_f32 (y1b);
                const float32x4_t x2 = vcombine_f32 (restPair, restPair);
                const float32x4_t y2a = vaddq_f32 (vmulq_f32 (s2B0, x2), z1_2a);
                z1_2a = vaddq_f32 (vsubq_f32 (vmulq_f32 (s2B1, x2), vmulq_f32 (s2A1, y2a)), z2_2a);
                z2_2a = vsubq_f32 (vmulq_f32 (s2B2, x2), vmulq_f32 (s2A2, y2a));

                const float32x4_t y2b = vaddq_f32 (vmulq_f32 (s2B0, y2a), z1_2b);
                z1_2b = vaddq_f32 (vsubq_f32 (vmulq_f32 (s2B1, y2a), vmulq_f32 (s2A1, y2b)), z2_2b);
                z2_2b = vsubq_f32 (vmulq_f32 (s2B2, y2a), vmulq_f32 (s2A2, y2b));

                vst1q_f32 (out2, y2b);
                midL [(size_t) i] = out2[0];
                midR [(size_t) i] = out2[1];
                highL[(size_t) i] = out2[2];
                highR[(size_t) i] = out2[3];
            }
#else
            Chain cl = proto, cr = proto;   // 每帧从零状态开始
            cl.reset();
            cr.reset();

            for (int i = 0; i < n; ++i)
            {
                const float l = std::isfinite (L[i]) ? std::clamp (L[i], -1.0e12f, 1.0e12f) : 0.0f;
                const float r = std::isfinite (R[i]) ? std::clamp (R[i], -1.0e12f, 1.0e12f) : 0.0f;

                float lo, mi, hi;
                cl.process (l, lo, mi, hi);
                lowL[(size_t) i] = lo; midL[(size_t) i] = mi; highL[(size_t) i] = hi;

                cr.process (r, lo, mi, hi);
                lowR[(size_t) i] = lo; midR[(size_t) i] = mi; highR[(size_t) i] = hi;
            }
#endif
        }

    private:
        struct Biquad
        {
            float b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0, z1 = 0, z2 = 0;
            float process (float x) noexcept
            {
                const float y = b0 * x + z1;
                z1 = b1 * x - a1 * y + z2;
                z2 = b2 * x - a2 * y;
                return y;
            }
            void reset() noexcept { z1 = z2 = 0.0f; }
        };

        struct Chain
        {
            Biquad lp1a, lp1b;       // 低通 f1 ×2
            Biquad hp1a, hp1b;       // 高通 f1 ×2
            Biquad lp2a, lp2b;       // 低通 f2 ×2（作用在 hp1 之后 → 中频）
            Biquad hp2a, hp2b;       // 高通 f2 ×2（作用在 hp1 之后 → 高频）

            void reset() noexcept
            {
                lp1a.reset(); lp1b.reset(); hp1a.reset(); hp1b.reset();
                lp2a.reset(); lp2b.reset(); hp2a.reset(); hp2b.reset();
            }

            void process (float x, float& low, float& mid, float& high) noexcept
            {
                low = lp1b.process (lp1a.process (x));
                const float rest = hp1b.process (hp1a.process (x));
                mid  = lp2b.process (lp2a.process (rest));
                high = hp2b.process (hp2a.process (rest));
            }
        };

        static void designOne (Biquad& bq, double fs, float freq, bool highPass) noexcept
        {
            constexpr double kPi = 3.14159265358979323846;
            const double safeFs = (std::isfinite (fs) && fs > 100.0) ? fs : 48000.0;
            const double maxF = std::max (20.0, safeFs * 0.45);
            const double f0 = std::clamp ((double) freq, 10.0, maxF);
            const double w0 = 2.0 * kPi * f0 / safeFs;
            const double cw = std::cos (w0), sw = std::sin (w0);
            const double alpha = sw / (2.0 * 0.70710678118654752);
            const double a0 = 1.0 + alpha;
            const double b0 = highPass ? (1.0 + cw) * 0.5 : (1.0 - cw) * 0.5;
            const double b1 = highPass ? -(1.0 + cw)      : (1.0 - cw);
            bq.b0 = (float) (b0 / a0);
            bq.b1 = (float) (b1 / a0);
            bq.b2 = (float) (b0 / a0);
            bq.a1 = (float) ((-2.0 * cw) / a0);
            bq.a2 = (float) ((1.0 - alpha) / a0);
        }

        void design() noexcept
        {
            const float nyqSafeHi = (float) std::max (40.0, fs * 0.45);
            const float effF2 = std::min (f2, nyqSafeHi);
            const float effF1 = (effF2 < f2) ? std::min (f1, std::max (20.0f, effF2 * 0.75f)) : f1;

            designOne (proto.lp1a, fs, effF1, false); designOne (proto.lp1b, fs, effF1, false);
            designOne (proto.hp1a, fs, effF1, true);  designOne (proto.hp1b, fs, effF1, true);
            designOne (proto.lp2a, fs, effF2, false); designOne (proto.lp2b, fs, effF2, false);
            designOne (proto.hp2a, fs, effF2, true);  designOne (proto.hp2b, fs, effF2, true);
            proto.reset();

            s1_b0[0] = proto.lp1a.b0; s1_b0[1] = proto.lp1a.b0; s1_b0[2] = proto.hp1a.b0; s1_b0[3] = proto.hp1a.b0;
            s1_b1[0] = proto.lp1a.b1; s1_b1[1] = proto.lp1a.b1; s1_b1[2] = proto.hp1a.b1; s1_b1[3] = proto.hp1a.b1;
            s1_b2[0] = proto.lp1a.b2; s1_b2[1] = proto.lp1a.b2; s1_b2[2] = proto.hp1a.b2; s1_b2[3] = proto.hp1a.b2;
            s1_a1[0] = proto.lp1a.a1; s1_a1[1] = proto.lp1a.a1; s1_a1[2] = proto.hp1a.a1; s1_a1[3] = proto.hp1a.a1;
            s1_a2[0] = proto.lp1a.a2; s1_a2[1] = proto.lp1a.a2; s1_a2[2] = proto.hp1a.a2; s1_a2[3] = proto.hp1a.a2;

            s2_b0[0] = proto.lp2a.b0; s2_b0[1] = proto.lp2a.b0; s2_b0[2] = proto.hp2a.b0; s2_b0[3] = proto.hp2a.b0;
            s2_b1[0] = proto.lp2a.b1; s2_b1[1] = proto.lp2a.b1; s2_b1[2] = proto.hp2a.b1; s2_b1[3] = proto.hp2a.b1;
            s2_b2[0] = proto.lp2a.b2; s2_b2[1] = proto.lp2a.b2; s2_b2[2] = proto.hp2a.b2; s2_b2[3] = proto.hp2a.b2;
            s2_a1[0] = proto.lp2a.a1; s2_a1[1] = proto.lp2a.a1; s2_a1[2] = proto.hp2a.a1; s2_a1[3] = proto.hp2a.a1;
            s2_a2[0] = proto.lp2a.a2; s2_a2[1] = proto.lp2a.a2; s2_a2[2] = proto.hp2a.a2; s2_a2[3] = proto.hp2a.a2;
        }

        double fs = 48000.0;
        float f1 = kDefaultLowCross, f2 = kDefaultHighCross;
        Chain proto;   // 系数原型；split() 拷贝一份并清零状态
        alignas(16) float s1_b0[4] { 1, 1, 1, 1 }, s1_b1[4] {}, s1_b2[4] {}, s1_a1[4] {}, s1_a2[4] {};
        alignas(16) float s2_b0[4] { 1, 1, 1, 1 }, s2_b1[4] {}, s2_b2[4] {}, s2_a1[4] {}, s2_a2[4] {};
    };

    // 三路默认配色（MiniMeters Stereometer 经典默认值，用户可在模块设置里自定义每段颜色）：
    //   低 #E60045（红）/ 中 #665AFF（蓝紫）/ 高 #00FFFF（青）
    struct Rgb { float r, g, b; };
    inline constexpr Rgb kLowRgb  { 0.902f, 0.000f, 0.271f };   // 230,  0, 69
    inline constexpr Rgb kMidRgb  { 0.400f, 0.353f, 1.000f };   // 102, 90,255
    inline constexpr Rgb kHighRgb { 0.000f, 1.000f, 1.000f };   //   0,255,255
    inline constexpr unsigned int kDefaultLowRgb24  = 0xE60045u;
    inline constexpr unsigned int kDefaultMidRgb24  = 0x665AFFu;
    inline constexpr unsigned int kDefaultHighRgb24 = 0x00FFFFu;
}
