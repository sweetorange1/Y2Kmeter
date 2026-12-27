// Compiled once by ModulePanel.cpp, also used by the Add menu.
// Ink planes are authored on integer grids. '#' is primary, '+' secondary,
// '-' the caption surface, '~' a half-tone and '.' transparent.
#include "source/ui/modules/MillenniumModuleIcons.h"

namespace PinkXP::Millennium
{
namespace moduleInk
{
    // Keep split meters distinct for old layouts even though they no longer
    // appear in the Add menu. No text, font lookup or image cache is involved.
    constexpr const char* symbol (ModuleType type) noexcept
    {
        switch (type)
        {
            case ModuleType::loudness:
                return ".......+."
                       "...#...++"
                       "..##.#..+"
                       "####..#.+"
                       "####..#.+"
                       "####..#.+"
                       "..##.#..+"
                       "...#...++"
                       ".......+.";
            case ModuleType::oscilloscope:
                return "..##....."
                       "..##....."
                       ".#..#...."
                       ".#..#...."
                       "##..#..##"
                       "....#..#."
                       "....#..#."
                       ".....##.."
                       ".....##..";
            case ModuleType::spectrum:
                return "...+....."
                       "........."
                       "...##.+.."
                       "...##...."
                       "+..##.##."
                       "...##.##."
                       "##.##.##."
                       "##.##.##."
                       "##.##.##.";
            case ModuleType::phase:
                return "....#...."
                       ".##.#.##."
                       ".#.#.#.#."
                       "..#.#.#.."
                       "#+.#.#.+#"
                       "..#.#.#.."
                       ".#.#.#.#."
                       ".##.#.##."
                       "....#....";
            case ModuleType::dynamics:
                return "....+...."
                       "...+++..."
                       "..+++++.."
                       "........."
                       "#########"
                       "........."
                       "..+++++.."
                       "...+++..."
                       "....+....";
            case ModuleType::lufsRealtime:
                return "##.....+."
                       "##.....+."
                       "##..+..+."
                       "##..+..+."
                       "##..+..+."
                       "##......."
                       "##......."
                       "########."
                       "########.";
            case ModuleType::truePeak:
                return "+++++++++"
                       "........."
                       "....##..."
                       "...###..."
                       "...#.#..."
                       "..##.##.."
                       "..#...#.."
                       ".##...##."
                       "##.....##";
            case ModuleType::oscilloscopeWave:
                return "........."
                       "..#......"
                       "..##....."
                       ".#.#....."
                       "##.##..##"
                       "....#..#."
                       "....##.#."
                       ".....##.."
                       ".........";
            case ModuleType::phaseCorrelation:
                return "....+...#"
                       "....+..##"
                       "....+.##."
                       "....+##.."
                       "+++###+++"
                       "..##+...."
                       ".##.+...."
                       "##..+...."
                       "#...+....";
            case ModuleType::phaseBalance:
                return "....+...."
                       ".#..+..#."
                       "##..+..##"
                       "#...+...#"
                       "#########"
                       "#...+...#"
                       "##..+..##"
                       ".#..+..#."
                       "....+....";
            case ModuleType::dynamicsMeters:
                return ".##...++."
                       "........."
                       ".##...++."
                       ".##......"
                       ".##...##."
                       ".##...##."
                       ".##...##."
                       ".##...##."
                       ".##...##.";
            case ModuleType::dynamicsDr:
                return "#########"
                       "....+...."
                       "...+++..."
                       "..+++++.."
                       "....+...."
                       "..+++++.."
                       "...+++..."
                       "....+...."
                       "#########";
            case ModuleType::dynamicsCrest:
                return "....#...."
                       "...##...."
                       "...##...."
                       "...###..."
                       "..#..#..."
                       "..#..##.."
                       ".##...#.."
                       "##....###"
                       "+++++++++";
            case ModuleType::waveform:
                return "...#....."
                       "...#..#.."
                       ".#.##.#.."
                       ".#.##.##."
                       "#########"
                       ".#.##.##."
                       ".#.##.#.."
                       "...#..#.."
                       "...#.....";
            case ModuleType::vuMeter:
                return "...###..."
                       ".##...##."
                       "#..+...+#"
                       "#.....+#."
                       "..#..+#.."
                       "..#.##..."
                       "...##...."
                       "...###..."
                       "....#....";
            case ModuleType::spectrogram:
                return "..++..###"
                       "#..++++.."
                       "###.++..."
                       "....##++."
                       "..##.+..+"
                       "######..+"
                       ".+..###.."
                       ".++...###"
                       "..+++..##";
            case ModuleType::spectrogram3d:
                return "....#...."
                       "...###..."
                       "..#...#.."
                       ".#..+..#."
                       "#..+++.##"
                       "..+...+.."
                       "++..#..++"
                       "...###..."
                       "###...###";
            case ModuleType::stereoField:
                return "...###..."
                       ".##...##."
                       "#..+++..#"
                       "#.+...+.#"
                       ".+..#..+."
                       "...###..."
                       "..#####.."
                       "....#...."
                       "...###...";
            case ModuleType::stereoMap:
                return "....+...."
                       "##..+..##"
                       "###.+...."
                       "....+...#"
                       ".##.+..##"
                       "....+.###"
                       "#...+...."
                       "###.+..##"
                       "....+....";
            case ModuleType::virtuPet:
                return "##.....##"
                       "###...###"
                       "#.#####.#"
                       "#.......#"
                       "#.#...#.#"
                       "#...+...#"
                       ".#.#.#.#."
                       ".##...##."
                       "...###...";
            case ModuleType::milkdrop:
                return "....#...."
                       "...###..."
                       "..#####.."
                       "..##.##.."
                       ".##..###."
                       ".##.####."
                       ".#######."
                       "..#####.."
                       "...###...";
            case ModuleType::tempoKey:
                return "....#####"
                       "...######"
                       "...#....#"
                       "...#....#"
                       "...#..###"
                       ".###.####"
                       "####.###."
                       "###......"
                       ".........";
            case ModuleType::recorder:
                return "...###..."
                       ".##...##."
                       ".#.....#."
                       "#..+++..#"
                       "#..+++..#"
                       "#..+++..#"
                       ".#.....#."
                       ".##...##."
                       "...###...";
            case ModuleType::systemMonitor:
                return "#########"
                       "#.......#"
                       "#...+...#"
                       "#..++.+.#"
                       "#.+.++..#"
                       "#.......#"
                       "#########"
                       "...###..."
                       "..#####..";
            case ModuleType::utility:
                return "......#.."
                       ".....##.."
                       ".....#..#"
                       ".....####"
                       "...###..."
                       "..###...."
                       ".###....."
                       "#.#......"
                       "##.......";
            case ModuleType::wovenScope:
                return "..##....."
                       ".#..#..++"
                       "#...#+..+"
                       "#..++#..+"
                       "#.+..#..+"
                       "#.+...#.+"
                       "++....##."
                       ".+....+.#"
                       "..++++...";
            case ModuleType::harmonicRoll:
                return "...+++++."
                       "......+++"
                       ".###....."
                       "......###"
                       ".++++...."
                       "#########"
                       "#.#.#.#.#"
                       "#.#.#.#.#"
                       "#...#...#";
            case ModuleType::visualStage:
                return "...###..+"
                       ".##....+."
                       ".#....+.."
                       "#..#.+..#"
                       "#..#+#..#"
                       "#..###..#"
                       ".#.....#."
                       ".##...##."
                       "...###...";
            case ModuleType::winampPlayer:
                return "....####."
                       "...####.."
                       "..####..."
                       ".#######."
                       "...####.."
                       "...###..."
                       "..###...."
                       "..##....."
                       ".#.......";
            case ModuleType::liquidChrome:
                return ".....#..+"
                       "....##..."
                       "...#..#.."
                       "..#....#."
                       ".#..+...#"
                       ".#.+....#"
                       ".#....+.#"
                       "..#..+.#."
                       "...####..";
            case ModuleType::stereoSpeakers:
                return "####.####"
                       "#..#.#..#"
                       "#++#.#++#"
                       "#..#.#..#"
                       "####.####"
                       "+..+.+..+"
                       "+..+.+..+"
                       "####.####"
                       ".........";
            case ModuleType::trackCard:
                return "........."
                       "#########"
                       "#.......#"
                       "#.+.###.#"
                       "#++.....#"
                       "#.+.###.#"
                       "#.......#"
                       "#########"
                       ".........";
        }
        return nullptr;
    }

    constexpr const char* housing (SkinId id) noexcept
    {
        switch (id)
        {
            // MiniDisc shutter, cropped corner and moulded lower seam.
            case SkinId::blueberryMD:
                return ".##########...."
                       "#~---++++--#..."
                       "#-----------#.."
                       "#------------#."
                       "#------------~#"
                       "#------------~#"
                       "#------------~#"
                       "#------------~#"
                       "#------------~#"
                       "#------------~#"
                       "#------------~#"
                       "#------------~#"
                       "#------------~#"
                       "#~~#######~~+~#"
                       ".#############.";
            // OSD overscan brackets and playback strip.
            case SkinId::midnightVCD:
                return "#####.........+"
                       "#.............+"
                       "#.............."
                       "#.............."
                       "..............."
                       "..............."
                       "..............."
                       "..............."
                       "..............."
                       "..............."
                       "..............."
                       "..............#"
                       "..............#"
                       "+++...........#"
                       "++++++++..#####";
            // Opposed banks of slanted VFD segments.
            case SkinId::dolphinDeck:
                return ".....~~~~~~~###"
                       "....~~....++##."
                       "...~......+##.."
                       "..............."
                       ".#............."
                       ".+............."
                       "#+............+"
                       "#.............#"
                       "+............+#"
                       ".............+."
                       ".............#."
                       "..............."
                       "..##+......~..."
                       ".##++....~~...."
                       "###~~~~~~~.....";
            // Scalloped sticker die with a four-point sparkle.
            case SkinId::purikura:
                return "...###.###...+."
                       "..#---#---#.+#+"
                       ".#---------#.+."
                       "#-----------#.."
                       "#------------#."
                       "#-------------#"
                       ".#-----------#."
                       "#-------------#"
                       "#-------------#"
                       "#------------#."
                       ".#-----------#."
                       ".#------------#"
                       "..#----------#."
                       "...##---##--#.."
                       ".....###..##...";
            // Reversed ticket punch with clipped ends and side notches.
            case SkinId::basementRave:
                return "...######.#####"
                       "..#######.#####"
                       ".##############"
                       "#############.#"
                       "###############"
                       "###############"
                       ".#############."
                       "..###########.."
                       ".#############."
                       "###############"
                       "###############"
                       "#.#############"
                       "##############."
                       "#####.#######.."
                       "#####.######...";
            // Antenna, earpiece, LCD surround and the two softkeys.
            case SkinId::flipPhone:
                return "#+..#######...."
                       "#+.#--+++--#..."
                       "###---------##."
                       "#~-----------~#"
                       "#~-----------~#"
                       "#~-----------~#"
                       "#~-----------~#"
                       "#~-----------~#"
                       "#~-----------~#"
                       "#~-----------~#"
                       "#~-----------~#"
                       "#~-----------~#"
                       ".##---------##."
                       "...#########..."
                       "...++..#..++...";
            // Inflated seal, glint on the crown and a tiny valve at 4 o'clock.
            case SkinId::airPop:
                return "....~#####~...."
                       "..~#...~~~.#~.."
                       ".~#..++.....#~."
                       ".#..+........#."
                       "~............~#"
                       "#............~#"
                       "#............~#"
                       "#............~#"
                       "#............~#"
                       "#............~#"
                       "~.............~"
                       ".#...........+."
                       ".~#........~+#+"
                       "..~#......#~.+."
                       "....~#####~....";
            // DV safe frame, status lamp and the tape counter along the foot.
            case SkinId::miniDV:
                return "#####.....#####"
                       "#......++.....#"
                       "#.............#"
                       "#.............#"
                       "..............."
                       "..............."
                       "..............."
                       "..............."
                       "..............."
                       "..............."
                       "..............."
                       "#.............#"
                       "#.............#"
                       "#.....+.+.....#"
                       "#####.....#####";
            // Cut vinyl race number panel, two diagonal slashes at either end.
            case SkinId::redline:
                return "...##.##.~~~~~~"
                       "..##.##.......~"
                       ".##.##........."
                       "##............."
                       "#.............."
                       "..............."
                       "..............."
                       "..............."
                       "..............."
                       "..............."
                       "..............#"
                       ".............##"
                       ".........##.##."
                       "~.......##.##.."
                       "~~~~~~.##.##...";
            default: return nullptr;
        }
    }

    // Keep all nine columns of the pictogram even at 75% UI density.
    // Collapse the secondary rim first. A 16px slot takes the native 15px art.
    inline int boundary (int i, int side) noexcept
    {
        if (side >= 15 || side < 9) return (side * i + 7) / 15;
        const int start = (side - 9) / 2;
        if (i < 3) return juce::jmin (i, start);
        if (i > 12) return juce::jmax (start + 9, side - 15 + i);
        return start + i - 3;
    }
}

void drawModuleMark (juce::Graphics& g, Box slot, ModuleType type, juce::Colour foreground, juce::Colour surface)
{
    if (slot.isEmpty() || ! g.clipRegionIntersects (slot)) return;
    const auto id = getCurrentSkin();
    const auto* body = moduleInk::housing (id);
    const auto* art = moduleInk::symbol (type);
    if (art == nullptr) return;
    const int width = juce::jmin (slot.getWidth(), slot.getHeight());
    const int side = width == 16 ? 15 : width;
    const auto tile = slot.withSizeKeepingCentre (side, side);
    const auto fg = Craft::readableAccentOn (foreground, surface, 5.f);
    const auto detail = Craft::readableAccentOn (accent2, surface, 4.5f).withAlpha (fg.getAlpha());
    const auto mid = surface.interpolatedWith (fg, .52f).withAlpha (fg.getAlpha());
    const auto back = surface.withAlpha (fg.getAlpha());
    if (body == nullptr)
    {
        // Legacy finishes use the same module pictograms. Keep the centre
        // unobstructed, with only the material's perimeter in the outer gutter.
        if (side < 5) return;
        juce::Graphics::ScopedSaveState guard (g);
        if (! g.reduceClipRegion (tile)) return;
        g.setColour (mid);
        if (id == SkinId::glass || (id == SkinId::chrome && getSkinVariant (id) == 1))
            g.drawRoundedRectangle (tile.toFloat().reduced (.55f), 4.f, 1.f);
        else if (id == SkinId::neon || id == SkinId::crt)
            drawPixelCorners (g, tile, detail, 3, 1);
        else if (id == SkinId::chrome || (id == SkinId::pinkXP && getSkinVariant (id) == 1))
            g.drawRect (tile, 1);
        const int span = juce::jlimit (5, 12, side - 3);
        const auto square = tile.withSizeKeepingCentre (span, span);
        for (int y = 0; y < 9; ++y)
            for (int x = 0; x < 9; ++x)
            {
                const auto c = art[9 * y + x];
                if (c == '.') continue;
                g.setColour (c == '+' ? detail : fg);
                const auto at = [span] (int n) { return (n * span + 4) / 9; };
                g.fillRect (square.getX() + at (x), square.getY() + at (y),
                            at (x + 1) - at (x), at (y + 1) - at (y));
            }
        return;
    }
    const bool ticket = id == SkinId::basementRave;
    const bool italic = (id == SkinId::dolphinDeck || id == SkinId::redline) && side >= 15;
    int edge[16];
    for (int i = 0; i <= 15; ++i)
        edge[i] = moduleInk::boundary (i, side);

    // Composite in one pass, coalescing runs. Drawing only the final pixels
    // keeps negative space true on dimmed menu rows as well as opaque panels.
    char current = 0;
    for (int y = 0; y < 15; ++y)
    {
        const int h = edge[y + 1] - edge[y];
        if (h == 0) continue;
        const int left = italic ? (y < 6 ? 4 : y < 9 ? 3 : 2) : 3;
        const auto at = [&] (int x)
        {
            if (y >= 3 && y < 12 && x >= left && x < left + 9)
            {
                const char c = art[(y - 3) * 9 + x - left];
                if (c != '.') return ticket ? '-' : c;
            }
            return body[y * 15 + x];
        };
        for (int x = 0; x < 15;)
        {
            const char c = at (x);
            const int start = edge[x];
            do { ++x; } while (x < 15 && at (x) == c);
            if (c == '.' || edge[x] == start) continue;
            if (c != current)
            {
                g.setColour (c == '#' ? fg : c == '+' ? detail : c == '~' ? mid : back);
                current = c;
            }
            g.fillRect (tile.getX() + start, tile.getY() + edge[y], edge[x] - start, h);
        }
    }
}
}
