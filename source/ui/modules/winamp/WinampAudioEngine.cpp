#include "source/ui/modules/winamp/WinampAudioEngine.h"
#include "source/steam/Y2KSteam.h"
#if defined(Y2K_PETJAM_INTEGRATED)
 #include "source/PetJamProfile.h"
#endif

#include <algorithm>
#include <cmath>
#include <cstring>
#include <mutex>
#include <random>

#if JUCE_WINDOWS
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #ifndef WIN32_LEAN_AND_MEAN
  #define WIN32_LEAN_AND_MEAN
 #endif
 #include <windows.h>
 #include <objbase.h>
 #include <mfapi.h>
 #include <mfidl.h>
 #include <mfreadwrite.h>
 #include <mferror.h>
 #include <propsys.h>
#endif

namespace y2k::winamp
{

namespace
{
    constexpr float kTwoPi = 6.28318530717958647692f;
    constexpr float kEqMinDb = -12.0f;
    constexpr float kEqMaxDb =  12.0f;
    constexpr int   kVisRingSize = 2048;
    constexpr int   kVisRingMask = kVisRingSize - 1;
    constexpr const char* kBundledDemoMp3FileName = "Toshiki Kadomatsu - Weekend Fly To The Sun.mp3";
    constexpr const char* kSteamDemoMp3FileName = "Millennium CRT Showroom.mp3";

    juce::File installedDemo (const char* name)
    {
        auto root = juce::File::getSpecialLocation (juce::File::currentExecutableFile).getParentDirectory();
       #if JUCE_MAC
        // The Steam app keeps assets in Contents/Resources, even when launched
        // offline. Unbundled command-line tests use the directory by the binary.
        if (y2k::steam::backendLinked() && root.getFileName() == "MacOS")
            root = root.getParentDirectory().getChildFile ("Resources");
       #endif
        return root.getChildFile ("assets/winamp_demo").getChildFile (name);
    }

    float clampEqDb (float db) noexcept
    {
        return juce::jlimit (kEqMinDb, kEqMaxDb, db);
    }

    float dbToLinear (float db) noexcept
    {
        return std::pow (10.0f, db * 0.05f);
    }

    juce::String cleanDisplayName (const juce::File& f, const juce::StringPairArray& meta)
    {
        auto pickMeta = [&meta] (std::initializer_list<const char*> keys) -> juce::String
        {
            for (const char* k : keys)
            {
                auto v = meta.getValue (k, {}).trim();
                if (v.isNotEmpty())
                    return v;
            }
            return {};
        };

        const auto artist = pickMeta ({ "artist", "ARTIST", "Artist", "TPE1", "IART" });
        const auto title  = pickMeta ({ "title",  "TITLE",  "Title",  "TIT2", "INAM" });

        if (artist.isNotEmpty() && title.isNotEmpty())
            return artist + " - " + title;
        if (title.isNotEmpty())
            return title;

        return f.getFileNameWithoutExtension().replaceCharacter ('_', ' ');
    }

    void collectAudioFilesRecursive (const juce::File& item,
                                     juce::Array<juce::File>& out,
                                     int maxDepth)
    {
        if (item.isDirectory())
        {
            if (maxDepth <= 0)
                return;

            juce::Array<juce::File> children;
            item.findChildFiles (children, juce::File::findFilesAndDirectories, false);
            children.sort();
            for (const auto& c : children)
                collectAudioFilesRecursive (c, out, maxDepth - 1);
            return;
        }

        if (WinampAudioEngine::isSupportedAudioFile (item)
            || (WinampAudioEngine::isLikelyAudioOrPlaylistFile (item)
                && ! WinampAudioEngine::isPlaylistFile (item)))
            out.add (item);
    }

#if JUCE_WINDOWS
    // ========================================================================
    // Native Windows Media Foundation AudioFormat (Zero External Link Libs)
    //   Dynamically loads mfplat.dll + mfreadwrite.dll (+ shlwapi.dll fallback)
    //   so .m4a (AAC & ALAC), .aac, .mp4, .wma, .opus, .webm, .mka, .3gp,
    //   .amr, .ac3, .asf decode natively on Windows 10/11 without extra DLLs.
    // ========================================================================
    namespace mf_detail
    {
        constexpr GUID kGuidNull = { 0x00000000, 0x0000, 0x0000, { 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00 } };
        constexpr GUID kMF_MT_MAJOR_TYPE = { 0x48eba18e, 0xf8c9, 0x4687, { 0xbf, 0x11, 0x0a, 0x74, 0xc9, 0xf9, 0x6a, 0x8f } };
        constexpr GUID kMF_MT_SUBTYPE = { 0xf7e34c9a, 0x42e8, 0x4714, { 0xb7, 0x4b, 0xcb, 0x29, 0xd7, 0x2c, 0x35, 0xe5 } };
        constexpr GUID kMF_MT_AUDIO_NUM_CHANNELS = { 0x37e48bf5, 0x645e, 0x4c5b, { 0x89, 0xde, 0xad, 0xa9, 0xe2, 0x9b, 0x69, 0x6a } };
        constexpr GUID kMF_MT_AUDIO_SAMPLES_PER_SECOND = { 0x5faeeae7, 0x0290, 0x4c31, { 0x9e, 0x8a, 0xc5, 0x34, 0xf6, 0x8d, 0x9d, 0xba } };
        constexpr GUID kMF_MT_AUDIO_AVG_BYTES_PER_SECOND = { 0x1aab75c8, 0xcfef, 0x451c, { 0xab, 0x95, 0xac, 0x03, 0x4b, 0x8e, 0x17, 0x31 } };
        constexpr GUID kMF_MT_AUDIO_BITS_PER_SAMPLE = { 0xf2deb57f, 0x40fa, 0x4764, { 0xaa, 0x33, 0xed, 0x4f, 0x2d, 0x1f, 0xf6, 0x69 } };
        constexpr GUID kMFMediaType_Audio = { 0x73647561, 0x0000, 0x0010, { 0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71 } };
        constexpr GUID kMFAudioFormat_PCM = { 0x00000001, 0x0000, 0x0010, { 0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71 } };
        constexpr GUID kMFAudioFormat_Float = { 0x00000003, 0x0000, 0x0010, { 0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71 } };
        constexpr GUID kMF_PD_DURATION = { 0x6c990d33, 0xbb8e, 0x477a, { 0x85, 0x98, 0x0d, 0x5d, 0x96, 0xfc, 0xd8, 0x8a } };
        constexpr GUID kMF_BYTESTREAM_ORIGIN_NAME = { 0xfc358288, 0x3cb6, 0x460c, { 0xa4, 0x24, 0xb6, 0x68, 0x12, 0x60, 0x37, 0x5a } };
        constexpr GUID kMF_PROPERTY_HANDLER_SERVICE = { 0xa3face02, 0x32b8, 0x41dd, { 0x90, 0xe7, 0x5f, 0xef, 0x7c, 0x89, 0x91, 0xb5 } };

        constexpr PROPERTYKEY kPKEY_Title = { { 0xF29F85E0, 0x4FF9, 0x1068, { 0xAB, 0x91, 0x08, 0x00, 0x2B, 0x27, 0xB3, 0xD9 } }, 2 };
        constexpr PROPERTYKEY kPKEY_Author = { { 0xF29F85E0, 0x4FF9, 0x1068, { 0xAB, 0x91, 0x08, 0x00, 0x2B, 0x27, 0xB3, 0xD9 } }, 4 };
        constexpr PROPERTYKEY kPKEY_Music_Artist = { { 0x56A3372E, 0xCE9C, 0x11D2, { 0x9F, 0x0E, 0x00, 0x60, 0x97, 0xC6, 0x86, 0xF6 } }, 2 };

        constexpr size_t kMaxInMemoryStreamBytes = 256u * 1024u * 1024u;

        template <typename T>
        void safeRelease (T*& ptr) noexcept
        {
            if (ptr != nullptr)
            {
                ptr->Release();
                ptr = nullptr;
            }
        }

        // Per-thread COM initialization guard:
        // - UI/message thread uses STA (COINIT_APARTMENTTHREADED) and NEVER calls CoUninitialize
        // - Worker threads (e.g. Y2KWinampIO) use MTA (COINIT_MULTITHREADED) respecting RPC_E_CHANGED_MODE
        struct ThreadComGuard
        {
            bool shouldUninit = false;

            ThreadComGuard() noexcept
            {
                const auto* mm = juce::MessageManager::getInstanceWithoutCreating();
                const bool isMsgThread = (mm != nullptr && mm->isThisTheMessageThread());
                const DWORD coInitFlags = isMsgThread ? (DWORD) COINIT_APARTMENTTHREADED
                                                      : (DWORD) COINIT_MULTITHREADED;
                const HRESULT hr = ::CoInitializeEx (nullptr, coInitFlags);
                shouldUninit = (! isMsgThread) && (hr == S_OK || hr == S_FALSE);
            }

            ~ThreadComGuard() noexcept
            {
                if (shouldUninit)
                    ::CoUninitialize();
            }
        };

        void ensureThreadComInit() noexcept
        {
            thread_local ThreadComGuard guard;
            (void) guard;
        }

        struct MfRuntime
        {
            using FnMFStartup = HRESULT (STDAPICALLTYPE*) (ULONG, DWORD);
            using FnMFShutdown = HRESULT (STDAPICALLTYPE*) ();
            using FnMFCreateMediaType = HRESULT (STDAPICALLTYPE*) (IMFMediaType**);
            using FnMFCreateMFByteStreamOnStream = HRESULT (STDAPICALLTYPE*) (IStream*, IMFByteStream**);
            using FnMFCreateSourceReaderFromURL = HRESULT (STDAPICALLTYPE*) (LPCWSTR, IMFAttributes*, IMFSourceReader**);
            using FnMFCreateSourceReaderFromByteStream = HRESULT (STDAPICALLTYPE*) (IMFByteStream*, IMFAttributes*, IMFSourceReader**);
            using FnSHCreateMemStream = IStream* (STDAPICALLTYPE*) (const BYTE*, UINT);

            std::mutex mutex;
            int        refCount      = 0;
            bool       loadAttempted = false;
            bool       dllsReady     = false;
            bool       mfStarted     = false;

            HMODULE hMfPlat      = nullptr;
            HMODULE hMfReadWrite = nullptr;
            HMODULE hShlwapi     = nullptr;

            FnMFStartup                          pMFStartup                          = nullptr;
            FnMFShutdown                         pMFShutdown                         = nullptr;
            FnMFCreateMediaType                  pMFCreateMediaType                  = nullptr;
            FnMFCreateMFByteStreamOnStream       pMFCreateMFByteStreamOnStream       = nullptr;
            FnMFCreateSourceReaderFromURL        pMFCreateSourceReaderFromURL        = nullptr;
            FnMFCreateSourceReaderFromByteStream pMFCreateSourceReaderFromByteStream = nullptr;
            FnSHCreateMemStream                  pSHCreateMemStream                  = nullptr;

            static MfRuntime& get()
            {
                static MfRuntime instance;
                return instance;
            }

            bool acquire()
            {
                ensureThreadComInit();
                std::lock_guard<std::mutex> lock (mutex);

                if (! loadAttempted)
                {
                    loadAttempted = true;
                    hMfPlat      = ::LoadLibraryW (L"mfplat.dll");
                    hMfReadWrite = ::LoadLibraryW (L"mfreadwrite.dll");
                    hShlwapi     = ::LoadLibraryW (L"shlwapi.dll");

                    if (hMfPlat != nullptr && hMfReadWrite != nullptr)
                    {
                        pMFStartup                          = reinterpret_cast<FnMFStartup>                          (::GetProcAddress (hMfPlat,      "MFStartup"));
                        pMFShutdown                         = reinterpret_cast<FnMFShutdown>                         (::GetProcAddress (hMfPlat,      "MFShutdown"));
                        pMFCreateMediaType                  = reinterpret_cast<FnMFCreateMediaType>                  (::GetProcAddress (hMfPlat,      "MFCreateMediaType"));
                        pMFCreateMFByteStreamOnStream       = reinterpret_cast<FnMFCreateMFByteStreamOnStream>       (::GetProcAddress (hMfPlat,      "MFCreateMFByteStreamOnStream"));
                        pMFCreateSourceReaderFromURL        = reinterpret_cast<FnMFCreateSourceReaderFromURL>        (::GetProcAddress (hMfReadWrite, "MFCreateSourceReaderFromURL"));
                        pMFCreateSourceReaderFromByteStream = reinterpret_cast<FnMFCreateSourceReaderFromByteStream> (::GetProcAddress (hMfReadWrite, "MFCreateSourceReaderFromByteStream"));
                        if (hShlwapi != nullptr)
                            pSHCreateMemStream = reinterpret_cast<FnSHCreateMemStream> (::GetProcAddress (hShlwapi, "SHCreateMemStream"));

                        dllsReady = (pMFStartup != nullptr
                                     && pMFShutdown != nullptr
                                     && pMFCreateMediaType != nullptr
                                     && pMFCreateSourceReaderFromURL != nullptr);
                    }
                }

                if (! dllsReady)
                    return false;

                if (refCount == 0)
                {
                    const HRESULT hr = pMFStartup (MF_VERSION, MFSTARTUP_NOSOCKET);
                    if (FAILED (hr))
                        return false;
                    mfStarted = true;
                }

                ++refCount;
                return true;
            }

            void release() noexcept
            {
                std::lock_guard<std::mutex> lock (mutex);
                if (refCount <= 0)
                    return;
                --refCount;
                if (refCount == 0 && mfStarted && pMFShutdown != nullptr)
                {
                    pMFShutdown();
                    mfStarted = false;
                }
            }
        };

        struct ScopedMfRef
        {
            bool active = false;

            ScopedMfRef() = default;
            ~ScopedMfRef() { reset(); }

            ScopedMfRef (const ScopedMfRef&) = delete;
            ScopedMfRef& operator= (const ScopedMfRef&) = delete;

            ScopedMfRef (ScopedMfRef&& other) noexcept : active (other.active) { other.active = false; }
            ScopedMfRef& operator= (ScopedMfRef&& other) noexcept
            {
                if (this != &other)
                {
                    reset();
                    active = other.active;
                    other.active = false;
                }
                return *this;
            }

            bool acquire()
            {
                if (active)
                    return true;
                active = MfRuntime::get().acquire();
                return active;
            }

            void reset() noexcept
            {
                if (active)
                {
                    MfRuntime::get().release();
                    active = false;
                }
            }
        };

        juce::String readPropertyString (IPropertyStore* store, const PROPERTYKEY& key)
        {
            if (store == nullptr)
                return {};

            PROPVARIANT pv;
            PropVariantInit (&pv);
            juce::String out;

            if (SUCCEEDED (store->GetValue (key, &pv)))
            {
                if (pv.vt == VT_LPWSTR && pv.pwszVal != nullptr)
                {
                    out = juce::String (pv.pwszVal).trim();
                }
                else if (pv.vt == (VT_VECTOR | VT_LPWSTR) && pv.calpwstr.pElems != nullptr)
                {
                    juce::StringArray parts;
                    for (ULONG i = 0; i < pv.calpwstr.cElems; ++i)
                    {
                        if (pv.calpwstr.pElems[i] != nullptr)
                        {
                            const auto s = juce::String (pv.calpwstr.pElems[i]).trim();
                            if (s.isNotEmpty())
                                parts.add (s);
                        }
                    }
                    out = parts.joinIntoString (", ");
                }
            }

            ::PropVariantClear (&pv);
            return out;
        }

        class MediaFoundationAudioFormatReader final : public juce::AudioFormatReader
        {
        public:
            MediaFoundationAudioFormatReader (juce::InputStream* in,
                                              ScopedMfRef&& mfRef,
                                              IMFSourceReader* reader,
                                              IMFByteStream* byteStream,
                                              IStream* memStream)
                : juce::AudioFormatReader (in, "Windows Media Foundation"),
                  mfRef_ (std::move (mfRef)),
                  srcReader_ (reader),
                  byteStream_ (byteStream),
                  memStream_ (memStream)
            {
                bitsPerSample = 32;
                usesFloatingPointData = true;
            }

            ~MediaFoundationAudioFormatReader() override
            {
                const juce::ScopedLock sl (readLock_);
                ensureThreadComInit();
                safeRelease (srcReader_);
                safeRelease (byteStream_);
                safeRelease (memStream_);
                mfRef_.reset();
            }

            bool initialiseAndProbe (juce::int64 knownFileSizeBytes)
            {
                const juce::ScopedLock sl (readLock_);
                ensureThreadComInit();
                if (srcReader_ == nullptr)
                    return false;

                auto& rt = MfRuntime::get();

                if (FAILED (srcReader_->SetStreamSelection ((DWORD) MF_SOURCE_READER_ALL_STREAMS, FALSE)))
                    return false;
                if (FAILED (srcReader_->SetStreamSelection ((DWORD) MF_SOURCE_READER_FIRST_AUDIO_STREAM, TRUE)))
                    return false;

                // Optional: query native average bytes/sec for duration fallback on headerless streams (e.g. raw .aac ADTS)
                UINT32 nativeAvgBytesPerSec = 0;
                {
                    IMFMediaType* nativeType = nullptr;
                    if (SUCCEEDED (srcReader_->GetNativeMediaType ((DWORD) MF_SOURCE_READER_FIRST_AUDIO_STREAM, 0, &nativeType))
                        && nativeType != nullptr)
                    {
                        nativeType->GetUINT32 (kMF_MT_AUDIO_AVG_BYTES_PER_SECOND, &nativeAvgBytesPerSec);
                        safeRelease (nativeType);
                    }
                }

                // Request uncompressed 32-bit IEEE float PCM (fallback to 16-bit integer PCM)
                bool configured = false;
                {
                    IMFMediaType* partial = nullptr;
                    if (SUCCEEDED (rt.pMFCreateMediaType (&partial)) && partial != nullptr)
                    {
                        partial->SetGUID (kMF_MT_MAJOR_TYPE, kMFMediaType_Audio);
                        partial->SetGUID (kMF_MT_SUBTYPE, kMFAudioFormat_Float);
                        if (SUCCEEDED (srcReader_->SetCurrentMediaType ((DWORD) MF_SOURCE_READER_FIRST_AUDIO_STREAM, nullptr, partial)))
                        {
                            configured = true;
                        }
                        else
                        {
                            partial->SetGUID (kMF_MT_SUBTYPE, kMFAudioFormat_PCM);
                            partial->SetUINT32 (kMF_MT_AUDIO_BITS_PER_SAMPLE, 16);
                            if (SUCCEEDED (srcReader_->SetCurrentMediaType ((DWORD) MF_SOURCE_READER_FIRST_AUDIO_STREAM, nullptr, partial)))
                                configured = true;
                        }
                        safeRelease (partial);
                    }
                }

                if (! configured)
                    return false;

                if (! refreshOutputMediaType (/*isInitial=*/true))
                    return false;

                // Extract container title / artist tags if available
                {
                    IPropertyStore* props = nullptr;
                    if (SUCCEEDED (srcReader_->GetServiceForStream ((DWORD) MF_SOURCE_READER_MEDIASOURCE,
                                                                    kMF_PROPERTY_HANDLER_SERVICE,
                                                                    __uuidof (IPropertyStore),
                                                                    reinterpret_cast<void**> (&props)))
                        && props != nullptr)
                    {
                        const auto title = readPropertyString (props, kPKEY_Title);
                        auto artist      = readPropertyString (props, kPKEY_Music_Artist);
                        if (artist.isEmpty())
                            artist = readPropertyString (props, kPKEY_Author);

                        if (title.isNotEmpty())
                            metadataValues.set ("title", title);
                        if (artist.isNotEmpty())
                            metadataValues.set ("artist", artist);

                        safeRelease (props);
                    }
                }

                // Query total duration via MF_PD_DURATION (100-nanosecond ticks)
                {
                    PROPVARIANT var;
                    PropVariantInit (&var);
                    if (SUCCEEDED (srcReader_->GetPresentationAttribute ((DWORD) MF_SOURCE_READER_MEDIASOURCE,
                                                                         kMF_PD_DURATION,
                                                                         &var)))
                    {
                        juce::int64 dur100ns = 0;
                        if (var.vt == VT_UI8)      dur100ns = (juce::int64) var.uhVal.QuadPart;
                        else if (var.vt == VT_I8)  dur100ns = (juce::int64) var.hVal.QuadPart;
                        if (dur100ns > 0)
                            lengthInSamples = (juce::int64) std::llround ((double) dur100ns * sampleRate / 10000000.0);
                    }
                    ::PropVariantClear (&var);
                }

                // Probe-decode the first packet right now:
                // 1) Catches corrupt/fake/unplayable files immediately during createReaderFor()
                // 2) Primes pendingInterleaved_ so readSamples(0, ...) has zero wasted work
                juce::int64 firstTs100ns = 0;
                if (! decodeNextPacket (&firstTs100ns) || availablePendingFrames() == 0)
                    return false;

                currentFramePos_ = 0;

                if (lengthInSamples <= 0)
                {
                    if (knownFileSizeBytes > 0 && nativeAvgBytesPerSec > 0)
                    {
                        const double estSec = (double) knownFileSizeBytes / (double) nativeAvgBytesPerSec;
                        lengthInSamples = juce::jmax ((juce::int64) availablePendingFrames(),
                                                      (juce::int64) std::llround (estSec * sampleRate));
                    }
                    else
                    {
                        lengthInSamples = (juce::int64) availablePendingFrames();
                    }
                }

                return (sampleRate > 0.0 && numChannels > 0 && lengthInSamples > 0);
            }

            bool readSamples (int* const* destChannels,
                              int numDestChannels,
                              int startOffsetInDestBuffer,
                              juce::int64 startSampleInFile,
                              int numSamples) override
            {
                const juce::ScopedLock sl (readLock_);
                ensureThreadComInit();

                if (destChannels == nullptr || numDestChannels <= 0 || numSamples <= 0)
                    return true;

                // Pre-clear destination region so EOF or out-of-range regions are always clean silence
                for (int c = 0; c < numDestChannels; ++c)
                    if (destChannels[c] != nullptr)
                        std::memset (destChannels[c] + startOffsetInDestBuffer, 0, (size_t) numSamples * sizeof (float));

                if (srcReader_ == nullptr || startSampleInFile < 0)
                    return true;

                if (lengthInSamples > 0 && startSampleInFile >= lengthInSamples)
                    return true;

                int destPos  = startOffsetInDestBuffer;
                int toRead   = numSamples;
                const int readerCh = (int) numChannels;

                const juce::int64 delta = startSampleInFile - currentFramePos_;
                const juce::int64 maxSmallSkip = (juce::int64) std::llround (sampleRate * 1.5);

                if (delta < 0 || delta > maxSmallSkip)
                {
                    // Random seek (backward or large forward jump)
                    pendingInterleaved_.clear();
                    pendingReadFrame_ = 0;
                    atEof_ = false;

                    const juce::int64 target100ns = juce::jmax ((juce::int64) 0,
                        (juce::int64) std::llround ((double) startSampleInFile * 10000000.0 / sampleRate));

                    PROPVARIANT posVar;
                    PropVariantInit (&posVar);
                    posVar.vt = VT_I8;
                    posVar.hVal.QuadPart = target100ns;
                    const HRESULT hr = srcReader_->SetCurrentPosition (kGuidNull, posVar);
                    ::PropVariantClear (&posVar);

                    if (FAILED (hr))
                    {
                        atEof_ = true;
                        return true;
                    }

                    juce::int64 packetTs100ns = target100ns;
                    if (! decodeNextPacket (&packetTs100ns))
                        return true;

                    currentFramePos_ = juce::jmax ((juce::int64) 0,
                        (juce::int64) std::llround ((double) packetTs100ns * sampleRate / 10000000.0));

                    if (currentFramePos_ < startSampleInFile)
                    {
                        const juce::int64 skipCount = juce::jmin (startSampleInFile - currentFramePos_,
                                                                  (juce::int64) std::llround (sampleRate * 10.0));
                        discardFrames (skipCount);
                    }
                    else if (currentFramePos_ > startSampleInFile)
                    {
                        const juce::int64 gap = currentFramePos_ - startSampleInFile;
                        if (gap >= (juce::int64) toRead)
                            return true;
                        destPos += (int) gap;
                        toRead  -= (int) gap;
                    }
                }
                else if (delta > 0)
                {
                    discardFrames (delta);
                }

                while (toRead > 0)
                {
                    size_t avail = availablePendingFrames();
                    if (avail == 0)
                    {
                        if (atEof_ || ! decodeNextPacket (nullptr))
                            break;
                        avail = availablePendingFrames();
                        if (avail == 0)
                            break;
                    }

                    const int take = (int) juce::jmin ((size_t) toRead, avail);
                    const float* src = pendingInterleaved_.data() + pendingReadFrame_ * (size_t) readerCh;

                    for (int c = 0; c < numDestChannels && c < readerCh; ++c)
                    {
                        if (auto* dst = reinterpret_cast<float*> (destChannels[c]))
                        {
                            float* out = dst + destPos;
                            for (int i = 0; i < take; ++i)
                                out[i] = src[(size_t) i * (size_t) readerCh + (size_t) c];
                        }
                    }

                    pendingReadFrame_ += (size_t) take;
                    currentFramePos_  += (juce::int64) take;
                    destPos           += take;
                    toRead            -= take;
                }

                return true;
            }

        private:
            size_t availablePendingFrames() const noexcept
            {
                if (numChannels == 0)
                    return 0;
                const size_t totalFrames = pendingInterleaved_.size() / (size_t) numChannels;
                return (pendingReadFrame_ < totalFrames) ? (totalFrames - pendingReadFrame_) : 0;
            }

            void discardFrames (juce::int64 count)
            {
                while (count > 0)
                {
                    size_t avail = availablePendingFrames();
                    if (avail == 0)
                    {
                        if (atEof_ || ! decodeNextPacket (nullptr))
                            break;
                        avail = availablePendingFrames();
                        if (avail == 0)
                            break;
                    }

                    const size_t take = (size_t) juce::jmin (count, (juce::int64) avail);
                    pendingReadFrame_ += take;
                    currentFramePos_  += (juce::int64) take;
                    count             -= (juce::int64) take;
                }
            }

            bool refreshOutputMediaType (bool isInitial)
            {
                IMFMediaType* actualType = nullptr;
                if (FAILED (srcReader_->GetCurrentMediaType ((DWORD) MF_SOURCE_READER_FIRST_AUDIO_STREAM, &actualType))
                    || actualType == nullptr)
                    return false;

                UINT32 sr   = 0;
                UINT32 ch   = 0;
                UINT32 bits = 0;
                GUID subtype = kGuidNull;

                const bool okSr   = SUCCEEDED (actualType->GetUINT32 (kMF_MT_AUDIO_SAMPLES_PER_SECOND, &sr));
                const bool okCh   = SUCCEEDED (actualType->GetUINT32 (kMF_MT_AUDIO_NUM_CHANNELS, &ch));
                const bool okBits = SUCCEEDED (actualType->GetUINT32 (kMF_MT_AUDIO_BITS_PER_SAMPLE, &bits));
                const bool okSub  = SUCCEEDED (actualType->GetGUID (kMF_MT_SUBTYPE, &subtype));
                safeRelease (actualType);

                if (! okSr || ! okCh || ! okBits || ! okSub)
                    return false;

                if (sr < 8000 || sr > 384000 || ch < 1 || ch > 8)
                    return false;

                const bool isFloat = (std::memcmp (&subtype, &kMFAudioFormat_Float, sizeof (GUID)) == 0);
                const bool isPcm   = (std::memcmp (&subtype, &kMFAudioFormat_PCM,   sizeof (GUID)) == 0);
                if (! isFloat && ! isPcm)
                    return false;
                if (isFloat && bits != 32)
                    return false;
                if (isPcm && bits != 16 && bits != 24 && bits != 32)
                    return false;

                outputIsFloat_       = isFloat;
                outputBitsPerSample_ = (int) bits;
                outputChannels_      = (int) ch;

                if (isInitial)
                {
                    sampleRate  = (double) sr;
                    numChannels = ch;
                }
                return true;
            }

            bool decodeNextPacket (juce::int64* outTimestamp100ns)
            {
                pendingInterleaved_.clear();
                pendingReadFrame_ = 0;

                if (srcReader_ == nullptr || atEof_)
                    return false;

                for (int attempt = 0; attempt < 32; ++attempt)
                {
                    DWORD streamIdx = 0;
                    DWORD flags     = 0;
                    LONGLONG ts100ns = 0;
                    IMFSample* sample = nullptr;

                    const HRESULT hr = srcReader_->ReadSample ((DWORD) MF_SOURCE_READER_FIRST_AUDIO_STREAM,
                                                               0, &streamIdx, &flags, &ts100ns, &sample);
                    if (FAILED (hr))
                    {
                        safeRelease (sample);
                        atEof_ = true;
                        return false;
                    }

                    if ((flags & MF_SOURCE_READERF_CURRENTMEDIATYPECHANGED) != 0)
                        refreshOutputMediaType (/*isInitial=*/false);

                    if ((flags & MF_SOURCE_READERF_ENDOFSTREAM) != 0)
                    {
                        safeRelease (sample);
                        atEof_ = true;
                        return false;
                    }

                    if (sample == nullptr)
                        continue; // stream tick or empty notification

                    IMFMediaBuffer* mediaBuf = nullptr;
                    const HRESULT bufHr = sample->ConvertToContiguousBuffer (&mediaBuf);
                    safeRelease (sample);

                    if (FAILED (bufHr) || mediaBuf == nullptr)
                    {
                        safeRelease (mediaBuf);
                        continue;
                    }

                    BYTE* rawData = nullptr;
                    DWORD curLen  = 0;
                    const HRESULT lockHr = mediaBuf->Lock (&rawData, nullptr, &curLen);
                    if (SUCCEEDED (lockHr) && rawData != nullptr && curLen > 0)
                    {
                        const int srcCh = juce::jmax (1, outputChannels_);
                        const int dstCh = juce::jmax (1, (int) numChannels);
                        const int bytesPerSample = juce::jmax (1, outputBitsPerSample_ / 8);
                        const int bytesPerFrame  = srcCh * bytesPerSample;
                        const size_t numFrames   = (size_t) (curLen / (DWORD) bytesPerFrame);

                        if (numFrames > 0)
                        {
                            pendingInterleaved_.resize (numFrames * (size_t) dstCh, 0.0f);

                            if (outputIsFloat_ && outputBitsPerSample_ == 32)
                            {
                                const auto* srcF = reinterpret_cast<const float*> (rawData);
                                if (srcCh == dstCh)
                                {
                                    std::memcpy (pendingInterleaved_.data(), srcF, numFrames * (size_t) dstCh * sizeof (float));
                                }
                                else
                                {
                                    const int copyCh = juce::jmin (srcCh, dstCh);
                                    for (size_t f = 0; f < numFrames; ++f)
                                    {
                                        for (int c = 0; c < copyCh; ++c)
                                            pendingInterleaved_[f * (size_t) dstCh + (size_t) c] = srcF[f * (size_t) srcCh + (size_t) c];
                                    }
                                }
                            }
                            else if (! outputIsFloat_ && outputBitsPerSample_ == 16)
                            {
                                const auto* srcI16 = reinterpret_cast<const int16_t*> (rawData);
                                const int copyCh = juce::jmin (srcCh, dstCh);
                                constexpr float kScale16 = 1.0f / 32768.0f;
                                for (size_t f = 0; f < numFrames; ++f)
                                {
                                    for (int c = 0; c < copyCh; ++c)
                                        pendingInterleaved_[f * (size_t) dstCh + (size_t) c] = (float) srcI16[f * (size_t) srcCh + (size_t) c] * kScale16;
                                }
                            }
                            else if (! outputIsFloat_ && outputBitsPerSample_ == 24)
                            {
                                const int copyCh = juce::jmin (srcCh, dstCh);
                                constexpr float kScale24 = 1.0f / 8388608.0f;
                                for (size_t f = 0; f < numFrames; ++f)
                                {
                                    for (int c = 0; c < copyCh; ++c)
                                    {
                                        const BYTE* p = rawData + (f * (size_t) srcCh + (size_t) c) * 3u;
                                        int32_t v = ((int32_t) p[0]) | ((int32_t) p[1] << 8) | ((int32_t) p[2] << 16);
                                        if ((v & 0x00800000) != 0)
                                            v |= ~0x00FFFFFF;
                                        pendingInterleaved_[f * (size_t) dstCh + (size_t) c] = (float) v * kScale24;
                                    }
                                }
                            }
                            else if (! outputIsFloat_ && outputBitsPerSample_ == 32)
                            {
                                const auto* srcI32 = reinterpret_cast<const int32_t*> (rawData);
                                const int copyCh = juce::jmin (srcCh, dstCh);
                                constexpr float kScale32 = 1.0f / 2147483648.0f;
                                for (size_t f = 0; f < numFrames; ++f)
                                {
                                    for (int c = 0; c < copyCh; ++c)
                                        pendingInterleaved_[f * (size_t) dstCh + (size_t) c] = (float) srcI32[f * (size_t) srcCh + (size_t) c] * kScale32;
                                }
                            }

                            mediaBuf->Unlock();
                            safeRelease (mediaBuf);
                            if (outTimestamp100ns != nullptr)
                                *outTimestamp100ns = (juce::int64) ts100ns;
                            return true;
                        }
                    }

                    if (SUCCEEDED (lockHr))
                        mediaBuf->Unlock();
                    safeRelease (mediaBuf);
                }

                atEof_ = true;
                return false;
            }

            juce::CriticalSection readLock_;
            ScopedMfRef           mfRef_;
            IMFSourceReader*      srcReader_  = nullptr;
            IMFByteStream*        byteStream_ = nullptr;
            IStream*              memStream_  = nullptr;

            bool                  outputIsFloat_       = true;
            int                   outputBitsPerSample_ = 32;
            int                   outputChannels_      = 2;
            std::vector<float>    pendingInterleaved_;
            size_t                pendingReadFrame_    = 0;
            juce::int64           currentFramePos_     = 0;
            bool                  atEof_               = false;
        };

        class MediaFoundationAudioFormat final : public juce::AudioFormat
        {
        public:
            MediaFoundationAudioFormat()
                : juce::AudioFormat ("Windows Media Foundation",
                                     juce::StringArray { ".m4a", ".aac", ".mp4", ".wma", ".alac",
                                                         ".opus", ".webm", ".mka", ".3gp", ".amr",
                                                         ".ac3", ".asf", ".m4b", ".m4r" })
            {
                // Lazy MFStartup/LoadLibrary: createReaderFor() acquires ScopedMfRef on demand
                // when an M4A/AAC/WMA/etc. file is actually opened, avoiding DLL load stalls on Winamp creation.
            }

            ~MediaFoundationAudioFormat() override
            {
                mfRef_.reset();
            }

            juce::Array<int> getPossibleSampleRates() override
            {
                return { 8000, 11025, 12000, 16000, 22050, 24000, 32000, 44100, 48000, 88200, 96000, 192000 };
            }

            juce::Array<int> getPossibleBitDepths() override
            {
                return { 16, 24, 32 };
            }

            bool canDoStereo() override   { return true; }
            bool canDoMono() override     { return true; }
            bool isCompressed() override  { return true; }

            juce::AudioFormatReader* createReaderFor (juce::InputStream* sourceStream,
                                                      bool deleteStreamIfOpeningFails) override
            {
                auto failCleanup = [&]() -> juce::AudioFormatReader*
                {
                    if (deleteStreamIfOpeningFails)
                        delete sourceStream;
                    return nullptr;
                };

                if (sourceStream == nullptr)
                    return nullptr;

                ScopedMfRef readerMfRef;
                if (! readerMfRef.acquire())
                    return failCleanup();

                auto& rt = MfRuntime::get();
                IMFSourceReader* srcReader  = nullptr;
                IMFByteStream*   byteStream = nullptr;
                IStream*         memStream  = nullptr;
                juce::int64      knownSize  = 0;
                juce::String     originName;

                if (auto* fileStream = dynamic_cast<juce::FileInputStream*> (sourceStream))
                {
                    const auto file = fileStream->getFile();
                    if (file.existsAsFile())
                    {
                        knownSize  = file.getSize();
                        originName = file.getFileName();
                        const HRESULT urlHr = rt.pMFCreateSourceReaderFromURL (file.getFullPathName().toWideCharPointer(),
                                                                               nullptr,
                                                                               &srcReader);
                        if (FAILED (urlHr))
                            safeRelease (srcReader);
                    }
                }

                // Fallback for non-FileInputStream inputs OR file paths rejected by MFCreateSourceReaderFromURL (e.g. '#'/'%')
                if (srcReader == nullptr
                    && rt.pSHCreateMemStream != nullptr
                    && rt.pMFCreateMFByteStreamOnStream != nullptr
                    && rt.pMFCreateSourceReaderFromByteStream != nullptr)
                {
                    const juce::int64 savedPos = sourceStream->getPosition();
                    sourceStream->setPosition (0);
                    juce::MemoryBlock data;
                    const juce::int64 totalLen = sourceStream->getTotalLength();
                    if (totalLen <= 0 || (size_t) totalLen <= kMaxInMemoryStreamBytes)
                    {
                        char chunk[16384];
                        while (! sourceStream->isExhausted() && data.getSize() < kMaxInMemoryStreamBytes)
                        {
                            const int n = sourceStream->read (chunk, (int) sizeof (chunk));
                            if (n <= 0)
                                break;
                            data.append (chunk, (size_t) n);
                        }
                    }
                    sourceStream->setPosition (savedPos);

                    if (data.getSize() > 0 && data.getSize() <= (size_t) UINT_MAX)
                    {
                        knownSize = (juce::int64) data.getSize();
                        memStream = rt.pSHCreateMemStream (static_cast<const BYTE*> (data.getData()),
                                                           (UINT) data.getSize());
                        if (memStream != nullptr
                            && SUCCEEDED (rt.pMFCreateMFByteStreamOnStream (memStream, &byteStream))
                            && byteStream != nullptr)
                        {
                            if (originName.isNotEmpty())
                            {
                                IMFAttributes* attrs = nullptr;
                                if (SUCCEEDED (byteStream->QueryInterface (__uuidof (IMFAttributes),
                                                                           reinterpret_cast<void**> (&attrs)))
                                    && attrs != nullptr)
                                {
                                    attrs->SetString (kMF_BYTESTREAM_ORIGIN_NAME, originName.toWideCharPointer());
                                    safeRelease (attrs);
                                }
                            }

                            if (FAILED (rt.pMFCreateSourceReaderFromByteStream (byteStream, nullptr, &srcReader)))
                                safeRelease (srcReader);
                        }
                    }
                }

                if (srcReader == nullptr)
                {
                    safeRelease (byteStream);
                    safeRelease (memStream);
                    return failCleanup();
                }

                // Ownership of sourceStream moves to reader only if initialiseAndProbe succeeds
                auto reader = std::make_unique<MediaFoundationAudioFormatReader> (
                    sourceStream, std::move (readerMfRef), srcReader, byteStream, memStream);
                if (! reader->initialiseAndProbe (knownSize))
                {
                    if (! deleteStreamIfOpeningFails)
                        reader->input = nullptr; // prevent ~AudioFormatReader from deleting caller's stream
                    return nullptr;
                }

                return reader.release();
            }

            std::unique_ptr<juce::AudioFormatWriter> createWriterFor (std::unique_ptr<juce::OutputStream>&,
                                                                      const juce::AudioFormatWriterOptions&) override
            {
                return nullptr;
            }

        private:
            ScopedMfRef mfRef_;
        };
    } // namespace mf_detail
#endif
}

// ============================================================================
// Built-in classic Winamp EQ presets
// ============================================================================
const std::vector<EqPreset>& getBuiltInEqPresets()
{
    static const std::vector<EqPreset> presets = {
        { "Flat",                0.0f, {  0.0f,  0.0f,  0.0f,  0.0f,  0.0f,  0.0f,  0.0f,  0.0f,  0.0f,  0.0f } },
        { "Rock",                0.0f, {  4.8f,  3.0f, -3.4f, -4.8f, -2.0f,  2.4f,  5.4f,  6.8f,  6.8f,  6.8f } },
        { "Pop",                 0.0f, { -1.0f,  2.8f,  4.4f,  4.8f,  3.2f, -0.6f, -1.4f, -1.4f, -1.0f, -1.0f } },
        { "Techno",              0.0f, {  4.8f,  3.4f,  0.0f, -3.4f, -2.8f,  0.0f,  4.8f,  5.8f,  5.8f,  5.4f } },
        { "Classical",           0.0f, {  0.0f,  0.0f,  0.0f,  0.0f,  0.0f,  0.0f, -4.4f, -4.4f, -4.4f, -5.8f } },
        { "Club",                0.0f, {  0.0f,  0.0f,  4.8f,  3.4f,  3.4f,  3.4f,  2.0f,  0.0f,  0.0f,  0.0f } },
        { "Dance",               0.0f, {  5.8f,  4.4f,  1.4f,  0.0f,  0.0f, -3.4f, -4.4f, -4.4f,  0.0f,  0.0f } },
        { "Full Bass",           0.0f, { -4.8f,  5.8f,  5.8f,  3.4f,  1.0f, -2.4f, -5.0f, -6.2f, -6.8f, -6.8f } },
        { "Full Bass & Treble",  0.0f, {  4.4f,  3.4f,  0.0f, -4.4f, -2.8f,  1.0f,  5.0f,  6.8f,  7.4f,  7.4f } },
        { "Full Treble",         0.0f, { -5.8f, -5.8f, -5.8f, -2.4f,  1.6f,  6.8f,  9.6f,  9.6f,  9.6f, 10.2f } },
        { "Headphones",          0.0f, {  2.8f,  6.8f,  3.4f, -2.0f, -1.4f,  1.0f,  2.8f,  5.8f,  7.8f,  8.8f } },
        { "Live",                0.0f, { -2.8f,  0.0f,  2.4f,  3.4f,  3.4f,  3.4f,  2.4f,  1.4f,  1.4f,  1.4f } },
        { "Soft",                0.0f, {  2.8f,  1.0f, -0.6f, -1.4f, -0.6f,  2.4f,  5.0f,  5.8f,  6.8f,  7.4f } },
        { "Y2K Loudness",        0.0f, {  5.5f,  3.5f,  1.0f, -1.5f, -1.0f,  1.5f,  3.5f,  5.0f,  5.5f,  4.5f } }
    };
    return presets;
}

// ============================================================================
// Pure M3U / PLS playlist helpers
// ============================================================================
namespace
{
    juce::String makeDisplayTitleFromUrl (const juce::String& url)
    {
        auto u = url.trim();
        if (u.startsWithIgnoreCase ("https://")) u = u.substring (8);
        else if (u.startsWithIgnoreCase ("http://")) u = u.substring (7);
        while (u.endsWithChar ('/'))
            u = u.dropLastCharacters (1);
        const int q = u.indexOfChar ('?');
        if (q > 0)
            u = u.substring (0, q);
        return u.isNotEmpty() ? u : url.trim();
    }

    bool sameTrackIdentity (const TrackEntry& a, const TrackEntry& b) noexcept
    {
        if (a.isStream() || b.isStream())
            return a.isStream() && b.isStream() && a.streamUrl == b.streamUrl;
        return a.file == b.file;
    }
}

juce::StringArray parseM3uPlaylistText (const juce::String& text, const juce::File& baseDir)
{
    juce::StringArray result;
    for (const auto& entry : parseM3uPlaylistEntries (text, baseDir))
        result.add (entry.target);
    return result;
}

juce::StringArray parsePlsPlaylistText (const juce::String& text, const juce::File& baseDir)
{
    juce::StringArray result;
    for (const auto& entry : parsePlsPlaylistEntries (text, baseDir))
        result.add (entry.target);
    return result;
}

juce::String formatM3uPlaylistText (const std::vector<TrackEntry>& tracks)
{
    juce::String out;
    out << "#EXTM3U\n";
    for (const auto& t : tracks)
    {
        if (t.isStream())
        {
            out << "#EXTINF:-1," << t.displayTitle << "\n";
            out << t.streamUrl << "\n";
        }
        else
        {
            const int secs = (int) std::llround (juce::jmax (0.0, t.durationSec));
            out << "#EXTINF:" << secs << "," << t.displayTitle << "\n";
            out << t.file.getFullPathName() << "\n";
        }
    }
    return out;
}

void sampleEqGraphCurve (float preampDb,
                         const std::array<float, kEqBandCount>& bandsDb,
                         bool eqEnabled,
                         float* outCurve,
                         int numPoints) noexcept
{
    if (outCurve == nullptr || numPoints <= 0)
        return;

    if (! eqEnabled)
    {
        std::fill_n (outCurve, numPoints, 0.0f);
        return;
    }

    const float safePreampDb = std::isfinite (preampDb) ? preampDb : 0.0f;

    // Smooth Catmull-Rom interpolation across the 10 EQ bands + preamp offset
    for (int i = 0; i < numPoints; ++i)
    {
        const float u = (numPoints > 1)
                            ? ((float) i / (float) (numPoints - 1)) * (float) (kEqBandCount - 1)
                            : 0.0f;
        const int idx = juce::jlimit (0, kEqBandCount - 2, (int) std::floor (u));
        const float t = juce::jlimit (0.0f, 1.0f, u - (float) idx);

        auto getVal = [&bandsDb] (int k) noexcept -> float
        {
            const float v = bandsDb[(size_t) juce::jlimit (0, kEqBandCount - 1, k)];
            return std::isfinite (v) ? v : 0.0f;
        };

        const float p0 = getVal (idx - 1);
        const float p1 = getVal (idx);
        const float p2 = getVal (idx + 1);
        const float p3 = getVal (idx + 2);

        const float t2 = t * t;
        const float t3 = t2 * t;
        const float db = 0.5f * ((2.0f * p1)
                                 + (-p0 + p2) * t
                                 + (2.0f * p0 - 5.0f * p1 + 4.0f * p2 - p3) * t2
                                 + (-p0 + 3.0f * p1 - 3.0f * p2 + p3) * t3)
                         + safePreampDb * 0.5f;

        const float norm = db / 12.0f;
        outCurve[i] = std::isfinite (norm) ? juce::jlimit (-1.0f, 1.0f, norm) : 0.0f;
    }
}

// ============================================================================
// ProcessingSource —— Lock-free 10-band EQ + Volume/Balance + Vis ring tap
// ============================================================================
class WinampAudioEngine::ProcessingSource final : public juce::AudioSource
{
public:
    explicit ProcessingSource (juce::AudioSource& input)
        : inputSource_ (input)
    {
        for (auto& g : bandGainsDb_)
            g.store (0.0f, std::memory_order_relaxed);
    }

    void setVolume (float v) noexcept
    {
        volume_.store (juce::jlimit (0.0f, 1.0f, v), std::memory_order_relaxed);
    }
    float getVolume() const noexcept
    {
        return volume_.load (std::memory_order_relaxed);
    }

    void setBalance (float b) noexcept
    {
        balance_.store (juce::jlimit (-1.0f, 1.0f, b), std::memory_order_relaxed);
    }
    float getBalance() const noexcept
    {
        return balance_.load (std::memory_order_relaxed);
    }

    void setEqEnabled (bool en) noexcept
    {
        eqEnabled_.store (en, std::memory_order_relaxed);
        eqGen_.fetch_add (1, std::memory_order_release);
    }
    bool isEqEnabled() const noexcept
    {
        return eqEnabled_.load (std::memory_order_relaxed);
    }

    void setPreampDb (float db) noexcept
    {
        preampDb_.store (clampEqDb (db), std::memory_order_relaxed);
        eqGen_.fetch_add (1, std::memory_order_release);
    }
    float getPreampDb() const noexcept
    {
        return preampDb_.load (std::memory_order_relaxed);
    }

    void setBandDb (int band, float db) noexcept
    {
        if (band < 0 || band >= kEqBandCount)
            return;
        bandGainsDb_[(size_t) band].store (clampEqDb (db), std::memory_order_relaxed);
        eqGen_.fetch_add (1, std::memory_order_release);
    }
    float getBandDb (int band) const noexcept
    {
        if (band < 0 || band >= kEqBandCount)
            return 0.0f;
        return bandGainsDb_[(size_t) band].load (std::memory_order_relaxed);
    }

    struct Biquad
    {
        float b0 = 1.0f, b1 = 0.0f, b2 = 0.0f;
        float a1 = 0.0f, a2 = 0.0f;
        float z1 = 0.0f, z2 = 0.0f;

        void reset() noexcept { z1 = 0.0f; z2 = 0.0f; }

        void setPeaking (double sr, double freqHz, double q, float gainDb) noexcept
        {
            const double A     = std::pow (10.0, (double) gainDb / 40.0);
            const double w0    = (double) kTwoPi * freqHz / sr;
            const double cosW0 = std::cos (w0);
            const double sinW0 = std::sin (w0);
            const double alpha = sinW0 / (2.0 * q);

            const double nb0 =  1.0 + alpha * A;
            const double nb1 = -2.0 * cosW0;
            const double nb2 =  1.0 - alpha * A;
            const double na0 =  1.0 + alpha / A;
            const double na1 = -2.0 * cosW0;
            const double na2 =  1.0 - alpha / A;

            const double invA0 = 1.0 / na0;
            b0 = (float) (nb0 * invA0);
            b1 = (float) (nb1 * invA0);
            b2 = (float) (nb2 * invA0);
            a1 = (float) (na1 * invA0);
            a2 = (float) (na2 * invA0);
        }

        inline float process (float x) noexcept
        {
            if (! std::isfinite (x))
                x = 0.0f;
            const float y   = b0 * x + z1;
            const float nz1 = b1 * x - a1 * y + z2;
            const float nz2 = b2 * x - a2 * y;
            if (! std::isfinite (y) || ! std::isfinite (nz1) || ! std::isfinite (nz2))
            {
                z1 = 0.0f;
                z2 = 0.0f;
                return 0.0f;
            }
            z1 = nz1;
            z2 = nz2;
            return y;
        }
    };

    void prepareToPlay (int samplesPerBlockExpected, double sampleRate) override
    {
        sampleRate_ = (sampleRate > 8000.0 ? sampleRate : 44100.0);
        inputSource_.prepareToPlay (samplesPerBlockExpected, sampleRate_);

        for (int b = 0; b < kEqBandCount; ++b)
        {
            filtersL_[(size_t) b].reset();
            filtersR_[(size_t) b].reset();
        }
        appliedEqGen_ = eqGen_.load (std::memory_order_acquire) - 1;
        updateFilterCoefficientsIfNeeded();
        smoothedGainL_ = volume_.load (std::memory_order_relaxed);
        smoothedGainR_ = smoothedGainL_;
    }

    void releaseResources() override
    {
        inputSource_.releaseResources();
    }

    void getNextAudioBlock (const juce::AudioSourceChannelInfo& info) override
    {
        juce::ScopedNoDenormals noDenormals;

        inputSource_.getNextAudioBlock (info);

        if (info.buffer == nullptr || info.numSamples <= 0)
            return;

        const int numCh = info.buffer->getNumChannels();
        const int n     = info.numSamples;
        if (numCh <= 0)
            return;

        float* chL = info.buffer->getWritePointer (0, info.startSample);
        float* chR = (numCh >= 2) ? info.buffer->getWritePointer (1, info.startSample) : nullptr;

        for (int i = 0; i < n; ++i)
        {
            if (! std::isfinite (chL[i]))
                chL[i] = 0.0f;
        }
        if (chR != nullptr)
        {
            for (int i = 0; i < n; ++i)
            {
                if (! std::isfinite (chR[i]))
                    chR[i] = 0.0f;
            }
        }

        if (! std::isfinite (smoothedGainL_)) smoothedGainL_ = 0.0f;
        if (! std::isfinite (smoothedGainR_)) smoothedGainR_ = 0.0f;

        updateFilterCoefficientsIfNeeded();

        const bool eqOn = eqEnabled_.load (std::memory_order_relaxed);
        if (eqOn)
        {
            const float preLin = dbToLinear (preampDb_.load (std::memory_order_relaxed));
            if (std::abs (preLin - 1.0f) > 0.0005f)
            {
                juce::FloatVectorOperations::multiply (chL, preLin, n);
                if (chR != nullptr)
                    juce::FloatVectorOperations::multiply (chR, preLin, n);
            }

            for (int b = 0; b < kEqBandCount; ++b)
            {
                if (! bandActive_[(size_t) b])
                    continue;
                auto& fL = filtersL_[(size_t) b];
                auto& fR = filtersR_[(size_t) b];
                for (int i = 0; i < n; ++i)
                {
                    chL[i] = fL.process (chL[i]);
                    if (chR != nullptr)
                        chR[i] = fR.process (chR[i]);
                }
            }
        }

        // Volume + Classic Winamp attenuation pan with per-sample smoothing
        const float vol = volume_.load (std::memory_order_relaxed);
        // Gentle perceptual curve: blend linear and quadratic for responsive low-end control
        const float volCurve = vol * (0.25f + 0.75f * vol);
        const float bal = balance_.load (std::memory_order_relaxed);
        const float targetL = volCurve * (bal > 0.0f ? (1.0f - bal) : 1.0f);
        const float targetR = volCurve * (bal < 0.0f ? (1.0f + bal) : 1.0f);

        const float stepL = (targetL - smoothedGainL_) / (float) n;
        const float stepR = (targetR - smoothedGainR_) / (float) n;

        uint32_t wp = visWritePos_.load (std::memory_order_relaxed);
        for (int i = 0; i < n; ++i)
        {
            smoothedGainL_ += stepL;
            smoothedGainR_ += stepR;

            float sL = chL[i] * smoothedGainL_;
            float sR = (chR != nullptr ? chR[i] : chL[i]) * smoothedGainR_;
            if (! std::isfinite (sL)) sL = 0.0f;
            if (! std::isfinite (sR)) sR = 0.0f;

            // Soft knee ceiling prevents harsh digital clipping when cranking EQ + preamp
            if (std::abs (sL) > 0.98f) sL = std::tanh (sL);
            if (std::abs (sR) > 0.98f) sR = std::tanh (sR);

            chL[i] = sL;
            if (chR != nullptr)
                chR[i] = sR;

            visRing_[(size_t) (wp & kVisRingMask)] = 0.5f * (sL + sR);
            ++wp;
        }
        visWritePos_.store (wp, std::memory_order_release);
       #if defined(Y2K_PETJAM_INTEGRATED)
        if (silentProbe) info.clearActiveBufferRegion();
       #endif
    }

   #if defined(Y2K_PETJAM_INTEGRATED)
    const bool silentProbe = y2k::profile::isQa();
   #endif

    void copyRecentVisSamples (float* dest, int count) const noexcept
    {
        if (dest == nullptr || count <= 0)
            return;

        const uint32_t wp = visWritePos_.load (std::memory_order_acquire);
        const uint32_t start = wp - (uint32_t) count;
        for (int i = 0; i < count; ++i)
            dest[i] = visRing_[(size_t) ((start + (uint32_t) i) & kVisRingMask)];
    }

    void clearVisRing() noexcept
    {
        visRing_.fill (0.0f);
    }

private:
    void updateFilterCoefficientsIfNeeded() noexcept
    {
        const uint32_t gen = eqGen_.load (std::memory_order_acquire);
        if (gen == appliedEqGen_)
            return;
        appliedEqGen_ = gen;

        const double nyquistLimit = sampleRate_ * 0.45;
        for (int b = 0; b < kEqBandCount; ++b)
        {
            const float db = bandGainsDb_[(size_t) b].load (std::memory_order_relaxed);
            const double freq = juce::jmin ((double) kEqBandFreqsHz[(size_t) b], nyquistLimit);
            if (std::abs (db) < 0.05f || freq < 20.0)
            {
                bandActive_[(size_t) b] = false;
                continue;
            }
            bandActive_[(size_t) b] = true;
            filtersL_[(size_t) b].setPeaking (sampleRate_, freq, 1.41421356, db);
            filtersR_[(size_t) b].setPeaking (sampleRate_, freq, 1.41421356, db);
        }
    }

    juce::AudioSource& inputSource_;
    double sampleRate_ = 44100.0;

    std::atomic<float>    volume_    { 0.85f };
    std::atomic<float>    balance_   { 0.0f };
    std::atomic<bool>     eqEnabled_ { true };
    std::atomic<float>    preampDb_  { 0.0f };
    std::array<std::atomic<float>, kEqBandCount> bandGainsDb_;
    std::atomic<uint32_t> eqGen_     { 1 };
    uint32_t              appliedEqGen_ = 0;

    std::array<Biquad, kEqBandCount> filtersL_;
    std::array<Biquad, kEqBandCount> filtersR_;
    std::array<bool, kEqBandCount>   bandActive_ {};

    float smoothedGainL_ = 0.85f;
    float smoothedGainR_ = 0.85f;

    std::array<float, kVisRingSize> visRing_ {};
    std::atomic<uint32_t>           visWritePos_ { 0 };
};

// ============================================================================
// MuxInputSource —— Lock-free selector between local file & live radio stream
// ============================================================================
class WinampAudioEngine::MuxInputSource final : public juce::AudioSource
{
public:
    MuxInputSource (juce::AudioSource& fileSrc, juce::AudioSource& radioSrc)
        : fileSrc_ (fileSrc), radioSrc_ (radioSrc)
    {
    }

    void setUseRadio (bool useRadio) noexcept
    {
        useRadio_.store (useRadio, std::memory_order_release);
    }

    void prepareToPlay (int samplesPerBlockExpected, double sampleRate) override
    {
        fileSrc_.prepareToPlay (samplesPerBlockExpected, sampleRate);
        radioSrc_.prepareToPlay (samplesPerBlockExpected, sampleRate);
    }

    void releaseResources() override
    {
        fileSrc_.releaseResources();
        radioSrc_.releaseResources();
    }

    void getNextAudioBlock (const juce::AudioSourceChannelInfo& info) override
    {
        if (useRadio_.load (std::memory_order_acquire))
            radioSrc_.getNextAudioBlock (info);
        else
            fileSrc_.getNextAudioBlock (info);
    }

private:
    juce::AudioSource& fileSrc_;
    juce::AudioSource& radioSrc_;
    std::atomic<bool>  useRadio_ { false };
};

// ============================================================================
// WinampAudioEngine lifecycle
// ============================================================================
WinampAudioEngine::WinampAudioEngine()
{
    formatManager_.registerBasicFormats();
   #if JUCE_WINDOWS
    // Register AFTER basic formats so WAV/AIFF/FLAC/OGG/MP3 keep JUCE's fast built-in readers
    // while M4A (AAC & ALAC), AAC, MP4, WMA, Opus, WebM, MKA, 3GP, AMR, AC3, ASF decode via MF.
    formatManager_.registerFormat (new mf_detail::MediaFoundationAudioFormat(), false);
   #endif
    // Lazy-start readAheadThread_ on first local-file load (avoids spawning/joining
    // an idle OS thread during WinampModule construction & teardown).

    radioSource_.onMetadataChanged = [this] { handleRadioMetadataChanged(); };

    muxSource_        = std::make_unique<MuxInputSource> (transportSource_, radioSource_);
    processingSource_ = std::make_unique<ProcessingSource> (*muxSource_);
    processingSource_->setEqEnabled (eqEnabled_);
    sourcePlayer_.setSource (processingSource_.get());

    // Precompute Hann window for the classic 512-pt mini spectrum visualizer
    for (int i = 0; i < kVisFftSize; ++i)
        visWindow_[(size_t) i] = 0.5f * (1.0f - std::cos (kTwoPi * (float) i / (float) (kVisFftSize - 1)));

    startTimerHz (10); // Watch for end-of-track transitions
}

WinampAudioEngine::~WinampAudioEngine()
{
    stopTimer();
    radioSource_.onMetadataChanged = nullptr;
    radioSource_.stopStream();
    transportSource_.stop();
    transportSource_.setSource (nullptr);

    if (deviceInitialised_)
    {
        deviceManager_.removeAudioCallback (&sourcePlayer_);
        deviceManager_.closeAudioDevice();
        deviceInitialised_ = false;
    }

    sourcePlayer_.setSource (nullptr);
    processingSource_.reset();
    muxSource_.reset();
    readerSource_.reset();
    if (readAheadThread_.isThreadRunning())
        readAheadThread_.stopThread (1500);
}

bool WinampAudioEngine::isSupportedAudioFile (const juce::File& f)
{
    if (! f.existsAsFile())
        return false;

    const auto ext = f.getFileExtension().toLowerCase();
    return ext == ".mp3" || ext == ".wav" || ext == ".flac"
        || ext == ".ogg" || ext == ".oga" || ext == ".aif"
        || ext == ".aiff" || ext == ".m4a" || ext == ".aac"
        || ext == ".mp4" || ext == ".wma" || ext == ".alac"
        || ext == ".opus" || ext == ".webm" || ext == ".mka"
        || ext == ".3gp" || ext == ".amr" || ext == ".ac3"
        || ext == ".caf" || ext == ".asf" || ext == ".m4b"
        || ext == ".m4r";
}

bool WinampAudioEngine::isPlaylistFile (const juce::File& f)
{
    if (! f.existsAsFile())
        return false;

    const auto ext = f.getFileExtension().toLowerCase();
    return ext == ".m3u" || ext == ".m3u8" || ext == ".pls";
}

bool WinampAudioEngine::isLikelyAudioOrPlaylistFile (const juce::File& file)
{
    if (file == juce::File() || file.isDirectory())
        return false;

    const auto ext = file.getFileExtension().toLowerCase();
    if (ext.isEmpty())
        return false;

    if (ext == ".mp3" || ext == ".wav" || ext == ".flac"
        || ext == ".ogg" || ext == ".oga" || ext == ".aif"
        || ext == ".aiff" || ext == ".m4a" || ext == ".aac"
        || ext == ".mp4" || ext == ".wma" || ext == ".alac"
        || ext == ".opus" || ext == ".webm" || ext == ".mka"
        || ext == ".3gp" || ext == ".amr" || ext == ".ac3"
        || ext == ".caf" || ext == ".asf" || ext == ".m4b"
        || ext == ".m4r"
        || ext == ".m3u" || ext == ".m3u8" || ext == ".pls")
        return true;

    // Known unsupported/exotic audio extensions so drag-and-drop triggers a friendly
    // "Unsupported audio format" notice instead of silently doing nothing.
    return ext == ".ape" || ext == ".wv" || ext == ".dsf" || ext == ".dff"
        || ext == ".tak" || ext == ".tta" || ext == ".mpc" || ext == ".mp+"
        || ext == ".mid" || ext == ".midi" || ext == ".ra" || ext == ".rm"
        || ext == ".shn" || ext == ".spx" || ext == ".ofr" || ext == ".ofs"
        || ext == ".au"  || ext == ".snd" || ext == ".mod" || ext == ".xm"
        || ext == ".it"  || ext == ".s3m" || ext == ".m4p";
}

juce::String WinampAudioEngine::getAudioWildcardPattern()
{
    return getAudioFileWildcard() + ";*.m3u;*.m3u8;*.pls";
}

juce::String WinampAudioEngine::getAudioFileWildcard()
{
    return "*.mp3;*.wav;*.flac;*.ogg;*.oga;*.aif;*.aiff;*.m4a;*.aac;*.mp4;*.wma;*.alac;*.opus;*.webm;*.mka;*.3gp;*.amr;*.ac3;*.caf;*.asf;*.m4b;*.m4r";
}

bool WinampAudioEngine::canDecodeAudioFile (const juce::File& file) const
{
    TrackEntry unused;
    return tryProbeAudioFile (file, unused);
}

std::unique_ptr<juce::AudioFormatReader> WinampAudioEngine::createAudioReader (const juce::File& file) const
{
    if (! file.existsAsFile() || file.getSize() <= 0)
        return nullptr;
    auto reader = std::unique_ptr<juce::AudioFormatReader> (formatManager_.createReaderFor (file));
    if (reader == nullptr || reader->sampleRate <= 0.0 || reader->numChannels == 0 || reader->lengthInSamples <= 0)
        return nullptr;
    return reader;
}

juce::File WinampAudioEngine::steamDemoPath()
{
    return y2k::steam::backendLinked() ? installedDemo (kSteamDemoMp3FileName) : juce::File {};
}

bool WinampAudioEngine::readSteamDemo (TrackEntry& entry) const
{
    const auto file = steamDemoPath();
    return file != juce::File {} && tryProbeAudioFile (file, entry);
}

juce::File WinampAudioEngine::findBundledDemoMp3 (bool installedOnly)
{
    // Standalone registers its backend before main, including offline and --no-steam launches.
    // SharedCode is also linked by non-Steam targets, so a compile-time Y2K_STEAM check fails here.
    if (y2k::steam::backendLinked() || installedDemo (kSteamDemoMp3FileName).existsAsFile())
    {
        const auto track = installedDemo (kSteamDemoMp3FileName);
        return track.existsAsFile() ? track : juce::File {};
    }

    auto tryDir = [] (const juce::File& root) -> juce::File
    {
        if (root == juce::File())
            return {};
        const auto candidate = root.getChildFile ("assets")
                                   .getChildFile ("winamp_demo")
                                   .getChildFile (kBundledDemoMp3FileName);
        return candidate.existsAsFile() ? candidate : juce::File {};
    };

    const auto exeFile = juce::File::getSpecialLocation (juce::File::currentExecutableFile);
    const auto exeDir  = exeFile.getParentDirectory();

    // 1. Standard Windows install & dev build: <exeDir>/assets/winamp_demo/<demo>.mp3
    if (auto f = tryDir (exeDir); f.existsAsFile())
        return f;

   #if ! JUCE_MAC
    if (installedOnly) return {};
   #endif
    // 2. macOS app bundle: <App>.app/Contents/Resources/assets/winamp_demo/<demo>.mp3
    if (auto f = tryDir (exeDir.getParentDirectory().getChildFile ("Resources")); f.existsAsFile())
        return f;
   #if JUCE_MAC
    if (installedOnly) return {};
   #endif

    // 3. User AppData override / cache: <appData>/Y2Kmeter/winamp_demo/<demo>.mp3
    {
        auto appData = juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory);
       #if JUCE_MAC
        appData = appData.getChildFile ("Application Support");
       #endif
        const auto appCandidate = appData.getChildFile ("Y2Kmeter")
                                         .getChildFile ("winamp_demo")
                                         .getChildFile (kBundledDemoMp3FileName);
        if (appCandidate.existsAsFile())
            return appCandidate;
    }

    // 4. Dev walk-up from executable directory (e.g. build/pr-verify/... -> repo root)
    {
        juce::File dir = exeDir;
        for (int depth = 0; depth < 6; ++depth)
        {
            const auto parent = dir.getParentDirectory();
            if (parent == dir || parent == juce::File())
                break;
            dir = parent;
            if (auto f = tryDir (dir); f.existsAsFile())
                return f;
        }
    }

    // 5. Dev walk-up from current working directory
    {
        juce::File dir = juce::File::getCurrentWorkingDirectory();
        for (int depth = 0; depth < 4; ++depth)
        {
            if (auto f = tryDir (dir); f.existsAsFile())
                return f;
            const auto parent = dir.getParentDirectory();
            if (parent == dir || parent == juce::File())
                break;
            dir = parent;
        }
    }

    return {};
}

bool WinampAudioEngine::resolveSavedLocalTrack (TrackEntry& entry) const
{
    // Only the old file in this installation belongs to us. Never substitute
    // a user's own file with the same name or insert a demo they previously removed.
    if (entry.file.getFileName().equalsIgnoreCase (kBundledDemoMp3FileName)
        && entry.file == installedDemo (kBundledDemoMp3FileName))
    {
        const auto replacement = installedDemo (kSteamDemoMp3FileName);
        if (replacement.existsAsFile())
            return tryProbeAudioFile (replacement, entry);
        if (y2k::steam::backendLinked())
            return false;
    }
    return entry.file.existsAsFile();
}

TrackEntry WinampAudioEngine::makeDefaultRadioEntry()
{
    TrackEntry e;
    e.streamUrl    = "https://vaporwave.stream.laut.fm/vaporwave";
    e.displayTitle = "Laut.fm Vaporwave";
    e.durationSec  = 0.0;
    e.sampleRateHz = 44100;
    e.bitrateKbps  = 128;
    e.numChannels  = 2;
    return e;
}

TrackEntry WinampAudioEngine::makeSystemFollowEntry()
{
    TrackEntry e;
    e.streamUrl    = kSystemFollowPlaylistUri;
    e.displayTitle = "Follow System Playing";
    e.durationSec  = 0.0;
    e.sampleRateHz = 48000;
    e.bitrateKbps  = 0;
    e.numChannels  = 2;
    return e;
}

int WinampAudioEngine::insertTrackAt (int index, const TrackEntry& entry)
{
    const int clamped = juce::jlimit (0, (int) playlist_.size(), index);
    playlist_.insert (playlist_.begin() + clamped, entry);
    if (currentIndex_ >= clamped)
        ++currentIndex_;
    rebuildShuffleOrder (currentIndex_);
    notifyChanged();
    return clamped;
}

void WinampAudioEngine::populateDefaultStarterPlaylist (const juce::Array<juce::File>& prependAudioFiles,
                                                        AddFilesResult* outPrependResult)
{
    clearPlaylist();

    AddFilesResult prependRes;
    if (! prependAudioFiles.isEmpty())
        prependRes = addFilesChecked (prependAudioFiles);
    if (outPrependResult != nullptr)
        *outPrependResult = prependRes;

   #if ! defined(Y2K_PETJAM_INTEGRATED)
    const auto demoMp3 = findBundledDemoMp3();
    if (demoMp3.existsAsFile())
    {
        bool alreadyPresent = false;
        for (const auto& existing : playlist_)
        {
            if (! existing.isStream() && existing.file == demoMp3)
            {
                alreadyPresent = true;
                break;
            }
        }
        if (! alreadyPresent)
        {
            TrackEntry demoEntry;
            if (tryProbeAudioFile (demoMp3, demoEntry))
                playlist_.push_back (std::move (demoEntry));
            else
                playlist_.push_back (probeFileMetadata (demoMp3));
        }
    }

    // Steam ships a single local starter. Never connect to a station implicitly
    // when the file is missing. An existing user's station is restored separately.
    if (! y2k::steam::backendLinked())
    {
        const auto defaultRadio = makeDefaultRadioEntry();
        const bool radioPresent = std::any_of (playlist_.begin(), playlist_.end(), [&] (const auto& existing)
        {
            return existing.isStream() && existing.streamUrl.equalsIgnoreCase (defaultRadio.streamUrl);
        });
        if (! radioPresent)
            playlist_.push_back (defaultRadio);
    }
   #endif

    if (! playlist_.empty())
        currentIndex_ = 0;

    setEqEnabled (true);
    rebuildShuffleOrder (currentIndex_);
    notifyChanged();
}

bool WinampAudioEngine::ensureAudioDeviceOpen()
{
    if (deviceInitialised_)
        return true;

    // Exercise the real reader and transport in the isolated P03 harness.
    // No system output, device selection or callback in that test process.
    if (juce::SystemStats::getEnvironmentVariable ("Y2KM_TEST_MODE", {}) == "1"
        && juce::File::getSpecialLocation (juce::File::currentExecutableFile)
               .getFileNameWithoutExtension().equalsIgnoreCase ("Y2Kmeter_winamp_smtc_p03_test"))
    {
        if (transportSource_.getLengthInSeconds() <= 0.0)
            transportSource_.prepareToPlay (512, 48000.0);
        return true;
    }

    // Output-only initialization: 0 inputs, 2 outputs.
    // Never requests microphone permission and never collides with Loopback capture!
    const auto err = deviceManager_.initialise (0, 2, nullptr, true);
    if (err.isNotEmpty())
    {
        lastError_ = err;
        return false;
    }

    deviceManager_.addAudioCallback (&sourcePlayer_);
    deviceInitialised_ = true;
    lastError_.clear();
    return true;
}

namespace
{
    // Fast MP3 header prober (ISO 11172-3 / 13818-3 Layer III + Xing/Info/VBRI).
    // Avoids JUCE MP3AudioFormat::createReaderFor() synchronously scanning every
    // MPEG frame of an entire MP3 file on the UI thread (~75 ms per 8 MB MP3!).
    // Requires two consecutive valid MPEG frames with matching version/layer/SR
    // so corrupt or non-MP3 files safely return false and fall back to JUCE.
    bool tryFastProbeMp3Header (const juce::File& f, int64_t fileSize, TrackEntry& outEntry)
    {
        if (fileSize < 128 || ! f.hasFileExtension (".mp3"))
            return false;

        juce::FileInputStream in (f);
        if (! in.openedOk())
            return false;

        int64_t audioStart = 0;
        uint8_t id3[10] {};
        if (in.read (id3, 10) == 10
            && id3[0] == 'I' && id3[1] == 'D' && id3[2] == '3'
            && id3[3] < 0xFF && id3[4] < 0xFF
            && (id3[6] & 0x80) == 0 && (id3[7] & 0x80) == 0
            && (id3[8] & 0x80) == 0 && (id3[9] & 0x80) == 0)
        {
            const int64_t tagSize = ((int64_t) id3[6] << 21)
                                  | ((int64_t) id3[7] << 14)
                                  | ((int64_t) id3[8] << 7)
                                  |  (int64_t) id3[9];
            const int64_t footerSize = (id3[5] & 0x10) ? 10 : 0;
            audioStart = 10 + tagSize + footerSize;
        }

        if (audioStart < 0 || audioStart >= fileSize - 16)
            return false;
        if (! in.setPosition (audioStart))
            return false;

        constexpr int kProbeBytes = 16384;
        uint8_t buf[kProbeBytes];
        const int bufLen = in.read (buf, kProbeBytes);
        if (bufLen < 16)
            return false;

        static constexpr int kBitrateMpeg1L3[16] = {
            0, 32, 40, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320, 0
        };
        static constexpr int kBitrateMpeg2L3[16] = {
            0, 8, 16, 24, 32, 40, 48, 56, 64, 80, 96, 112, 128, 144, 160, 0
        };
        static constexpr int kSampleRates[4][3] = {
            { 11025, 12000,  8000 }, // 0: MPEG 2.5
            {     0,     0,     0 }, // 1: reserved
            { 22050, 24000, 16000 }, // 2: MPEG 2
            { 44100, 48000, 32000 }  // 3: MPEG 1
        };

        auto readBe32 = [] (const uint8_t* p) noexcept -> uint32_t
        {
            return ((uint32_t) p[0] << 24) | ((uint32_t) p[1] << 16)
                 | ((uint32_t) p[2] << 8)  |  (uint32_t) p[3];
        };

        for (int pos = 0; pos + 8 <= bufLen; ++pos)
        {
            if (buf[pos] != 0xFF || (buf[pos + 1] & 0xE0) != 0xE0)
                continue;

            const int verBits   = (buf[pos + 1] >> 3) & 0x3;
            const int layerBits = (buf[pos + 1] >> 1) & 0x3;
            const int brIdx     = (buf[pos + 2] >> 4) & 0xF;
            const int srIdx     = (buf[pos + 2] >> 2) & 0x3;
            const int padding   = (buf[pos + 2] >> 1) & 0x1;
            const int chanMode  = (buf[pos + 3] >> 6) & 0x3;

            // Fast path handles MPEG 1/2/2.5 Layer III (layerBits == 1) only.
            if (verBits == 1 || layerBits != 1 || brIdx == 0 || brIdx == 15 || srIdx == 3)
                continue;

            const int sr = kSampleRates[verBits][srIdx];
            const int brKbps = (verBits == 3) ? kBitrateMpeg1L3[brIdx] : kBitrateMpeg2L3[brIdx];
            if (sr <= 0 || brKbps <= 0)
                continue;

            const int samplesPerFrame = (verBits == 3) ? 1152 : 576;
            const int frameBytes = ((verBits == 3 ? 144000 : 72000) * brKbps) / sr + padding;
            if (frameBytes < 24 || pos + frameBytes + 4 > bufLen)
                continue;

            // Verify second consecutive MPEG header to reject false syncs / corrupt files.
            const uint8_t* n = buf + pos + frameBytes;
            if (n[0] != 0xFF || (n[1] & 0xE0) != 0xE0)
                continue;
            const int nVer   = (n[1] >> 3) & 0x3;
            const int nLayer = (n[1] >> 1) & 0x3;
            const int nBr    = (n[2] >> 4) & 0xF;
            const int nSr    = (n[2] >> 2) & 0x3;
            if (nVer != verBits || nLayer != layerBits || nBr == 0 || nBr == 15 || nSr != srIdx)
                continue;

            const int channels = (chanMode == 3) ? 1 : 2;
            const int sideInfoBytes = (verBits == 3) ? (channels == 1 ? 17 : 32)
                                                     : (channels == 1 ? 9 : 17);

            double durationSec = 0.0;
            const int xingOff = pos + 4 + sideInfoBytes;
            if (xingOff + 12 <= bufLen
                && ((buf[xingOff] == 'X' && buf[xingOff + 1] == 'i' && buf[xingOff + 2] == 'n' && buf[xingOff + 3] == 'g')
                    || (buf[xingOff] == 'I' && buf[xingOff + 1] == 'n' && buf[xingOff + 2] == 'f' && buf[xingOff + 3] == 'o')))
            {
                const uint32_t flags = readBe32 (buf + xingOff + 4);
                if ((flags & 0x1u) != 0u)
                {
                    const uint32_t totalFrames = readBe32 (buf + xingOff + 8);
                    if (totalFrames > 0u)
                        durationSec = (double) totalFrames * (double) samplesPerFrame / (double) sr;
                }
            }

            if (durationSec <= 0.0)
            {
                const int vbriOff = pos + 4 + 32;
                if (vbriOff + 18 <= bufLen
                    && buf[vbriOff] == 'V' && buf[vbriOff + 1] == 'B'
                    && buf[vbriOff + 2] == 'R' && buf[vbriOff + 3] == 'I')
                {
                    const uint32_t totalFrames = readBe32 (buf + vbriOff + 14);
                    if (totalFrames > 0u)
                        durationSec = (double) totalFrames * (double) samplesPerFrame / (double) sr;
                }
            }

            const int64_t audioBytes = juce::jmax<int64_t> (0, fileSize - (audioStart + pos));
            if (durationSec <= 0.0 && audioBytes > 0)
                durationSec = ((double) audioBytes * 8.0) / ((double) brKbps * 1000.0);

            if (durationSec <= 0.0)
                continue;

            TrackEntry e;
            e.file         = f;
            e.sampleRateHz = sr;
            e.numChannels  = channels;
            e.durationSec  = durationSec;
            if (e.durationSec > 0.1)
            {
                const double bits = (double) fileSize * 8.0;
                e.bitrateKbps = juce::jlimit (32, 9999, (int) std::llround (bits / e.durationSec / 1000.0));
            }
            else
            {
                e.bitrateKbps = brKbps;
            }
            e.displayTitle = cleanDisplayName (f, {});
            outEntry = std::move (e);
            return true;
        }
        return false;
    }

    struct AudioProbeCacheSlot
    {
        juce::String fullPath;
        int64_t      sizeBytes = -1;
        int64_t      mtimeMs   = 0;
        TrackEntry   entry;
    };

    constexpr size_t kAudioProbeCacheCap = 64;
    std::mutex gAudioProbeCacheMutex;
    std::array<AudioProbeCacheSlot, kAudioProbeCacheCap> gAudioProbeCache {};
    size_t gAudioProbeCacheCursor = 0;
}

bool WinampAudioEngine::tryProbeAudioFile (const juce::File& f, TrackEntry& outEntry) const
{
    if (! f.existsAsFile())
        return false;
    const int64_t fileSize = f.getSize();
    if (fileSize <= 0)
        return false;

    const auto fullPath = f.getFullPathName();
    const int64_t mtimeMs = f.getLastModificationTime().toMilliseconds();

    {
        std::lock_guard<std::mutex> lock (gAudioProbeCacheMutex);
        for (const auto& slot : gAudioProbeCache)
        {
            if (slot.sizeBytes == fileSize && slot.mtimeMs == mtimeMs && slot.fullPath == fullPath)
            {
                outEntry = slot.entry;
                return true;
            }
        }
    }

    TrackEntry e;
    bool ok = tryFastProbeMp3Header (f, fileSize, e);
    if (! ok)
    {
        auto reader = std::unique_ptr<juce::AudioFormatReader> (formatManager_.createReaderFor (f));
        if (reader == nullptr || reader->sampleRate <= 0.0 || reader->numChannels == 0 || reader->lengthInSamples <= 0)
            return false;

        e.file         = f;
        e.sampleRateHz = (int) std::llround (reader->sampleRate);
        e.numChannels  = (int) reader->numChannels;
        e.durationSec  = (double) reader->lengthInSamples / reader->sampleRate;
        if (e.durationSec > 0.1)
        {
            const double bits = (double) fileSize * 8.0;
            e.bitrateKbps = juce::jlimit (32, 9999, (int) std::llround (bits / e.durationSec / 1000.0));
        }
        e.displayTitle = cleanDisplayName (f, reader->metadataValues);
        ok = true;
    }

    if (ok)
    {
        std::lock_guard<std::mutex> lock (gAudioProbeCacheMutex);
        auto& slot = gAudioProbeCache[gAudioProbeCacheCursor];
        gAudioProbeCacheCursor = (gAudioProbeCacheCursor + 1) % kAudioProbeCacheCap;
        slot.fullPath  = fullPath;
        slot.sizeBytes = fileSize;
        slot.mtimeMs   = mtimeMs;
        slot.entry     = e;
        outEntry = std::move (e);
    }
    return ok;
}

TrackEntry WinampAudioEngine::probeFileMetadata (const juce::File& f) const
{
    TrackEntry e;
    if (tryProbeAudioFile (f, e))
        return e;

    e.file = f;
    e.displayTitle = f.getFileNameWithoutExtension().replaceCharacter ('_', ' ');
    return e;
}

const TrackEntry* WinampAudioEngine::getTrack (int index) const noexcept
{
    if (index < 0 || index >= (int) playlist_.size())
        return nullptr;
    return &playlist_[(size_t) index];
}

const TrackEntry* WinampAudioEngine::getCurrentTrack() const noexcept
{
    return getTrack (currentIndex_);
}

WinampAudioEngine::AddFilesResult WinampAudioEngine::addFilesChecked (const juce::Array<juce::File>& filesOrDirs)
{
    AddFilesResult result;

    auto appendEntry = [&] (TrackEntry&& te)
    {
        if (result.firstAddedIndex < 0)
            result.firstAddedIndex = (int) playlist_.size();
        playlist_.push_back (std::move (te));
        ++result.addedCount;
    };

    auto recordUnsupported = [&] (const juce::File& f)
    {
        const auto label = f.getFileName().isNotEmpty() ? f.getFileName() : f.getFullPathName();
        if (label.isNotEmpty())
            result.unsupportedFiles.addIfNotAlreadyThere (label);
    };

    for (const auto& f : filesOrDirs)
    {
        if (isPlaylistFile (f))
        {
            const auto text    = f.loadFileAsString();
            const auto baseDir = f.getParentDirectory();
            const auto ext     = f.getFileExtension().toLowerCase();
            const auto items   = (ext == ".pls")
                                     ? parsePlsPlaylistEntries (text, baseDir)
                                     : parseM3uPlaylistEntries (text, baseDir);
            for (const auto& item : items)
            {
                if (item.isStream)
                {
                    TrackEntry te;
                    te.streamUrl    = item.target;
                    te.displayTitle = item.title.isNotEmpty() ? item.title : makeDisplayTitleFromUrl (item.target);
                    te.durationSec  = 0.0;
                    te.sampleRateHz = 44100;
                    te.numChannels  = 2;
                    appendEntry (std::move (te));
                }
                else
                {
                    juce::File af (item.target);
                    if (! af.existsAsFile())
                        continue;

                    TrackEntry te;
                    if (tryProbeAudioFile (af, te))
                    {
                        if (item.title.isNotEmpty()
                            && te.displayTitle == af.getFileNameWithoutExtension().replaceCharacter ('_', ' '))
                            te.displayTitle = item.title;
                        appendEntry (std::move (te));
                    }
                    else
                    {
                        recordUnsupported (af);
                    }
                }
            }
            continue;
        }

        if (f.isDirectory())
        {
            juce::Array<juce::File> expanded;
            collectAudioFilesRecursive (f, expanded, 4);
            for (const auto& af : expanded)
            {
                TrackEntry te;
                if (tryProbeAudioFile (af, te))
                    appendEntry (std::move (te));
                else
                    recordUnsupported (af);
            }
            continue;
        }

        TrackEntry te;
        if (tryProbeAudioFile (f, te))
            appendEntry (std::move (te));
        else
            recordUnsupported (f);
    }

    if (result.addedCount > 0)
    {
        if (currentIndex_ < 0 && ! playlist_.empty())
            currentIndex_ = 0;
        rebuildShuffleOrder (currentIndex_);
        notifyChanged();
    }
    return result;
}

int WinampAudioEngine::addFiles (const juce::Array<juce::File>& filesOrDirs)
{
    return addFilesChecked (filesOrDirs).addedCount;
}

int WinampAudioEngine::addStreamUrl (const juce::String& url, const juce::String& title)
{
    const auto trimmed = url.trim();
    if (! isHttpStreamUrl (trimmed))
        return -1;

    TrackEntry e;
    e.streamUrl    = trimmed;
    e.displayTitle = title.trim().isNotEmpty() ? title.trim() : makeDisplayTitleFromUrl (trimmed);
    e.durationSec  = 0.0;
    e.sampleRateHz = 44100;
    e.bitrateKbps  = 0;
    e.numChannels  = 2;

    const int newIdx = (int) playlist_.size();
    playlist_.push_back (std::move (e));
    if (currentIndex_ < 0)
        currentIndex_ = 0;
    rebuildShuffleOrder (currentIndex_);
    notifyChanged();
    return newIdx;
}

int WinampAudioEngine::addTracks (const std::vector<TrackEntry>& entries)
{
    int added = 0;
    for (const auto& entry : entries)
    {
        if (entry.isSystemFollow())
        {
            playlist_.push_back (entry);
            ++added;
        }
        else if (entry.isStream())
        {
            if (! isHttpStreamUrl (entry.streamUrl))
                continue;
            playlist_.push_back (entry);
            ++added;
        }
        else if (entry.file != juce::File())
        {
            if (entry.durationSec <= 0.0 && entry.file.existsAsFile())
            {
                auto probed = probeFileMetadata (entry.file);
                if (entry.displayTitle.isNotEmpty())
                    probed.displayTitle = entry.displayTitle;
                playlist_.push_back (std::move (probed));
            }
            else
            {
                playlist_.push_back (entry);
            }
            ++added;
        }
    }

    if (added > 0)
    {
        if (currentIndex_ < 0 && ! playlist_.empty())
            currentIndex_ = 0;
        rebuildShuffleOrder (currentIndex_);
        notifyChanged();
    }
    return added;
}

void WinampAudioEngine::replacePlaylist (const std::vector<TrackEntry>& entries)
{
    stop();
    transportSource_.setSource (nullptr);
    readerSource_.reset();
    radioSource_.stopStream();
    activeIsStream_ = false;
    if (muxSource_ != nullptr)
        muxSource_->setUseRadio (false);

    playlist_.clear();
    shuffleOrder_.clear();
    shuffleCursor_ = -1;
    currentIndex_ = -1;

    for (const auto& entry : entries)
    {
        if (entry.isSystemFollow())
        {
            playlist_.push_back (entry);
        }
        else if (entry.isStream())
        {
            if (isHttpStreamUrl (entry.streamUrl))
                playlist_.push_back (entry);
        }
        else if (entry.file != juce::File())
        {
            playlist_.push_back (entry);
        }
    }

    if (! playlist_.empty())
        currentIndex_ = 0;
    rebuildShuffleOrder (currentIndex_);
    notifyChanged();
}

void WinampAudioEngine::restoreSavedPlaylistBatch (const std::vector<TrackEntry>& entries, int savedCurrentIndex)
{
    stop();
    transportSource_.setSource (nullptr);
    readerSource_.reset();
    radioSource_.stopStream();
    activeIsStream_ = false;
    if (muxSource_ != nullptr)
        muxSource_->setUseRadio (false);

    playlist_.clear();
    shuffleOrder_.clear();
    shuffleCursor_ = -1;
    currentIndex_ = -1;

    playlist_.reserve (entries.size());
    for (const auto& entry : entries)
    {
        if (entry.isSystemFollow())
        {
            playlist_.push_back (entry);
        }
        else if (entry.isStream())
        {
            if (isHttpStreamUrl (entry.streamUrl))
                playlist_.push_back (entry);
        }
        else if (entry.file != juce::File())
        {
            if (entry.displayTitle.isNotEmpty())
            {
                playlist_.push_back (entry);
            }
            else
            {
                TrackEntry copy = entry;
                copy.displayTitle = copy.file.getFileNameWithoutExtension().replaceCharacter ('_', ' ');
                playlist_.push_back (std::move (copy));
            }
        }
    }

    if (! playlist_.empty())
        currentIndex_ = juce::jlimit (0, (int) playlist_.size() - 1, savedCurrentIndex);
    rebuildShuffleOrder (currentIndex_);
    notifyChanged();
}

std::vector<TrackEntry> WinampAudioEngine::scanFilesAndPlaylistsToEntries (const juce::Array<juce::File>& filesOrDirs,
                                                                           juce::StringArray* outUnsupportedFiles)
{
    std::vector<TrackEntry> out;
    auto recordUnsupported = [&] (const juce::File& f)
    {
        if (outUnsupportedFiles == nullptr)
            return;
        const auto label = f.getFileName().isNotEmpty() ? f.getFileName() : f.getFullPathName();
        if (label.isNotEmpty())
            outUnsupportedFiles->addIfNotAlreadyThere (label);
    };

    for (const auto& f : filesOrDirs)
    {
        if (isPlaylistFile (f) && f.existsAsFile())
        {
            const auto text    = f.loadFileAsString();
            const auto baseDir = f.getParentDirectory();
            const auto ext     = f.getFileExtension().toLowerCase();
            const auto items   = (ext == ".pls")
                                     ? parsePlsPlaylistEntries (text, baseDir)
                                     : parseM3uPlaylistEntries (text, baseDir);
            for (const auto& item : items)
            {
                if (item.isStream)
                {
                    TrackEntry te;
                    te.streamUrl    = item.target;
                    te.displayTitle = item.title.isNotEmpty() ? item.title : makeDisplayTitleFromUrl (item.target);
                    te.sampleRateHz = 44100;
                    te.numChannels  = 2;
                    out.push_back (std::move (te));
                }
                else
                {
                    juce::File af (item.target);
                    if (! af.existsAsFile())
                        continue;

                    TrackEntry te;
                    if (tryProbeAudioFile (af, te))
                    {
                        if (item.title.isNotEmpty() && te.displayTitle == af.getFileNameWithoutExtension().replaceCharacter ('_', ' '))
                            te.displayTitle = item.title;
                        out.push_back (std::move (te));
                    }
                    else
                    {
                        recordUnsupported (af);
                    }
                }
            }
            continue;
        }

        if (f.isDirectory())
        {
            juce::Array<juce::File> expanded;
            collectAudioFilesRecursive (f, expanded, 4);
            for (const auto& af : expanded)
            {
                TrackEntry te;
                if (tryProbeAudioFile (af, te))
                    out.push_back (std::move (te));
                else
                    recordUnsupported (af);
            }
            continue;
        }

        TrackEntry te;
        if (tryProbeAudioFile (f, te))
            out.push_back (std::move (te));
        else
            recordUnsupported (f);
    }
    return out;
}

void WinampAudioEngine::removeTrack (int index)
{
    if (index < 0 || index >= (int) playlist_.size())
        return;

    const bool removingCurrent = (index == currentIndex_);
    if (removingCurrent)
        stop();

    playlist_.erase (playlist_.begin() + index);

    if (playlist_.empty())
    {
        currentIndex_ = -1;
    }
    else if (removingCurrent)
    {
        currentIndex_ = juce::jlimit (0, (int) playlist_.size() - 1, index);
    }
    else if (index < currentIndex_)
    {
        --currentIndex_;
    }

    rebuildShuffleOrder (currentIndex_);
    notifyChanged();
}

void WinampAudioEngine::clearPlaylist()
{
    stop();
    transportSource_.setSource (nullptr);
    readerSource_.reset();
    radioSource_.stopStream();
    activeIsStream_ = false;
    if (muxSource_ != nullptr)
        muxSource_->setUseRadio (false);
    playlist_.clear();
    shuffleOrder_.clear();
    shuffleCursor_ = -1;
    currentIndex_ = -1;
    notifyChanged();
}

void WinampAudioEngine::moveTrack (int fromIndex, int toIndex)
{
    const int n = (int) playlist_.size();
    if (fromIndex < 0 || fromIndex >= n || toIndex < 0 || toIndex >= n || fromIndex == toIndex)
        return;

    auto moved = std::move (playlist_[(size_t) fromIndex]);
    playlist_.erase (playlist_.begin() + fromIndex);
    playlist_.insert (playlist_.begin() + toIndex, std::move (moved));

    if (currentIndex_ == fromIndex)
        currentIndex_ = toIndex;
    else if (fromIndex < currentIndex_ && toIndex >= currentIndex_)
        --currentIndex_;
    else if (fromIndex > currentIndex_ && toIndex <= currentIndex_)
        ++currentIndex_;

    rebuildShuffleOrder (currentIndex_);
    notifyChanged();
}

void WinampAudioEngine::sortPlaylistByName()
{
    if (playlist_.size() < 2)
        return;

    const bool hadCurrent = (currentIndex_ >= 0 && currentIndex_ < (int) playlist_.size());
    const TrackEntry savedCurrent = hadCurrent ? playlist_[(size_t) currentIndex_] : TrackEntry {};

    std::stable_sort (playlist_.begin(), playlist_.end(),
                      [] (const TrackEntry& a, const TrackEntry& b)
                      {
                          return a.displayTitle.compareNatural (b.displayTitle) < 0;
                      });

    if (hadCurrent)
    {
        for (int i = 0; i < (int) playlist_.size(); ++i)
        {
            if (sameTrackIdentity (playlist_[(size_t) i], savedCurrent))
            {
                currentIndex_ = i;
                break;
            }
        }
    }
    rebuildShuffleOrder (currentIndex_);
    notifyChanged();
}

void WinampAudioEngine::sortPlaylistByDuration()
{
    if (playlist_.size() < 2)
        return;

    const bool hadCurrent = (currentIndex_ >= 0 && currentIndex_ < (int) playlist_.size());
    const TrackEntry savedCurrent = hadCurrent ? playlist_[(size_t) currentIndex_] : TrackEntry {};

    std::stable_sort (playlist_.begin(), playlist_.end(),
                      [] (const TrackEntry& a, const TrackEntry& b)
                      {
                          // Place live streams at the end, then ascending duration
                          if (a.isStream() != b.isStream())
                              return ! a.isStream();
                          if (std::abs (a.durationSec - b.durationSec) > 0.05)
                              return a.durationSec < b.durationSec;
                          return a.displayTitle.compareNatural (b.displayTitle) < 0;
                      });

    if (hadCurrent)
    {
        for (int i = 0; i < (int) playlist_.size(); ++i)
        {
            if (sameTrackIdentity (playlist_[(size_t) i], savedCurrent))
            {
                currentIndex_ = i;
                break;
            }
        }
    }
    rebuildShuffleOrder (currentIndex_);
    notifyChanged();
}

int WinampAudioEngine::removeDuplicates()
{
    if (playlist_.size() < 2)
        return 0;

    const bool hadCurrent = (currentIndex_ >= 0 && currentIndex_ < (int) playlist_.size());
    const TrackEntry savedCurrent = hadCurrent ? playlist_[(size_t) currentIndex_] : TrackEntry {};

    std::vector<TrackEntry> unique;
    unique.reserve (playlist_.size());
    int removed = 0;

    for (const auto& item : playlist_)
    {
        bool dup = false;
        for (const auto& kept : unique)
        {
            if (sameTrackIdentity (kept, item))
            {
                dup = true;
                break;
            }
        }
        if (dup)
            ++removed;
        else
            unique.push_back (item);
    }

    if (removed == 0)
        return 0;

    playlist_ = std::move (unique);
    if (hadCurrent)
    {
        currentIndex_ = -1;
        for (int i = 0; i < (int) playlist_.size(); ++i)
        {
            if (sameTrackIdentity (playlist_[(size_t) i], savedCurrent))
            {
                currentIndex_ = i;
                break;
            }
        }
        if (currentIndex_ < 0 && ! playlist_.empty())
            currentIndex_ = 0;
    }
    rebuildShuffleOrder (currentIndex_);
    notifyChanged();
    return removed;
}

int WinampAudioEngine::removeMissingLocalFiles()
{
    if (playlist_.empty())
        return 0;

    const bool hadCurrent = (currentIndex_ >= 0 && currentIndex_ < (int) playlist_.size());
    const TrackEntry savedCurrent = hadCurrent ? playlist_[(size_t) currentIndex_] : TrackEntry {};
    const bool currentMissing = hadCurrent && ! savedCurrent.isStream() && ! savedCurrent.isSystemFollow() && ! savedCurrent.file.existsAsFile();

    if (currentMissing)
        stop();

    std::vector<TrackEntry> kept;
    kept.reserve (playlist_.size());
    int removed = 0;

    for (const auto& item : playlist_)
    {
        if (! item.isStream() && ! item.isSystemFollow() && ! item.file.existsAsFile())
            ++removed;
        else
            kept.push_back (item);
    }

    if (removed == 0)
        return 0;

    playlist_ = std::move (kept);
    if (playlist_.empty())
    {
        currentIndex_ = -1;
    }
    else if (hadCurrent && ! currentMissing)
    {
        currentIndex_ = 0;
        for (int i = 0; i < (int) playlist_.size(); ++i)
        {
            if (sameTrackIdentity (playlist_[(size_t) i], savedCurrent))
            {
                currentIndex_ = i;
                break;
            }
        }
    }
    else
    {
        currentIndex_ = juce::jlimit (0, (int) playlist_.size() - 1, currentIndex_);
    }

    rebuildShuffleOrder (currentIndex_);
    notifyChanged();
    return removed;
}

void WinampAudioEngine::reversePlaylist()
{
    if (playlist_.size() < 2)
        return;

    std::reverse (playlist_.begin(), playlist_.end());
    if (currentIndex_ >= 0)
        currentIndex_ = (int) playlist_.size() - 1 - currentIndex_;
    rebuildShuffleOrder (currentIndex_);
    notifyChanged();
}

void WinampAudioEngine::randomizePlaylistOrder()
{
    if (playlist_.size() < 2)
        return;

    const bool hadCurrent = (currentIndex_ >= 0 && currentIndex_ < (int) playlist_.size());
    const TrackEntry savedCurrent = hadCurrent ? playlist_[(size_t) currentIndex_] : TrackEntry {};

    std::random_device rd;
    std::mt19937 rng (rd());
    std::shuffle (playlist_.begin(), playlist_.end(), rng);

    if (hadCurrent)
    {
        for (int i = 0; i < (int) playlist_.size(); ++i)
        {
            if (sameTrackIdentity (playlist_[(size_t) i], savedCurrent))
            {
                currentIndex_ = i;
                break;
            }
        }
    }
    rebuildShuffleOrder (currentIndex_);
    notifyChanged();
}

bool WinampAudioEngine::loadPlaylistFile (const juce::File& file)
{
    if (! file.existsAsFile())
        return false;

    const auto text    = file.loadFileAsString();
    const auto baseDir = file.getParentDirectory();
    const auto ext     = file.getFileExtension().toLowerCase();

    const auto entries = (ext == ".pls")
                             ? parsePlsPlaylistEntries (text, baseDir)
                             : parseM3uPlaylistEntries (text, baseDir);

    int added = 0;
    for (const auto& item : entries)
    {
        if (item.isStream)
        {
            TrackEntry te;
            te.streamUrl    = item.target;
            te.displayTitle = item.title.isNotEmpty() ? item.title : makeDisplayTitleFromUrl (item.target);
            te.durationSec  = 0.0;
            te.sampleRateHz = 44100;
            te.numChannels  = 2;
            playlist_.push_back (std::move (te));
            ++added;
        }
        else
        {
            juce::File af (item.target);
            TrackEntry te;
            if (tryProbeAudioFile (af, te))
            {
                if (item.title.isNotEmpty() && te.displayTitle == af.getFileNameWithoutExtension().replaceCharacter ('_', ' '))
                    te.displayTitle = item.title;
                playlist_.push_back (std::move (te));
                ++added;
            }
        }
    }

    if (added > 0)
    {
        if (currentIndex_ < 0)
            currentIndex_ = 0;
        rebuildShuffleOrder (currentIndex_);
        notifyChanged();
    }
    return added > 0;
}

bool WinampAudioEngine::savePlaylistM3u (const juce::File& file) const
{
    return file.replaceWithText (formatM3uPlaylistText (playlist_));
}

bool WinampAudioEngine::loadTrackAtIndex (int index, std::unique_ptr<juce::AudioFormatReader> prepared)
{
    if (index < 0 || index >= (int) playlist_.size())
        return false;

    const auto& entry = playlist_[(size_t) index];

    transportSource_.stop();
    transportSource_.setSource (nullptr);
    readerSource_.reset();
    radioSource_.stopStream();

    if (entry.isStream())
    {
        activeIsStream_ = true;
        if (muxSource_ != nullptr)
            muxSource_->setUseRadio (true);
        currentIndex_ = index;
        playlist_[(size_t) index].liveStreamTitle.clear();
        lastError_.clear();
        radioSource_.startStream (entry.streamUrl);
        return true;
    }

    activeIsStream_ = false;
    if (muxSource_ != nullptr)
        muxSource_->setUseRadio (false);

    auto* reader = prepared ? prepared.release() : formatManager_.createReaderFor (entry.file);
    if (reader == nullptr)
    {
        lastError_ = "Unsupported or unreadable audio file: " + entry.file.getFileName();
        return false;
    }

    // Update entry metadata in case it was restored lazily from saved playlist XML
    auto& mutableEntry = playlist_[(size_t) index];
    mutableEntry.sampleRateHz = (int) std::llround (reader->sampleRate);
    mutableEntry.numChannels  = (int) reader->numChannels;
    if (reader->sampleRate > 0.0 && reader->lengthInSamples > 0)
    {
        mutableEntry.durationSec = (double) reader->lengthInSamples / reader->sampleRate;
        if (mutableEntry.durationSec > 0.1)
        {
            const double bits = (double) entry.file.getSize() * 8.0;
            mutableEntry.bitrateKbps = juce::jlimit (32, 9999,
                                                     (int) std::llround (bits / mutableEntry.durationSec / 1000.0));
        }
    }

    if (! readAheadThread_.isThreadRunning())
        readAheadThread_.startThread (juce::Thread::Priority::normal);
    readerSource_ = std::make_unique<juce::AudioFormatReaderSource> (reader, true);
    transportSource_.setSource (readerSource_.get(), 32768, &readAheadThread_, reader->sampleRate, reader->numChannels);
    currentIndex_ = index;
    lastError_.clear();
    return true;
}

void WinampAudioEngine::handleRadioMetadataChanged()
{
    if (! activeIsStream_)
        return;

    const auto meta = radioSource_.getMetadata();
    if (currentIndex_ >= 0 && currentIndex_ < (int) playlist_.size())
    {
        auto& entry = playlist_[(size_t) currentIndex_];
        if (meta.sampleRateHz > 0)
            entry.sampleRateHz = meta.sampleRateHz;
        if (meta.numChannels > 0)
            entry.numChannels = meta.numChannels;
        if (meta.bitrateKbps > 0)
            entry.bitrateKbps = meta.bitrateKbps;
        if (meta.liveTitle.isNotEmpty())
            entry.liveStreamTitle = meta.liveTitle;
        if (meta.stationName.isNotEmpty() && entry.displayTitle == makeDisplayTitleFromUrl (entry.streamUrl))
            entry.displayTitle = meta.stationName;
    }

    if (meta.status == RadioStreamStatus::error)
    {
        lastError_ = meta.errorMessage;
        if (playState_ == PlayState::playing)
            playState_ = PlayState::stopped;
    }
    notifyChanged();
}

bool WinampAudioEngine::playLocalFileOnce (const juce::File& file)
{
    const auto path = file.getFullPathName();
    if (path.startsWith ("\\\\") || path.startsWith ("//") || path.contains ("://")
        || ! isSupportedAudioFile (file))
        return false;

    const auto matches = [&file] (const TrackEntry& t)
    {
        return t.streamUrl.isEmpty() && t.file == file;
    };
    if (const auto* current = getCurrentTrack(); current && matches (*current)
        && playState_ == PlayState::playing)
    {
        stopAfterCurrent_ = true;
        return true;
    }

    // Open and validate before stopping the current transport or altering the
    // queue. Never feed the user's selection through the M3U/PLS importer.
    auto reader = createAudioReader (file);
    if (! reader || ! ensureAudioDeviceOpen())
        return false;

    const auto it = std::find_if (playlist_.begin(), playlist_.end(), matches);
    const int index = (int) std::distance (playlist_.begin(), it);
    const bool append = it == playlist_.end();
    if (append)
    {
        TrackEntry entry;
        entry.file = file;
        entry.displayTitle = file.getFileNameWithoutExtension().replaceCharacter ('_', ' ');
        playlist_.push_back (std::move (entry));
    }
    if (! loadTrackAtIndex (index, std::move (reader)))
    {
        if (append)
            playlist_.pop_back();
        return false;
    }
    if (append)
        rebuildShuffleOrder (index);
    startLoadedTrack (index, true);
    return true;
}

bool WinampAudioEngine::selectAndPlay (int index)
{
    if (index < 0 || index >= (int) playlist_.size())
        return false;

    if (playlist_[(size_t) index].isSystemFollow())
    {
        stop();
        currentIndex_ = index;
        notifyChanged();
        if (onSystemFollowActivated)
            onSystemFollowActivated();
        return true;
    }

    const bool isLocalTrack = ! playlist_[(size_t) index].isStream();
    if (isLocalTrack)
    {
        if (! loadTrackAtIndex (index))
        {
            const auto& failedEntry = playlist_[(size_t) index];
            const auto label = failedEntry.file.getFileName().isNotEmpty()
                                   ? failedEntry.file.getFileName()
                                   : failedEntry.displayTitle;
            notifyChanged();
            if (onUnsupportedFile)
                onUnsupportedFile (label);
            return false;
        }

        if (! ensureAudioDeviceOpen())
        {
            notifyChanged();
            return false;
        }
    }
    else
    {
        if (! ensureAudioDeviceOpen())
        {
            notifyChanged();
            return false;
        }

        if (! loadTrackAtIndex (index))
        {
            notifyChanged();
            return false;
        }
    }

    startLoadedTrack (index, false);
    return true;
}

void WinampAudioEngine::startLoadedTrack (int index, bool stopAfterCurrent)
{
    stopAfterCurrent_ = stopAfterCurrent;
    // Apply per-track EQ AUTO preset memory when switching tracks
    applyAutoEqForCurrentTrack();

    // Sync shuffle cursor
    for (int i = 0; i < (int) shuffleOrder_.size(); ++i)
    {
        if (shuffleOrder_[(size_t) i] == index)
        {
            shuffleCursor_ = i;
            break;
        }
    }

    if (! activeIsStream_)
    {
        transportSource_.setPosition (0.0);
        transportSource_.start();
    }
    playState_ = PlayState::playing;
    notifyChanged();
}

bool WinampAudioEngine::play()
{
    if (playlist_.empty())
        return false;

    if (activeIsStream_)
    {
        if (playState_ == PlayState::paused && radioSource_.isActive())
        {
            if (! ensureAudioDeviceOpen())
                return false;
            radioSource_.setPaused (false);
            playState_ = PlayState::playing;
            notifyChanged();
            return true;
        }
        const int idx = (currentIndex_ >= 0 && currentIndex_ < (int) playlist_.size()) ? currentIndex_ : 0;
        return selectAndPlay (idx);
    }

    if (playState_ == PlayState::paused && readerSource_ != nullptr)
    {
        if (! ensureAudioDeviceOpen())
            return false;
        transportSource_.start();
        playState_ = PlayState::playing;
        notifyChanged();
        return true;
    }

    if (playState_ == PlayState::playing && readerSource_ != nullptr)
    {
        // Classic Winamp behavior: pressing Play while already playing restarts current track
        stopAfterCurrent_ = false;
        transportSource_.setPosition (0.0);
        notifyChanged();
        return true;
    }

    int idx = (currentIndex_ >= 0 && currentIndex_ < (int) playlist_.size()) ? currentIndex_ : 0;
    // Play (>) skips [SYS] sentinel when playable tracks exist; only activates [SYS] if it is the sole item
    if (playlist_[(size_t) idx].isSystemFollow())
    {
        const int playableIdx = findFirstPlayableTrackIndex();
        if (playableIdx >= 0)
            idx = playableIdx;
    }
    return selectAndPlay (idx);
}

void WinampAudioEngine::pause()
{
    if (activeIsStream_)
    {
        if (playState_ == PlayState::playing && radioSource_.isActive())
        {
            radioSource_.setPaused (true);
            playState_ = PlayState::paused;
            notifyChanged();
        }
        else if (playState_ == PlayState::paused && radioSource_.isActive())
        {
            if (ensureAudioDeviceOpen())
            {
                radioSource_.setPaused (false);
                playState_ = PlayState::playing;
                notifyChanged();
            }
        }
        return;
    }

    if (playState_ == PlayState::playing)
    {
        transportSource_.stop();
        playState_ = PlayState::paused;
        notifyChanged();
    }
    else if (playState_ == PlayState::paused && readerSource_ != nullptr)
    {
        if (ensureAudioDeviceOpen())
        {
            transportSource_.start();
            playState_ = PlayState::playing;
            notifyChanged();
        }
    }
}

void WinampAudioEngine::togglePlayPause()
{
    if (playState_ == PlayState::playing)
        pause();
    else
        play();
}

void WinampAudioEngine::stop()
{
    stopAfterCurrent_ = false;
    transportSource_.stop();
    transportSource_.setPosition (0.0);
    radioSource_.stopStream();
    playState_ = PlayState::stopped;
    if (processingSource_ != nullptr)
        processingSource_->clearVisRing();
    notifyChanged();
}

int WinampAudioEngine::findFirstPlayableTrackIndex() const noexcept
{
    for (int i = 0; i < (int) playlist_.size(); ++i)
        if (! playlist_[(size_t) i].isSystemFollow())
            return i;
    return -1;
}

void WinampAudioEngine::rebuildShuffleOrder (int anchorIndex)
{
    const int n = (int) playlist_.size();
    shuffleOrder_.clear();
    shuffleOrder_.reserve ((size_t) n);
    // Only include playable tracks (local files & radio streams) in shuffle order — NEVER [SYS] sentinel!
    for (int i = 0; i < n; ++i)
        if (! playlist_[(size_t) i].isSystemFollow())
            shuffleOrder_.push_back (i);

    const int m = (int) shuffleOrder_.size();
    if (m > 1)
    {
        std::random_device rd;
        std::mt19937 rng (rd());
        std::shuffle (shuffleOrder_.begin(), shuffleOrder_.end(), rng);

        if (anchorIndex >= 0 && anchorIndex < n && ! playlist_[(size_t) anchorIndex].isSystemFollow())
        {
            auto it = std::find (shuffleOrder_.begin(), shuffleOrder_.end(), anchorIndex);
            if (it != shuffleOrder_.end())
                std::iter_swap (shuffleOrder_.begin(), it);
            shuffleCursor_ = 0;
        }
        else
        {
            shuffleCursor_ = -1;
        }
    }
    else
    {
        shuffleCursor_ = (m == 1 ? 0 : -1);
    }
}

int WinampAudioEngine::chooseNextIndex (bool manualAdvance, bool wrapIfRepeat)
{
    if (! manualAdvance && stopAfterCurrent_)
        return -1;
    const int n = (int) playlist_.size();
    if (n <= 0)
        return -1;

    if (findFirstPlayableTrackIndex() < 0)
        return -1;

    if (shuffle_)
    {
        int playableCount = 0;
        for (const auto& t : playlist_)
            if (! t.isSystemFollow())
                ++playableCount;
        if ((int) shuffleOrder_.size() != playableCount)
            rebuildShuffleOrder (currentIndex_);
        if (shuffleOrder_.empty())
            return -1;

        const int nextCur = shuffleCursor_ + 1;
        if (nextCur < (int) shuffleOrder_.size())
        {
            shuffleCursor_ = nextCur;
            return shuffleOrder_[(size_t) shuffleCursor_];
        }
        if (manualAdvance || (wrapIfRepeat && repeat_))
        {
            rebuildShuffleOrder (-1);
            shuffleCursor_ = 0;
            return shuffleOrder_[0];
        }
        return -1;
    }

    const int start = (currentIndex_ >= 0 && currentIndex_ < n) ? currentIndex_ : -1;
    for (int i = start + 1; i < n; ++i)
        if (! playlist_[(size_t) i].isSystemFollow())
            return i;

    if (manualAdvance || (wrapIfRepeat && repeat_))
    {
        for (int i = 0; i <= start && i < n; ++i)
            if (! playlist_[(size_t) i].isSystemFollow())
                return i;
    }
    return -1;
}

int WinampAudioEngine::choosePrevIndex()
{
    const int n = (int) playlist_.size();
    if (n <= 0)
        return -1;

    if (findFirstPlayableTrackIndex() < 0)
        return -1;

    if (shuffle_)
    {
        int playableCount = 0;
        for (const auto& t : playlist_)
            if (! t.isSystemFollow())
                ++playableCount;
        if ((int) shuffleOrder_.size() != playableCount)
            rebuildShuffleOrder (currentIndex_);
        if (shuffleOrder_.empty())
            return -1;
        const int m = (int) shuffleOrder_.size();
        shuffleCursor_ = (shuffleCursor_ > 0) ? (shuffleCursor_ - 1) : (m - 1);
        return shuffleOrder_[(size_t) shuffleCursor_];
    }

    const int start = (currentIndex_ >= 0 && currentIndex_ < n) ? currentIndex_ : n;
    for (int i = start - 1; i >= 0; --i)
        if (! playlist_[(size_t) i].isSystemFollow())
            return i;
    for (int i = n - 1; i >= start && i >= 0; --i)
        if (! playlist_[(size_t) i].isSystemFollow())
            return i;
    return -1;
}

bool WinampAudioEngine::nextTrack (bool wrapIfRepeat)
{
    const int next = chooseNextIndex (/*manualAdvance=*/true, wrapIfRepeat);
    if (next < 0)
        return false;
    return selectAndPlay (next);
}

bool WinampAudioEngine::prevTrack()
{
    if (! activeIsStream_ && playState_ == PlayState::playing && getCurrentPositionSec() > 3.0)
    {
        setPositionSec (0.0);
        return true;
    }
    const int prev = choosePrevIndex();
    if (prev < 0)
        return false;
    return selectAndPlay (prev);
}

bool WinampAudioEngine::isCurrentTrackStream() const noexcept
{
    if (const auto* t = getCurrentTrack())
        return t->isStream();
    return activeIsStream_;
}

RadioStreamStatus WinampAudioEngine::getRadioStatus() const noexcept
{
    if (! activeIsStream_)
        return RadioStreamStatus::idle;
    return radioSource_.getMetadata().status;
}

RadioStreamMetadata WinampAudioEngine::getRadioMetadata() const
{
    if (! activeIsStream_)
    {
        RadioStreamMetadata empty;
        empty.targetBufferSec = radioSource_.getTargetBufferSeconds();
        return empty;
    }
    return radioSource_.getMetadata();
}

void WinampAudioEngine::setRadioBufferSeconds (float seconds) noexcept
{
    radioSource_.setTargetBufferSeconds (seconds);
}

float WinampAudioEngine::getRadioBufferSeconds() const noexcept
{
    return radioSource_.getTargetBufferSeconds();
}

juce::String WinampAudioEngine::getCurrentStreamLiveTitle() const
{
    if (const auto* t = getCurrentTrack())
        if (t->liveStreamTitle.isNotEmpty())
            return t->liveStreamTitle;
    if (activeIsStream_)
        return radioSource_.getMetadata().liveTitle;
    return {};
}

double WinampAudioEngine::getCurrentPositionSec() const noexcept
{
    if (activeIsStream_)
        return radioSource_.getElapsedSec();
    if (readerSource_ == nullptr)
        return 0.0;
    return juce::jmax (0.0, transportSource_.getCurrentPosition());
}

double WinampAudioEngine::getCurrentDurationSec() const noexcept
{
    if (activeIsStream_)
        return 0.0;
    if (readerSource_ != nullptr)
    {
        const double len = transportSource_.getLengthInSeconds();
        if (len > 0.0)
            return len;
    }
    if (auto* t = getCurrentTrack())
        return t->durationSec;
    return 0.0;
}

double WinampAudioEngine::getNormalizedPosition() const noexcept
{
    if (activeIsStream_)
        return 0.0;
    const double dur = getCurrentDurationSec();
    if (dur <= 0.001)
        return 0.0;
    return juce::jlimit (0.0, 1.0, getCurrentPositionSec() / dur);
}

void WinampAudioEngine::setNormalizedPosition (double norm01)
{
    if (activeIsStream_)
        return;
    const double dur = getCurrentDurationSec();
    if (dur <= 0.001)
        return;
    setPositionSec (juce::jlimit (0.0, 1.0, norm01) * dur);
}

void WinampAudioEngine::setPositionSec (double sec)
{
    if (activeIsStream_ || readerSource_ == nullptr)
        return;
    const double dur = getCurrentDurationSec();
    transportSource_.setPosition (juce::jlimit (0.0, juce::jmax (0.0, dur - 0.02), sec));
    notifyChanged();
}

void WinampAudioEngine::setVolume (float vol01) noexcept
{
    if (processingSource_ != nullptr)
        processingSource_->setVolume (vol01);
}

float WinampAudioEngine::getVolume() const noexcept
{
    return processingSource_ != nullptr ? processingSource_->getVolume() : 0.85f;
}

void WinampAudioEngine::setBalance (float panNeg1To1) noexcept
{
    if (processingSource_ != nullptr)
        processingSource_->setBalance (panNeg1To1);
}

float WinampAudioEngine::getBalance() const noexcept
{
    return processingSource_ != nullptr ? processingSource_->getBalance() : 0.0f;
}

void WinampAudioEngine::setShuffle (bool enabled)
{
    if (shuffle_ == enabled)
        return;
    shuffle_ = enabled;
    if (shuffle_)
        rebuildShuffleOrder (currentIndex_);
    notifyChanged();
}

void WinampAudioEngine::setRepeat (bool enabled)
{
    if (repeat_ == enabled)
        return;
    repeat_ = enabled;
    notifyChanged();
}

void WinampAudioEngine::setEqEnabled (bool enabled) noexcept
{
    eqEnabled_ = enabled;
    if (processingSource_ != nullptr)
        processingSource_->setEqEnabled (enabled);
}

bool WinampAudioEngine::isEqEnabled() const noexcept
{
    return processingSource_ != nullptr ? processingSource_->isEqEnabled() : eqEnabled_;
}

void WinampAudioEngine::setEqAuto (bool enabled)
{
    if (eqAuto_ == enabled)
        return;

    eqAuto_ = enabled;
    if (eqAuto_)
    {
        const auto key = getCurrentTrackEqKey();
        if (key.isNotEmpty() && eqTrackPresets_.find (key) != eqTrackPresets_.end())
            applyAutoEqForCurrentTrack();
        else
            eqDefaultCurve_ = getCurrentEqCurve();
    }
    notifyChanged();
}

void WinampAudioEngine::setPreampDb (float db) noexcept
{
    if (processingSource_ != nullptr)
        processingSource_->setPreampDb (db);
    recordCurrentEqChange();
}

float WinampAudioEngine::getPreampDb() const noexcept
{
    return processingSource_ != nullptr ? processingSource_->getPreampDb() : 0.0f;
}

void WinampAudioEngine::setEqBandDb (int bandIndex, float db) noexcept
{
    if (processingSource_ != nullptr)
        processingSource_->setBandDb (bandIndex, db);
    recordCurrentEqChange();
}

float WinampAudioEngine::getEqBandDb (int bandIndex) const noexcept
{
    return processingSource_ != nullptr ? processingSource_->getBandDb (bandIndex) : 0.0f;
}

std::array<float, kEqBandCount> WinampAudioEngine::getAllEqBandsDb() const noexcept
{
    std::array<float, kEqBandCount> out {};
    for (int i = 0; i < kEqBandCount; ++i)
        out[(size_t) i] = getEqBandDb (i);
    return out;
}

void WinampAudioEngine::applyEqPreset (const EqPreset& preset) noexcept
{
    {
        const juce::ScopedValueSetter<bool> guard (applyingAutoEq_, true);
        if (processingSource_ != nullptr)
        {
            processingSource_->setPreampDb (preset.preampDb);
            for (int i = 0; i < kEqBandCount; ++i)
                processingSource_->setBandDb (i, preset.bandsDb[(size_t) i]);
        }
    }
    recordCurrentEqChange();
}

void WinampAudioEngine::resetEqFlat() noexcept
{
    {
        const juce::ScopedValueSetter<bool> guard (applyingAutoEq_, true);
        if (processingSource_ != nullptr)
        {
            processingSource_->setPreampDb (0.0f);
            for (int i = 0; i < kEqBandCount; ++i)
                processingSource_->setBandDb (i, 0.0f);
        }
    }
    recordCurrentEqChange();
}

juce::String WinampAudioEngine::getTrackEqKey (const TrackEntry& track)
{
    if (track.isStream())
        return track.streamUrl.trim();
    if (track.file != juce::File())
    {
       #if JUCE_WINDOWS
        return track.file.getFullPathName().trim().toLowerCase();
       #else
        return track.file.getFullPathName().trim();
       #endif
    }
    return {};
}

juce::String WinampAudioEngine::getCurrentTrackEqKey() const
{
    if (const auto* tr = getCurrentTrack())
        return getTrackEqKey (*tr);
    return {};
}

WinampAudioEngine::EqCurve WinampAudioEngine::getCurrentEqCurve() const noexcept
{
    EqCurve curve {};
    curve[0] = getPreampDb();
    for (int i = 0; i < kEqBandCount; ++i)
        curve[(size_t) (i + 1)] = getEqBandDb (i);
    return curve;
}

bool WinampAudioEngine::hasSavedEqPresetForTrack (const juce::String& trackKey) const
{
    if (trackKey.isEmpty())
        return false;
    return eqTrackPresets_.find (trackKey) != eqTrackPresets_.end();
}

void WinampAudioEngine::clearEqTrackPresets()
{
    eqTrackPresets_.clear();
    eqTrackPresetOrder_.clear();
    eqDefaultCurve_.fill (0.0f);
}

void WinampAudioEngine::applyEqCurveRaw (const EqCurve& curve) noexcept
{
    if (processingSource_ == nullptr)
        return;
    processingSource_->setPreampDb (clampEqDb (curve[0]));
    for (int i = 0; i < kEqBandCount; ++i)
        processingSource_->setBandDb (i, clampEqDb (curve[(size_t) (i + 1)]));
}

void WinampAudioEngine::upsertTrackEqPreset (const juce::String& key, const EqCurve& curve)
{
    if (key.isEmpty())
        return;

    EqCurve clamped {};
    for (size_t i = 0; i < clamped.size(); ++i)
        clamped[i] = clampEqDb (curve[i]);

    eqTrackPresets_[key] = clamped;
    eqTrackPresetOrder_.erase (std::remove (eqTrackPresetOrder_.begin(), eqTrackPresetOrder_.end(), key),
                               eqTrackPresetOrder_.end());
    eqTrackPresetOrder_.push_back (key);

    while ((int) eqTrackPresets_.size() > kMaxEqTrackPresets && ! eqTrackPresetOrder_.empty())
    {
        const auto oldestKey = eqTrackPresetOrder_.front();
        eqTrackPresetOrder_.erase (eqTrackPresetOrder_.begin());
        eqTrackPresets_.erase (oldestKey);
    }
}

void WinampAudioEngine::recordCurrentEqChange()
{
    if (applyingAutoEq_)
        return;

    const EqCurve cur = getCurrentEqCurve();
    if (eqAuto_)
    {
        const auto key = getCurrentTrackEqKey();
        if (key.isNotEmpty())
            upsertTrackEqPreset (key, cur);
        else
            eqDefaultCurve_ = cur;
    }
    else
    {
        eqDefaultCurve_ = cur;
    }
}

void WinampAudioEngine::applyAutoEqForCurrentTrack()
{
    if (! eqAuto_)
        return;

    const auto key = getCurrentTrackEqKey();
    const juce::ScopedValueSetter<bool> guard (applyingAutoEq_, true);
    if (key.isNotEmpty())
    {
        const auto it = eqTrackPresets_.find (key);
        if (it != eqTrackPresets_.end())
        {
            applyEqCurveRaw (it->second);
            eqTrackPresetOrder_.erase (std::remove (eqTrackPresetOrder_.begin(), eqTrackPresetOrder_.end(), key),
                                       eqTrackPresetOrder_.end());
            eqTrackPresetOrder_.push_back (key);
            return;
        }
    }
    applyEqCurveRaw (eqDefaultCurve_);
}

void WinampAudioEngine::selectTrackForAutoEqTest (int index)
{
    if (index < 0 || index >= (int) playlist_.size())
        return;
    currentIndex_ = index;
    applyAutoEqForCurrentTrack();
    notifyChanged();
}

juce::ValueTree WinampAudioEngine::saveStateToValueTree() const
{
    juce::ValueTree node ("eqAutoState");
    node.setProperty ("version",   1, nullptr);
    node.setProperty ("eqEnabled", isEqEnabled(), nullptr);
    node.setProperty ("eqAuto",    eqAuto_, nullptr);

    const auto cur = getCurrentEqCurve();
    node.setProperty ("eqPreamp",      (double) cur[0], nullptr);
    node.setProperty ("defaultPreamp", (double) eqDefaultCurve_[0], nullptr);
    for (int i = 0; i < kEqBandCount; ++i)
    {
        node.setProperty ("eqBand"      + juce::String (i), (double) cur[(size_t) (i + 1)], nullptr);
        node.setProperty ("defaultBand" + juce::String (i), (double) eqDefaultCurve_[(size_t) (i + 1)], nullptr);
    }

    juce::ValueTree presetsNode ("trackPresets");
    auto emitPreset = [&] (const juce::String& key, const EqCurve& curve)
    {
        juce::ValueTree p ("preset");
        p.setProperty ("key",    key, nullptr);
        p.setProperty ("preamp", (double) curve[0], nullptr);
        for (int i = 0; i < kEqBandCount; ++i)
            p.setProperty ("b" + juce::String (i), (double) curve[(size_t) (i + 1)], nullptr);
        presetsNode.appendChild (p, nullptr);
    };

    for (const auto& key : eqTrackPresetOrder_)
    {
        const auto it = eqTrackPresets_.find (key);
        if (it != eqTrackPresets_.end())
            emitPreset (key, it->second);
    }
    for (const auto& kv : eqTrackPresets_)
    {
        if (std::find (eqTrackPresetOrder_.begin(), eqTrackPresetOrder_.end(), kv.first) == eqTrackPresetOrder_.end())
            emitPreset (kv.first, kv.second);
    }

    node.appendChild (presetsNode, nullptr);
    return node;
}

void WinampAudioEngine::loadStateFromValueTree (const juce::ValueTree& state)
{
    if (! state.isValid())
        return;

    const bool isDirectNode = state.hasType ("eqAutoState");
    const juce::ValueTree node = isDirectNode ? state : state.getChildWithName ("eqAutoState");
    if (! node.isValid())
        return;

    const juce::ScopedValueSetter<bool> guard (applyingAutoEq_, true);

    eqTrackPresets_.clear();
    eqTrackPresetOrder_.clear();
    eqDefaultCurve_.fill (0.0f);

    if (node.hasProperty ("defaultPreamp"))
        eqDefaultCurve_[0] = clampEqDb ((float) (double) node.getProperty ("defaultPreamp"));
    for (int i = 0; i < kEqBandCount; ++i)
    {
        const auto key = "defaultBand" + juce::String (i);
        if (node.hasProperty (key))
            eqDefaultCurve_[(size_t) (i + 1)] = clampEqDb ((float) (double) node.getProperty (key));
    }

    if (const auto presetsNode = node.getChildWithName ("trackPresets"); presetsNode.isValid())
    {
        for (int idx = 0; idx < presetsNode.getNumChildren(); ++idx)
        {
            const auto p = presetsNode.getChild (idx);
            if (! p.hasType ("preset"))
                continue;
            const auto key = p.getProperty ("key", "").toString().trim();
            if (key.isEmpty())
                continue;

            EqCurve curve {};
            curve[0] = clampEqDb ((float) (double) p.getProperty ("preamp", 0.0));
            for (int b = 0; b < kEqBandCount; ++b)
                curve[(size_t) (b + 1)] = clampEqDb ((float) (double) p.getProperty ("b" + juce::String (b), 0.0));
            upsertTrackEqPreset (key, curve);
        }
    }

    if (isDirectNode)
    {
        if (node.hasProperty ("eqEnabled"))
            setEqEnabled ((bool) node.getProperty ("eqEnabled"));
        if (node.hasProperty ("eqAuto"))
            eqAuto_ = (bool) node.getProperty ("eqAuto");

        EqCurve liveCurve = getCurrentEqCurve();
        bool hasLive = false;
        if (node.hasProperty ("eqPreamp"))
        {
            liveCurve[0] = clampEqDb ((float) (double) node.getProperty ("eqPreamp"));
            hasLive = true;
        }
        for (int i = 0; i < kEqBandCount; ++i)
        {
            const auto key = "eqBand" + juce::String (i);
            if (node.hasProperty (key))
            {
                liveCurve[(size_t) (i + 1)] = clampEqDb ((float) (double) node.getProperty (key));
                hasLive = true;
            }
        }
        if (hasLive)
            applyEqCurveRaw (liveCurve);
    }
}

void WinampAudioEngine::computeVisualizer (std::array<float, 19>& bars19,
                                           std::array<float, 19>& peaks19,
                                           std::array<float, 76>& scope76,
                                           float dtSec)
{
    dtSec = juce::jlimit (0.004f, 0.1f, dtSec);
    const bool active = (playState_ == PlayState::playing && processingSource_ != nullptr);

    if (active)
    {
        std::array<float, kVisFftSize> pcm {};
        processingSource_->copyRecentVisSamples (pcm.data(), kVisFftSize);

        // Downsample 512 samples -> 76 oscilloscope pixels
        for (int x = 0; x < 76; ++x)
        {
            const int srcIdx = juce::jlimit (0, kVisFftSize - 1, (x * kVisFftSize) / 76);
            visScope_[(size_t) x] = juce::jlimit (-1.0f, 1.0f, pcm[(size_t) srcIdx] * 1.4f);
        }

        // Windowed FFT for 19 Winamp classic log-spaced bars
        visFftData_.fill (0.0f);
        for (int i = 0; i < kVisFftSize; ++i)
            visFftData_[(size_t) i] = pcm[(size_t) i] * visWindow_[(size_t) i];

        visFft_.performFrequencyOnlyForwardTransform (visFftData_.data());

        // Classic Winamp 19-band logarithmic bin table across 256 FFT bins
        static constexpr std::array<int, 20> kBinEdges = {
            1, 2, 3, 4, 5, 6, 8, 10, 13, 17, 22, 28, 36, 47, 61, 79, 103, 134, 175, 240
        };

        const float fallRate = 2.6f * dtSec;
        for (int b = 0; b < 19; ++b)
        {
            const int b0 = kBinEdges[(size_t) b];
            const int b1 = juce::jmax (b0 + 1, kBinEdges[(size_t) b + 1]);
            float peakMag = 0.0f;
            for (int k = b0; k < b1 && k < kVisFftSize / 2; ++k)
                peakMag = juce::jmax (peakMag, visFftData_[(size_t) k]);

            // Convert magnitude to perceptually pleasing [0..1] bar height
            const float normMag = peakMag / (float) (kVisFftSize / 4);
            const float db = 20.0f * std::log10 (juce::jmax (1e-5f, normMag));
            // Slight high-frequency tilt (+0.15 per band) like classic Winamp analyzer
            const float level = juce::jlimit (0.0f, 1.0f, (db + 54.0f + (float) b * 0.65f) / 54.0f);

            if (level >= visBars_[(size_t) b])
                visBars_[(size_t) b] = level;
            else
                visBars_[(size_t) b] = juce::jmax (0.0f, visBars_[(size_t) b] - fallRate);

            if (visBars_[(size_t) b] >= visPeaks_[(size_t) b])
            {
                visPeaks_[(size_t) b] = visBars_[(size_t) b];
                visPeakVel_[(size_t) b] = 0.0f;
            }
            else
            {
                visPeakVel_[(size_t) b] += 1.6f * dtSec;
                visPeaks_[(size_t) b] = juce::jmax (visBars_[(size_t) b],
                                                    visPeaks_[(size_t) b] - visPeakVel_[(size_t) b] * dtSec);
            }
        }
    }
    else
    {
        // Smooth decay to rest when stopped/paused
        const float decay = 3.0f * dtSec;
        for (int b = 0; b < 19; ++b)
        {
            visBars_[(size_t) b]  = juce::jmax (0.0f, visBars_[(size_t) b] - decay);
            visPeaks_[(size_t) b] = juce::jmax (0.0f, visPeaks_[(size_t) b] - decay * 0.7f);
            visPeakVel_[(size_t) b] = 0.0f;
        }
        for (int x = 0; x < 76; ++x)
            visScope_[(size_t) x] *= juce::jmax (0.0f, 1.0f - 10.0f * dtSec);
    }

    bars19  = visBars_;
    peaks19 = visPeaks_;
    scope76 = visScope_;
}

void WinampAudioEngine::timerCallback()
{
    if (playState_ != PlayState::playing || activeIsStream_ || readerSource_ == nullptr)
        return;

    if (transportSource_.hasStreamFinished())
    {
        const int next = chooseNextIndex (/*manualAdvance=*/false, /*wrapIfRepeat=*/true);
        if (next >= 0)
        {
            selectAndPlay (next);
        }
        else
        {
            stop();
        }
    }
}

void WinampAudioEngine::notifyChanged()
{
    if (onStateChanged)
        onStateChanged();
}

} // namespace y2k::winamp
