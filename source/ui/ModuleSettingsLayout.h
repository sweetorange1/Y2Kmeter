#pragma once

#include "source/ui/ModuleWorkspace.h"
#include <algorithm>
#include <initializer_list>
#include <tuple>
#include <utility>

namespace y2k::settings
{
// A drawer is a presentation of the module's stable parameter definitions.
// Do not reorder the underlying definitions used by presets, randomisation or the CLI.
struct Page
{
    const char* name;
    std::initializer_list<const char*> controls;
};

template <size_t N>
void arrange (std::vector<ParamDef>& defs, const Page (&pages)[N])
{
    static_assert (N >= 1 && N <= 4, "Module settings have at most four pages");

    struct Slot
    {
        size_t page, position;
        ParamDef* def;
    };
    std::vector<Slot> slots;
    slots.reserve (defs.size());
    for (auto& def : defs)
    {
        // Future controls stay accessible at the end of a matching page or on
        // the first page. Missing host-specific controls never create empty tabs.
        Slot slot { 0, pages[0].controls.size(), &def };
        for (size_t p = 0; p < N; ++p)
        {
            const auto ids = pages[p].controls;
            const auto found = std::find_if (ids.begin(), ids.end(), [&def] (const char* id) { return def.id == id; });
            if (found != ids.end())
            {
                slot = { p, static_cast<size_t> (found - ids.begin()), &def };
                break;
            }
            if (def.group == pages[p].name)
                slot = { p, ids.size(), &def };
        }
        slots.push_back (slot);
    }

    std::stable_sort (slots.begin(), slots.end(), [] (const Slot& a, const Slot& b)
    {
        return std::tie (a.page, a.position) < std::tie (b.page, b.position);
    });
    std::vector<ParamDef> ordered;
    ordered.reserve (defs.size());
    for (const auto& slot : slots)
    {
        slot.def->group = pages[slot.page].name;
        ordered.push_back (std::move (*slot.def));
    }
    defs.swap (ordered);
}

inline void arrangeDrawer (ModuleType type, std::vector<ParamDef>& defs)
{
    // ModulePanel appends the two shared Toybox controls in the Interact group.
    // They follow any module-specific actions on that page.
    const Page interact { "Interact", {} };
    switch (type)
    {
        case ModuleType::spectrum:
            return arrange (defs, {
                { "View", { "direction", "freqOrder", "channel", "fftScale", "freqRange", "showGrid",
                            "showLabels" } },
                { "Style", { "fillStyle", "barBands", "colorMap", "energyContrast", "curve", "sharp" } },
                { "Analysis", { "fftMode", "floorDb", "ceilDb", "slope", "release", "peakHold", "peakFall" } },
                interact
            });

        case ModuleType::spectrogram:
            return arrange (defs, {
                { "View", { "direction", "freqOrder", "speed", "channelView", "fftScale", "freqRange", "showGrid",
                            "showLabels" } },
                { "Style", { "displayStyle", "contourMode", "contourLevels", "colour", "gamma", "smooth",
                             "pixelSize", "beatGrid" } },
                { "Analysis", { "resolution", "floorDb", "ceilDb", "slope", "timeSmooth", "timeWarp", "shaper" } },
                interact
            });

        case ModuleType::spectrogram3d:
            return arrange (defs, {
                { "View", { "freqOrder", "speed", "cameraPreset", "zoom", "fftScale", "freqRange", "showGrid",
                            "showLabels" } },
                { "Style", { "renderStyle", "colourMode", "heightScale", "silkFlow", "showRidges", "depthFade" } },
                { "Analysis", { "fftMode", "floorDb", "ceilDb", "slope" } },
                { "Interact", { "viewDrag" } }
            });

        case ModuleType::stereoMap:
            return arrange (defs, {
                { "View", { "direction", "freqOrder", "mode", "fftScale", "freqRange", "showGrid", "showLabels" } },
                { "Style", { "style", "colorMode" } },
                { "Analysis", { "fftMode", "smoothing", "peakHold", "cancelScale" } },
                interact
            });

        case ModuleType::waveform:
            return arrange (defs, {
                { "View", { "direction", "speed", "dual", "swapChannels", "showGuides", "showRms" } },
                { "Style", { "symmetric", "colorSource", "colorMap" } },
                { "Analysis", { "gainDb", "floorDb", "sibThreshold" } },
                interact
            });

        case ModuleType::wovenScope:
            return arrange (defs, {
                { "View", { "layoutDir", "splitRatio", "scopeHeight", "speed", "syncMode", "scopeTimeMs",
                            "autoGain", "gainDb", "showGrid" } },
                { "Style", { "stylePreset", "colorMap", "glowIntensity", "lineWidth", "historyStyle",
                             "historyShape", "seamStyle", "seamWidth", "loomNeedleWidth" } },
                { "Weave", { "layer1Mode", "layer2Mode", "layer3Mode", "weaveSymmetry", "strandCount",
                             "smoothness" } },
                interact
            });

        case ModuleType::oscilloscope:
            return arrange (defs, {
                { "View", { "displayMode", "waveChannel", "showGrid", "showRings" } },
                { "Style", { "waveColor", "scatterColor", "bandColour", "bandLowColour", "bandMidColour",
                             "bandHighColour", "lineWidth", "fillWave", "dotSize", "fadeSpeed" } },
                { "Analysis", { "waveSyncMode", "pitchCycle", "timeScale", "waveGainDb", "autoGain",
                                "scatterGainDb", "crossLow", "crossHigh" } },
                { "Interact", { "holdSlowdown", "holdFreeze" } }
            });

        case ModuleType::loudness:
            return arrange (defs, {
                { "View", { "itemM", "itemS", "itemI", "itemTp", "itemRms" } },
                { "Style", { "style", "colorMode" } },
                { "Analysis", { "targetLufs", "floorDb", "peakHold", "peakHoldSec" } },
                interact
            });

        case ModuleType::dynamics:
            return arrange (defs, {
                { "View", { "itemPeak", "itemRms", "itemDrShort", "itemDrInt", "itemCrest", "itemHist",
                            "bandGrid" } },
                { "Style", { "style", "colorMode", "histStyle" } },
                { "Analysis", { "barFloorDb", "peakHold", "histSpan", "histMaxDb", "bandSpan", "bandLowFloor",
                                "bandMidFloor", "bandHighFloor", "bandLowHz", "bandHighHz", "bandSlow" } },
                interact
            });

        case ModuleType::vuMeter:
            return arrange (defs, {
                { "View", { "meterType", "channels", "showLed", "showReadout", "backlight", "vcdLineL",
                            "vcdLineR" } },
                { "Style", { "needleDialStyle", "barDialStyle", "exclusiveVuBlocks", "needleShape", "barDensity",
                             "barFinish", "colorMap" } },
                { "Analysis", { "ballistics", "rmsWindowMs", "trimDb", "scaleRange", "warnDb", "peakHold",
                                "peakHoldSec" } },
                interact
            });

        case ModuleType::phase:
            return arrange (defs, {
                { "View", { "itemGonio", "itemCorr", "itemWidth", "itemBal", "showGrid" } },
                { "Style", { "gonioStyle", "gonioSize", "barStyle", "bandColour", "scatterColor", "bandLowColour",
                             "bandMidColour", "bandHighColour" } },
                { "Analysis", { "gonioGain", "smoothing", "crossLow", "crossHigh" } },
                interact
            });

        case ModuleType::stereoField:
            return arrange (defs, {
                { "View", { "dotShape", "showRings", "showLabels", "fanPeakArc" } },
                { "Style", { "fanFillStyle", "fanPointerStyle", "dotSize", "bandColour", "scatterColor",
                             "bandLowColour", "bandMidColour", "bandHighColour" } },
                { "Analysis", { "autoGain", "manualGainDb", "fadeSpeed", "crossLow", "crossHigh" } },
                interact
            });

        case ModuleType::harmonicRoll:
            return arrange (defs, {
                { "View", { "scrollSpeed", "itemRoll", "itemWheel", "itemTuner", "showChord", "showGrid",
                            "octaveRange" } },
                { "Style", { "displayStyle", "colorMode" } },
                { "Analysis", { "polyMode", "fftWindow", "harmonicReject", "sensitivity" } },
                interact
            });

        case ModuleType::tempoKey:
            return arrange (defs, {
                { "View", { "showBpm", "showKey", "bpmPrecision", "keyNotation", "showRelative", "showConfidence",
                            "showStatus" } },
                { "Style", { "displayStyle", "colorMap" } },
                interact
            });

        case ModuleType::stereoSpeakers:
            return arrange (defs, {
                { "View", { "speakerLayout", "speakerGap", "speakerBody", "speakerTreble", "speakerLabels",
                            "speakerMeters" } },
                { "Style", { "speakerModel", "speakerDriver", "colorMap", "speakerColours", "speakerRing" } },
                { "Response", { "speakerGain", "speakerTravel", "speakerReturn", "speakerLight" } },
                interact
            });

        case ModuleType::visualStage:
            return arrange (defs, {
                { "View", { "polar_mode", "polar_wireShape", "polar_mirror", "polar_folds", "polar_bars",
                            "polar_reticle" } },
                { "Style", { "polar_color", "polar_glitch" } },
                { "Motion", { "polar_speed", "polar_react", "polar_fft" } },
                interact
            });

        case ModuleType::liquidChrome:
            return arrange (defs, {
                { "View", { "lcScale", "lcPetals", "lcInclination", "lcDrops", "lcFlares", "lcSky", "lcDetail" } },
                { "Style", { "lcShape", "lcMaterial", "colorMap", "lcShine" } },
                { "Motion", { "lcSpeed", "lcBass", "lcStretch", "lcDamping", "lcRipple" } },
                { "Interact", { "lcPull" } }
            });

        case ModuleType::systemMonitor:
            return arrange (defs, {
                { "View", { "itemCpu", "itemCpuTemp", "itemGpu", "itemGpuTemp", "itemRam", "itemVram", "itemDisk",
                            "itemNet", "itemBattery", "perCore", "infoBar" } },
                { "Style", { "style", "colorMap", "colourByLoad" } },
                { "Options", { "interval", "histSpan", "tempUnit" } },
                interact
            });

        case ModuleType::trackCard:
            return arrange (defs, {
                { "Card", { "trackTitle", "producerCredit", "customBpm", "customKey", "followSystem",
                            "importAudioMeta" } },
                { "Style", { "style", "fontScale", "showBpmKey", "showTransportBar", "colorMap" } },
                { "Cover", { "showCoverSlot", "chooseCover", "coverStyle", "vinylSpin", "pixelCoverFilter",
                             "clearCover" } },
                interact
            });

        case ModuleType::utility:
            return arrange (defs, {
                { "Tool", { "tool", "showQuickTabs", "calcTape", "pickFormat", "pickAutoCopy", "swHundredths",
                            "tmSound", "tmFlash", "cvA4", "clk24h", "clkSeconds", "clkDate", "noteSize" } },
                { "Style", { "displayStyle", "clkStyle", "colorMap" } },
                interact
            });

        case ModuleType::recorder:
            return arrange (defs, {
                { "Recording", { "outputFormat", "recorderDisplay", "colorMap" } },
                interact
            });

        default:
            // Custom menus and legacy types do not need a separate layout.
            return arrange (defs, { { "View", {} }, { "Style", {} }, { "Analysis", {} }, interact });
    }
}
} // namespace y2k::settings
