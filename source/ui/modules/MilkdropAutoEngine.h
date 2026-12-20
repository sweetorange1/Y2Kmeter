#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

// ==========================================================
// MilkdropAutoEngine —— MilkDrop 自动轮播触发状态机（纯 C++，零堆分配）
//
// 支持 5 种自动切换触发模式：
//   · kTime (0) : 固定时间间隔（1.0 - 60.0 s）
//   · kBeat (1) : DAW 宿主拍网格同步（1 - 64 beat，仅插件宿主模式）
//   · kDrop (2) : 高潮 / Drop 爆发切（短/长窗口能量比骤升 + 自适应防鬼畜冷却）
//   · kKick (3) : 鼓点计数切（低频 Kick 瞬态上升沿检测 + 220ms 消抖，每 N 次切换）
//   · kSong (4) : 切歌 / 静音回升切（音频跌落静音达指定时长后，再次响起瞬间切换）
//
// 同时统一管理：
//   · 静音暂停轮播（pauseOnSilence）：静音 ≥ 0.45s 时冻结定时/爆发/鼓点计时计数
//   · 帧率无关指数包络（显式接收 dtSec，60Hz / 120Hz / 144Hz 行为一致）
//   · 从 2048 样本交错/双声道环形缓冲提取最新 512 样本低频与全频 RMS（无重叠重复采样）
// ==========================================================

enum class MilkdropAutoTriggerMode : int
{
    kTime = 0,
    kBeat = 1,
    kDrop = 2,
    kKick = 3,
    kSong = 4,
    kCount = 5
};

inline MilkdropAutoTriggerMode clampMilkdropAutoTriggerMode (int raw) noexcept
{
    if (raw < 0 || raw >= static_cast<int> (MilkdropAutoTriggerMode::kCount))
        return MilkdropAutoTriggerMode::kTime;
    return static_cast<MilkdropAutoTriggerMode> (raw);
}

struct MilkdropAutoConfig
{
    bool enabled = false;
    MilkdropAutoTriggerMode mode = MilkdropAutoTriggerMode::kTime;

    float intervalSec     = 10.0f;  // kTime: [1.0, 60.0]
    int   beats           = 4;      // kBeat: [1, 64]
    float dropSensitivity = 0.60f;  // kDrop: [0.10, 1.00]
    int   kickCount       = 8;      // kKick: [1, 64]
    float songGapSec      = 1.2f;   // kSong: [0.5, 5.0]

    bool  sequential      = false;  // false = 随机（不重复洗牌）；true = 顺序 (+1)
    bool  pauseOnSilence  = false;  // true = 静音时暂停轮播计时/计数
};

class MilkdropAutoEngine
{
public:
    static constexpr float kMinIntervalSec     = 1.0f;
    static constexpr float kMaxIntervalSec     = 60.0f;
    static constexpr int   kMinBeats           = 1;
    static constexpr int   kMaxBeats           = 64;
    static constexpr float kMinDropSensitivity = 0.10f;
    static constexpr float kMaxDropSensitivity = 1.00f;
    static constexpr int   kMinKickCount       = 1;
    static constexpr int   kMaxKickCount       = 64;
    static constexpr float kMinSongGapSec      = 0.5f;
    static constexpr float kMaxSongGapSec      = 5.0f;

    // 静音判定双门限（迟滞防止底噪抖动）
    static constexpr float kSilenceEnterRms = 0.0025f; // ~ -52 dBFS
    static constexpr float kSilenceExitRms  = 0.0050f; // ~ -46 dBFS
    static constexpr float kSilenceHoldMin  = 0.45f;   // 连续静音 ≥ 450ms 才判为静音（跳过正常节拍休止）

    struct AudioFeatures
    {
        float fullRms = 0.0f;
        float bassRms = 0.0f;
    };

    // 从时间从旧到新排列的立体声样本切片提取最新 512 样本的全频与低频（<150Hz）RMS。
    //   · 用前 256 样本预热 2 阶一阶低通滤波器，对末尾 512 样本积分；
    //   · 512 样本 @ 48kHz ≈ 10.6ms，在 60Hz（800 样本/帧）下天然不重叠、零重复计数。
    static AudioFeatures extractFeaturesFromStereoBuffer (const float* left,
                                                          const float* right,
                                                          int numSamples,
                                                          double sampleRate = 48000.0) noexcept
    {
        AudioFeatures out;
        if (left == nullptr || right == nullptr || numSamples <= 0)
            return out;

        const double sr = (sampleRate >= 8000.0 && sampleRate <= 384000.0) ? sampleRate : 48000.0;
        const float lpAlpha = 1.0f - std::exp (static_cast<float> (-2.0 * 3.14159265358979323846 * 150.0 / sr));

        const int measureN = std::min (512, numSamples);
        const int measureStart = numSamples - measureN;
        const int warmupStart  = std::max (0, measureStart - 256);

        float lp1 = 0.0f;
        float lp2 = 0.0f;
        for (int i = warmupStart; i < measureStart; ++i)
        {
            const float m = 0.5f * (left[i] + right[i]);
            lp1 += lpAlpha * (m - lp1);
            lp2 += lpAlpha * (lp1 - lp2);
        }

        double fullSumSq = 0.0;
        double bassSumSq = 0.0;
        for (int i = measureStart; i < numSamples; ++i)
        {
            float m = 0.5f * (left[i] + right[i]);
            if (! std::isfinite (m))
                m = 0.0f;
            lp1 += lpAlpha * (m - lp1);
            lp2 += lpAlpha * (lp1 - lp2);
            fullSumSq += static_cast<double> (m) * static_cast<double> (m);
            bassSumSq += static_cast<double> (lp2) * static_cast<double> (lp2);
        }

        const double invN = 1.0 / static_cast<double> (std::max (1, measureN));
        out.fullRms = static_cast<float> (std::sqrt (fullSumSq * invN));
        out.bassRms = static_cast<float> (std::sqrt (bassSumSq * invN));
        return out;
    }

    // 重置全部检测与计时状态（开关 auto、切换模式、视频导出恢复时调用）
    void reset (bool preserveAudioPresence = false) noexcept
    {
        timeAccumSec_         = 0.0f;
        fastEnergy_           = 0.0f;
        slowEnergy_           = 0.0f;
        bassFast_             = 0.0f;
        bassSlow_             = 0.0f;
        dropCooldownSec_      = 0.0f;
        dropMeter01_          = 0.0f;
        kickSlow_             = 0.0f;
        kickPrevBass_         = 0.0f;
        kickDebounceSec_      = 0.0f;
        kickCounter_          = 0;
        kickFlashAlpha_       = 0.0f;
        songGapArmed_         = false;
        songCooldownSec_      = 0.0f;
        activeAudioSec_       = 0.0f;
        envPrimed_            = false;
        if (! preserveAudioPresence)
        {
            hasHeardAudio_    = false;
            inSilenceSignal_  = false;
            silenceHoldSec_   = 0.0f;
            isSilentPaused_   = false;
        }
    }

    void resetTimeAccumulator() noexcept { timeAccumSec_ = 0.0f; }
    void resetKickCounter() noexcept     { kickCounter_ = 0; }

    // 音频帧推进（由 MilkdropModule::onFrame 或测试每帧调用）：
    //   · 更新静音迟滞状态与全部能量/鼓点包络；
    //   · 仅对音频驱动模式（kDrop / kKick / kSong）返回 true 表示本帧触发切预设；
    //   · kTime 由 advanceTimeTick() 推进（支持无音频帧时仍按墙钟工作）。
    bool processAudioFeatures (float fullRms,
                               float bassRms,
                               float dtSec,
                               const MilkdropAutoConfig& cfg) noexcept
    {
        if (! std::isfinite (fullRms) || fullRms < 0.0f) fullRms = 0.0f;
        if (! std::isfinite (bassRms) || bassRms < 0.0f) bassRms = 0.0f;
        const float dt = std::clamp (std::isfinite (dtSec) ? dtSec : (1.0f / 60.0f), 0.001f, 0.25f);

        // 1) 静音迟滞检测
        if (inSilenceSignal_)
        {
            if (fullRms >= kSilenceExitRms)
            {
                inSilenceSignal_ = false;
                silenceHoldSec_  = 0.0f;
            }
            else
            {
                silenceHoldSec_ += dt;
            }
        }
        else
        {
            if (fullRms < kSilenceEnterRms)
            {
                inSilenceSignal_ = true;
                silenceHoldSec_  = dt;
            }
            else
            {
                silenceHoldSec_ = 0.0f;
            }
        }

        const bool silentNow = inSilenceSignal_ && (silenceHoldSec_ >= kSilenceHoldMin);
        isSilentPaused_ = silentNow;

        if (! silentNow && fullRms >= kSilenceExitRms)
            activeAudioSec_ = std::min (activeAudioSec_ + dt, 60.0f);
        else if (silentNow)
        {
            activeAudioSec_ = 0.0f;
            envPrimed_      = false; // 静音恢复时重新预充包络基线，避免从 0 爬升产生假 Drop / 假 Kick
        }

        // 2) 视觉脉冲衰减 & 冷却递减
        kickFlashAlpha_  = std::max (0.0f, kickFlashAlpha_ - dt * 5.5f);
        dropCooldownSec_ = std::max (0.0f, dropCooldownSec_ - dt);
        kickDebounceSec_ = std::max (0.0f, kickDebounceSec_ - dt);
        songCooldownSec_ = std::max (0.0f, songCooldownSec_ - dt);

        if (! cfg.enabled)
            return false;

        // 3) 音频包络更新（首帧有效信号直接预充快/慢包络，杜绝冷启动虚高比值）
        const float energy = 0.65f * bassRms + 0.35f * fullRms;
        if (! envPrimed_ && ! silentNow && fullRms >= kSilenceExitRms)
        {
            fastEnergy_   = energy;
            slowEnergy_   = energy;
            bassFast_     = bassRms;
            bassSlow_     = bassRms;
            kickSlow_     = bassRms;
            kickPrevBass_ = bassRms;
            envPrimed_    = true;
        }
        else if (! silentNow)
        {
            auto smoothAlpha = [dt] (float tauSec) noexcept -> float
            {
                return 1.0f - std::exp (-dt / std::max (0.001f, tauSec));
            };
            fastEnergy_ += smoothAlpha (0.08f) * (energy  - fastEnergy_);
            slowEnergy_ += smoothAlpha (3.20f) * (energy  - slowEnergy_);
            bassFast_   += smoothAlpha (0.05f) * (bassRms - bassFast_);
            bassSlow_   += smoothAlpha (2.40f) * (bassRms - bassSlow_);
            kickSlow_   += smoothAlpha (0.65f) * (bassRms - kickSlow_);
        }

        // 4) 分模式触发判定
        bool fired = false;
        switch (cfg.mode)
        {
            case MilkdropAutoTriggerMode::kDrop:
            {
                const float s = std::clamp (cfg.dropSensitivity, kMinDropSensitivity, kMaxDropSensitivity);
                const float normS = (s - kMinDropSensitivity) / (kMaxDropSensitivity - kMinDropSensitivity);
                // 灵敏度高 → 较低倍率(1.42x) + 较短冷却(2.2s)；灵敏度低 → 高倍率(2.75x) + 长冷却(6.5s)
                const float ratioThresh = 2.75f + normS * (1.42f - 2.75f);
                const float minLevel    = 0.075f + normS * (0.024f - 0.075f);
                const float cooldownSec = 6.5f   + normS * (2.2f   - 6.5f);

                const float fullRatio = fastEnergy_ / std::max (slowEnergy_, 0.008f);
                const float bassRatio = bassFast_   / std::max (bassSlow_,   0.008f);
                const float peakRatio = std::max (fullRatio, bassRatio / 1.12f);
                dropMeter01_ = std::clamp ((peakRatio - 1.0f) / std::max (0.2f, ratioThresh - 1.0f), 0.0f, 1.0f);

                if (cfg.pauseOnSilence && silentNow)
                    break;

                if (dropCooldownSec_ <= 0.0f
                    && ! silentNow
                    && activeAudioSec_ >= 0.85f
                    && ((fastEnergy_ >= minLevel && fullRatio >= ratioThresh)
                        || (bassFast_ >= minLevel && bassRatio >= ratioThresh * 1.12f)))
                {
                    dropCooldownSec_ = cooldownSec;
                    // 抬高慢包络基线，避免同一段高潮持续期间冷却结束就误二次触发
                    slowEnergy_ = std::max (slowEnergy_, fastEnergy_ * 0.88f);
                    bassSlow_   = std::max (bassSlow_,   bassFast_   * 0.88f);
                    kickFlashAlpha_ = 1.0f;
                    fired = true;
                }
                break;
            }

            case MilkdropAutoTriggerMode::kKick:
            {
                if (cfg.pauseOnSilence && silentNow)
                    break;

                const int targetKicks = std::clamp (cfg.kickCount, kMinKickCount, kMaxKickCount);
                if (! silentNow
                    && kickDebounceSec_ <= 0.0f
                    && bassRms >= 0.032f
                    && bassRms > kickSlow_ * 1.38f
                    && bassRms > kickPrevBass_ * 1.04f)
                {
                    kickDebounceSec_ = 0.22f; // 220ms 消抖（最高支持 ~270 BPM，单次 808 绝不重复计数）
                    kickFlashAlpha_  = 1.0f;
                    ++kickCounter_;
                    if (kickCounter_ >= targetKicks)
                    {
                        kickCounter_ = 0;
                        fired = true;
                    }
                }
                break;
            }

            case MilkdropAutoTriggerMode::kSong:
            {
                const float gapTarget = std::clamp (cfg.songGapSec, kMinSongGapSec, kMaxSongGapSec);
                if (! inSilenceSignal_ && fullRms >= kSilenceExitRms)
                {
                    if (songGapArmed_ && songCooldownSec_ <= 0.0f)
                    {
                        songGapArmed_    = false;
                        songCooldownSec_ = 1.5f;
                        kickFlashAlpha_  = 1.0f;
                        fired = true;
                    }
                    hasHeardAudio_ = true;
                }
                else if (inSilenceSignal_ && hasHeardAudio_ && silenceHoldSec_ >= gapTarget)
                {
                    songGapArmed_ = true;
                }
                break;
            }

            case MilkdropAutoTriggerMode::kTime:
            case MilkdropAutoTriggerMode::kBeat:
            default:
                break;
        }

        kickPrevBass_ = bassRms;
        return fired;
    }

    // 定时模式推进（由 checkAutoMode 按墙钟 dt 调用，兼容无音频帧的静音/离线环境）
    bool advanceTimeTick (float dtSec, const MilkdropAutoConfig& cfg) noexcept
    {
        if (! cfg.enabled || cfg.mode != MilkdropAutoTriggerMode::kTime)
            return false;

        const float dt = std::clamp (std::isfinite (dtSec) ? dtSec : 0.0f, 0.0f, 1.0f);
        if (cfg.pauseOnSilence && isSilentPaused_)
            return false;

        const float target = std::clamp (cfg.intervalSec, kMinIntervalSec, kMaxIntervalSec);
        timeAccumSec_ += dt;
        if (timeAccumSec_ >= target)
        {
            timeAccumSec_ = std::fmod (timeAccumSec_, target);
            return true;
        }
        return false;
    }

    // ---- UI 实时状态只读接口 ----
    bool  isSilentPaused() const noexcept       { return isSilentPaused_; }
    bool  isSongGapArmed() const noexcept       { return songGapArmed_; }
    int   getKickCounter() const noexcept       { return kickCounter_; }
    float getKickFlashAlpha() const noexcept    { return kickFlashAlpha_; }
    float getDropMeter01() const noexcept       { return dropMeter01_; }
    float getDropCooldownSec() const noexcept   { return dropCooldownSec_; }
    float getTimeAccumulatorSec() const noexcept { return timeAccumSec_; }

private:
    float timeAccumSec_    = 0.0f;

    float fastEnergy_      = 0.0f;
    float slowEnergy_      = 0.0f;
    float bassFast_        = 0.0f;
    float bassSlow_        = 0.0f;
    float dropCooldownSec_ = 0.0f;
    float dropMeter01_     = 0.0f;

    float kickSlow_        = 0.0f;
    float kickPrevBass_    = 0.0f;
    float kickDebounceSec_ = 0.0f;
    int   kickCounter_     = 0;
    float kickFlashAlpha_  = 0.0f;

    bool  hasHeardAudio_   = false;
    bool  songGapArmed_    = false;
    float songCooldownSec_ = 0.0f;

    bool  inSilenceSignal_ = false;
    float silenceHoldSec_  = 0.0f;
    bool  isSilentPaused_  = false;
    float activeAudioSec_  = 0.0f;
    bool  envPrimed_       = false;
};
