#include "source/system/SystemMediaInfo.h"

#if defined(__APPLE__)

#import <Cocoa/Cocoa.h>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <thread>

namespace y2k::media
{

namespace
{
    bool isBundleRunning (NSString* bundleId)
    {
        @autoreleasepool
        {
            NSArray<NSRunningApplication*>* apps =
                [NSRunningApplication runningApplicationsWithBundleIdentifier: bundleId];
            return apps != nil && [apps count] > 0;
        }
    }

    juce::String nsStringToJuce (id obj)
    {
        if (obj == nil || ! [obj isKindOfClass: [NSString class]])
            return {};
        const char* utf8 = [(NSString*) obj UTF8String];
        return utf8 != nullptr ? juce::String::fromUTF8 (utf8).trim() : juce::String();
    }

    double nsNumberToDouble (id obj)
    {
        if (obj == nil || ! [obj isKindOfClass: [NSNumber class]])
            return 0.0;
        return [(NSNumber*) obj doubleValue];
    }

    bool runOsascriptCommand (const juce::String& script)
    {
        if (script.isEmpty())
            return false;
        juce::ChildProcess proc;
        juce::StringArray args;
        args.add ("/usr/bin/osascript");
        args.add ("-e");
        args.add (script);
        if (! proc.start (args))
            return false;
        proc.waitForProcessToFinish (1200);
        return proc.getExitCode() == 0;
    }

    class MacMediaBackend final : public IPlatformMediaBackend
    {
    public:
        MacMediaBackend() = default;
        ~MacMediaBackend() override { stop(); }

        void start (std::function<void (SystemMediaSnapshot)> onUpdate) override
        {
            stop();
            onUpdate_ = std::move (onUpdate);
            stopRequested_.store (false, std::memory_order_release);

            @autoreleasepool
            {
                observerTokens_ = [[NSMutableArray alloc] init];
                NSDistributedNotificationCenter* dnc = [NSDistributedNotificationCenter defaultCenter];

                auto addObs = [&] (NSString* name, const char* appId, const char* appName)
                {
                    id tok = [dnc addObserverForName: name
                                              object: nil
                                               queue: nil
                                          usingBlock: ^(NSNotification* note)
                                          {
                                              handleNotification (note, appId, appName);
                                          }];
                    if (tok != nil)
                        [observerTokens_ addObject: tok];
                };

                addObs (@"com.apple.Music.playerInfo",           "com.apple.Music",   "Apple Music");
                addObs (@"com.spotify.client.PlaybackStateChanged", "com.spotify.client", "Spotify");
            }

            worker_ = std::thread ([this]() { runCommandWorker(); });
        }

        void stop() override
        {
            stopRequested_.store (true, std::memory_order_release);
            cv_.notify_all();
            if (worker_.joinable())
                worker_.join();

            @autoreleasepool
            {
                if (observerTokens_ != nil)
                {
                    NSDistributedNotificationCenter* dnc = [NSDistributedNotificationCenter defaultCenter];
                    for (id tok in observerTokens_)
                        [dnc removeObserver: tok];
                    [observerTokens_ removeAllObjects];
                    observerTokens_ = nil;
                }
            }
        }

        bool sendCommand (TransportCommand cmd) override
        {
            if (stopRequested_.load (std::memory_order_acquire))
                return false;
            {
                std::lock_guard<std::mutex> lk (cmdMutex_);
                cmdQueue_.push_back (cmd);
            }
            cv_.notify_one();
            return true;
        }

    private:
        void handleNotification (NSNotification* note, const char* appId, const char* appName)
        {
            if (stopRequested_.load (std::memory_order_acquire) || note == nil)
                return;

            NSDictionary* info = [note userInfo];
            if (info == nil)
                return;

            SystemMediaSnapshot snap;
            snap.sourceAppId     = appId;
            snap.sourceAppName   = appName;
            snap.snapshotWallSec = juce::Time::getMillisecondCounterHiRes() * 0.001;
            snap.title           = nsStringToJuce ([info objectForKey: @"Name"]);
            snap.artist          = nsStringToJuce ([info objectForKey: @"Artist"]);
            snap.album           = nsStringToJuce ([info objectForKey: @"Album"]);

            const auto stateStr  = nsStringToJuce ([info objectForKey: @"Player State"]).toLowerCase();
            snap.playing         = (stateStr == "playing");
            snap.active          = snap.title.isNotEmpty() && (stateStr == "playing" || stateStr == "paused");

            const double durRaw  = nsNumberToDouble ([info objectForKey: @"Total Time"]);
            snap.durationSec     = (durRaw > 10000.0) ? (durRaw * 0.001) : juce::jmax (0.0, durRaw);
            snap.positionSec     = juce::jmax (0.0, nsNumberToDouble ([info objectForKey: @"Playback Position"]));

            {
                std::lock_guard<std::mutex> lk (cmdMutex_);
                lastActiveAppId_ = appId;
            }

            if (onUpdate_)
                onUpdate_ (std::move (snap));
        }

        void runCommandWorker()
        {
            while (! stopRequested_.load (std::memory_order_acquire))
            {
                TransportCommand cmd = TransportCommand::playPause;
                juce::String targetApp;
                {
                    std::unique_lock<std::mutex> lk (cmdMutex_);
                    cv_.wait_for (lk, std::chrono::milliseconds (500), [this]()
                    {
                        return stopRequested_.load (std::memory_order_acquire) || ! cmdQueue_.empty();
                    });
                    if (stopRequested_.load (std::memory_order_acquire) || cmdQueue_.empty())
                        continue;
                    cmd = cmdQueue_.front();
                    cmdQueue_.pop_front();
                    targetApp = lastActiveAppId_;
                }

                // 仅向已经在运行的播放器发指令，绝不误启动未开的 Apple Music / Spotify
                const bool spotifyRunning = isBundleRunning (@"com.spotify.client");
                const bool musicRunning   = isBundleRunning (@"com.apple.Music");

                juce::String appName;
                if (targetApp == "com.spotify.client" && spotifyRunning)
                    appName = "Spotify";
                else if (targetApp == "com.apple.Music" && musicRunning)
                    appName = "Music";
                else if (spotifyRunning)
                    appName = "Spotify";
                else if (musicRunning)
                    appName = "Music";

                if (appName.isEmpty())
                    continue;

                const char* verb = (cmd == TransportCommand::nextTrack) ? "next track"
                                 : (cmd == TransportCommand::prevTrack) ? "previous track"
                                                                        : "playpause";
                runOsascriptCommand ("tell application \"" + appName + "\" to " + verb);
            }
        }

        std::function<void (SystemMediaSnapshot)> onUpdate_;
        std::atomic<bool>                         stopRequested_ { false };
        NSMutableArray*                           observerTokens_ = nil;
        std::mutex                                cmdMutex_;
        std::condition_variable                   cv_;
        std::deque<TransportCommand>              cmdQueue_;
        juce::String                              lastActiveAppId_;
        std::thread                               worker_;
    };
} // namespace

std::unique_ptr<IPlatformMediaBackend> createPlatformMediaBackend()
{
    return std::make_unique<MacMediaBackend>();
}

} // namespace y2k::media

#endif // defined(__APPLE__)
