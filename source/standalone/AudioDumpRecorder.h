#pragma once

#include <JuceHeader.h>
#include <atomic>
#include <condition_variable>
#include <cstdio>
#include <mutex>
#include <thread>
#include <vector>

class AudioDumpRecorder
{
public:
    enum class Route
    {
        microphone,
        output
    };

    static AudioDumpRecorder& instance();

    void configureFromEnvironment();
    bool isEnabled() const noexcept { return enabled.load (std::memory_order_acquire); }

    // Real-time lock-free SPSC push: zero heap allocations, zero SpinLock, zero disk I/O on audio thread.
    void push (Route route,
               const float* left,
               const float* right,
               int numSamples,
               double sampleRate) noexcept;

    void flushSummary();
    juce::File getSessionDirectory() const;

private:
    AudioDumpRecorder();
    ~AudioDumpRecorder();

    static constexpr int kFifoCapacityFrames = 1 << 18; // 262,144 stereo frames (~1.36s @ 192 kHz)

    struct StreamStats
    {
        uint64_t frames = 0;
        uint64_t clippedSamples = 0;
        double peakAbs = 0.0;
        double sumSqL = 0.0;
        double sumSqR = 0.0;
        double sampleRate = 0.0;
    };

    struct StreamState
    {
        juce::AbstractFifo fifo { kFifoCapacityFrames };
        std::vector<float> fifoInterleaved;
        std::atomic<double> latestSampleRate { 0.0 };

        std::FILE* rawFile = nullptr;
        StreamStats stats;
        juce::String fileName;
    };

    void workerLoop();
    void drainAllStreamsLocked();
    void drainStreamLocked (StreamState& state);
    void writeSummaryToDiskLocked() const;
    static std::FILE* openBinaryWrite (const juce::File& file) noexcept;

    mutable std::mutex ioMutex;
    std::condition_variable writerCv;
    std::thread writerThread;

    std::atomic<bool> enabled    { false };
    std::atomic<bool> configured { false };
    std::atomic<bool> stopWriter { false };

    juce::File sessionDir;
    StreamState micState;
    StreamState outState;
};
