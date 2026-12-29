// ============================================================================
// tests/ai_cli_test.cpp
//   Automated tests for Y2Kmeter headless AI CLI:
//     1) isCliCommand recognition
//     2) schema JSON generation (modules, skins, themes, presets, reflected params)
//     3) presets listing
//     4) validate (grid layout, param reflection, unknown param warnings, invalid module errors)
//     5) preview PNG & filmstrip generation
//     6) render MP4 with demo track + Y2K-SET:// short code output
//     7) background_video transparent overlay preview + render (using rendered MP4 as bg!)
// ============================================================================

#include "source/cli/AiVideoCli.h"
#include "source/export/Mp4VideoEncoder.h"
#include "source/preset/DeskShortCode.h"
#include "tests/scoped_test_gui.h"

#include <cstdlib>
#include <iostream>

namespace
{

int gFailures = 0;

void check (bool cond, const char* msg)
{
    if (! cond)
    {
        std::cerr << "[FAIL] " << msg << std::endl;
        ++gFailures;
    }
    else
    {
        std::cout << "[PASS] " << msg << std::endl;
    }
}

} // namespace

int main()
{
    y2k::test::ScopedTestGui gui;
    juce::AudioProcessor::setTypeOfNextNewPlugin (juce::AudioProcessor::wrapperType_Standalone);

    const auto tmpDir = juce::File::getSpecialLocation (juce::File::tempDirectory)
                            .getChildFile ("y2kmeter_ai_cli_test_" + juce::String (juce::Time::currentTimeMillis()));
    tmpDir.createDirectory();

    // 1) Command recognition
    check (y2k::cli::isCliCommand ({ "schema" }), "isCliCommand recognizes schema");
    check (y2k::cli::isCliCommand ({ "render", "--demo" }), "isCliCommand recognizes render");
    check (! y2k::cli::isCliCommand ({ "--autostart" }), "isCliCommand ignores GUI flags");
    check (! y2k::cli::isCliCommand ({}), "isCliCommand ignores empty args");

    // 2) Schema reflection
    {
        juce::String out, err;
        const int rc = y2k::cli::runCliWithStreams ({ "schema" }, &out, &err);
        check (rc == 0, "schema exits 0");
        juce::var parsed;
        check (juce::JSON::parse (out, parsed).wasOk(), "schema emits valid JSON");
        auto* root = parsed.getDynamicObject();
        check (root != nullptr, "schema root is object");
        if (root != nullptr)
        {
            auto* mods  = root->getProperty ("modules").getArray();
            auto* skins = root->getProperty ("skins").getArray();
            auto* themes = root->getProperty ("themes").getArray();
            auto* presets = root->getProperty ("presets").getArray();
            check (mods != nullptr && mods->size() >= 18, "schema exposes >= 18 active modules");
            check (skins != nullptr && skins->size() >= 16, "schema exposes >= 16 skins");
            check (themes != nullptr && themes->size() >= 12, "schema exposes >= 12 themes");
            check (presets != nullptr && presets->size() >= 8, "schema exposes >= 8 presets");

            bool foundSpectrumWithParams = false;
            if (mods != nullptr)
            {
                for (const auto& m : *mods)
                    if (auto* mo = m.getDynamicObject(); mo != nullptr && mo->getProperty ("type").toString() == "spectrum")
                        if (auto* pa = mo->getProperty ("params").getArray(); pa != nullptr && pa->size() >= 3)
                            foundSpectrumWithParams = true;
            }
            check (foundSpectrumWithParams, "schema reflects live ParamDefs for spectrum");
        }
    }

    // 3) Presets JSON
    {
        juce::String out, err;
        const int rc = y2k::cli::runCliWithStreams ({ "presets", "--json" }, &out, &err);
        juce::var parsed;
        check (rc == 0 && juce::JSON::parse (out, parsed).wasOk() && parsed.isArray() && parsed.getArray()->size() >= 8,
               "presets --json emits valid non-empty array");
    }

    // 4) Validate custom grid job.json
    const auto specFile = tmpDir.getChildFile ("job_grid.json");
    specFile.replaceWithText (R"({
        "audio": { "demo": true, "demo_duration_sec": 1.2 },
        "video": { "format": "16x9", "resolution": "1080p", "fps": 30, "backdrop": "normal" },
        "style": { "skin": "neon", "theme": "black_pink" },
        "metadata": { "title": "CLI TEST TRACK", "artist": "AI AGENT" },
        "layout": {
            "kind": "grid",
            "gap": 8,
            "padding": 16,
            "rows": ["20%", "50%", "30%"],
            "cols": ["50%", "50%"],
            "items": [
                { "type": "track_card",   "row": 0, "col": 0, "col_span": 2, "params": { "style": "Compact Bar" } },
                { "type": "spectrum",     "row": 1, "col": 0, "theme_exclusive": true },
                { "type": "visual_stage", "row": 1, "col": 1, "params": { "polar_mode": "Orbital Ring" } },
                { "type": "oscilloscope", "row": 2, "col": 0, "params": { "displayMode": "Lissajous", "bandColour": true } },
                { "type": "waveform",     "row": 2, "col": 1, "params": { "colorSource": "Pitch", "symmetric": "Symmetric" } }
            ]
        }
    })");

    {
        juce::String out, err;
        const int rc = y2k::cli::runCliWithStreams ({ "validate", "--spec", specFile.getFullPathName() }, &out, &err);
        juce::var parsed;
        check (rc == 0 && juce::JSON::parse (out, parsed).wasOk() && (bool) parsed.getProperty ("ok", false),
               "validate passes for valid grid job.json");
        auto* warns = parsed.getProperty ("warnings", juce::var()).getArray();
        check (warns != nullptr && warns->isEmpty(), "validate emits 0 warnings for valid grid job.json");

        // Verify all built-in presets pass validate with 0 warnings
        bool allPresetsClean = true;
        for (const char* slug : { "mv_hud_overlay", "mv_cinema_frame", "mv_bottom_dock", "mv_vertical_hud",
                                  "studio_showcase", "cyber_vertical", "square_album", "minimal_bar" })
        {
            juce::String po, pe;
            const int prc = y2k::cli::runCliWithStreams ({ "validate", "--demo", "--preset", slug }, &po, &pe);
            juce::var pv;
            if (prc != 0 || ! juce::JSON::parse (po, pv).wasOk()
                || ! (bool) pv.getProperty ("ok", false)
                || pv.getProperty ("warnings", juce::var()).getArray()->size() != 0)
            {
                std::cerr << "Preset '" << slug << "' validation warnings/errors: " << po << std::endl;
                allPresetsClean = false;
            }
        }
        check (allPresetsClean, "all 8 built-in presets validate with 0 errors and 0 warnings");
    }

    // 5) Preview PNG & filmstrip
    const auto previewPng = tmpDir.getChildFile ("preview.png");
    {
        juce::String out, err;
        const int rc = y2k::cli::runCliWithStreams (
            { "preview", "--spec", specFile.getFullPathName(), "--at", "0.6", "--out", previewPng.getFullPathName() },
            &out, &err);
        check (rc == 0 && previewPng.existsAsFile() && previewPng.getSize() > 5000,
               "preview renders non-empty PNG");
        auto img = juce::ImageFileFormat::loadFrom (previewPng);
        check (img.isValid() && img.getWidth() > 300 && img.getHeight() > 150,
               "preview PNG decodes cleanly");
    }

    const auto filmstripPng = tmpDir.getChildFile ("filmstrip.png");
    {
        juce::String out, err;
        const int rc = y2k::cli::runCliWithStreams (
            { "preview", "--spec", specFile.getFullPathName(), "--filmstrip", "4", "--out", filmstripPng.getFullPathName() },
            &out, &err);
        check (rc == 0 && filmstripPng.existsAsFile() && filmstripPng.getSize() > 8000,
               "preview --filmstrip 4 renders contact sheet PNG");
    }

    // 6) Render full base MP4 (also used as background_video input for test 7!)
    const auto baseMp4 = tmpDir.getChildFile ("base_mv.mp4");
    {
        juce::String out, err;
        const int rc = y2k::cli::runCliWithStreams (
            { "render", "--spec", specFile.getFullPathName(), "--out", baseMp4.getFullPathName() },
            &out, &err);
        check (rc == 0 && baseMp4.existsAsFile() && baseMp4.getSize() > 16000,
               "render produces valid MP4");

        // Verify JSONL final event contains ok:true and valid Y2K-SET:// short_code
        const auto lines = juce::StringArray::fromLines (out.trim());
        juce::var lastEvent;
        const bool parsedLast = ! lines.isEmpty() && juce::JSON::parse (lines[lines.size() - 1], lastEvent).wasOk();
        check (parsedLast && lastEvent.getProperty ("event", "").toString() == "done" && (bool) lastEvent.getProperty ("ok", false),
               "render emits JSONL done event");
        const auto code = lastEvent.getProperty ("short_code", "").toString();
        const auto dec  = y2k::preset::decodeDeskShortCode (code);
        check (code.startsWith ("Y2K-SET://") && dec.isValid(),
               "render emits decodable Y2K-SET:// short code");
    }

    // 7) Render transparent HUD overlay on top of background_video (baseMp4 -> overlayMp4)
    const auto overlayPreview = tmpDir.getChildFile ("overlay_preview.png");
    const auto overlayMp4     = tmpDir.getChildFile ("overlay_mv.mp4");
    {
        juce::String out, err;
        const int rcPrev = y2k::cli::runCliWithStreams (
            { "preview", "--bg-video", baseMp4.getFullPathName(), "--preset", "mv_hud_overlay",
              "--skin", "chrome", "--bg-dim", "0.25", "--title", "OVERLAY TEST", "--artist", "Y2K",
              "--at", "0.5", "--out", overlayPreview.getFullPathName() },
            &out, &err);
        check (rcPrev == 0 && overlayPreview.existsAsFile() && overlayPreview.getSize() > 5000,
               "background_video transparent preview PNG succeeds");

        out.clear(); err.clear();
        const int rcRen = y2k::cli::runCliWithStreams (
            { "render", "--bg-video", baseMp4.getFullPathName(), "--preset", "mv_hud_overlay",
              "--skin", "chrome", "--bg-dim", "0.25", "--fps", "30", "--res", "1080p",
              "--title", "OVERLAY TEST", "--artist", "Y2K",
              "--out", overlayMp4.getFullPathName() },
            &out, &err);
        check (rcRen == 0 && overlayMp4.existsAsFile() && overlayMp4.getSize() > 16000,
               "background_video transparent overlay MP4 render succeeds");

       #if JUCE_WINDOWS
        const auto probed = y2k::video_export::probeAndDecodeMp4File (overlayMp4, 0.5);
        check (probed.valid && probed.hasVideo && probed.hasAudio && probed.width == 1920 && probed.height == 1080,
               "background_video overlay MP4 probes valid 1080p H.264 + AAC");
       #endif
    }

    tmpDir.deleteRecursively();
    juce::AudioProcessor::setTypeOfNextNewPlugin (juce::AudioProcessor::wrapperType_Undefined);
    std::cout << "ai_cli_test finished with " << gFailures << " failure(s)." << std::endl;
    std::_Exit (gFailures == 0 ? 0 : 1);
}
