#include "AudioDumpRecorder.h"

#include <algorithm>
#include <chrono>
#include <cmath>

namespace
{
constexpr const char* kEnableEnv = "Y2K_AUDIO_DUMP";
constexpr const char* kDirEnv    = "Y2K_AUDIO_DUMP_DIR";

juce::String routeFileName (AudioDumpRecorder::Route route)
{
    return route == AudioDumpRecorder::Route::microphone ? "mic_f32le.raw" : "output_f32le.raw";
}

double safeRmsDbfs (double sumSq, uint64_t n) noexcept
{
    if (n == 0 || ! std::isfinite (sumSq) || sumSq <= 0.0)
        return -160.0;
    const double rms = std::sqrt (sumSq / (double) n);
    if (! std::isfinite (rms) || rms <= 1.0e-12)
        return -160.0;
    return 20.0 * std::log10 (rms);
}
} // namespace

AudioDumpRecorder& AudioDumpRecorder::instance()
{
    static AudioDumpRecorder g;
    return g;
}

AudioDumpRecorder::AudioDumpRecorder()
{
    configureFromEnvironment();
}

AudioDumpRecorder::~AudioDumpRecorder()
{
    stopWriter.store (true, std::memory_order_release);
    writerCv.notify_all();
    // DLL_PROCESS_DETACH LdrpLoaderLock safety: never join inside static singleton destructor.
    if (writerThread.joinable())
    {
        writerThread.detach();
        return;
    }

    if (micState.rawFile != nullptr)
    {
        std::fclose (micState.rawFile);
        micState.rawFile = nullptr;
    }
    if (outState.rawFile != nullptr)
    {
        std::fclose (outState.rawFile);
        outState.rawFile = nullptr;
    }
}

std::FILE* AudioDumpRecorder::openBinaryWrite (const juce::File& file) noexcept
{
#if JUCE_WINDOWS
    return _wfopen (file.getFullPathName().toWideCharPointer(), L"wb");
#else
    return std::fopen (file.getFullPathName().toRawUTF8(), "wb");
#endif
}

void AudioDumpRecorder::configureFromEnvironment()
{
    if (configured.load (std::memory_order_acquire))
        return;

    const std::lock_guard<std::mutex> lk (ioMutex);
    if (configured.load (std::memory_order_relaxed))
        return;

    const juce::String flag = juce::SystemStats::getEnvironmentVariable (kEnableEnv, {}).trim();
    const bool on = flag == "1" || flag.equalsIgnoreCase ("true") || flag.equalsIgnoreCase ("yes");
    if (! on)
    {
        enabled.store (false, std::memory_order_release);
        configured.store (true, std::memory_order_release);
        return;
    }

    const juce::String customDir = juce::SystemStats::getEnvironmentVariable (kDirEnv, {}).trim();
    if (customDir.isNotEmpty())
        sessionDir = juce::File (customDir);
    else
        sessionDir = juce::File::getSpecialLocation (juce::File::userHomeDirectory)
                         .getChildFile ("Y2Kmeter_AudioDump");

    const auto stamp = juce::Time::getCurrentTime().formatted ("%Y%m%d_%H%M%S");
    sessionDir = sessionDir.getChildFile ("session_" + stamp);
    sessionDir.createDirectory();

    micState.fifoInterleaved.assign ((size_t) kFifoCapacityFrames * 2u, 0.0f);
    outState.fifoInterleaved.assign ((size_t) kFifoCapacityFrames * 2u, 0.0f);
    micState.fifo.reset();
    outState.fifo.reset();

    micState.fileName = routeFileName (Route::microphone);
    outState.fileName = routeFileName (Route::output);
    micState.rawFile  = openBinaryWrite (sessionDir.getChildFile (micState.fileName));
    outState.rawFile  = openBinaryWrite (sessionDir.getChildFile (outState.fileName));

    stopWriter.store (false, std::memory_order_release);
    enabled.store (true, std::memory_order_release);
    configured.store (true, std::memory_order_release);

    writerThread = std::thread ([this]() { workerLoop(); });
}

void AudioDumpRecorder::push (Route route,
                              const float* left,
                              const float* right,
                              int numSamples,
                              double sampleRate) noexcept
{
    if (! enabled.load (std::memory_order_acquire)
        || left == nullptr || right == nullptr || numSamples <= 0)
        return;

    auto& st = (route == Route::microphone) ? micState : outState;
    if (st.fifoInterleaved.empty())
        return;

    if (sampleRate > 0.0 && std::isfinite (sampleRate))
        st.latestSampleRate.store (sampleRate, std::memory_order_relaxed);

    const int wanted = juce::jmin (numSamples, kFifoCapacityFrames - 1);
    int start1 = 0, size1 = 0, start2 = 0, size2 = 0;
    st.fifo.prepareToWrite (wanted, start1, size1, start2, size2);

    float* dst = st.fifoInterleaved.data();
    for (int i = 0; i < size1; ++i)
    {
        const float l = std::isfinite (left[i])  ? left[i]  : 0.0f;
        const float r = std::isfinite (right[i]) ? right[i] : 0.0f;
        const size_t idx = (size_t) (start1 + i) * 2u;
        dst[idx]     = l;
        dst[idx + 1] = r;
    }
    for (int i = 0; i < size2; ++i)
    {
        const float l = std::isfinite (left[size1 + i])  ? left[size1 + i]  : 0.0f;
        const float r = std::isfinite (right[size1 + i]) ? right[size1 + i] : 0.0f;
        const size_t idx = (size_t) (start2 + i) * 2u;
        dst[idx]     = l;
        dst[idx + 1] = r;
    }

    const int total = size1 + size2;
    if (total > 0)
        st.fifo.finishedWrite (total);
}

void AudioDumpRecorder::workerLoop()
{
    while (! stopWriter.load (std::memory_order_acquire))
    {
        {
            std::unique_lock<std::mutex> lk (ioMutex);
            writerCv.wait_for (lk, std::chrono::milliseconds (15),
                               [this]() { return stopWriter.load (std::memory_order_acquire); });
            drainAllStreamsLocked();
        }
    }
}

void AudioDumpRecorder::drainAllStreamsLocked()
{
    drainStreamLocked (micState);
    drainStreamLocked (outState);
}

void AudioDumpRecorder::drainStreamLocked (StreamState& state)
{
    const double sr = state.latestSampleRate.load (std::memory_order_relaxed);
    if (sr > 0.0)
        state.stats.sampleRate = sr;

    for (;;)
    {
        const int ready = state.fifo.getNumReady();
        if (ready <= 0)
            break;

        int start1 = 0, size1 = 0, start2 = 0, size2 = 0;
        state.fifo.prepareToRead (juce::jmin (ready, 8192), start1, size1, start2, size2);

        auto processSpan = [&] (int startFrame, int count)
        {
            if (count <= 0)
                return;
            const float* src = state.fifoInterleaved.data() + (size_t) startFrame * 2u;
            for (int i = 0; i < count; ++i)
            {
                const float l = src[(size_t) i * 2u];
                const float r = src[(size_t) i * 2u + 1u];
                const double al = std::abs ((double) l);
                const double ar = std::abs ((double) r);
                state.stats.peakAbs = std::max (state.stats.peakAbs, std::max (al, ar));
                state.stats.sumSqL += (double) l * (double) l;
                state.stats.sumSqR += (double) r * (double) r;
                if (al >= 0.999) ++state.stats.clippedSamples;
                if (ar >= 0.999) ++state.stats.clippedSamples;
            }
            state.stats.frames += (uint64_t) count;
            if (state.rawFile != nullptr)
                std::fwrite (src, sizeof (float) * 2u, (size_t) count, state.rawFile);
        };

        processSpan (start1, size1);
        processSpan (start2, size2);
        state.fifo.finishedRead (size1 + size2);
    }
}

juce::File AudioDumpRecorder::getSessionDirectory() const
{
    const std::lock_guard<std::mutex> lk (ioMutex);
    return sessionDir;
}

void AudioDumpRecorder::writeSummaryToDiskLocked() const
{
    if (! sessionDir.isDirectory())
        return;

    juce::String s;
    s << "audio_dump_version=1\n";

    auto append = [&s] (const StreamState& st, const char* key)
    {
        const double dbL = safeRmsDbfs (st.stats.sumSqL, st.stats.frames);
        const double dbR = safeRmsDbfs (st.stats.sumSqR, st.stats.frames);
        s << key << ".file=" << st.fileName << "\n";
        s << key << ".frames=" << (juce::int64) st.stats.frames << "\n";
        s << key << ".samplerate=" << st.stats.sampleRate << "\n";
        s << key << ".peak_abs=" << st.stats.peakAbs << "\n";
        s << key << ".clipped_samples=" << (juce::int64) st.stats.clippedSamples << "\n";
        s << key << ".rms_dbfs_L=" << dbL << "\n";
        s << key << ".rms_dbfs_R=" << dbR << "\n";
    };

    append (micState, "microphone");
    append (outState, "output");

    const auto summary = sessionDir.getChildFile ("summary.txt");
    if (std::FILE* fp = openBinaryWrite (summary))
    {
        const auto utf8Bytes = (size_t) s.getNumBytesAsUTF8();
        if (utf8Bytes > 0)
            std::fwrite (s.toRawUTF8(), 1, utf8Bytes, fp);
        std::fclose (fp);
    }
}

void AudioDumpRecorder::flushSummary()
{
    if (! enabled.load (std::memory_order_acquire))
        return;

    stopWriter.store (true, std::memory_order_release);
    writerCv.notify_all();
    if (writerThread.joinable() && writerThread.get_id() != std::this_thread::get_id())
        writerThread.join();

    const std::lock_guard<std::mutex> lk (ioMutex);
    drainAllStreamsLocked();
    if (micState.rawFile != nullptr) std::fflush (micState.rawFile);
    if (outState.rawFile != nullptr) std::fflush (outState.rawFile);
    writeSummaryToDiskLocked();
}
