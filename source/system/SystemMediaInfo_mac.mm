// 避免 JuceHeader.h 的全局 `using namespace juce;` 与随后 import 的
// Cocoa/CoreServices → MacTypes.h 里的 C 类型 Point / Component 撞名。
#define DONT_SET_USING_JUCE_NAMESPACE 1
#include "source/system/SystemMediaInfo.h"

#if defined(__APPLE__)

#import <Cocoa/Cocoa.h>
#import <Carbon/Carbon.h>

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
    pid_t runningPid (NSString* bundleId)
    {
        @autoreleasepool
        {
            NSArray<NSRunningApplication*>* apps =
                [NSRunningApplication runningApplicationsWithBundleIdentifier: bundleId];
            return apps != nil && [apps count] > 0 ? [[apps firstObject] processIdentifier] : 0;
        }
    }

    pid_t playerPid (const juce::String& appId)
    {
        if (appId == "com.spotify.client") return runningPid (@"com.spotify.client");
        if (appId == "com.apple.Music") return runningPid (@"com.apple.Music");
        return 0;
    }

    // A newly visible title bar must never open a system permission dialog
    // in the background. Notifications still give us a read-only song title.
    bool automationAllowed (pid_t pid)
    {
        if (pid == 0) return false;
        if (@available (macOS 10.14, *))
        {
            AEAddressDesc target {};
            if (AECreateDesc (typeKernelProcessID, &pid, sizeof (pid), &target) != noErr)
                return false;
            const auto status = AEDeterminePermissionToAutomateTarget (&target, typeWildCard, typeWildCard, false);
            AEDisposeDesc (&target);
            return status == noErr;
        }
        return true;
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

    bool runOsascriptCommand (const juce::String& script, juce::String* outStdout = nullptr)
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
        if (! proc.waitForProcessToFinish (1200))
        {
            proc.kill();
            return false;
        }
        if (outStdout != nullptr)
            *outStdout = proc.readAllProcessOutput().trim();
        return proc.getExitCode() == 0;
    }

    bool queryRunningPlayerSnapshot (const char* appName,
                                     const char* bundleId,
                                     const char* displayName,
                                     bool durationInMs,
                                     SystemMediaSnapshot& outSnap)
    {
        // 单条受保护查询脚本：由调用方先验 NSRunningApplication 确认已运行，绝不拉起未开播放器
        const auto pid = playerPid (bundleId);
        if (! automationAllowed (pid)) return false;
        const juce::String script =
            "if application \"" + juce::String (appName) + "\" is not running then return \"\"\n"
            "tell application \"" + juce::String (appName) + "\"\n"
            "  set st to (player state as string)\n"
            "  if st is \"playing\" or st is \"paused\" then\n"
            "    set tName to (name of current track as string)\n"
            "    set tArt to (artist of current track as string)\n"
            "    set tAlb to (album of current track as string)\n"
            "    set tDur to (duration of current track as string)\n"
            "    set tPos to (player position as string)\n"
            "    return st & tab & tName & tab & tArt & tab & tAlb & tab & tDur & tab & tPos\n"
            "  end if\n"
            "end tell\n"
            "return \"\"";

        juce::String output;
        if (! runOsascriptCommand (script, &output) || output.isEmpty() || pid != playerPid (bundleId))
            return false;

        juce::StringArray parts;
        parts.addTokens (output, "\t", {});
        if (parts.size() < 6)
            return false;

        const auto stLower = parts[0].trim().toLowerCase();
        if (stLower != "playing" && stLower != "paused")
            return false;

        outSnap = {};
        outSnap.sourceAppId     = bundleId;
        outSnap.sourceAppName   = displayName;
        outSnap.snapshotWallSec = juce::Time::getMillisecondCounterHiRes() * 0.001;
        outSnap.title           = parts[1].trim();
        outSnap.artist          = parts[2].trim();
        outSnap.album           = parts[3].trim();
        outSnap.playing         = (stLower == "playing");
        outSnap.active          = outSnap.title.isNotEmpty();
        outSnap.sessionId       = static_cast<uint64_t> (pid);
        outSnap.canControl      = outSnap.canSkipNext = outSnap.canSkipPrevious = outSnap.active;

        const double durRaw = parts[4].trim().getDoubleValue();
        outSnap.durationSec = (durationInMs && durRaw > 1000.0) ? (durRaw * 0.001) : juce::jmax (0.0, durRaw);
        outSnap.positionSec = juce::jmax (0.0, parts[5].trim().getDoubleValue());
        return outSnap.active;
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
                   #if ! __has_feature(objc_arc)
                    [observerTokens_ release];
                   #endif
                    observerTokens_ = nil;
                }
            }
        }

        bool sendCommand (const TransportRequest& cmd) override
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
            const auto pid = playerPid (snap.sourceAppId);
            snap.sessionId = static_cast<uint64_t> (pid);
            snap.canControl = snap.canSkipNext = snap.canSkipPrevious = snap.active && automationAllowed (pid);

            const double durRaw  = nsNumberToDouble ([info objectForKey: @"Total Time"]);
            snap.durationSec     = (durRaw > 10000.0) ? (durRaw * 0.001) : juce::jmax (0.0, durRaw);
            snap.positionSec     = juce::jmax (0.0, nsNumberToDouble ([info objectForKey: @"Playback Position"]));

            {
                std::lock_guard<std::mutex> lk (cmdMutex_);
                if (lastActiveAppId_.isNotEmpty() && lastActiveAppId_ != appId && ! snap.playing)
                    return;
                lastActiveAppId_ = snap.active ? snap.sourceAppId : juce::String();
            }

            if (onUpdate_)
                onUpdate_ (std::move (snap));
        }

        void queryInitialStateIfAlreadyRunning()
        {
            if (stopRequested_.load (std::memory_order_acquire))
                return;

            SystemMediaSnapshot initial;
            bool found = false;
            if (runningPid (@"com.spotify.client"))
                found = queryRunningPlayerSnapshot ("Spotify", "com.spotify.client", "Spotify", true, initial);

            if ((! found || ! initial.playing) && ! stopRequested_.load (std::memory_order_acquire)
                && runningPid (@"com.apple.Music"))
            {
                SystemMediaSnapshot music;
                if (queryRunningPlayerSnapshot ("Music", "com.apple.Music", "Apple Music", false, music)
                    && (! found || music.playing))
                {
                    initial = music;
                    found = true;
                }
            }

            if (found && ! stopRequested_.load (std::memory_order_acquire))
            {
                {
                    std::lock_guard<std::mutex> lk (cmdMutex_);
                    if (lastActiveAppId_.isNotEmpty()) return;
                    lastActiveAppId_ = initial.sourceAppId;
                }
                if (onUpdate_)
                    onUpdate_ (std::move (initial));
            }
        }

        void runCommandWorker()
        {
            // 冷启动一次性快照同步：仅向已在运行的 Spotify / Apple Music 查询当前曲目，绝不拉起未运行应用
            queryInitialStateIfAlreadyRunning();

            while (! stopRequested_.load (std::memory_order_acquire))
            {
                TransportRequest request;
                juce::String targetApp;
                {
                    std::unique_lock<std::mutex> lk (cmdMutex_);
                    cv_.wait_for (lk, std::chrono::milliseconds (500), [this]()
                    {
                        return stopRequested_.load (std::memory_order_acquire) || ! cmdQueue_.empty();
                    });
                    if (stopRequested_.load (std::memory_order_acquire))
                        continue;
                    if (cmdQueue_.empty())
                    {
                        if (lastActiveAppId_.isNotEmpty() && playerPid (lastActiveAppId_) == 0)
                        {
                            lastActiveAppId_.clear();
                            lk.unlock();
                            if (onUpdate_) onUpdate_ ({});
                        }
                        continue;
                    }
                    request = cmdQueue_.front();
                    cmdQueue_.pop_front();
                    targetApp = lastActiveAppId_;
                }

                // 仅向已经在运行的播放器发指令，绝不误启动未开的 Apple Music / Spotify
                const bool spotifyRunning = runningPid (@"com.spotify.client") != 0;
                const bool musicRunning   = runningPid (@"com.apple.Music") != 0;
                const auto cmd = request.command;
                if (request.sessionId != 0)
                {
                    if (request.sourceAppId != targetApp || request.sessionId != static_cast<uint64_t> (playerPid (targetApp)))
                        continue;
                    const bool spotify = targetApp == "com.spotify.client";
                    const char* name = spotify ? "Spotify" : "Music";
                    SystemMediaSnapshot actual;
                    if (! queryRunningPlayerSnapshot (name, targetApp.toRawUTF8(), spotify ? "Spotify" : "Apple Music",
                                                       spotify, actual) || ! request.matches (actual))
                        continue;
                    {
                        std::lock_guard<std::mutex> lock (cmdMutex_);
                        if (stopRequested_.load() || targetApp != lastActiveAppId_) continue;
                    }
                    // Only literal player names and verbs go into the script.
                    const auto verb = cmd == TransportCommand::nextTrack ? "next track"
                                    : cmd == TransportCommand::prevTrack ? "previous track"
                                    : request.wasPlaying ? "pause" : "play";
                    const auto app = juce::String (name);
                    if (runOsascriptCommand ("if application \"" + app + "\" is running then tell application \""
                                             + app + "\" to " + verb)
                        && ! stopRequested_.load()
                        && queryRunningPlayerSnapshot (name, targetApp.toRawUTF8(), spotify ? "Spotify" : "Apple Music",
                                                       spotify, actual))
                    {
                        std::unique_lock<std::mutex> lock (cmdMutex_);
                        const bool current = lastActiveAppId_ == targetApp && actual.sessionId == request.sessionId;
                        lock.unlock();
                        if (onUpdate_ && current)
                            onUpdate_ (std::move (actual));
                    }
                    continue;
                }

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
        std::deque<TransportRequest>              cmdQueue_;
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
