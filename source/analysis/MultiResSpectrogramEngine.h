#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>

#include "source/analysis/FreqScale.h"
#include "source/analysis/music/RealFft.h"

// ==========================================================
// MultiResSpectrogramEngine —— 多分辨率单帧解析重分配谱图引擎
//
// 核心目标：
//   解决单路固定 FFT 语谱图在 Sharper 模式下的根本矛盾：
//     · FFT 拉大（8192/16384）：高频旋律线因窗长过长、大 hop 相位折叠、
//       全局 -30 dB 门限被低频抬高而严重变暗/断续甚至消失；
//     · FFT 拉小（1024/2048）：低频主瓣过宽，贝斯半音与谐波混叠，
//       低频旋律线无法分辨。
//
// 算法要点（纯 C++17，零 JUCE 依赖，UI 线程按新列调用，音频线程零新增 FFT）：
//   1. 5 频段中心对齐多分辨率 STFT（48 kHz 基准，高采样率自动倍率缩放）：
//        · Sub/Bass :   20 –  180 Hz  →  8192 (Balanced) / 16384 (HQ)
//        · Low-Mid  :  180 –  520 Hz  →  4096
//        · Mid      :  520 – 1500 Hz  →  2048
//        · High-Mid : 1500 – 4500 Hz  →  1024
//        · High/Air : 4500 – Nyq      →   512
//      各窗共享同一时间中心（零纵轴斜切），相邻频段仅 2× 步进并在交界处做
//      ±0.25 八度 cos²/sin² 能量守恒平滑过渡，兼顾音高分辨、瞬态锐度与宽带噪声无接缝。
//   2. 单帧解析频率重分配（Auger-Flandrin）+ 4 项 Nuttall C1 连续窗（旁瓣 -93.3 dB）：
//      一次无窗实数 FFT 在频域 7 抽头线性组合同时产出加窗谱 X_h 与导数窗谱 X_dh，
//      直接解析求瞬时频偏 δ_k = -Im(X_dh / X_h)，彻底告别跨帧相位折叠与高旁瓣伪影。
//   3. 按八度局部相对门限（低频底鼓绝不压暗高频旋律）+ 柔和相干权重（保留颤音/滑音）
//      + 亚像素双行线性插值（消除 1px 线条断续与边界堆积）。
// ==========================================================

namespace y2k::spectrogram
{

enum class ResolutionMode : int
{
    multiRes    = 0,  // 自适应多分辨率（8192 / 4096 / 2048 / 1024 / 512 @ 48k，~85 ms 中心延迟）
    multiResHq  = 1,  // 高清多分辨率（16384 / 4096 / 2048 / 1024 / 512 @ 48k，极致低频半音分辨）
    transient1k = 2,  // 单窗 1024（鼓点/打击乐高时间精度，亦兼容旧版 2=FollowFFT 外部传参）
    balanced2k  = 3,  // 单窗 2048（均衡工作室瀑布图）
    harmonic4k  = 4,  // 单窗 4096（人声共振峰与中频泛音细节）
    deep8k      = 5,  // 单窗 8192（长音与密集泛音列）
    followFft   = 2   // 兼容旧枚举别名（当 globalFftSize > 0 且显式调用旧三参接口时可覆盖尺寸）
};

struct PrecomputedRawFft
{
    int          fftSize = 0;
    const float* rawRe   = nullptr; // 长度 fftSize / 2 + 1（已去直流无窗实数 FFT）
    const float* rawIm   = nullptr; // 长度 fftSize / 2 + 1
};

// ==========================================================
// ScrollPacer —— 与显示器 VBlank 严格对齐的语谱图列步进器
//
//   解决旧实现的两大运动缺陷：
//     1. 旧实现忽略 VBlankPacer 给出的 frame.dtSec，改在消息线程调 wall-clock
//        getMillisecondCounterHiRes()，受 Windows 消息队列 ±4~8ms 抖动影响，
//        列步进在 0/1/2 之间乱跳、移动速度忽快忽慢；
//     2. 60 px/s 在 59.94 / 60.x / 120 Hz 屏上因极微小的时钟偏差与 GL_LINEAR
//        亚像素偏移产生 ~2 Hz 拍频明暗闪烁。
//   本步进器通过 9 帧中值滤波锁定稳态刷新周期 steadyDt_，并对常见整数/有理
//   帧率比例（1/1, 1/2, 1/3, 2/3, 2/1 等）在 ±4.5% 内平滑锁相，保证每帧匀速
//   严格对齐刷新率推进。
// ==========================================================
class ScrollPacer
{
public:
    static constexpr std::size_t kWindowSize = 9;

    void reset (bool keepSteadyEstimate = false) noexcept
    {
        accumulator_ = 0.0f;
        if (! keepSteadyEstimate)
        {
            dtWindow_.fill (0.0f);
            dtCount_  = 0;
            dtCursor_ = 0;
            steadyDt_ = 0.0f;
        }
    }

    int step (float frameDtSec, float pixelsPerSecond, int cellPx) noexcept
    {
        if (! std::isfinite (frameDtSec) || frameDtSec <= 0.0f)
            return 0;

        const float dt = std::clamp (frameDtSec, 0.001f, 0.1f);

        // 滚动中值跟踪显示器真实稳态帧周期（免疫偶发掉帧与消息队列抖动）
        if (dt <= 0.05f)
        {
            dtWindow_[dtCursor_] = dt;
            dtCursor_ = (dtCursor_ + 1) % kWindowSize;
            if (dtCount_ < kWindowSize)
                ++dtCount_;

            if (dtCount_ >= 3)
            {
                std::array<float, kWindowSize> sorted {};
                for (std::size_t i = 0; i < dtCount_; ++i)
                    sorted[i] = dtWindow_[i];
                std::sort (sorted.begin(), sorted.begin() + (std::ptrdiff_t) dtCount_);
                steadyDt_ = sorted[dtCount_ / 2];
            }
            else
            {
                steadyDt_ = dt;
            }
        }

        const float baseDt = (steadyDt_ > 0.001f) ? steadyDt_ : dt;

        // 单 VBlank 轻微抖动统一按 1.0 帧计；真实掉帧（>1.55x）按就近整数帧补齐时间
        float effectiveFrames = 1.0f;
        if (dt > baseDt * 1.55f)
            effectiveFrames = std::clamp (std::round (dt / baseDt), 2.0f, 8.0f);
        else if (dt < baseDt * 0.55f)
            effectiveFrames = dt / baseDt;

        const float colsPerSec   = std::max (0.1f, pixelsPerSecond) / (float) std::max (1, cellPx);
        float       colsPerFrame = colsPerSec * baseDt;

        // 对齐常见显示器刷新节拍（±4.5% 容差，消除 59.94 vs 60 Hz 长期漂移跳帧）
        static constexpr float kSnapRatios[] = {
            0.25f, 1.0f / 3.0f, 0.5f, 2.0f / 3.0f, 1.0f, 1.5f, 2.0f, 3.0f, 4.0f
        };
        for (float r : kSnapRatios)
        {
            if (std::fabs (colsPerFrame - r) <= r * 0.045f)
            {
                colsPerFrame = r;
                break;
            }
        }

        accumulator_ += colsPerFrame * effectiveFrames;
        const int nCols = (int) std::floor (accumulator_ + 1.0e-5f);
        accumulator_ = std::max (0.0f, accumulator_ - (float) nCols);
        return nCols;
    }

    float steadyDtSec() const noexcept { return steadyDt_; }

private:
    std::array<float, kWindowSize> dtWindow_ {};
    std::size_t dtCount_     = 0;
    std::size_t dtCursor_    = 0;
    float       steadyDt_    = 0.0f;
    float       accumulator_ = 0.0f;
};

// ==========================================================
// blendSharpColumn —— 锐利（Sharp，默认）模式的视觉融合器
//
//   定位：自然、统一地介于 Classic（宽厚柔和）与 Sharper（1px 激光细线）之间：
//     1. 对多分辨率重分配谱峰施加 5 抽头丝绒聚焦核 [0.085, 0.40, 1.0, 0.40, 0.085]（能量域）：
//        形成 0 dB 明亮核心 → -4.0 dB 饱满色彩肩部 → -10.7 dB 丝滑羽化边，
//        自然过渡色谱每一段高光与中间色，斜向滑音/颤音完全连续无阶梯感；
//     2. 不做强行挖黑圈（杜绝人工暗环/双图层割裂感），改以正交能量和
//        sqrt(E_ribbon + (0.30 * cMag)^2) 与 -10.5 dB 的多分辨率 Classic 连续融合：
//        · 乐音宽度收缩至 Classic 的约一半、单调光滑衰减；
//        · 鼓点瞬态、踩镲与空间混响保留自然柔润的音乐质感。
// ==========================================================
inline void blendSharpColumn (const float* reassMag,
                              const float* classicMag,
                              int numRows,
                              float* outMag) noexcept
{
    if (reassMag == nullptr || classicMag == nullptr || outMag == nullptr || numRows <= 0)
        return;

    constexpr float kW1           = 0.40f;       // ±1 px 饱满色彩肩（-4.0 dB）
    constexpr float kW2           = 0.085f;      // ±2 px 丝滑羽化边（-10.7 dB）
    constexpr float kClassicScale = 0.30f;       // -10.5 dB 柔润 Classic 底衬（无暗环割裂）
    constexpr float kClassicSq    = kClassicScale * kClassicScale;

    for (int i = 0; i < numRows; ++i)
    {
        const float r0  = std::fabs (reassMag[i]);
        const float rL1 = (i >= 1)           ? std::fabs (reassMag[i - 1]) : 0.0f;
        const float rR1 = (i + 1 < numRows)  ? std::fabs (reassMag[i + 1]) : 0.0f;
        const float rL2 = (i >= 2)           ? std::fabs (reassMag[i - 2]) : 0.0f;
        const float rR2 = (i + 2 < numRows)  ? std::fabs (reassMag[i + 2]) : 0.0f;

        const float ribbonE = r0 * r0
                            + kW1 * (rL1 * rL1 + rR1 * rR1)
                            + kW2 * (rL2 * rL2 + rR2 * rR2);

        const float cMag = std::fabs (classicMag[i]);
        outMag[i] = std::sqrt (ribbonE + kClassicSq * (cMag * cMag));
    }
}

class MultiResSpectrogramEngine
{
public:
    static constexpr int kMinFftOrder       = 9;   // 512
    static constexpr int kMaxFftOrder       = 15;  // 32768
    static constexpr int kNumFftOrders      = kMaxFftOrder - kMinFftOrder + 1;
    static constexpr int kMaxHistorySamples = 1 << kMaxFftOrder; // 32768
    static constexpr int kMaxBands          = 5;

    MultiResSpectrogramEngine() = default;

    static int singleWindowBaseSize (ResolutionMode mode, int explicitFftSize) noexcept
    {
        if (explicitFftSize >= 512)
            return explicitFftSize;
        switch (mode)
        {
            case ResolutionMode::transient1k: return 1024;
            case ResolutionMode::balanced2k:  return 2048;
            case ResolutionMode::harmonic4k:  return 4096;
            case ResolutionMode::deep8k:      return 8192;
            default:                          return 2048;
        }
    }

    static bool isMultiBandMode (ResolutionMode mode) noexcept
    {
        return mode == ResolutionMode::multiRes || mode == ResolutionMode::multiResHq;
    }

    // 查询当前模式与采样率下所需的最大单窗样本数（供调用方决定拷贝多少历史样本）
    static int requiredWindowSamples (ResolutionMode mode, double sampleRate, int explicitFftSize = 0) noexcept
    {
        const double sr = (std::isfinite (sampleRate) && sampleRate > 1000.0) ? sampleRate : 48000.0;
        const int srMul = sampleRateMultiplier (sr);

        if (! isMultiBandMode (mode))
        {
            const int base = singleWindowBaseSize (mode, explicitFftSize);
            const int scaled = (explicitFftSize >= 512) ? base : (base * srMul);
            return clampPow2 (scaled, 512, kMaxHistorySamples);
        }

        const int baseLow = (mode == ResolutionMode::multiResHq) ? 16384 : 8192;
        return clampPow2 (baseLow * srMul, 1024, kMaxHistorySamples);
    }

    // 单列一体化便捷接口（支持 Classic / Sharper / 默认 Sharp 融合输出，自动复用内部列缓冲）
    void computeColumn (const float* monoHistory,
                        int historyLen,
                        double sampleRate,
                        ResolutionMode mode,
                        y2k::fscale::Scale scale,
                        float fMinHz,
                        float fMaxHz,
                        bool sharperMode,
                        bool classicOnly,
                        int numRows,
                        std::vector<float>& outRows,
                        int explicitFftSize = 0,
                        int endOffsetSamples = 0,
                        const PrecomputedRawFft* sharedMaxFft = nullptr)
    {
        if (numRows <= 0)
        {
            outRows.clear();
            return;
        }
        outRows.assign ((size_t) numRows, 0.0f);
        if (numRows < 2)
            return;

        if (classicOnly)
        {
            analyzeColumn (monoHistory, historyLen, endOffsetSamples, sampleRate,
                           mode, explicitFftSize, numRows, fMinHz, fMaxHz, scale,
                           true, false, outRows.data(), nullptr, sharedMaxFft);
        }
        else if (sharperMode)
        {
            analyzeColumn (monoHistory, historyLen, endOffsetSamples, sampleRate,
                           mode, explicitFftSize, numRows, fMinHz, fMaxHz, scale,
                           false, true, nullptr, outRows.data(), sharedMaxFft);
        }
        else
        {
            classicColScratch_.resize ((size_t) numRows);
            reassColScratch_.resize ((size_t) numRows);
            analyzeColumn (monoHistory, historyLen, endOffsetSamples, sampleRate,
                           mode, explicitFftSize, numRows, fMinHz, fMaxHz, scale,
                           true, true, classicColScratch_.data(), reassColScratch_.data(), sharedMaxFft);
            blendSharpColumn (reassColScratch_.data(), classicColScratch_.data(), numRows, outRows.data());
        }
    }

    // 分析单列频谱：
    //   monoHistory[0 .. historyLen - 1] 为时间顺序（oldest -> newest）的单声道波形；
    //   endOffsetSamples >= 0 表示相对最新样本回退的样本数（供每帧多列渲染精确对齐时间）；
    //   sharedMaxFft 可选传入 AnalyserHub 共享缓存中已算好的最新窗口（[historyLen - maxN, historyLen)）无窗 FFT，
    //   当 endOffsetSamples == 0 且尺寸匹配时直接零计算复用，避免多模块并开时重复跑 8K/16K 大 FFT。
    void analyzeColumn (const float* monoHistory,
                        int historyLen,
                        int endOffsetSamples,
                        double sampleRate,
                        ResolutionMode mode,
                        int explicitFftSize,
                        int numRows,
                        float fMinHz,
                        float fMaxHz,
                        y2k::fscale::Scale scale,
                        bool needClassic,
                        bool needReassigned,
                        float* outClassicMag,
                        float* outReassignedMag,
                        const PrecomputedRawFft* sharedMaxFft = nullptr)
    {
        if (numRows < 2)
            return;

        if (needClassic && outClassicMag != nullptr)
            std::fill_n (outClassicMag, (size_t) numRows, 0.0f);
        if (needReassigned && outReassignedMag != nullptr)
            std::fill_n (outReassignedMag, (size_t) numRows, 0.0f);

        if (monoHistory == nullptr || historyLen < 512)
            return;
        if ((! needClassic || outClassicMag == nullptr) && (! needReassigned || outReassignedMag == nullptr))
            return;

        const double sr      = (std::isfinite (sampleRate) && sampleRate > 1000.0) ? sampleRate : 48000.0;
        const double nyquist = sr * 0.5;
        const double fLo     = std::max (1.0, (double) fMinHz);
        const double fHi     = std::min (nyquist, (double) fMaxHz);
        if (fHi <= fLo)
            return;

        // 1) 构建本次分析的频段计划（MultiRes / MultiResHQ 为 4 段，FollowFFT 为 1 段）
        BandPlan bands[kMaxBands] {};
        int numBands = 0;
        int maxN     = 0;
        buildBandPlan (mode, sr, explicitFftSize, historyLen, bands, numBands, maxN);
        if (numBands <= 0 || maxN < 512)
            return;

        // 2) 确定公共中心窗口范围 [windowStartMax, windowEnd)
        const int maxOffset      = std::max (0, historyLen - maxN);
        const int clampedOffset  = std::clamp (endOffsetSamples, 0, maxOffset);
        const int windowEnd      = historyLen - clampedOffset;
        const int windowStartMax = windowEnd - maxN;

        // 3) 缓存行频率表（仅在行数/范围/刻度变化时重算）
        ensureRowPlan (numRows, fLo, fHi, scale);

        if (needClassic && outClassicMag != nullptr)
            classicAccumSq_.assign ((size_t) numRows, 0.0f);
        if (needReassigned && outReassignedMag != nullptr)
            reassAccum_.assign ((size_t) numRows, 0.0f);

        // 4) 逐频段计算（每个频段仅运行 1 次无窗 FFT + 频域 Nuttall 7 抽头加窗/解析重分配）
        for (int b = 0; b < numBands; ++b)
        {
            const auto& band = bands[b];

            // 跳过完全落在当前显示频段 [fLo, fHi] 之外的频段（例如 Bass 视野可跳过高频段）
            if (band.activeMaxHz < fLo * 0.95 || band.activeMinHz > fHi * 1.05)
                continue;

            const int N     = band.fftSize;
            const int halfN = N >> 1;
            const int bins  = halfN + 1;

            // 所有频段以同一时间中心对齐：sliceStart + N/2 == windowStartMax + maxN/2
            const int sliceStart = windowStartMax + ((maxN - N) >> 1);

            const bool canBorrowShared = (sharedMaxFft != nullptr
                                          && clampedOffset == 0
                                          && N == maxN
                                          && sliceStart + N == historyLen
                                          && sharedMaxFft->fftSize == N
                                          && sharedMaxFft->rawRe != nullptr
                                          && sharedMaxFft->rawIm != nullptr);

            const float* bandRawRe = nullptr;
            const float* bandRawIm = nullptr;

            if (canBorrowShared)
            {
                // 零拷贝直接读取共享缓存中的无窗复频谱，省去每帧 64KB 向量复制
                bandRawRe = sharedMaxFft->rawRe;
                bandRawIm = sharedMaxFft->rawIm;
            }
            else
            {
                const float* src = monoHistory + sliceStart;

                // 拷贝并做消毒 + 去直流均值（防止 DC 偏移通过窗主瓣泄漏到 20 Hz 极低频）
                timeBuf_.resize ((size_t) N);
                double meanSum = 0.0;
                for (int i = 0; i < N; ++i)
                {
                    const float v = std::isfinite (src[i]) ? std::clamp (src[i], -1024.0f, 1024.0f) : 0.0f;
                    timeBuf_[(size_t) i] = v;
                    meanSum += (double) v;
                }
                const float mean = (float) (meanSum / (double) N);
                for (int i = 0; i < N; ++i)
                    timeBuf_[(size_t) i] -= mean;

                auto& fft = getFftForSize (N);
                rawRe_.resize ((size_t) bins);
                rawIm_.resize ((size_t) bins);
                fft.forwardRealComplex (timeBuf_.data(), rawRe_.data(), rawIm_.data());
                bandRawRe = rawRe_.data();
                bandRawIm = rawIm_.data();
            }

            const double binHz = sr / (double) N;
            const double invBinHz = 1.0 / binHz;

            // 仅计算覆盖本频段有效范围（含 ±4 bin 邻域守卫）的区间，大幅节省高阶 FFT 后处理开销
            const double guardMinHz = std::max (0.0, std::max (band.activeMinHz, fLo * 0.85));
            const double guardMaxHz = std::min (nyquist, std::min (band.activeMaxHz, fHi * 1.15));
            const int kLo = std::clamp ((int) std::floor (guardMinHz * invBinHz) - 4, 1, halfN - 1);
            const int kHi = std::clamp ((int) std::ceil  (guardMaxHz * invBinHz) + 4, kLo, halfN - 1);

            processBand (b, numBands, band, N, halfN, binHz, kLo, kHi,
                         bandRawRe, bandRawIm,
                         fLo, fHi, numRows,
                         needClassic && outClassicMag != nullptr,
                         needReassigned && outReassignedMag != nullptr);
        }

        // 5) 能量开方还原线性幅度
        if (needClassic && outClassicMag != nullptr)
        {
            for (int r = 0; r < numRows; ++r)
                outClassicMag[r] = std::sqrt (std::max (0.0f, classicAccumSq_[(size_t) r]));
        }
        if (needReassigned && outReassignedMag != nullptr)
        {
            for (int r = 0; r < numRows; ++r)
                outReassignedMag[r] = std::sqrt (std::max (0.0f, reassAccum_[(size_t) r]));
        }
    }

private:
    struct BandPlan
    {
        int    fftSize     = 1024;
        double activeMinHz = 0.0;
        double activeMaxHz = 24000.0;
    };

    // 4 项 Nuttall C1 连续窗：h(0)=h(N)=0 精确为零（解析重分配零边界误差），峰值旁瓣 -93.3 dB
    static constexpr double kA0 =  0.355768;
    static constexpr double kA1 = -0.487396;
    static constexpr double kA2 =  0.144232;
    static constexpr double kA3 = -0.012604;
    static constexpr double kW0 =  kA0;
    static constexpr double kW1 =  0.5 * kA1;
    static constexpr double kW2 =  0.5 * kA2;
    static constexpr double kW3 =  0.5 * kA3;
    static constexpr double kD1 =  0.5 * 1.0 * kA1;
    static constexpr double kD2 =  0.5 * 2.0 * kA2;
    static constexpr double kD3 =  0.5 * 3.0 * kA3;
    // 窗能量系数 E_h = a0^2 + 0.5*(a1^2 + a2^2 + a3^2) ≈ 0.2558291728
    static constexpr double kWindowEnergyFactor =
        kA0 * kA0 + 0.5 * (kA1 * kA1 + kA2 * kA2 + kA3 * kA3);
    // 与原 Hann (E_h = 0.375, coherent gain = 0.5) 严格同 dB 口径的归一化修正系数
    static constexpr double kReassGainMatch   = 1.2107105486; // sqrt(0.375 / kWindowEnergyFactor)
    static constexpr double kClassicGainMatch = 0.5 / kA0;    // 0.5 / 0.355768 ≈ 1.4054102674

    // 5 频段分频点（约每 1.5 八度步进 2× 窗长）及 ±0.25 八度（半八度宽）cos²/sin² 过渡带
    static constexpr double kCrossHz[4]   = { 180.0, 520.0, 1500.0, 4500.0 };
    static constexpr double kHalfRatio    = 1.189207115002721; // 2^(+0.25)
    static constexpr double kInvHalfRatio = 0.8408964152537145; // 2^(-0.25)
    static constexpr double kHalfPi       = 1.5707963267948966;
    static constexpr double kPi           = 3.1415926535897932;

    static int sampleRateMultiplier (double sr) noexcept
    {
        if (sr > 112000.0) return 4;
        if (sr >  56000.0) return 2;
        return 1;
    }

    static int clampPow2 (int v, int minPow2, int maxPow2) noexcept
    {
        int s = minPow2;
        while (s < v && s < maxPow2)
            s <<= 1;
        return std::clamp (s, minPow2, maxPow2);
    }

    static int floorPow2 (int v, int minPow2, int maxPow2) noexcept
    {
        int s = minPow2;
        while ((s << 1) <= v && (s << 1) <= maxPow2)
            s <<= 1;
        return std::clamp (s, minPow2, maxPow2);
    }

    static void buildBandPlan (ResolutionMode mode, double sr, int explicitFftSize, int historyLen,
                               BandPlan (&out)[kMaxBands], int& outNumBands, int& outMaxN) noexcept
    {
        const double nyquist = sr * 0.5;
        const int maxAvail   = floorPow2 (historyLen, 512, kMaxHistorySamples);
        const int srMul      = sampleRateMultiplier (sr);

        if (! isMultiBandMode (mode))
        {
            const int base = singleWindowBaseSize (mode, explicitFftSize);
            const int target = (explicitFftSize >= 512) ? base : (base * srMul);
            const int n = clampPow2 (target, 512, maxAvail);
            out[0]      = { n, 0.0, nyquist };
            outNumBands = 1;
            outMaxN     = n;
            return;
        }

        const int baseLow = (mode == ResolutionMode::multiResHq) ? 16384 : 8192;

        const int sizes[kMaxBands] = {
            clampPow2 (baseLow * srMul, 1024, maxAvail),
            clampPow2 (4096    * srMul, 1024, maxAvail),
            clampPow2 (2048    * srMul, 1024, maxAvail),
            clampPow2 (1024    * srMul,  512, maxAvail),
            clampPow2 (512     * srMul,  512, maxAvail)
        };

        out[0] = { sizes[0], 0.0,                         kCrossHz[0] * kHalfRatio };
        out[1] = { sizes[1], kCrossHz[0] * kInvHalfRatio, kCrossHz[1] * kHalfRatio };
        out[2] = { sizes[2], kCrossHz[1] * kInvHalfRatio, kCrossHz[2] * kHalfRatio };
        out[3] = { sizes[3], kCrossHz[2] * kInvHalfRatio, kCrossHz[3] * kHalfRatio };
        out[4] = { sizes[4], kCrossHz[3] * kInvHalfRatio, nyquist };
        outNumBands = kMaxBands;
        outMaxN     = std::max ({ sizes[0], sizes[1], sizes[2], sizes[3], sizes[4] });
    }

    // 严格能量守恒分频权重：任意频率处各段权重之和恒为 1.0（cos² + sin² ≡ 1）
    static float bandPowerWeight (int bandIdx, int numBands, double freqHz) noexcept
    {
        if (numBands <= 1)
            return 1.0f;

        double w = 1.0;

        if (bandIdx > 0)
        {
            const double fLo = kCrossHz[bandIdx - 1] * kInvHalfRatio;
            const double fHi = kCrossHz[bandIdx - 1] * kHalfRatio;
            if (freqHz <= fLo)
                return 0.0f;
            if (freqHz < fHi)
            {
                const double u = std::clamp (std::log2 (freqHz / fLo) * 2.0, 0.0, 1.0);
                const double s = std::sin (kHalfPi * u);
                w *= (s * s);
            }
        }

        if (bandIdx < numBands - 1)
        {
            const double fLo = kCrossHz[bandIdx] * kInvHalfRatio;
            const double fHi = kCrossHz[bandIdx] * kHalfRatio;
            if (freqHz >= fHi)
                return 0.0f;
            if (freqHz > fLo)
            {
                const double u = std::clamp (std::log2 (freqHz / fLo) * 2.0, 0.0, 1.0);
                const double c = std::cos (kHalfPi * u);
                w *= (c * c);
            }
        }

        return (float) w;
    }

    y2k::music::RealFft& getFftForSize (int fftSize)
    {
        int order = 0;
        int s = 1;
        while (s < fftSize && order < kMaxFftOrder) { s <<= 1; ++order; }
        const int idx = std::clamp (order - kMinFftOrder, 0, kNumFftOrders - 1);
        auto& fft = fftPool_[(size_t) idx];
        if (! fft.isPrepared() || fft.size() != (1 << (idx + kMinFftOrder)))
            fft.prepare (1 << (idx + kMinFftOrder));
        return fft;
    }

    void ensureRowPlan (int numRows, double fLo, double fHi, y2k::fscale::Scale scale)
    {
        if (cachedRows_ == numRows && cachedScale_ == scale
            && cachedFLo_ == fLo && cachedFHi_ == fHi
            && (int) rowCenterFreq_.size() == numRows)
            return;

        cachedRows_  = numRows;
        cachedScale_ = scale;
        cachedFLo_   = fLo;
        cachedFHi_   = fHi;
        axisMapper_.configure (scale, fLo, fHi);

        rowCenterFreq_.resize ((size_t) numRows);
        rowEdgeFreq_.resize ((size_t) (numRows + 1));

        const double denom = (double) std::max (1, numRows - 1);
        for (int r = 0; r < numRows; ++r)
        {
            const double u = (double) r / denom;
            rowCenterFreq_[(size_t) r] = axisMapper_.fromUnit (u);
        }

        rowEdgeFreq_[0] = fLo;
        for (int r = 1; r < numRows; ++r)
        {
            const double uMid = ((double) r - 0.5) / denom;
            rowEdgeFreq_[(size_t) r] = axisMapper_.fromUnit (uMid);
        }
        rowEdgeFreq_[(size_t) numRows] = fHi;

        for (int b = 0; b < kMaxBands; ++b)
        {
            auto& wVec = multiBandRowWeights_[(size_t) b];
            wVec.resize ((size_t) numRows);
            for (int r = 0; r < numRows; ++r)
                wVec[(size_t) r] = bandPowerWeight (b, kMaxBands, rowCenterFreq_[(size_t) r]);
        }
    }

    void processBand (int bandIdx, int numBands, const BandPlan& band,
                      int N, int halfN, double binHz, int kLo, int kHi,
                      const float* rRaw, const float* iRaw,
                      double fLo, double fHi, int numRows,
                      bool needClassic, bool needReassigned)
    {

        auto getX = [rRaw, iRaw, halfN] (int idx, double& outRe, double& outIm) noexcept
        {
            if (idx < 0)
            {
                const int m = std::min (-idx, halfN);
                outRe =  (double) rRaw[m];
                outIm = -(double) iRaw[m];
            }
            else if (idx > halfN)
            {
                const int m = std::max (0, 2 * halfN - idx);
                outRe =  (double) rRaw[m];
                outIm = -(double) iRaw[m];
            }
            else
            {
                outRe = (double) rRaw[idx];
                outIm = (double) iRaw[idx];
            }
        };

        const int span = kHi - kLo + 1;
        if (span <= 0)
            return;

        if (needClassic)
            bandClassicMag_.resize ((size_t) span);
        if (needReassigned)
        {
            bandReassM2_.resize ((size_t) span);
            bandFhat_.resize ((size_t) span);
            bandValid_.assign ((size_t) span, 0);
        }

        const double baseScale    = 2.0 / (double) N;
        const double classicScale = baseScale * kClassicGainMatch;
        const double reassScale   = baseScale * kReassGainMatch;
        const double reassScaleSq = reassScale * reassScale;

        // 绝对底噪门限（~ -110 dBFS 能量域）
        constexpr float kAbsMinM2    = 1.0e-11f;
        // 4 项 Nuttall 主瓣内有效重分配偏移上限（±2.05 bin 覆盖 >99.9% 真实乐音能量，避免 ±2.0 边界浮点抖动）
        constexpr double kMaxBinShift = 2.05;

        // 12 个八度桶（16 Hz 起算，覆盖至 65 kHz）的局部峰值：
        //   彻底解耦低频 808/底鼓与高频旋律的动态门限（低频再猛也不压暗高频）
        std::array<float, 12> octMaxM2 {};

        // ---- Pass 1：频域 7 抽头 Nuttall 加窗 + 单帧解析瞬时频率 ----
        static constexpr float kW0f = (float) kW0;
        static constexpr float kW1f = (float) kW1;
        static constexpr float kW2f = (float) kW2;
        static constexpr float kW3f = (float) kW3;
        const float reassScaleSqF   = (float) reassScaleSq;

        for (int k = kLo; k <= kHi; ++k)
        {
            const size_t loc = (size_t) (k - kLo);
            const bool isInterior = (k >= 3 && k <= halfN - 3);

            if (! needClassic && needReassigned && isInterior)
            {
                const float xReF = kW0f * rRaw[k]
                                 + kW1f * (rRaw[k - 1] + rRaw[k + 1])
                                 + kW2f * (rRaw[k - 2] + rRaw[k + 2])
                                 + kW3f * (rRaw[k - 3] + rRaw[k + 3]);
                const float xImF = kW0f * iRaw[k]
                                 + kW1f * (iRaw[k - 1] + iRaw[k + 1])
                                 + kW2f * (iRaw[k - 2] + iRaw[k + 2])
                                 + kW3f * (iRaw[k - 3] + iRaw[k + 3]);
                const float m2Approx = (xReF * xReF + xImF * xImF) * reassScaleSqF;
                if (m2Approx < 0.5f * kAbsMinM2)
                {
                    bandReassM2_[loc] = m2Approx;
                    bandFhat_[loc]    = (float) ((double) k * binHz);
                    continue;
                }
            }

            double xr0, xi0;
            double xrm1, xim1, xrp1, xip1;
            double xrm2, xim2, xrp2, xip2;
            double xrm3, xim3, xrp3, xip3;
            if (isInterior)
            {
                xr0  = (double) rRaw[k];     xi0  = (double) iRaw[k];
                xrm1 = (double) rRaw[k - 1]; xim1 = (double) iRaw[k - 1]; xrp1 = (double) rRaw[k + 1]; xip1 = (double) iRaw[k + 1];
                xrm2 = (double) rRaw[k - 2]; xim2 = (double) iRaw[k - 2]; xrp2 = (double) rRaw[k + 2]; xip2 = (double) iRaw[k + 2];
                xrm3 = (double) rRaw[k - 3]; xim3 = (double) iRaw[k - 3]; xrp3 = (double) rRaw[k + 3]; xip3 = (double) iRaw[k + 3];
            }
            else
            {
                getX (k,     xr0,  xi0);
                getX (k - 1, xrm1, xim1); getX (k + 1, xrp1, xip1);
                getX (k - 2, xrm2, xim2); getX (k + 2, xrp2, xip2);
                getX (k - 3, xrm3, xim3); getX (k + 3, xrp3, xip3);
            }

            // X_h[k] = a0*X[k] + sum_{m=1..3} (a_m/2)*(X[k-m] + X[k+m])
            const double xhRe = kW0 * xr0
                              + kW1 * (xrm1 + xrp1)
                              + kW2 * (xrm2 + xrp2)
                              + kW3 * (xrm3 + xrp3);
            const double xhIm = kW0 * xi0
                              + kW1 * (xim1 + xip1)
                              + kW2 * (xim2 + xip2)
                              + kW3 * (xim3 + xip3);
            const double mag2Raw = xhRe * xhRe + xhIm * xhIm;

            if (needClassic)
                bandClassicMag_[loc] = (float) (std::sqrt (mag2Raw) * classicScale);

            if (needReassigned)
            {
                const float m2 = (float) (mag2Raw * reassScaleSq);
                bandReassM2_[loc] = m2;

                if (m2 < kAbsMinM2 || mag2Raw <= 1.0e-30)
                {
                    bandFhat_[loc] = (float) ((double) k * binHz);
                    continue;
                }

                // ~X_dh[k] = (N / 2π) * X_dh[k] = j * sum_{m=1..3} (m*a_m/2)*(X[k-m] - X[k+m])
                const double diffRe = kD1 * (xrm1 - xrp1)
                                    + kD2 * (xrm2 - xrp2)
                                    + kD3 * (xrm3 - xrp3);
                const double diffIm = kD1 * (xim1 - xip1)
                                    + kD2 * (xim2 - xip2)
                                    + kD3 * (xim3 - xip3);
                const double xdhRe = -diffIm;
                const double xdhIm =  diffRe;

                // δ_k = -Im( ~X_dh[k] / X_h[k] )
                const double delta = -(xdhIm * xhRe - xdhRe * xhIm) / mag2Raw;
                if (! std::isfinite (delta) || std::fabs (delta) > kMaxBinShift)
                {
                    bandFhat_[loc] = (float) ((double) k * binHz);
                    continue;
                }

                const double fk = ((double) k + delta) * binHz;
                if (! std::isfinite (fk) || fk <= 0.0)
                {
                    bandFhat_[loc] = (float) ((double) k * binHz);
                    continue;
                }

                bandFhat_[loc]  = (float) fk;
                bandValid_[loc] = 1;

                if (fk >= band.activeMinHz && fk <= band.activeMaxHz)
                {
                    const int oct = octaveBucket (fk);
                    if (m2 > octMaxM2[(size_t) oct])
                        octMaxM2[(size_t) oct] = m2;
                }
            }
        }

        // ---- Pass 2A：Classic 频段重采样 + 能量守恒叠加 ----
        if (needClassic)
        {
            const double invBinHz = 1.0 / binHz;
            const float* cachedRowWeights = (numBands == kMaxBands && bandIdx >= 0 && bandIdx < kMaxBands)
                                                ? multiBandRowWeights_[(size_t) bandIdx].data()
                                                : nullptr;
            for (int r = 0; r < numRows; ++r)
            {
                const double fCenter = rowCenterFreq_[(size_t) r];
                const float  wBand   = (cachedRowWeights != nullptr)
                                           ? cachedRowWeights[r]
                                           : bandPowerWeight (bandIdx, numBands, fCenter);
                if (wBand <= 1.0e-6f)
                    continue;

                const double bLoF = rowEdgeFreq_[(size_t) r]     * invBinHz;
                const double bHiF = rowEdgeFreq_[(size_t) (r + 1)] * invBinHz;
                const int    bLo  = (int) std::ceil  (bLoF);
                const int    bHi  = (int) std::floor (bHiF);

                float peakMag = 0.0f;
                if (bHi < bLo)
                {
                    // 行宽窄于 1 个 bin（低频区域）：线性插值消除水平台阶
                    const double bf = fCenter * invBinHz;
                    const int    i0 = std::clamp ((int) std::floor (bf), kLo, kHi);
                    const int    i1 = std::clamp (i0 + 1, kLo, kHi);
                    const float  fr = (float) std::clamp (bf - (double) i0, 0.0, 1.0);
                    const float  m0 = bandClassicMag_[(size_t) (i0 - kLo)];
                    const float  m1 = bandClassicMag_[(size_t) (i1 - kLo)];
                    peakMag = m0 + (m1 - m0) * fr;
                }
                else
                {
                    const int cLo = std::clamp (bLo, kLo, kHi);
                    const int cHi = std::clamp (bHi, cLo, kHi);
                    for (int k = cLo; k <= cHi; ++k)
                    {
                        const float mv = bandClassicMag_[(size_t) (k - kLo)];
                        if (mv > peakMag)
                            peakMag = mv;
                    }
                }

                classicAccumSq_[(size_t) r] += wBand * (peakMag * peakMag);
            }
        }

        // ---- Pass 2B：柔和相干过滤 + 八度局部相对门限 + 亚像素双行插值 ----
        if (needReassigned)
        {
            const double invBinHz = 1.0 / binHz;
            // 同八度内相对门限 -54 dB（Nuttall 旁瓣已达 -93.3 dB，此处仅压极端残留且留足 54 dB 局部动态）
            constexpr float kOctRelScale = 3.9810717e-6f; // 10^(-54 / 10)
            // 柔和相干过渡区：[0.35, 0.95] bin
            //   · 纯音 / 强颤音 / 滑音主瓣内相邻 bin 差通常 < 0.30 bin → 权重 1.0 无损；
            //   · 宽带噪声 / 冲击脉冲相邻 bin 差 ≥ 1.0 bin → 权重平滑归零，不产生水平伪影线。
            constexpr double kCohFullBins = 0.35;
            constexpr double kCohZeroBins = 0.95;
            constexpr double kInvCohSpan  = 1.0 / (kCohZeroBins - kCohFullBins);

            const double fLoGuard = fLo * 0.985;
            const double fHiGuard = fHi * 1.015;
            const double maxRowD  = (double) (numRows - 1);

            for (int k = kLo; k <= kHi; ++k)
            {
                const size_t loc = (size_t) (k - kLo);
                if (bandValid_[loc] == 0)
                    continue;

                const float m2 = bandReassM2_[loc];
                if (m2 < kAbsMinM2)
                    continue;

                const double fk = (double) bandFhat_[loc];
                if (fk < fLoGuard || fk > fHiGuard)
                    continue;

                const float wBand = bandPowerWeight (bandIdx, numBands, fk);
                if (wBand <= 1.0e-6f)
                    continue;

                // 八度局部相对门限（含相邻八度 -6 dB 平滑承接，避免跨八度临界跳变）
                const int oct = octaveBucket (fk);
                float localPeak = octMaxM2[(size_t) oct];
                if (oct > 0)
                    localPeak = std::max (localPeak, 0.25f * octMaxM2[(size_t) (oct - 1)]);
                if (oct < 11)
                    localPeak = std::max (localPeak, 0.25f * octMaxM2[(size_t) (oct + 1)]);
                const float octFloor = std::max (kAbsMinM2, localPeak * kOctRelScale);
                if (m2 < octFloor)
                    continue;

                // 柔和邻域相干检测：要求左右至少一个有效邻 bin 与之收敛到同一频率
                double bestDiffBins = 1.0e9;
                if (k > kLo && bandValid_[loc - 1] != 0)
                    bestDiffBins = std::min (bestDiffBins, std::fabs (fk - (double) bandFhat_[loc - 1]) * invBinHz);
                if (k < kHi && bandValid_[loc + 1] != 0)
                    bestDiffBins = std::min (bestDiffBins, std::fabs (fk - (double) bandFhat_[loc + 1]) * invBinHz);

                if (bestDiffBins >= kCohZeroBins)
                    continue;

                float wCoh = 1.0f;
                if (bestDiffBins > kCohFullBins)
                {
                    const double u = (bestDiffBins - kCohFullBins) * kInvCohSpan;
                    wCoh = (float) (0.5 * (1.0 + std::cos (kPi * u)));
                }

                // 亚像素双行线性插值（能量严格守恒：(1 - frac) + frac == 1）
                const double unit = axisMapper_.toUnit (std::clamp (fk, fLo, fHi));
                const double yf   = unit * maxRowD;
                const int    r0   = std::clamp ((int) std::floor (yf), 0, numRows - 1);
                const int    r1   = std::min (r0 + 1, numRows - 1);
                const float  fr   = (float) std::clamp (yf - (double) r0, 0.0, 1.0);
                const float  e    = m2 * wCoh * wBand;

                reassAccum_[(size_t) r0] += e * (1.0f - fr);
                reassAccum_[(size_t) r1] += e * fr;
            }
        }
    }

    static int octaveBucket (double freqHz) noexcept
    {
        if (! (freqHz > 16.0))
            return 0;
        std::uint64_t bits = 0;
        std::memcpy (&bits, &freqHz, sizeof (bits));
        const int expBits = static_cast<int> ((bits >> 52) & 0x7FFu);
        return std::clamp (expBits - 1027, 0, 11);
    }

    // 懒加载 FFT 池（512..32768），仅在用到对应尺寸时初始化一次
    std::array<y2k::music::RealFft, kNumFftOrders> fftPool_ {};

    // 复用工作缓冲（热路径零堆分配）
    std::vector<float>         timeBuf_;
    std::vector<float>         rawRe_;
    std::vector<float>         rawIm_;
    std::vector<float>         bandClassicMag_;
    std::vector<float>         bandReassM2_;
    std::vector<float>         bandFhat_;
    std::vector<unsigned char> bandValid_;
    std::vector<float>         classicAccumSq_;
    std::vector<float>         reassAccum_;
    std::vector<float>         classicColScratch_;
    std::vector<float>         reassColScratch_;

    // 行频率映射与 5 频段分频权重缓存
    int                                          cachedRows_  = 0;
    y2k::fscale::Scale                           cachedScale_ = y2k::fscale::Scale::log;
    double                                       cachedFLo_   = 0.0;
    double                                       cachedFHi_   = 0.0;
    y2k::fscale::AxisMapper                      axisMapper_;
    std::vector<double>                          rowCenterFreq_;
    std::vector<double>                          rowEdgeFreq_;
    std::array<std::vector<float>, kMaxBands>    multiBandRowWeights_ {};
};

} // namespace y2k::spectrogram
