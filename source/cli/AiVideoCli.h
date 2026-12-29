#pragma once

// ============================================================================
// source/cli/AiVideoCli.h
//   Headless AI-friendly CLI interface for Y2Kmeter.
//   Subcommands:
//     schema   - Output machine-readable JSON schema of all modules/skins/themes/looks/presets
//     looks    - List curated aesthetic/color-grading looks (skin + theme + colormap bundles)
//     presets  - List built-in layout presets (including MV video-overlay HUDs)
//     validate - Validate a job.json spec or CLI flags (probes audio & background media)
//     preview  - Render a fast WYSIWYG PNG frame (or --filmstrip contact sheet)
//     render   - Render full offline H.264/AAC MP4 with JSONL progress & Y2K-SET:// code
//     help / --version
//
//   Invariants:
//     - Zero GUI windows, zero Steam API calls, zero mutations to %APPDATA% settings;
//     - Safe to run concurrently alongside a live desktop Y2Kmeter instance.
// ============================================================================

#include <JuceHeader.h>

namespace y2k::cli
{

bool isCliCommand (const juce::StringArray& args);
int  runCli (const juce::StringArray& args);

// Testable in-process entry point (captures stdout/stderr into optional strings).
int runCliWithStreams (const juce::StringArray& args,
                       juce::String* capturedStdout,
                       juce::String* capturedStderr);

} // namespace y2k::cli
