// ============================================================================
// tests/ai_cli_test.cpp
//   Automated tests for Y2Kmeter headless AI CLI:
//     1) isCliCommand recognition (schema, looks, presets, validate, preview, render)
//     2) schema JSON generation (modules, skins, themes, 12 looks, 13 presets, reflected params)
//     3) looks & presets JSON listing
//     4) validate (grid layout, all 13 presets x all 12 looks = 0 errors & 0 warnings)
//     5) compatibility hardening: UTF-8 BOM, flat root JSON, format/res/fps/module/param aliases,
//        smart filename Artist-Title extraction, mv_floating_pure auto pure_meter
//     6) preview PNG & filmstrip generation
//     7) render MP4 with demo track + deterministic Y2K-SET:// short code across validate/preview/render
//     8) background_video transparent overlay preview + render with auto background_fit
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
    check (y2k::cli::isCliCommand ({ "looks" }), "isCliCommand recognizes looks");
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
            auto* mods    = root->getProperty ("modules").getArray();
            auto* skins   = root->getProperty ("skins").getArray();
            auto* themes  = root->getProperty ("themes").getArray();
            auto* looks   = root->getProperty ("looks").getArray();
            auto* presets = root->getProperty ("presets").getArray();
            auto* bgFits  = root->getProperty ("background_fits").getArray();
            check (mods != nullptr && mods->size() >= 18, "schema exposes >= 18 active modules");
            check (skins != nullptr && skins->size() >= 16, "schema exposes >= 16 skins");
            check (themes != nullptr && themes->size() >= 12, "schema exposes >= 12 themes");
            check (looks != nullptr && looks->size() >= 12, "schema exposes >= 12 curated looks");
            check (presets != nullptr && presets->size() >= 13, "schema exposes >= 13 curated presets");
            check (bgFits != nullptr && bgFits->contains (juce::var ("auto")), "schema background_fits includes 'auto'");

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

    // 3) Looks & Presets JSON
    juce::StringArray allLookSlugs;
    {
        juce::String out, err;
        const int rc = y2k::cli::runCliWithStreams ({ "looks", "--json" }, &out, &err);
        juce::var parsed;
        const bool ok = (rc == 0 && juce::JSON::parse (out, parsed).wasOk() && parsed.isArray() && parsed.getArray()->size() >= 12);
        check (ok, "looks --json emits >= 12 curated looks");
        if (ok)
            for (const auto& item : *parsed.getArray())
                allLookSlugs.add (item.getProperty ("slug", "").toString());
    }

    juce::StringArray allPresetSlugs;
    {
        juce::String out, err;
        const int rc = y2k::cli::runCliWithStreams ({ "presets", "--json" }, &out, &err);
        juce::var parsed;
        const bool ok = (rc == 0 && juce::JSON::parse (out, parsed).wasOk() && parsed.isArray() && parsed.getArray()->size() >= 13);
        check (ok, "presets --json emits >= 13 curated presets");
        if (ok)
            for (const auto& item : *parsed.getArray())
                allPresetSlugs.add (item.getProperty ("slug", "").toString());
    }

    // 4) Validate custom grid job.json + all 13 presets + all 12 looks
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

    juce::String validateShortCode;
    {
        juce::String out, err;
        const int rc = y2k::cli::runCliWithStreams ({ "validate", "--spec", specFile.getFullPathName() }, &out, &err);
        juce::var parsed;
        check (rc == 0 && juce::JSON::parse (out, parsed).wasOk() && (bool) parsed.getProperty ("ok", false),
               "validate passes for valid grid job.json");
        auto* warns = parsed.getProperty ("warnings", juce::var()).getArray();
        check (warns != nullptr && warns->isEmpty(), "validate emits 0 warnings for valid grid job.json");
        if (auto* res = parsed.getProperty ("resolved", juce::var()).getDynamicObject())
            validateShortCode = res->getProperty ("short_code").toString();

        // Verify all 13 built-in presets pass validate with 0 errors and 0 warnings
        bool allPresetsClean = ! allPresetSlugs.isEmpty();
        for (const auto& slug : allPresetSlugs)
        {
            juce::String po, pe;
            const int prc = y2k::cli::runCliWithStreams ({ "validate", "--demo", "--preset", slug }, &po, &pe);
            juce::var pv;
            if (prc != 0 || ! juce::JSON::parse (po, pv).wasOk()
                || ! (bool) pv.getProperty ("ok", false)
                || pv.getProperty ("warnings", juce::var()).getArray()->size() != 0)
            {
                std::cerr << "Preset '" << slug << "' validation issues: " << po << std::endl;
                allPresetsClean = false;
            }
        }
        check (allPresetsClean, "all 13 built-in presets validate with 0 errors and 0 warnings");

        // Verify all 12 curated looks applied onto flagship mv_cyber_cinema & studio_showcase pass with 0 warnings
        bool allLooksClean = ! allLookSlugs.isEmpty();
        for (const auto& lk : allLookSlugs)
        {
            for (const char* ps : { "mv_cyber_cinema", "studio_showcase" })
            {
                juce::String po, pe;
                const int prc = y2k::cli::runCliWithStreams ({ "validate", "--demo", "--preset", ps, "--look", lk }, &po, &pe);
                juce::var pv;
                if (prc != 0 || ! juce::JSON::parse (po, pv).wasOk()
                    || ! (bool) pv.getProperty ("ok", false)
                    || pv.getProperty ("warnings", juce::var()).getArray()->size() != 0)
                {
                    std::cerr << "Look '" << lk << "' + preset '" << ps << "' issues: " << po << std::endl;
                    allLooksClean = false;
                }
            }
        }
        check (allLooksClean, "all 12 curated looks x flagship presets validate with 0 errors and 0 warnings");

        // Verify mv_floating_pure automatically enables pure_meter
        {
            juce::String po, pe;
            const int prc = y2k::cli::runCliWithStreams ({ "validate", "--demo", "--preset", "mv_floating_pure" }, &po, &pe);
            juce::var pv;
            const bool pureOk = (prc == 0 && juce::JSON::parse (po, pv).wasOk()
                                 && (bool) pv.getProperty ("resolved", juce::var()).getProperty ("pure_meter", false));
            check (pureOk, "mv_floating_pure auto-enables pure_meter=true");
        }
    }

    // 5) Compatibility hardening tests (UTF-8 BOM, flat root JSON, module/param/look/preset/fps/res aliases)
    {
        const auto bomFlatSpec = tmpDir.getChildFile ("bom_flat_job.json");
        const juce::String jsonBody = R"({
            "demo": true,
            "look": "cyberpunk",
            "preset": "cinema",
            "aspect_ratio": "16:9",
            "resolution": "720p",
            "fps": 24,
            "duration": 1.2
        })";
        // Prepend literal UTF-8 BOM (EF BB BF) as PowerShell 5.1 Out-File -Encoding UTF8 does
        juce::MemoryBlock mb;
        const uint8_t bom[3] = { 0xEF, 0xBB, 0xBF };
        mb.append (bom, 3);
        const auto utf8 = jsonBody.toRawUTF8();
        mb.append (utf8, std::strlen (utf8));
        bomFlatSpec.replaceWithData (mb.getData(), mb.getSize());

        juce::String out, err;
        const int rc = y2k::cli::runCliWithStreams ({ "validate", "--spec", bomFlatSpec.getFullPathName() }, &out, &err);
        juce::var parsed;
        const bool ok = (rc == 0 && juce::JSON::parse (out, parsed).wasOk() && (bool) parsed.getProperty ("ok", false));
        auto* res = parsed.getProperty ("resolved", juce::var()).getDynamicObject();
        check (ok && res != nullptr
               && res->getProperty ("look").toString() == "cyber_pink"
               && res->getProperty ("resolution").toString() == "1080p"
               && (int) res->getProperty ("fps") == 30,
               "UTF-8 BOM + flat JSON + forgiving aliases (cyberpunk/cinema/16:9/720p/24fps) validate cleanly");

        // Forgiving module & param aliases must produce 0 errors and 0 warnings
        const auto aliasSpec = tmpDir.getChildFile ("alias_modules.json");
        aliasSpec.replaceWithText (R"({
            "demo": true,
            "look": "phonk",
            "modules": [
                { "type": "card",           "rect": [0.02, 0.02, 0.30, 0.15], "params": { "title": "ALIAS SONG", "artist": "BOT" } },
                { "type": "polar",          "rect": [0.02, 0.20, 0.25, 0.35], "params": { "mode": "Wireframe 3D", "shape": "4D Hypercube", "color": "Inferno" } },
                { "type": "chrome",         "rect": [0.30, 0.20, 0.25, 0.35], "params": { "shape": "Star ring", "material": "Iridescent alloy" } },
                { "type": "3d_spectrogram", "rect": [0.58, 0.20, 0.40, 0.35], "params": { "style": "Cyber Grid", "camera": "Auto Orbit", "palette": "Heat" } },
                { "type": "speakers",       "rect": [0.02, 0.60, 0.20, 0.35], "params": { "model": "Boombox" } },
                { "type": "fft",            "rect": [0.24, 0.60, 0.35, 0.35], "params": { "style": "Mirrored", "color": "Dual Accent" } },
                { "type": "woven",          "rect": [0.61, 0.60, 0.20, 0.35], "params": { "style": "Cyber Loom" } },
                { "type": "vu",             "rect": [0.83, 0.60, 0.15, 0.35], "params": { "mode": "Bar", "style": "LED ladder" } }
            ]
        })");

        out.clear(); err.clear();
        const int arc = y2k::cli::runCliWithStreams ({ "validate", "--spec", aliasSpec.getFullPathName() }, &out, &err);
        juce::var ap;
        const bool aliasOk = (arc == 0 && juce::JSON::parse (out, ap).wasOk()
                              && (bool) ap.getProperty ("ok", false)
                              && ap.getProperty ("warnings", juce::var()).getArray()->size() == 0);
        if (! aliasOk)
            std::cerr << "Alias spec validation output: " << out << std::endl;
        check (aliasOk, "forgiving module & param aliases (card/polar/chrome/3d_spectrogram/speakers/fft/woven/vu) validate with 0 warnings");
    }

    // 6) Preview PNG & filmstrip + short_code determinism
    const auto previewPng = tmpDir.getChildFile ("preview.png");
    juce::String previewShortCode;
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
        juce::var pv;
        if (juce::JSON::parse (out, pv).wasOk())
            previewShortCode = pv.getProperty ("short_code", "").toString();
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

    // 7) Render full base MP4 (also used as background_video input for test 8!)
    const auto baseMp4 = tmpDir.getChildFile ("Karencici - Ignore (Official Music Video).mp4");
    juce::String renderShortCode;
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
        renderShortCode = lastEvent.getProperty ("short_code", "").toString();
        const auto dec  = y2k::preset::decodeDeskShortCode (renderShortCode);
        check (renderShortCode.startsWith ("Y2K-SET://") && dec.isValid(),
               "render emits decodable Y2K-SET:// short code");
        check (validateShortCode.isNotEmpty() && validateShortCode == previewShortCode && previewShortCode == renderShortCode,
               "short_code is 100% deterministic across validate, preview, and render");
    }

    // 8) Render transparent HUD overlay using ultimate "dumb model 1-liner" (no preset, no bg-fit, no title/artist!)
    const auto overlayPreview = tmpDir.getChildFile ("overlay_preview.png");
    const auto overlayMp4     = tmpDir.getChildFile ("overlay_mv.mp4");
    {
        juce::String out, err;
        const int rcPrev = y2k::cli::runCliWithStreams (
            { "preview", "--bg-video", baseMp4.getFullPathName(), "--look", "cyber_pink",
              "--at", "0.5", "--out", overlayPreview.getFullPathName() },
            &out, &err);
        check (rcPrev == 0 && overlayPreview.existsAsFile() && overlayPreview.getSize() > 5000,
               "1-liner dumb-model background_video preview PNG succeeds (auto mv_cyber_cinema + auto bg_fit + auto filename parse)");

        // Verify smart filename parser extracted "Ignore" as clean title into short_code package!
        juce::var pv;
        if (juce::JSON::parse (out, pv).wasOk())
        {
            const auto dec = y2k::preset::decodeDeskShortCode (pv.getProperty ("short_code", "").toString());
            check (dec.isValid() && dec.package.title == "Ignore",
                   "smart filename parser extracts clean title 'Ignore' from 'Karencici - Ignore (Official Music Video).mp4'");
        }

        out.clear(); err.clear();
        const int rcRen = y2k::cli::runCliWithStreams (
            { "render", "--bg-video", baseMp4.getFullPathName(), "--look", "acid_chrome",
              "--fps", "30", "--res", "1080p", "--out", overlayMp4.getFullPathName() },
            &out, &err);
        check (rcRen == 0 && overlayMp4.existsAsFile() && overlayMp4.getSize() > 16000,
               "1-liner background_video overlay MP4 render succeeds");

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
