#pragma once

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>

namespace y2k::audio
{

// ==========================================================
// PianoSineSynth —— 扒谱模块钢琴键发声核心（零 JUCE 依赖，无锁音频线程安全）
//
//   · 默认模式（timbre < 0）：8 复音纯正弦振荡器（A4 = 440 Hz，精确校音）；
//   · 主题限定模式（timbre = 0..17）：18 套匹配视觉主题的乐器/合成器音色
//     （8-bit 脉冲、Win95 OPL3 电钢、WinXP 玻璃铃、DX7 镀铬电钢、液态水银马林巴、
//      温暖毡槌钢琴、水晶玻璃琴、霓虹双锯齿合成器、CRT 电子管三角波、蓝莓 MD 水晶键、
//      午夜 VCD 合唱电钢、海豚甲板水波卡林巴、大头贴八音盒、锐舞 Acid 303、
//      翻盖手机铃声方波、空气波普气泡弹拨、便携 DV 磁带抖动电钢、红线街机 FM 主音）；
//   · 全部音色基频精确锁定十二平均律、防混叠（Nyquist 保护）、无咔嗒包络 + 复音柔和限幅；
//   · UI 线程通过无锁 SPSC 环形命令队列写入 NoteOn / NoteOff / AllNotesOff，
//     音频线程零分配消费并累加输出到立体声缓冲。
// ==========================================================
class PianoSineSynth
{
public:
    static constexpr int      kMaxVoices           = 8;
    static constexpr int      kNumExclusiveTimbres = 18;
    static constexpr uint32_t kCmdCapacity         = 64; // 必须为 2 的幂
    static constexpr double   kTwoPi               = 6.283185307179586476925286766559;
    static constexpr float    kVoiceGain           = 0.20f;

    static double midiToFrequencyHz (int midi) noexcept
    {
        return 440.0 * std::pow (2.0, ((double) midi - 69.0) / 12.0);
    }

    PianoSineSynth() noexcept = default;

    // UI 线程调用：触发一个 MIDI 音高（21..108）发声；timbre < 0 为纯正弦，0..17 为主题限定音色
    void noteOn (int midi, float velocity = 1.0f, int timbre = -1) noexcept
    {
        if (midi < 0 || midi > 127)
            return;
        const float clampedVel = std::clamp (velocity, 0.05f, 1.5f);
        const int clampedTimbre = (timbre >= 0 && timbre < kNumExclusiveTimbres) ? timbre : -1;
        audible_.store (true, std::memory_order_release);
        pushCmd ({ CmdType::noteOn, midi, clampedVel, clampedTimbre });
    }

    // UI 线程调用：松开指定 MIDI 音高，进入平滑 Release 淡出
    void noteOff (int midi) noexcept
    {
        if (midi < 0 || midi > 127)
            return;
        pushCmd ({ CmdType::noteOff, midi, 0.0f, -1 });
    }

    // UI 线程调用：释放所有正在发声的音符
    void allNotesOff() noexcept
    {
        pushCmd ({ CmdType::allNotesOff, -1, 0.0f, -1 });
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

    // 音频线程调用：将当前活跃声部累加到 left（及可选 right）缓冲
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

        const double dt        = 1.0 / sampleRate;
        const double nyqLimit  = sampleRate * 0.42;
        const float attackInc  = 1.0f / std::max (1.0f, (float) (sampleRate * 0.004)); // 4 ms
        const float releaseMul = std::exp (-1.0f / std::max (1.0f, (float) (sampleRate * 0.055))); // ~250 ms 到 -40 dB

        auto hWeight = [nyqLimit] (double f, double mult) noexcept -> float
        {
            const double hf = f * mult;
            if (hf >= nyqLimit) return 0.0f;
            const double fadeStart = nyqLimit * 0.80;
            if (hf <= fadeStart) return 1.0f;
            return (float) ((nyqLimit - hf) / (nyqLimit - fadeStart));
        };

        for (int i = 0; i < numSamples; ++i)
        {
            float mixL = 0.0f;
            float mixR = 0.0f;
            for (auto& v : voices_)
            {
                if (! v.active)
                    continue;

                const float vAttack = (v.timbre == 6) ? (attackInc * 0.25f) // Liquid Glass: softer 16ms crystal bloom
                                    : (v.timbre == 14) ? (attackInc * 1.4f) // Flip Phone: crisp piezo gate
                                    : attackInc;

                if (v.gate)
                {
                    v.env = std::min (1.0f, v.env + vAttack);
                }
                else
                {
                    const float vRel = (v.timbre == 2 || v.timbre == 6 || v.timbre == 12)
                                           ? std::exp (-1.0f / std::max (1.0f, (float) (sampleRate * 0.095)))
                                           : releaseMul;
                    v.env *= vRel;
                    if (v.env < 1.0e-5f)
                    {
                        v.env    = 0.0f;
                        v.active = false;
                        continue;
                    }
                }

                float sL = 0.0f;
                float sR = 0.0f;

                if (v.timbre < 0)
                {
                    // 默认普通模式：精确纯正弦波（保持零漂移兼容）
                    sL = sR = (float) std::sin (v.phase);
                    v.phase += v.phaseInc;
                    if (v.phase >= kTwoPi)
                        v.phase -= kTwoPi;
                }
                else
                {
                    const float t  = (float) v.ageSec;
                    const double f = v.freqHz;
                    const double p = v.phase;
                    const double q = v.phase2;
                    double pitchMul = 1.0;
                    double detuneMul = 1.0024;

                    switch (v.timbre)
                    {
                        case 0: // Pixel Classic: 8-bit NES 25% pulse + triangle sub
                        {
                            const float vib = (t > 0.11f) ? (0.0040f * std::min (1.0f, (t - 0.11f) * 6.0f) * std::sin (t * 37.7f)) : 0.0f;
                            pitchMul = 1.0 + (double) vib;
                            float pulse = 0.0f;
                            static constexpr float kPulse25[6] = { 0.7071f, 0.5000f, 0.2357f, 0.0f, -0.1414f, -0.1667f };
                            for (int k = 1; k <= 6; ++k)
                            {
                                const float w = hWeight (f, (double) k);
                                if (w > 0.0f && kPulse25[k - 1] != 0.0f)
                                    pulse += w * kPulse25[k - 1] * (float) std::sin ((double) k * p);
                            }
                            const float tri = (float) std::sin (p) - (1.0f / 9.0f) * hWeight (f, 3.0) * (float) std::sin (3.0 * p);
                            const float shape = 0.44f + 0.56f * std::exp (-t * 7.2f);
                            const float out = (0.72f * pulse + 0.36f * tri) * shape;
                            sL = sR = out;
                            break;
                        }
                        case 1: // Classic Desktop: Win95 OPL3 / GM Electric Piano
                        {
                            const float idx = 1.45f * std::exp (-t * 4.8f) + 0.22f;
                            const float bell = 0.16f * std::exp (-t * 26.0f) * hWeight (f, 7.0) * (float) std::sin (7.0 * p);
                            const float core = (float) std::sin (p + (double) idx * std::sin (p)) + bell;
                            const float shape = 0.36f + 0.64f * std::exp (-t * 2.4f);
                            const float trem = 0.11f * std::sin (t * 26.4f);
                            sL = core * shape * (1.0f + trem);
                            sR = core * shape * (1.0f - trem);
                            break;
                        }
                        case 2: // Luna Desktop: Frutiger Aero WinXP glassy chime pad
                        {
                            detuneMul = 1.0022;
                            const float idx = 1.25f * std::exp (-t * 5.2f) + 0.14f;
                            const float c1 = (float) std::sin (p + (double) idx * std::sin (2.0 * p));
                            const float c2 = (float) std::sin (q + (double) (idx * 0.85f) * std::sin (2.0 * q));
                            const float air = 0.22f * hWeight (f, 2.0) * (float) std::sin (2.0 * p);
                            const float shape = 0.34f + 0.66f * std::exp (-t * 2.6f);
                            sL = (0.64f * c1 + 0.26f * c2 + air) * shape;
                            sR = (0.26f * c1 + 0.64f * c2 + air) * shape;
                            break;
                        }
                        case 3: // Mirror Silver: DX7 bright chrome FM tine
                        {
                            detuneMul = 1.0020;
                            const float idx = 2.05f * std::exp (-t * 6.8f) + 0.20f;
                            const float tine = (float) std::sin (p + (double) idx * std::sin (3.0 * p));
                            const float ping = 0.18f * std::exp (-t * 22.0f) * hWeight (f, 7.0) * (float) std::sin (7.0 * p);
                            const float body = (float) std::sin (q);
                            const float shape = 0.32f + 0.68f * std::exp (-t * 3.0f);
                            sL = (0.66f * tine + 0.28f * body + ping) * shape;
                            sR = (0.58f * tine + 0.36f * body + ping * 0.85f) * shape;
                            break;
                        }
                        case 4: // Liquid Mercury: resonant liquid metallic mallet
                        {
                            detuneMul = 1.0030;
                            const float idx = 2.15f * std::exp (-t * 8.5f) + 0.10f;
                            const float shimmer = 0.0028f * std::sin (t * 22.6f);
                            pitchMul = 1.0 + (double) shimmer;
                            const float m1 = (float) std::sin (p + (double) idx * std::sin (2.756 * p));
                            const float m2 = (float) std::sin (q + (double) (idx * 0.7f) * std::sin (2.0 * q));
                            const float shape = 0.30f + 0.70f * std::exp (-t * 3.1f);
                            sL = (0.68f * m1 + 0.28f * m2) * shape;
                            sR = (0.28f * m1 + 0.68f * m2) * shape;
                            break;
                        }
                        case 5: // Paper White: warm soft studio felt acoustic piano
                        {
                            const float h1 = (float) std::sin (p);
                            const float h2 = 0.42f * hWeight (f, 2.0) * std::exp (-t * 2.4f) * (float) std::sin (2.0 * p);
                            const float h3 = 0.20f * hWeight (f, 3.0) * std::exp (-t * 4.2f) * (float) std::sin (3.0 * p);
                            const float h4 = 0.09f * hWeight (f, 4.0) * std::exp (-t * 6.5f) * (float) std::sin (4.0 * p);
                            const float h5 = 0.04f * hWeight (f, 5.0) * std::exp (-t * 9.0f) * (float) std::sin (5.0 * p);
                            const float shape = 0.25f + 0.75f * std::exp (-t * 2.2f);
                            const float out = (h1 + h2 + h3 + h4 + h5) * 0.76f * shape;
                            sL = sR = out;
                            break;
                        }
                        case 6: // Liquid Glass: singing crystal bowl / glass harmonica
                        {
                            detuneMul = 1.0018;
                            const float o1 = (float) std::sin (p);
                            const float o2 = 0.26f * hWeight (f, 2.0) * (float) std::sin (2.0 * q);
                            const float o3 = 0.14f * hWeight (f, 3.0) * std::exp (-t * 3.0f) * (float) std::sin (3.008 * p);
                            const float o4 = 0.08f * hWeight (f, 5.0) * std::exp (-t * 5.0f) * (float) std::sin (4.992 * q);
                            const float shape = 0.48f + 0.52f * std::exp (-t * 1.4f);
                            sL = (0.72f * o1 + o2 + o3) * shape;
                            sR = (0.72f * (float) std::sin (q) + o2 * 0.9f + o4) * shape;
                            break;
                        }
                        case 7: // Neon Cyber: synthwave detuned dual-saw polysynth
                        {
                            detuneMul = 1.0046;
                            auto sawAt = [&] (double ph) noexcept
                            {
                                float acc = 0.0f;
                                for (int k = 1; k <= 7; ++k)
                                {
                                    const float w = hWeight (f, (double) k);
                                    if (w > 0.0f)
                                        acc += w * (1.0f / (float) k) * (float) std::sin ((double) k * ph);
                                }
                                return acc * 0.62f;
                            };
                            const float rawL = sawAt (p) * 0.75f + sawAt (q) * 0.35f;
                            const float rawR = sawAt (q) * 0.75f + sawAt (p) * 0.35f;
                            const double cutHz = std::min (nyqLimit * 0.9, f * (2.2 + 5.2 * (double) std::exp (-t * 6.5f)));
                            const float alpha = std::clamp ((float) (kTwoPi * cutHz * dt / (1.0 + kTwoPi * cutHz * dt)), 0.02f, 0.95f);
                            v.lpStateL += alpha * (rawL - v.lpStateL);
                            v.lpStateR += alpha * (rawR - v.lpStateR);
                            const float shape = 0.52f + 0.48f * std::exp (-t * 2.5f);
                            sL = v.lpStateL * 1.25f * shape;
                            sR = v.lpStateR * 1.25f * shape;
                            break;
                        }
                        case 8: // CRT Terminal: vintage analog lab triangle-sine + warm tube 3rd
                        {
                            const float sin1 = (float) std::sin (p);
                            const float tri  = sin1 - (1.0f / 9.0f) * hWeight (f, 3.0) * (float) std::sin (3.0 * p)
                                             + (1.0f / 25.0f) * hWeight (f, 5.0) * (float) std::sin (5.0 * p);
                            const float tube = 0.09f * hWeight (f, 3.0) * (float) std::sin (3.0 * p);
                            const float ping = 0.14f * std::exp (-t * 48.0f) * hWeight (f, 2.0) * (float) std::sin (2.0 * p);
                            const float out  = (0.64f * sin1 + 0.34f * tri + tube + ping);
                            sL = sR = out;
                            break;
                        }
                        case 9: // Blueberry MD: 2000s MiniDisc glossy J-Pop crystal FM keys
                        {
                            detuneMul = 1.0028;
                            const float idx = 1.65f * std::exp (-t * 6.8f) + 0.18f;
                            const float k1 = (float) std::sin (p + (double) idx * std::sin (2.0 * p));
                            const float k2 = (float) std::sin (q + (double) (idx * 0.8f) * std::sin (2.0 * q));
                            const float sparkle = 0.20f * std::exp (-t * 14.0f) * hWeight (f, 4.0) * (float) std::sin (4.0 * p);
                            const float shape = 0.34f + 0.66f * std::exp (-t * 2.8f);
                            sL = (0.62f * k1 + 0.28f * k2 + sparkle) * shape;
                            sR = (0.28f * k1 + 0.62f * k2 + sparkle * 0.9f) * shape;
                            break;
                        }
                        case 10: // Midnight VCD: 90s karaoke VCD / SC-88 warm chorus EP
                        {
                            detuneMul = 1.0032;
                            const float vib = 0.0025f * std::sin (t * 28.5f);
                            pitchMul = 1.0 + (double) vib;
                            const float idx = 1.10f * std::exp (-t * 3.5f) + 0.32f;
                            const float ep1 = (float) std::sin (p + (double) idx * std::sin (p));
                            const float ep2 = (float) std::sin (q + (double) (idx * 0.9f) * std::sin (q));
                            const float oct = 0.14f * hWeight (f, 2.0) * (float) std::sin (2.0 * p);
                            const float shape = 0.42f + 0.58f * std::exp (-t * 2.0f);
                            sL = (0.62f * ep1 + 0.32f * ep2 + oct) * shape;
                            sR = (0.32f * ep1 + 0.62f * ep2 + oct) * shape;
                            break;
                        }
                        case 11: // Dolphin Deck: Frutiger Aero aqua marimba / ocean kalimba
                        {
                            detuneMul = 1.0025;
                            const float body = (float) std::sin (p);
                            const float bar  = 0.42f * std::exp (-t * 16.0f) * hWeight (f, 4.0) * (float) std::sin (4.0 * p);
                            const float aqua = 0.22f * std::exp (-t * 8.5f) * hWeight (f, 2.0) * (float) std::sin (2.0 * q);
                            const float shape = 0.24f + 0.76f * std::exp (-t * 4.2f);
                            sL = (0.76f * body + bar + aqua * 0.8f) * shape;
                            sR = (0.76f * (float) std::sin (q) + bar * 0.85f + aqua) * shape;
                            break;
                        }
                        case 12: // Purikura: kawaii music box / toy celesta
                        {
                            detuneMul = 1.0016;
                            const float base = (float) std::sin (p);
                            const float h2   = 0.30f * std::exp (-t * 7.0f) * hWeight (f, 2.0) * (float) std::sin (2.0 * p);
                            const float h3   = 0.16f * std::exp (-t * 11.0f) * hWeight (f, 3.0) * (float) std::sin (3.0 * q);
                            const float tine = 0.34f * std::exp (-t * 20.0f) * hWeight (f, 2.756) * (float) std::sin (2.756 * p);
                            const float shape = 0.22f + 0.78f * std::exp (-t * 3.4f);
                            sL = (0.70f * base + h2 + tine) * shape;
                            sR = (0.70f * (float) std::sin (q) + h2 * 0.9f + h3 + tine * 0.85f) * shape;
                            break;
                        }
                        case 13: // B1 Rave: 90s underground acid 303 / rave stab
                        {
                            float raw = 0.0f;
                            for (int k = 1; k <= 7; ++k)
                            {
                                const float w = hWeight (f, (double) k);
                                if (w > 0.0f)
                                {
                                    const float sawC = 0.55f / (float) k;
                                    const float sqC  = (k % 2 == 1) ? (0.45f / (float) k) : 0.0f;
                                    raw += w * (sawC + sqC) * (float) std::sin ((double) k * p);
                                }
                            }
                            const double cutHz = std::min (nyqLimit * 0.9, f * (1.8 + 7.5 * (double) std::exp (-t * 10.5f)));
                            const float alpha = std::clamp ((float) (kTwoPi * cutHz * dt / (1.0 + kTwoPi * cutHz * dt)), 0.02f, 0.96f);
                            v.lpStateL += alpha * (raw - v.lpStateL);
                            // Mild acid resonance accent around 2nd/3rd harmonic during attack sweep
                            const float res = 0.22f * std::exp (-t * 9.5f) * hWeight (f, 3.0) * (float) std::sin (3.0 * p);
                            const float shape = 0.38f + 0.62f * std::exp (-t * 4.5f);
                            const float out = std::tanh ((v.lpStateL * 1.4f + res) * 1.15f) * shape;
                            sL = sR = out;
                            break;
                        }
                        case 14: // Flip Phone: 2000s Nokia/cellular polyphonic piezo square
                        {
                            float sq = 0.0f;
                            for (int k = 1; k <= 7; k += 2)
                            {
                                const float w = hWeight (f, (double) k);
                                if (w > 0.0f)
                                    sq += w * (1.0f / (float) k) * (float) std::sin ((double) k * p);
                            }
                            const float piezo = 0.14f * std::exp (-t * 28.0f) * hWeight (f, 4.0) * (float) std::sin (4.0 * p);
                            const float shape = 0.55f + 0.45f * std::exp (-t * 8.0f);
                            const float out = (sq * 0.78f + piezo) * shape;
                            sL = sR = out;
                            break;
                        }
                        case 15: // Air Pop: bouncy bubble-pop upward blip pluck
                        {
                            detuneMul = 1.0022;
                            const float blip = 0.018f * std::exp (-t * 85.0f); // crisp 12ms upward bubble pop
                            pitchMul = 1.0 + (double) blip;
                            const float sin1 = (float) std::sin (p);
                            const float sin2 = 0.26f * std::exp (-t * 12.0f) * hWeight (f, 2.0) * (float) std::sin (2.0 * p);
                            const float sin3 = 0.12f * std::exp (-t * 18.0f) * hWeight (f, 3.0) * (float) std::sin (3.0 * q);
                            const float shape = 0.30f + 0.70f * std::exp (-t * 5.2f);
                            sL = (0.80f * sin1 + sin2) * shape;
                            sR = (0.80f * (float) std::sin (q) + sin2 * 0.85f + sin3) * shape;
                            break;
                        }
                        case 16: // Mini DV: lo-fi analog VHS/tape-warbled Rhodes
                        {
                            const float wow = 0.0045f * std::sin (t * 10.8f) + 0.0014f * std::sin (t * 31.0f);
                            pitchMul = 1.0 + (double) wow;
                            const float idx = 0.85f * std::exp (-t * 4.2f) + 0.14f;
                            const float raw = (float) std::sin (p + (double) idx * std::sin (p))
                                            + 0.12f * hWeight (f, 2.0) * std::exp (-t * 5.0f) * (float) std::sin (2.0 * p);
                            const double cutHz = std::min (nyqLimit * 0.85, std::max (900.0, f * 3.0));
                            const float alpha = std::clamp ((float) (kTwoPi * cutHz * dt / (1.0 + kTwoPi * cutHz * dt)), 0.02f, 0.90f);
                            v.lpStateL += alpha * (raw - v.lpStateL);
                            const float shape = 0.38f + 0.62f * std::exp (-t * 2.5f);
                            sL = sR = v.lpStateL * shape;
                            break;
                        }
                        case 17: // Redline 02: arcade racing turbo FM synth lead
                        default:
                        {
                            detuneMul = 1.0038;
                            const float idx = 2.25f * std::exp (-t * 6.0f) + 0.58f;
                            const float l1 = (float) std::sin (p + (double) idx * std::sin (2.0 * p));
                            const float l2 = (float) std::sin (q + (double) (idx * 0.85f) * std::sin (2.0 * q));
                            const float bite = 0.22f * hWeight (f, 2.0) * (float) std::sin (2.0 * p);
                            const float shape = 0.48f + 0.52f * std::exp (-t * 3.2f);
                            sL = std::tanh ((0.65f * l1 + 0.26f * l2 + bite) * 1.05f) * shape;
                            sR = std::tanh ((0.26f * l1 + 0.65f * l2 + bite) * 1.05f) * shape;
                            break;
                        }
                    }

                    v.phase  += v.phaseInc * pitchMul;
                    v.phase2 += v.phaseInc * pitchMul * detuneMul;
                    if (v.phase >= kTwoPi)  v.phase  -= kTwoPi;
                    if (v.phase2 >= kTwoPi) v.phase2 -= kTwoPi;
                    v.ageSec += dt;
                }

                mixL += sL * v.env * v.gain;
                mixR += sR * v.env * v.gain;
            }

            // 复音柔和限幅，避免快速滑音多音叠加削波
            if (std::abs (mixL) > 0.65f)
                mixL = 0.65f * std::tanh (mixL / 0.65f);
            if (std::abs (mixR) > 0.65f)
                mixR = 0.65f * std::tanh (mixR / 0.65f);

            if (right != nullptr && right != left)
            {
                left[i]  += mixL;
                right[i] += mixR;
            }
            else
            {
                left[i] += 0.5f * (mixL + mixR);
            }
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
        int     timbre   = -1;
    };

    struct Voice
    {
        bool     active   = false;
        bool     gate     = false;
        int      midi     = -1;
        int      timbre   = -1;
        double   freqHz   = 440.0;
        double   phase    = 0.0;
        double   phase2   = 0.0;
        double   phaseInc = 0.0;
        double   ageSec   = 0.0;
        float    env      = 0.0f;
        float    gain     = kVoiceGain;
        float    lpStateL = 0.0f;
        float    lpStateR = 0.0f;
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
                const double hz  = midiToFrequencyHz (c.midi);
                const double inc = kTwoPi * hz / sampleRate;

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

                const bool samePitchReuse = (slot->active && slot->midi == c.midi && slot->timbre == c.timbre);
                slot->active   = true;
                slot->gate     = true;
                slot->midi     = c.midi;
                slot->timbre   = c.timbre;
                slot->freqHz   = hz;
                slot->phaseInc = inc;
                slot->gain     = kVoiceGain * c.velocity;
                slot->ageOrder = ++voiceCounter_;
                slot->ageSec   = 0.0;
                if (! samePitchReuse)
                {
                    slot->phase    = 0.0;
                    slot->phase2   = 0.0;
                    slot->env      = 0.0f;
                    slot->lpStateL = 0.0f;
                    slot->lpStateR = 0.0f;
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
