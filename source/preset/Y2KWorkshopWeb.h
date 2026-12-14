// ============================================================================
// source/preset/Y2KWorkshopWeb.h
//   Cross-platform Community Web Workshop backend connecting Y2K Meter
//   (Windows Installer / macOS / Open-Source / Steam dual-source) to
//   https://iisaacbeats.cn/api/workshop/*.
//
//   Strict Steam Isolation: ZERO Steamworks headers or symbols.
// ============================================================================
#pragma once

#include <JuceHeader.h>
#include "source/preset/Y2KPresetPackage.h"
#include "source/steam/Y2KWorkshop.h"

#include <functional>

namespace y2k::workshop_web
{

// Registers the Community Web Workshop backend into y2k::steam::workshop
// (idempotent; safe to call on Standalone startup).
void ensureRegistered();

// Reference-counted editor lifecycle guard so VST3/AU hosts cancel and join
// any in-flight HTTP threads before DLL unload (avoiding LdrpLoaderLock
// deadlocks inside static destructors).
void retainClientLifecycle();
void releaseClientLifecycle();

// Unregisters and cleanly cancels in-flight HTTP threads (call before app exit / tests).
void shutdown();

// URL allowlist check shared by API requests and thumbnail fetcher (blocks SSRF).
bool isAllowedMediaUrl (const juce::String& url);

// Per-item last download error for Community Web Workshop items (used by UI
// to recover immediately from failed downloads instead of staying on "DL...").
juce::String getLastDownloadError (y2k::steam::workshop::ItemId id);
void         clearLastDownloadError (y2k::steam::workshop::ItemId id);

// Configurable API base URL (defaults to "https://iisaacbeats.cn";
// overridable in CTest to point at a local 127.0.0.1 test server).
void         setBaseUrl (const juce::String& url);
juce::String getBaseUrl();

// Configurable cache root override (used by CTest to avoid touching %APPDATA%).
void       setCacheRootOverride (const juce::File& dir);
juce::File getWebWorkshopCacheRoot();

// Persistent author display name used for community submissions.
juce::String getSavedAuthorName();
void         setSavedAuthorName (const juce::String& name);

// Fetches a single preset by cloud short-code ("S3456789012" or "W42") over HTTPS,
// downloads & safely unpacks its .y2kpkg.zip (or decodes its offline short_code
// fallback), caches locally by SHA-256, and invokes callback on the message thread.
struct FetchPackageResult
{
    bool                       ok = false;
    juce::String               codeId;
    juce::String               title;
    juce::String               authorName;
    juce::String               errorMessage;
    y2k::preset::PresetPackage package;
};

void fetchAndLoadPackageByCode (const juce::String& codeId,
                                std::function<void (FetchPackageResult)> onComplete);

} // namespace y2k::workshop_web
