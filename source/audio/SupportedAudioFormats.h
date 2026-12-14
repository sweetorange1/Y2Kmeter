#pragma once

// ============================================================================
// source/audio/SupportedAudioFormats.h
//   Single Source of Truth for supported audio & image file extensions and
//   FileChooser wildcards across ExportVideoDialog, Winamp, TrackCard,
//   Workspace drag-and-drop, and Workshop cover choosers.
// ============================================================================

#include <JuceHeader.h>

namespace y2k::audio_formats
{
namespace detail
{
    inline juce::String extractLowerExtension (const juce::String& path)
    {
        const auto clean = path.trim().unquoted();
        if (clean.isEmpty())
            return {};

        const int lastSlash = juce::jmax (clean.lastIndexOfChar ('/'), clean.lastIndexOfChar ('\\'));
        const int dot       = clean.lastIndexOfChar ('.');
        if (dot < 0 || dot < lastSlash)
            return {};

        return clean.substring (dot).toLowerCase();
    }
} // namespace detail

inline juce::String getAudioFileWildcard()
{
   #if JUCE_MAC
    return "*.mp3;*.wav;*.flac;*.m4a;*.aac;*.ogg;*.oga;*.aiff;*.aif;*.mp4;*.caf";
   #else
    return "*.mp3;*.wav;*.flac;*.m4a;*.aac;*.ogg;*.oga;*.wma;*.aiff;*.aif;*.opus;*.mp4;*.webm;*.mka;*.caf;*.wv";
   #endif
}

inline bool isSupportedAudioPath (const juce::String& path)
{
    const auto ext = detail::extractLowerExtension (path);
    if (ext.isEmpty())
        return false;

   #if JUCE_MAC
    return ext == ".mp3"  || ext == ".wav"  || ext == ".wave" || ext == ".flac"
        || ext == ".m4a"  || ext == ".aac"  || ext == ".ogg"  || ext == ".oga"
        || ext == ".aiff" || ext == ".aif"  || ext == ".mp4"  || ext == ".caf";
   #else
    return ext == ".mp3"  || ext == ".wav"  || ext == ".wave" || ext == ".flac"
        || ext == ".m4a"  || ext == ".aac"  || ext == ".ogg"  || ext == ".oga"
        || ext == ".wma"  || ext == ".aiff" || ext == ".aif"  || ext == ".opus"
        || ext == ".mp4"  || ext == ".webm" || ext == ".mka"  || ext == ".caf"
        || ext == ".wv";
   #endif
}

inline bool isSupportedAudioFile (const juce::File& f)
{
    return f != juce::File {} && isSupportedAudioPath (f.getFileName());
}

inline juce::String getImageFileWildcard()
{
    return "*.png;*.jpg;*.jpeg;*.webp;*.bmp;*.gif";
}

inline bool isSupportedImagePath (const juce::String& path)
{
    const auto ext = detail::extractLowerExtension (path);
    if (ext.isEmpty())
        return false;

    return ext == ".png"  || ext == ".jpg" || ext == ".jpeg"
        || ext == ".webp" || ext == ".bmp" || ext == ".gif";
}

inline bool isSupportedImageFile (const juce::File& f)
{
    return f != juce::File {} && isSupportedImagePath (f.getFileName());
}

} // namespace y2k::audio_formats
