#pragma once

#include "source/analysis/AnalyserHub.h"
#include "source/ui/modules/FineSplitModules.h"
#include "source/ui/modules/SpectrumModule.h"
#include "source/ui/palette/SkinPalettes.h"
#include <array>
#include <cmath>
#include <iostream>
#include <memory>

namespace y2k::test
{
    // Opt-in, offscreen fixture. No editor, plugin state, audio device, media
    // player, or saved layout is opened. Only the requested PNGs go to disk.
    inline int renderMillenniumMeters (const juce::File& directory)
    {
        if (directory.createDirectory().failed()) return 1;
        using Id = PinkXP::SkinId;
        struct Shot { Id skin; const char* filename; };
        constexpr Shot shots[] {
            { Id::blueberryMD,  "01-blueberry-md.png" },
            { Id::midnightVCD,  "02-midnight-vcd.png" },
            { Id::dolphinDeck,  "03-dolphin-deck.png" },
            { Id::purikura,     "04-purikura.png" },
            { Id::basementRave, "05-basement-rave.png" },
            { Id::flipPhone,    "06-flip-phone.png" },
            { Id::airPop,       "07-air-pop.png" },
            { Id::miniDV,       "08-mini-dv.png" },
            { Id::redline,      "09-redline.png" }
        };
        constexpr int width = 720, height = 210, block = 512;
        constexpr double rate = 48000.0;
        PinkXP::applyBackdropMode (PinkXP::BackdropMode::normal);
        const auto hub = std::make_unique<AnalyserHub>();
        hub->prepare (rate, block);
        hub->setExternalFrameClock (true);
        hub->startFrameDispatcher (60);
        VuMeterModule vu (*hub);
        SpectrumModule spectrum (*hub);
        spectrum.setGlHostAvailable (false);
        for (auto* module : { static_cast<ModulePanel*> (&vu), static_cast<ModulePanel*> (&spectrum) })
        {
            module->setSize (width, height);
            module->setVisible (true);
        }
        vu.setParamValue ("meterType", 1);
        vu.setParamValue ("barDialStyle", 0);
        vu.setParamValue ("channels", 1);
        vu.setParamValue ("scaleRange", 2);
        const auto legacy = vu.saveModuleSpecificState();
        vu.setParamText ("vcdLineL", "  AUDIO TEST  ");
        vu.setParamText ("vcdLineR", juce::String::fromUTF8 ("左右声道"));
        const auto custom = vu.saveModuleSpecificState();
        vu.restoreModuleSpecificState (legacy);
        if (vu.getParamText ("vcdLineL").isNotEmpty() || vu.getParamText ("vcdLineR").isNotEmpty()) return 1;
        vu.restoreModuleSpecificState (custom);
        if (vu.getParamText ("vcdLineL") != "AUDIO TEST"
            || vu.getParamText ("vcdLineR") != juce::String::fromUTF8 ("左右声道")) return 1;
        vu.restoreModuleSpecificState (legacy);
        spectrum.setFloorDb (-72.0f);
        spectrum.setFillStyle (SpectrumModule::FillStyle::energy);
        spectrum.setFullParamValue ("fillStyle", 7);
        vu.setFullParamValue ("meterType", 2);
        if (! spectrum.isThemeExclusive() || ! vu.isThemeExclusive()) return 1;
        auto paint = [&]
        {
            juce::Image img (juce::Image::RGB, width + 24, 2 * height + 32, true, juce::SoftwareImageType {});
            juce::Graphics g (img);
            g.fillAll (PinkXP::desktop);
            g.setOrigin (12, 12);
            vu.paintEntireComponent (g, true);
            g.setOrigin (0, height + 8);
            spectrum.paintEntireComponent (g, true);
            return img;
        };
        int failures = 0;
        double clockSec = 0.0;
        for (const auto& shot : shots)
        {
            const auto palette = PinkXP::skinPaletteSpec (shot.skin, 0);
            if (! palette) return 1;
            PinkXP::restoreSkin (shot.skin, -1, -1);
            PinkXP::applyThemeFromSpec (*palette, PinkXP::skinPaletteName (shot.skin, 0));
            PinkXP::initCustomTypeface (PinkXP::loadActiveTypeface());
            vu.setParamValue ("exclusiveVuBlocks", PinkXP::hasTrioDisplayRim (shot.skin) ? 1 : 0);
            // A deterministic analyser test signal. Reverse the channel levels
            // first to verify that the rendered bars change in both directions.
            juce::Random random (0x1234);
            std::array<float, block> left {}, right {};
            auto drive = [&] (bool swapped)
            {
                for (int n = 0; n < 96; ++n)
                {
                    for (int i = 0; i < block; ++i)
                    {
                        const double t = juce::MathConstants<double>::twoPi * (n * block + i) / rate;
                        const float noise = (random.nextFloat() - 0.5f) * 0.026f;
                        const auto signal = (float) (0.38 * std::sin (68 * t) + 0.14 * std::sin (197 * t)
                                                 + 0.09 * std::sin (512 * t) + 0.05 * std::sin (1380 * t)
                                                 + 0.025 * std::sin (4073 * t) + 0.012 * std::sin (9750 * t)) + noise;
                        left[(size_t) i] = swapped ? signal * 0.24f : signal;
                        right[(size_t) i] = swapped ? signal : signal * 0.31f;
                    }
                    hub->pushStereo (left.data(), right.data(), block);
                    clockSec += block / rate;
                    if (n % 2 == 1)
                    {
                        hub->dispatchFrameNow (clockSec);
                        const auto frame = hub->getLatestFrame();
                        if (! frame) return false;
                        // The normal fan-out skips components without a visible
                        // native peer. Feed the real analysis frame offscreen.
                        vu.onFrame (*frame);
                        spectrum.onFrame (*frame);
                    }
                }
                const auto last = hub->getLatestFrame();
                return last && ! last->oscSilent && ! last->spectrumSilent;
            };
            if (! drive (true)) ++failures;
            const auto prior = paint();
            if (! drive (false)) ++failures;
            const auto img = paint();
            int changed = 0;
            for (int y = 40; y < height + 5; y += 2)
                for (int x = 80; x < width - 105; x += 2)
                    changed += (prior.getPixelAt (x, y) != img.getPixelAt (x, y)) ? 1 : 0;
            juce::MemoryOutputStream output;
            const bool saved = juce::PNGImageFormat().writeImageToStream (img, output)
                            && directory.getChildFile (shot.filename).replaceWithData (output.getData(), output.getDataSize());
            if (changed < 50 || ! saved) ++failures;
            std::cout << shot.filename << " changed VU samples=" << changed << " saved=" << saved << "\n";
            if (shot.skin == Id::redline)
            {
                const auto original = vu.saveModuleSpecificState();
                vu.setParamValue ("exclusiveVuBlocks", 0);
                if (! drive (true)) ++failures;
                const auto firstDial = paint();
                if (! drive (false)) ++failures;
                const auto secondDial = paint();
                int delta[2] {};
                for (int y = 46; y < height; ++y)
                    for (int x = 12; x < 12 + width; ++x)
                        delta[(x - 12) / (width / 2)] += firstDial.getPixelAt (x, y) != secondDial.getPixelAt (x, y);
                juce::MemoryOutputStream dial;
                if (delta[0] < 50 || delta[1] < 50 || ! juce::PNGImageFormat().writeImageToStream (secondDial, dial)
                    || ! directory.getChildFile ("10-redline-dials.png").replaceWithData (dial.getData(), dial.getDataSize()))
                    ++failures;
                std::cout << "Redline L/R changed pixels " << delta[0] << "/" << delta[1] << "\n";
                vu.restoreModuleSpecificState (original);
            }
            if (shot.skin == Id::midnightVCD)
            {
                const auto original = vu.saveModuleSpecificState();
                vu.setParamValue ("exclusiveVuBlocks", 1);
                auto previous = img;
                for (int density = 0; density < 3; ++density)
                {
                    vu.setParamValue ("barDensity", density);
                    const auto frame = paint();
                    int delta = 0;
                    for (int y = 40; y < height; ++y)
                        for (int x = 85; x < width - 120; ++x)
                            delta += previous.getPixelAt (x, y) != frame.getPixelAt (x, y);
                    std::cout << "VCD LED density " << density << " changed pixels=" << delta << "\n";
                    juce::MemoryOutputStream png;
                    if (delta < 100 || ! juce::PNGImageFormat().writeImageToStream (frame, png)
                        || ! directory.getChildFile ("vcd-density-" + juce::String (density) + ".png")
                                      .replaceWithData (png.getData(), png.getDataSize()))
                        ++failures;
                    previous = frame;
                }
                vu.restoreModuleSpecificState (original);
            }
            const auto visibility = PinkXP::getBackdropVisibility();
            for (const auto mode : { PinkXP::BackdropMode::transparent, PinkXP::BackdropMode::greenScreen,
                                     PinkXP::BackdropMode::transparentClickThrough })
            {
                PinkXP::applyBackdropMode (mode);
                PinkXP::resetBackdropVisibility();
                const auto before = paint();
                if (shot.skin == Id::midnightVCD)
                {
                    vu.setParamText ("vcdLineL", "TEST");
                    const auto after = paint();
                    int delta = 0;
                    for (int y = 16; y < height; y += 2)
                        for (int x = 80; x < width / 2; x += 2)
                            delta += before.getPixelAt (x, y) != after.getPixelAt (x, y);
                    std::cout << "VCD keyed caption " << (int) mode << " changed pixels=" << delta << "\n";
                    if (delta < 50) ++failures;
                    vu.setParamText ("vcdLineL", {});
                }
                auto retained = PinkXP::getBackdropVisibility();
                retained.moduleBackplate = true;
                PinkXP::setBackdropVisibility (retained);
                const auto plate = paint();
                retained.moduleGuides = true;
                PinkXP::setBackdropVisibility (retained);
                const auto guided = paint();
                int platePixels = 0, guidePixels = 0;
                for (int y = 22; y < height; y += 3)
                    for (int x = 40; x < width - 40; x += 3)
                    {
                        platePixels += before.getPixelAt (x, y) != plate.getPixelAt (x, y);
                        guidePixels += plate.getPixelAt (x, y) != guided.getPixelAt (x, y);
                    }
                std::cout << "Backdrop " << (int) mode << " plate=" << platePixels << " guides=" << guidePixels << "\n";
                if (platePixels < 500 || guidePixels < 50) ++failures;
            }
            PinkXP::setBackdropVisibility (visibility);
            PinkXP::applyBackdropMode (PinkXP::BackdropMode::normal);
        }
        hub->stopFrameDispatcher();
        return failures == 0 ? 0 : 1;
    }
}
