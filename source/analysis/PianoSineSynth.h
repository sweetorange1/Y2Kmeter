#pragma once

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>

namespace y2k::audio
{

// ==========================================================
// PianoSineSynth —— 扒谱模块钢琴键纯正弦波发声核心（零 JUCE 依赖，无锁音频线程安全）
//
//   · 8 复音纯正弦振荡器（支持快速连点、滑音 glissando 无咔嗒声平滑过渡）；
//   · 双精度相位累加器 + 精确十二平均律（A4 = 440 Hz）；
//   · 4 ms 无爆音起振（Attack）+ 按住恒定持续（Sustain）+ ~180 ms 平滑指数淡出（Release）；
//   · 单音温和响度（~0.20 峰值 ≈ -14 dBFS）+ 复音柔和限幅防削波；
//   · UI 线程通过无锁 SPSC 环形命令队列写入 NoteOn / NoteOff / AllNotesOff，
//     音频线程零分配消费并累加输出到立体声缓冲。
// ==========================================================
class PianoSineSynth
{
public:
    static constexpr int      kMaxVoices   = 8;
    static constexpr uint32_t kCmdCapacity = 64; // 必须为 2 的幂
    static constexpr double   kTwoPi       = 6.283185307179586476925286766559;
    static constexpr float    kVoiceGain   = 0.20f;

    static double midiToFrequencyHz (int midi) noexcept
    {
        return 440.0 * std::pow (2.0, ((double) midi - 69.0) / 12.0);
    }

    PianoSineSynth() noexcept = default;

    // UI 线程调用：触发一个 MIDI 音高（21..108）的正弦波
    void noteOn (int midi, float velocity = 1.0f) noexcept
    {
        if (midi < 0 || midi > 127)
            return;
        const float clampedVel = std::clamp (velocity, 0.05f, 1.5f);
        audible_.store (true, std::memory_order_release);
        pushCmd ({ CmdType::noteOn, midi, clampedVel });
    }

    // UI 线程调用：松开指定 MIDI 音高，进入平滑 Release 淡出
    void noteOff (int midi) noexcept
    {
        if (midi < 0 || midi > 127)
            return;
        pushCmd ({ CmdType::noteOff, midi, 0.0f });
    }

    // UI 线程调用：释放所有正在发声的音符
    void allNotesOff() noexcept
    {
        pushCmd ({ CmdType::allNotesOff, -1, 0.0f });
    }

    // 音频线程或 UI 线程快查：当前是否有待消费命令或活跃发声（无锁）
    bool isAudible() const noexcept
    {
        return audible_.load (std::memory_order_acquire);
    }

    // 离线测试或静音重置使用（调用方确保无并发 renderAdd）
    void reset() noexcept
    {
        cmdRead_.store (0u, std::memory_order_relaxed);
        cmdWrite_.store (0u, std::memory_order_relaxed);
        for (auto& v : voices_)
            v = Voice {};
        voiceCounter_ = 0;
        audible_.store (false, std::memory_order_release);
    }

    // 音频线程调用：将当前活跃正弦波累加到 left（及可选 right）缓冲
    void renderAdd (float* left, float* right, int numSamples, double sampleRate) noexcept
    {
        if (numSamples <= 0 || left == nullptr)
            return;
        if (sampleRate < 8000.0 || ! std::isfinite (sampleRate))
            sampleRate = 48000.0;

        drainCommands (sampleRate);

        bool anyVoiceAlive = false;
        for (const auto& v : voices_)
        {
            if (v.active)
            {
                anyVoiceAlive = true;
                break;
            }
        }

        if (! anyVoiceAlive)
        {
            if (cmdRead_.load (std::memory_order_acquire) == cmdWrite_.load (std::memory_order_acquire))
                audible_.store (false, std::memory_order_release);
            return;
        }

        const float attackInc  = 1.0f / std::max (1.0f, (float) (sampleRate * 0.004)); // 4 ms
        const float releaseMul = std::exp (-1.0f / std::max (1.0f, (float) (sampleRate * 0.055))); // ~250 ms 到 -40 dB

        for (int i = 0; i < numSamples; ++i)
        {
            float mix = 0.0f;
            for (auto& v : voices_)
            {
                if (! v.active)
                    continue;

                if (v.gate)
                {
                    v.env = std::min (1.0f, v.env + attackInc);
                }
                else
                {
                    v.env *= releaseMul;
                    if (v.env < 1.0e-5f)
                    {
                        v.env    = 0.0f;
                        v.active = false;
                        continue;
                    }
                }

                mix += (float) std::sin (v.phase) * v.env * v.gain;
                v.phase += v.phaseInc;
                if (v.phase >= kTwoPi)
                    v.phase -= kTwoPi;
            }

            // 复音柔和限幅，避免快速滑音多音叠加削波
            if (std::abs (mix) > 0.65f)
                mix = 0.65f * std::tanh (mix / 0.65f);

            left[i] += mix;
            if (right != nullptr && right != left)
                right[i] += mix;
        }

        bool stillActive = false;
        for (const auto& v : voices_)
        {
            if (v.active)
            {
                stillActive = true;
                break;
            }
        }
        if (! stillActive
            && cmdRead_.load (std::memory_order_acquire) == cmdWrite_.load (std::memory_order_acquire))
        {
            audible_.store (false, std::memory_order_release);
        }
    }

private:
    enum class CmdType : uint8_t
    {
        noteOn = 0,
        noteOff,
        allNotesOff
    };

    struct Command
    {
        CmdType type     = CmdType::noteOff;
        int     midi     = -1;
        float   velocity = 1.0f;
    };

    struct Voice
    {
        bool     active   = false;
        bool     gate     = false;
        int      midi     = -1;
        double   phase    = 0.0;
        double   phaseInc = 0.0;
        float    env      = 0.0f;
        float    gain     = kVoiceGain;
        uint64_t ageOrder = 0;
    };

    void pushCmd (const Command& c) noexcept
    {
        const uint32_t w    = cmdWrite_.load (std::memory_order_relaxed);
        const uint32_t r    = cmdRead_.load (std::memory_order_acquire);
        const uint32_t next = (w + 1u) & (kCmdCapacity - 1u);
        if (next == r)
            return; // 队列满时丢弃最晚事件，绝不阻塞 UI 线程
        cmds_[w] = c;
        cmdWrite_.store (next, std::memory_order_release);
    }

    void drainCommands (double sampleRate) noexcept
    {
        uint32_t r       = cmdRead_.load (std::memory_order_relaxed);
        const uint32_t w = cmdWrite_.load (std::memory_order_acquire);

        while (r != w)
        {
            const Command c = cmds_[r];
            r = (r + 1u) & (kCmdCapacity - 1u);

            if (c.type == CmdType::allNotesOff)
            {
                for (auto& v : voices_)
                    if (v.active)
                        v.gate = false;
            }
            else if (c.type == CmdType::noteOff)
            {
                for (auto& v : voices_)
                    if (v.active && v.midi == c.midi)
                        v.gate = false;
            }
            else if (c.type == CmdType::noteOn)
            {
                const double inc = kTwoPi * midiToFrequencyHz (c.midi) / sampleRate;

                // 优先复用同音高正在释放的声部（保留连续相位，零爆音平滑重触发）
                Voice* slot = nullptr;
                for (auto& v : voices_)
                {
                    if (v.active && v.midi == c.midi)
                    {
                        slot = &v;
                        break;
                    }
                }
                if (slot == nullptr)
                {
                    for (auto& v : voices_)
                    {
                        if (! v.active)
                        {
                            slot = &v;
                            break;
                        }
                    }
                }
                if (slot == nullptr)
                {
                    // 所有声部都忙：优先抢占最老的已松开声部，否则抢占最老声部
                    Voice* oldestReleasing = nullptr;
                    Voice* oldestAny       = &voices_[0];
                    for (auto& v : voices_)
                    {
                        if (v.ageOrder < oldestAny->ageOrder)
                            oldestAny = &v;
                        if (! v.gate && (oldestReleasing == nullptr || v.ageOrder < oldestReleasing->ageOrder))
                            oldestReleasing = &v;
                    }
                    slot = (oldestReleasing != nullptr) ? oldestReleasing : oldestAny;
                }

                const bool samePitchReuse = (slot->active && slot->midi == c.midi);
                slot->active   = true;
                slot->gate     = true;
                slot->midi     = c.midi;
                slot->phaseInc = inc;
                slot->gain     = kVoiceGain * c.velocity;
                slot->ageOrder = ++voiceCounter_;
                if (! samePitchReuse)
                {
                    slot->phase = 0.0;
                    slot->env   = 0.0f;
                }
            }
        }

        cmdRead_.store (r, std::memory_order_release);
    }

    std::array<Command, kCmdCapacity> cmds_ {};
    std::atomic<uint32_t>             cmdRead_  { 0u };
    std::atomic<uint32_t>             cmdWrite_ { 0u };
    std::atomic<bool>                 audible_  { false };

    std::array<Voice, kMaxVoices> voices_ {};
    uint64_t                      voiceCounter_ = 0;
};

} // namespace y2k::audio
