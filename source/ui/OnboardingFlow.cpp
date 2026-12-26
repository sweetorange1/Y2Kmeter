// ==========================================================
// source/ui/OnboardingFlow.cpp
//   「5 秒首启场景 4 选 1」向导 + 四赛道定制新手引导覆盖层实现。
// ==========================================================

#include "OnboardingFlow.h"
#include "source/ui/LiquidGlass.h"
#include "source/ui/Millennium.h"
#include "source/ui/DevicePanel.h"
#include "source/ui/ModuleWorkspace.h"
#include "source/ui/modules/MillenniumModuleIcons.h"
#include "source/ui/Paper.h"
#include "source/ui/SkinCraft.h"
#include "source/ui/SingleMonitorPopupGuard.h"
#include "source/i18n/Localisation.h"
#include "source/standalone/AutostartHelper.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace y2k::onboarding
{

namespace
{

// 5 张场景卡固定顺序（1..5 对应快捷键 1..5；上排 3 卡 + 下排 2 卡均衡排版）
constexpr std::array<Scenario, 5> kOrderedScenarios = {
    Scenario::musicDesk,
    Scenario::pixelPet,
    Scenario::proAudio,
    Scenario::streamOverlay,
    Scenario::dawRecording
};

// Tint the key itself so the focus colour follows its moulded rim.
void drawMillenniumAction (juce::Graphics& g, juce::Rectangle<int> bounds, bool hovered)
{
    const auto accent = PinkXP::Craft::readableAccentOn (PinkXP::sel, PinkXP::face, 2.4f);
    const auto field = hovered ? accent.interpolatedWith (PinkXP::readableInkOn (accent), .09f) : accent;
    PinkXP::drawRaised (g, bounds, field);
    g.setColour (PinkXP::readableInkOn (field));
}

// 安全测量单行文本宽度（含 SymbolGlyphs 分段兼容）
int measureSingleLineWidth (const juce::String& text, const juce::Font& font)
{
    if (text.isEmpty())
        return 0;
    return (int) std::ceil (PinkXP::SymbolGlyphs::getTextWidth (text, font));
}

// 构造多行自适应 TextLayout（避免 ChillBitmap DirectWrite 空白符号陷阱，所有正文均使用常规字符）
juce::TextLayout buildWrappedTextLayout (const juce::String& text,
                                         const juce::Font& font,
                                         juce::Colour colour,
                                         int maxWidth,
                                         juce::Justification just = juce::Justification::centredLeft,
                                         float lineSpacing = 2.0f)
{
    const int          clampedW  = juce::jmax (60, maxWidth);
    const float        fontH     = font.getHeight();
    const int          fontStyle = font.getStyleFlags();
    const uintptr_t    tfPtr     = reinterpret_cast<uintptr_t> (font.getTypefacePtr().get());
    const juce::uint32 colArgb   = colour.getARGB();
    const int          justFlags = just.getFlags();
    const juce::uint32 appGen    = PinkXP::getAppearanceGeneration();
    const juce::uint32 fontGen   = PinkXP::getFontGeneration();
    const float        uiSc      = PinkXP::uiScale();

    struct CachedWrappedLayout
    {
        juce::String     text;
        float            fontH       = 0.0f;
        int              fontStyle   = 0;
        uintptr_t        tfPtr       = 0;
        juce::uint32     colArgb     = 0;
        int              clampedW    = 0;
        int              justFlags   = 0;
        float            lineSpacing = 0.0f;
        juce::uint32     appGen      = 0;
        juce::uint32     fontGen     = 0;
        float            uiSc        = 0.0f;
        uint64_t         stamp       = 0;
        juce::TextLayout layout;
        bool             valid       = false;
    };
    constexpr size_t kWrappedLayoutSlots = 16;
    struct WrappedLayoutPool
    {
        std::array<CachedWrappedLayout, 16> slots {};
        uint64_t clock = 0;
    };
    thread_local WrappedLayoutPool sPool;

    for (auto& s : sPool.slots)
    {
        if (s.valid && s.clampedW == clampedW && s.colArgb == colArgb
            && s.tfPtr == tfPtr && s.fontH == fontH && s.fontStyle == fontStyle
            && s.justFlags == justFlags && s.lineSpacing == lineSpacing
            && s.appGen == appGen && s.fontGen == fontGen && s.uiSc == uiSc && s.text == text)
        {
            s.stamp = ++sPool.clock;
            return s.layout;
        }
    }

    juce::AttributedString as;
    as.setJustification (just);
    as.setWordWrap (juce::AttributedString::byWord);
    as.setLineSpacing (lineSpacing);
    as.append (text, font, colour);

    juce::TextLayout tl;
    tl.createLayout (as, (float) clampedW);

    size_t victim = 0;
    for (size_t i = 0; i < kWrappedLayoutSlots; ++i)
    {
        if (! sPool.slots[i].valid)
        {
            victim = i;
            break;
        }
        if (sPool.slots[i].stamp < sPool.slots[victim].stamp)
            victim = i;
    }
    auto& dst       = sPool.slots[victim];
    dst.text        = text;
    dst.fontH       = fontH;
    dst.fontStyle   = fontStyle;
    dst.tfPtr       = tfPtr;
    dst.colArgb     = colArgb;
    dst.clampedW    = clampedW;
    dst.justFlags   = justFlags;
    dst.lineSpacing = lineSpacing;
    dst.appGen      = appGen;
    dst.fontGen     = fontGen;
    dst.uiSc        = uiSc;
    dst.stamp       = ++sPool.clock;
    dst.layout      = tl;
    dst.valid       = true;
    return tl;
}

// 判断一个矩形是否完全落在 editorBounds 内且不与 spotlight 重叠
bool fitsCleanly (juce::Rectangle<int> candidate,
                  juce::Rectangle<int> safeBounds,
                  juce::Rectangle<int> spotlight) noexcept
{
    return safeBounds.contains (candidate)
        && (spotlight.isEmpty() || ! candidate.intersects (spotlight));
}

// 1-bit 12×12 像素精灵绘制器（零 Emoji 缺字、零外部 PNG 依赖，严格 0px 像素风格）
void drawBitmap12x12 (juce::Graphics& g,
                      juce::Rectangle<int> area,
                      const char* const rows[12],
                      juce::Colour primary,
                      juce::Colour accent,
                      juce::Colour hi)
{
    const int scale = juce::jmax (1, juce::jmin (area.getWidth() / 12, area.getHeight() / 12));
    const int drawW = 12 * scale;
    const int drawH = 12 * scale;
    const int ox    = area.getX() + (area.getWidth()  - drawW) / 2;
    const int oy    = area.getY() + (area.getHeight() - drawH) / 2;

    for (int y = 0; y < 12; ++y)
    {
        const char* row = rows[y];
        for (int x = 0; x < 12; ++x)
        {
            const char c = row[x];
            if (c == '.')
                continue;
            if (c == '#')
                g.setColour (primary);
            else if (c == 'A')
                g.setColour (accent);
            else
                g.setColour (hi);
            g.fillRect (ox + x * scale, oy + y * scale, scale, scale);
        }
    }
}

} // namespace

// ==========================================================
// 纯状态机与文案目录查询
// ==========================================================

Scenario scenarioFromInt (int raw) noexcept
{
    switch (raw)
    {
        case 1:  return Scenario::musicDesk;
        case 2:  return Scenario::pixelPet;
        case 3:  return Scenario::proAudio;
        case 4:  return Scenario::streamOverlay;
        case 5:  return Scenario::dawRecording;
        default: return Scenario::none;
    }
}

bool isStickModeSupportedOnPlatform() noexcept
{
   #if JUCE_WINDOWS
    return true;
   #else
    return false;
   #endif
}

int getStepCount (Scenario s) noexcept
{
    switch (s)
    {
        case Scenario::musicDesk:     return 4;
        case Scenario::pixelPet:      return 4;
        case Scenario::proAudio:      return isStickModeSupportedOnPlatform() ? 5 : 4;
        case Scenario::streamOverlay: return 4;
        case Scenario::dawRecording:  return 4;
        case Scenario::none:
        default:                      return 0;
    }
}

bool defaultAutostartForScenario (Scenario s) noexcept
{
    return s != Scenario::none;
}

bool resolveFirstRunCompleted (bool hasFirstRunKey,
                               bool firstRunKeyValue,
                               bool hadExistingUserSettings,
                               bool processorTutorialCompleted) noexcept
{
    if (hasFirstRunKey)
        return firstRunKeyValue;
    if (hadExistingUserSettings)
        return true;
    return processorTutorialCompleted;
}

const char* scenarioTitleKey (Scenario s) noexcept
{
    switch (s)
    {
        case Scenario::musicDesk:     return "Music & Desk Setup";
        case Scenario::pixelPet:      return "Pixel Pet Companion";
        case Scenario::proAudio:      return "Pro Audio & Mixing";
        case Scenario::streamOverlay: return "Stream / OBS Overlay";
        case Scenario::dawRecording:  return "DAW Screen-Rec";
        case Scenario::none:
        default:                      return "";
    }
}

const char* scenarioSubtitleKey (Scenario s) noexcept
{
    switch (s)
    {
        case Scenario::musicDesk:
            return "Retro Winamp deck, MilkDrop visuals & desktop status bar.";
        case Scenario::pixelPet:
            return "Hatch an audio-reactive VirtuPet & keep it on your desktop with Ctrl+P.";
        case Scenario::proAudio:
            return "LUFS loudness, spectrum, phase, stereo map & live transcriber.";
        case Scenario::streamOverlay:
            return "Ready-to-capture audio bar with Green Screen & Transparent mode.";
        case Scenario::dawRecording:
            return "Producer Track Card, spectrum, 1-click MP4 video export & clean capture.";
        case Scenario::none:
        default:
            return "";
    }
}

std::array<const char*, 3> scenarioTagKeys (Scenario s, bool isSteamBuild) noexcept
{
    switch (s)
    {
        case Scenario::musicDesk:
            return { "Winamp", "Player skins", isSteamBuild ? "Workshop" : "MilkDrop" };
        case Scenario::pixelPet:
            return { "VirtuPet", "Hatch Egg", "Ctrl+P" };
        case Scenario::proAudio:
            return { "LUFS / Peak", isStickModeSupportedOnPlatform() ? "Stick Dock" : "Gear Drawer", "App Audio" };
        case Scenario::streamOverlay:
            return { "Green Screen", "Transparent", "OBS Ready" };
        case Scenario::dawRecording:
            return { "Track Card", "Export Video", "Focus Mode" };
        case Scenario::none:
        default:
            return { "", "", "" };
    }
}

StepDescriptor getStepDescriptor (Scenario s,
                                  int stepIndex,
                                  bool isSteamBuild,
                                  bool petMenuOpen,
                                  PinkXP::BackdropMode activeBackdrop,
                                  bool stickActive,
                                  bool chromeHidden) noexcept
{
    StepDescriptor d;
    d.scenario   = s;
    d.totalSteps = getStepCount (s);
    if (d.totalSteps <= 0)
        return d;

    d.stepIndex = juce::jlimit (0, d.totalSteps - 1, stepIndex);
    const bool isTransparent = (activeBackdrop == PinkXP::BackdropMode::transparent
                                || activeBackdrop == PinkXP::BackdropMode::transparentClickThrough);
    const bool isKeyed       = (activeBackdrop != PinkXP::BackdropMode::normal);

    switch (s)
    {
        case Scenario::musicDesk:
            if (d.stepIndex == 0)
            {
                d.spotlight             = SpotlightKind::moduleBounds;
                d.action                = ActionKind::openRetroPlayer;
                d.preferSideOfSpotlight = true;
                d.titleKey              = "DESK SETUP (1/4)";
                d.bodyKey               = "Open Winamp for local music or radio. Player skins change only the Winamp window.";
                d.actionButtonKey       = "Open Retro Player & Radio";
            }
            else if (d.stepIndex == 1)
            {
                d.spotlight       = SpotlightKind::themeAndSkin;
                d.action          = ActionKind::openPalette;
                d.titleKey        = "DESK SETUP (2/4)";
                d.bodyKey         = "Pick a color below. Use Appearance for frames and Background for the canvas.";
                d.actionButtonKey = "Open Palette";
            }
            else if (d.stepIndex == 2)
            {
                d.spotlight       = SpotlightKind::presetsAndStick;
                d.action          = isSteamBuild ? ActionKind::openWorkshop : ActionKind::none;
                d.titleKey        = "DESK SETUP (3/4)";
                d.bodyKey         = isSteamBuild
                    ? "Choose a layout in Presets or find a desk in Workshop. Use Stick to dock the window."
                    : "Open Presets for 1-click full-screen or mini-bar setups! Use STICK to dock to any screen edge, or close to tray.";
                d.actionButtonKey = isSteamBuild ? "Open Workshop" : "";
            }
            else
            {
                d.spotlight       = SpotlightKind::hideChrome;
                d.action          = ActionKind::none;
                d.titleKey        = "DESK SETUP (4/4)";
                d.bodyKey         = chromeHidden
                    ? "Awesome! Focus Mode is active for a clean, borderless desk! Right-click anywhere, press Esc, or click Show in the top-right corner anytime to restore."
                    : "Try clicking the highlighted Focus button to enter borderless Focus Mode for a clean music desk! Right-click anywhere, press Esc, or click Show in the top-right corner anytime to restore.";
                d.actionButtonKey = "";
            }
            break;

        case Scenario::pixelPet:
            if (d.stepIndex == 0)
            {
                d.spotlight                   = SpotlightKind::fullCanvas;
                d.action                      = ActionKind::adoptVirtuPet;
                d.allowCanvasRightClickForPet = true;
                d.titleKey                    = petMenuOpen ? "NOW CHOOSE IT! (1/4)" : "PIXEL PET (1/4)";
                d.bodyKey                     = petMenuOpen
                    ? "Click 'VirtuPet' in the menu to bring your pixel egg home! <3"
                    : "Right-click the canvas and pick 'VirtuPet' (or click Adopt Now below) to summon your audio-reactive pixel pet!";
                d.actionButtonKey             = "Adopt Now";
            }
            else if (d.stepIndex == 1)
            {
                d.spotlight             = SpotlightKind::moduleBounds;
                d.action                = ActionKind::none;
                d.preferSideOfSpotlight = true;
                d.titleKey              = "PIXEL PET (2/4)";
                d.bodyKey               = "Play any music on your PC - audio energy hatches the egg & keeps your pet fed! Drag the pet around to play. :3";
                d.actionButtonKey       = "";
            }
            else if (d.stepIndex == 2)
            {
                d.spotlight       = SpotlightKind::themeAndSkin;
                d.action          = ActionKind::none;
                d.titleKey        = "PIXEL PET (3/4)";
                d.bodyKey         = isTransparent
                    ? "Transparent Overlay is on. Press Ctrl+P for click-through. To restore the background, choose Normal under Background."
                    : "To float your pet over the desktop, choose Background > Transparent Overlay.";
                d.actionButtonKey = "";
            }
            else
            {
                d.spotlight       = SpotlightKind::hideChrome;
                d.action          = ActionKind::none;
                d.titleKey        = "PIXEL PET (4/4)";
                d.bodyKey         = chromeHidden
                    ? "Awesome! Focus Mode is active - only your pet and meters remain! Right-click anywhere, press Esc, or click Show in the top-right corner anytime to restore."
                    : "Want zero toolbars around your pet? Click the highlighted Focus button to enter Focus Mode! Right-click anywhere, press Esc, or click Show in the top-right corner anytime to restore.";
                d.actionButtonKey = "";
            }
            break;

        case Scenario::proAudio:
        {
            const bool hasStickStep = isStickModeSupportedOnPlatform();
            if (d.stepIndex == 0)
            {
                d.spotlight             = SpotlightKind::moduleBounds;
                d.action                = ActionKind::openModuleGear;
                d.preferSideOfSpotlight = true;
                d.titleKey              = hasStickStep ? "PRO AUDIO (1/5)" : "PRO AUDIO (1/4)";
                d.bodyKey               = "Every meter has a Gear icon for deep DSP controls (LUFS target, bands, scale). Click below to open & try adjusting live!";
                d.actionButtonKey       = "Open Gear Panel";
            }
            else if (d.stepIndex == 1)
            {
                d.spotlight       = SpotlightKind::audioSource;
                d.action          = ActionKind::none;
                d.titleKey        = hasStickStep ? "PRO AUDIO (2/5)" : "PRO AUDIO (2/4)";
                d.bodyKey         = "Pick System Output to meter everything, or choose App Audio Capture to isolate a single DAW, browser, or player.";
                d.actionButtonKey = "";
            }
            else if (hasStickStep && d.stepIndex == 2)
            {
                d.spotlight       = SpotlightKind::stickControl;
                d.action          = ActionKind::toggleStickMode;
                d.titleKey        = "PRO AUDIO (3/5)";
                d.bodyKey         = stickActive
                    ? "Use the dock menu to change edges or undock."
                    : "Enable Stick mode to dock Y2Kmeter along your screen top/bottom/side edge so your DAW stays 100% unobstructed while mixing!";
                d.actionButtonKey = stickActive ? "Exit Stick Mode" : "Enable Stick Mode";
            }
            else if (d.stepIndex == (hasStickStep ? 3 : 2))
            {
                d.spotlight       = SpotlightKind::presetsAndStick;
                d.action          = ActionKind::switchToTranscriber;
                d.titleKey        = hasStickStep ? "PRO AUDIO (4/5)" : "PRO AUDIO (3/4)";
                d.bodyKey         = "Switch between Mixing, Mastering, Vocal, or Transcriber Studio in Presets. Right-click canvas anytime to add meters.";
                d.actionButtonKey = "Try Transcriber";
            }
            else
            {
                d.spotlight       = SpotlightKind::hideChrome;
                d.action          = ActionKind::none;
                d.titleKey        = hasStickStep ? "PRO AUDIO (5/5)" : "PRO AUDIO (4/4)";
                d.bodyKey         = chromeHidden
                    ? "Great! Focus Mode is active for full-focus metering! Right-click anywhere, press Esc, or click Show in the top-right corner anytime to restore."
                    : "Want a distraction-free metering wall while mixing? Click the highlighted Focus button to enter Focus Mode! Right-click anywhere, press Esc, or click Show in the top-right corner anytime to restore.";
                d.actionButtonKey = "";
            }
            break;
        }

        case Scenario::streamOverlay:
            if (d.stepIndex == 0)
            {
                d.spotlight       = SpotlightKind::themeAndSkin;
                d.action          = ActionKind::none;
                d.titleKey        = "OBS OVERLAY (1/4)";
                d.bodyKey         = isKeyed
                    ? "Your OBS background is active. Choose Normal under Background to switch back."
                    : "For OBS, open Background and select Green Screen (#00FF00) or Transparent Overlay.";
                d.actionButtonKey = "";
            }
            else if (d.stepIndex == 1)
            {
                d.spotlight       = SpotlightKind::themeAndSkin;
                d.action          = ActionKind::none;
                d.titleKey        = "OBS OVERLAY (2/4)";
                d.bodyKey         = isKeyed
                    ? "To switch back, choose Normal under Background or right-click the tray or taskbar icon."
                    : "Normal is on. Choose another backdrop under Background or right-click the tray or taskbar icon.";
                d.actionButtonKey = "";
            }
            else if (d.stepIndex == 2)
            {
                d.spotlight       = SpotlightKind::audioSource;
                d.action          = ActionKind::none;
                d.titleKey        = "OBS OVERLAY (3/4)";
                d.bodyKey         = "Use Source -> App Audio Capture or Mic so your stream bar reacts ONLY to music or voice, never game/chat noise.";
                d.actionButtonKey = "";
            }
            else
            {
                d.spotlight       = SpotlightKind::hideChrome;
                d.action          = ActionKind::none;
                d.titleKey        = "OBS OVERLAY (4/4)";
                d.bodyKey         = chromeHidden
                    ? "Great! Focus Mode is active for crisp OBS capture! Right-click anywhere, press Esc, or click Show in the top-right corner anytime to restore."
                    : "Try clicking the highlighted Focus button yourself to enter Focus Mode for clean OBS capture (right-click anywhere, press Esc, or click Show in the top-right corner to exit).";
                d.actionButtonKey = "";
            }
            break;

        case Scenario::dawRecording:
            if (d.stepIndex == 0)
            {
                d.spotlight             = SpotlightKind::moduleBounds;
                d.action                = ActionKind::openModuleGear;
                d.preferSideOfSpotlight = true;
                d.titleKey              = "DAW RECORDING (1/4)";
                d.bodyKey               = "Your Track Card nameplate is live! Double-click its title, producer, BPM or Key to edit inline, drop a cover PNG, or open Gear to adjust layout & display.";
                d.actionButtonKey       = "Open Gear Panel";
            }
            else if (d.stepIndex == 1)
            {
                d.spotlight       = SpotlightKind::audioSource;
                d.action          = ActionKind::none;
                d.titleKey        = "DAW RECORDING (2/4)";
                d.bodyKey         = "Load Y2Kmeter VST3/AU on your DAW master bus for exact BAR/BPM sync, or pick App Audio Capture here to isolate FL Studio / Ableton / Logic.";
                d.actionButtonKey = "";
            }
            else if (d.stepIndex == 2)
            {
                d.spotlight       = SpotlightKind::exportVideo;
                d.action          = ActionKind::openExportVideo;
                d.titleKey        = "DAW RECORDING (3/4)";
                d.bodyKey         = "Choose Share > Export Video to render your meters and Track Card with an audio file.";
                d.actionButtonKey = "Open Export Video";
            }
            else
            {
                d.spotlight       = SpotlightKind::hideChrome;
                d.action          = ActionKind::none;
                d.titleKey        = "DAW RECORDING (4/4)";
                d.bodyKey         = (chromeHidden || isTransparent)
                    ? "Awesome! Focus Mode is active for clean DAW screen recording! Right-click anywhere, press Esc, or click Show in the top-right corner anytime to restore controls."
                    : "Click Focus to hide borders while recording your DAW. Press Esc to restore them. For transparency, open Background.";
                d.actionButtonKey = "";
            }
            break;

        case Scenario::none:
        default:
            break;
    }

    return d;
}

juce::Rectangle<int> computeCoachBubbleBounds (juce::Rectangle<int> editorBounds,
                                               juce::Rectangle<int> spotlight,
                                               int bubbleW,
                                               int bubbleH,
                                               bool preferSideOfSpotlight) noexcept
{
    if (editorBounds.isEmpty())
        return { 0, 0, juce::jmax (1, bubbleW), juce::jmax (1, bubbleH) };

    const int margin = 8;
    const auto safe  = editorBounds.reduced (margin);
    const int w      = juce::jmin (bubbleW, juce::jmax (180, safe.getWidth()));
    const int h      = juce::jmin (bubbleH, juce::jmax (96,  safe.getHeight()));
    const int gap    = 12;

    auto clampToSafe = [safe, w, h] (int x, int y) noexcept -> juce::Rectangle<int>
    {
        const int cx = juce::jlimit (safe.getX(), juce::jmax (safe.getX(), safe.getRight()  - w), x);
        const int cy = juce::jlimit (safe.getY(), juce::jmax (safe.getY(), safe.getBottom() - h), y);
        return { cx, cy, w, h };
    };

    if (spotlight.isEmpty())
        return clampToSafe (safe.getCentreX() - w / 2, safe.getCentreY() - h / 2);

    // 聚光灯几乎覆盖整个画布（如 VirtuPet Step 1）→ 居中放置最清晰
    const bool spotlightCoversCanvas = (spotlight.getWidth()  >= safe.getWidth()  * 3 / 4)
                                    && (spotlight.getHeight() >= safe.getHeight() * 2 / 3);
    if (spotlightCoversCanvas)
        return clampToSafe (spotlight.getCentreX() - w / 2, spotlight.getCentreY() - h / 2);

    const bool spotOnRight = spotlight.getCentreX() > safe.getCentreX();

    auto tryAbove = [&]() noexcept { return clampToSafe (spotlight.getCentreX() - w / 2, spotlight.getY() - h - gap); };
    auto tryBelow = [&]() noexcept { return clampToSafe (spotlight.getCentreX() - w / 2, spotlight.getBottom() + gap); };
    auto tryLeft  = [&]() noexcept { return clampToSafe (spotlight.getX() - w - gap, spotlight.getCentreY() - h / 2); };
    auto tryRight = [&]() noexcept { return clampToSafe (spotlight.getRight() + gap, spotlight.getCentreY() - h / 2); };

    std::array<juce::Rectangle<int>, 4> candidates;
    if (preferSideOfSpotlight)
    {
        candidates = spotOnRight
            ? std::array<juce::Rectangle<int>, 4> { tryLeft(), tryRight(), tryAbove(), tryBelow() }
            : std::array<juce::Rectangle<int>, 4> { tryRight(), tryLeft(), tryAbove(), tryBelow() };
    }
    else
    {
        candidates = std::array<juce::Rectangle<int>, 4> { tryAbove(), tryBelow(),
                                                           spotOnRight ? tryLeft() : tryRight(),
                                                           spotOnRight ? tryRight() : tryLeft() };
    }

    for (const auto& c : candidates)
    {
        if (fitsCleanly (c, safe, spotlight))
            return c;
    }

    // 矮条窗口（如 1200×280 Stream Overlay）若聚光灯在底部工具栏，尽量把气泡贴到顶部空白区且避开底部
    if (spotlight.getCentreY() > safe.getCentreY())
    {
        auto topSpot = clampToSafe (spotlight.getCentreX() - w / 2, safe.getY() + 4);
        if (! topSpot.intersects (spotlight))
            return topSpot;
    }

    // 最终兜底：选与聚光灯交集面积最小的候选位（保证永不溢出 editorBounds）
    juce::Rectangle<int> best = candidates[0];
    int bestOverlap = best.getIntersection (spotlight).getWidth() * best.getIntersection (spotlight).getHeight();
    for (size_t i = 1; i < candidates.size(); ++i)
    {
        const auto inter = candidates[i].getIntersection (spotlight);
        const int area   = inter.getWidth() * inter.getHeight();
        if (area < bestOverlap)
        {
            bestOverlap = area;
            best = candidates[i];
        }
    }
    return best;
}

void drawScenarioPixelIcon (juce::Graphics& g,
                            juce::Rectangle<int> area,
                            Scenario scenario,
                            bool highlighted)
{
    const bool device = PinkXP::Millennium::enabled();
    const auto tile = highlighted ? PinkXP::pink50 : PinkXP::face;
    const auto primary = device ? PinkXP::readableInkOn (tile) : PinkXP::ink;
    const auto accent  = highlighted ? PinkXP::sel : PinkXP::pink500;
    const auto hi      = device ? y2k::ui::devicePanel::detail (tile) : PinkXP::chartAnchor;

    if (device)
    {
        using namespace PinkXP::Millennium;
        const auto icon = area.reduced (2);
        switch (scenario)
        {
            case Scenario::musicDesk: return drawGlyph (g, icon, Glyph::note, primary, hi);
            case Scenario::pixelPet: return drawModuleMark (g, icon, ModuleType::virtuPet, primary, tile);
            case Scenario::proAudio: return drawGlyph (g, icon, Glyph::gain, primary, hi);
            case Scenario::streamOverlay: return drawGlyph (g, icon, Glyph::backdrop, primary, hi);
            case Scenario::dawRecording: return drawModuleMark (g, icon, ModuleType::recorder, primary, tile);
            default: return;
        }
    }

    switch (scenario)
    {
        case Scenario::musicDesk:
        {
            // 复古头戴耳机 + 中央 3 段跳动频谱条
            static const char* const kRows[12] = {
                "....####....",
                "..##....##..",
                ".#........#.",
                ".#..A..A..#.",
                "##..A..A..##",
                "##H.A.HA.H##",
                "##H.A.HA.H##",
                "##H.AAHA.H##",
                "##..AAAA..##",
                ".#........#.",
                "............",
                "..########.."
            };
            drawBitmap12x12 (g, area, kRows, primary, accent, hi);
            break;
        }
        case Scenario::pixelPet:
        {
            // 拓麻歌子像素电子宠物笑脸 + 头顶小爱心
            static const char* const kRows[12] = {
                "....A..A....",
                "...AAAAAA...",
                "....AAAA....",
                "..########..",
                ".#........#.",
                "#..H....H..#",
                "#..H....H..#",
                "#..........#",
                "#...#..#...#",
                ".#...##...#.",
                "..########..",
                "...##..##..."
            };
            drawBitmap12x12 (g, area, kRows, primary, accent, hi);
            break;
        }
        case Scenario::proAudio:
        {
            // 三通道专业混音推子 + 指示灯
            static const char* const kRows[12] = {
                ".#....#....#",
                ".#...AAA...#",
                ".#...AAA...#",
                "AAA...#....#",
                "AAA...#....#",
                ".#....#...HH",
                ".#....#...HH",
                ".#....#....#",
                ".#...AAA...#",
                ".#....#....#",
                "############",
                "............"
            };
            drawBitmap12x12 (g, area, kRows, primary, accent, hi);
            break;
        }
        case Scenario::streamOverlay:
        {
            // 直播 CRT 显示器 + 左上 ON AIR 红点 + 屏幕频谱波
            static const char* const kRows[12] = {
                "############",
                "#A.........#",
                "#....H.....#",
                "#..H.H.H...#",
                "#..HHHHH.H.#",
                "#.HHHHHHHH.#",
                "#..........#",
                "############",
                "....####....",
                "..########..",
                "............",
                "............"
            };
            drawBitmap12x12 (g, area, kRows, primary, PinkXP::danger, accent);
            break;
        }
        case Scenario::dawRecording:
        {
            // 场记板 + REC 红灯 + DAW 节拍竖条（零 Emoji 缺字）
            static const char* const kRows[12] = {
                "##..##..##..",
                ".##..##..##.",
                "############",
                "#AA........#",
                "#AA..HH..H.#",
                "#....HH.HH.#",
                "#..HHHHHHH.#",
                "#.HHHHHHHH.#",
                "#..........#",
                "#..HHHHHH..#",
                "############",
                "............"
            };
            drawBitmap12x12 (g, area, kRows, primary, PinkXP::danger, accent);
            break;
        }
        case Scenario::none:
        default:
            break;
    }
}

void drawScenarioMiniPreview (juce::Graphics& g,
                              juce::Rectangle<int> area,
                              Scenario scenario,
                              bool highlighted)
{
    if (area.getWidth() < 40 || area.getHeight() < 20)
        return;

    const bool device = PinkXP::Millennium::enabled();
    const auto crtBg = device ? PinkXP::content : juce::Colour (0xff190b15);
    const auto crtPanel = device ? crtBg.interpolatedWith (PinkXP::face, .44f) : juce::Colour (0xff261121);
    const auto neonPink = device ? PinkXP::Millennium::edgeInk (crtPanel)
                                 : highlighted ? PinkXP::sel : PinkXP::pink400;
    const auto neonSoft = device ? PinkXP::readableInkOn (crtPanel) : PinkXP::pink200;
    const auto neonCyan = device ? y2k::ui::devicePanel::detail (crtPanel) : juce::Colour (0xff52f2ff);
    const auto neonGreen = device ? PinkXP::Craft::readableAccentOn (PinkXP::chartAnchor, crtPanel, 3.f)
                                  : juce::Colour (0xff38e86b);
    const auto neonYellow = device ? neonCyan : juce::Colour (0xffffd84a);
    const auto lineDim = (device ? neonPink : PinkXP::shdw).withAlpha (.55f);

    PinkXP::drawSunken (g, area, crtBg);
    auto inner = area.reduced (2);
    if (inner.isEmpty())
        return;

    juce::Graphics::ScopedSaveState save (g);
    g.reduceClipRegion (inner);

    const int ix = inner.getX();
    const int iy = inner.getY();
    const int iw = inner.getWidth();
    const int ih = inner.getHeight();

    switch (scenario)
    {
        case Scenario::musicDesk:
        {
            // Left: Retro Winamp mini deck | Right: MilkDrop pixel tunnel + spectrum
            const int splitX = ix + (iw * 50) / 100;
            auto leftPane  = juce::Rectangle<int> (ix + 3, iy + 3, splitX - ix - 5, ih - 6);
            auto rightPane = juce::Rectangle<int> (splitX + 2, iy + 3, ix + iw - splitX - 5, ih - 6);

            // Winamp shell
            g.setColour (crtPanel);
            g.fillRect (leftPane);
            g.setColour (neonPink);
            g.drawRect (leftPane, 1);
            g.fillRect (leftPane.getX(), leftPane.getY(), leftPane.getWidth(), 5);

            // LCD time block + EQ bars
            auto lcd = juce::Rectangle<int> (leftPane.getX() + 4, leftPane.getY() + 7,
                                             juce::jmax (44, (leftPane.getWidth() * 38) / 100),
                                             juce::jmax (14, leftPane.getHeight() - 16));
            g.setColour (device ? crtBg : juce::Colour (0xff0b050b));
            g.fillRect (lcd);
            g.setColour (neonGreen);
            // Pixel-exact 3x5 bitmap digits "02:47" (zero ambiguity)
            static const char* const kLcdDigits[4][5] = {
                { "###", "#.#", "#.#", "#.#", "###" }, // 0
                { "###", "..#", "###", "#..", "###" }, // 2
                { "#.#", "#.#", "###", "..#", "..#" }, // 4
                { "###", "..#", "..#", "..#", "..#" }  // 7
            };
            const int px = (lcd.getWidth() >= 40 && lcd.getHeight() >= 14) ? 2 : 1;
            const int totalDigitW = (4 * 3 + 3 + 2) * px; // 4 digits + gaps + colon
            const int totalDigitH = 5 * px;
            const int ox = lcd.getX() + (lcd.getWidth()  - totalDigitW) / 2;
            const int oy = lcd.getY() + (lcd.getHeight() - totalDigitH) / 2;
            int cursorX = ox;
            for (int d = 0; d < 4; ++d)
            {
                if (d == 2)
                {
                    g.fillRect (cursorX, oy + px,     px, px);
                    g.fillRect (cursorX, oy + px * 3, px, px);
                    cursorX += px * 2;
                }
                for (int r = 0; r < 5; ++r)
                    for (int c = 0; c < 3; ++c)
                        if (kLcdDigits[d][r][c] == '#')
                            g.fillRect (cursorX + c * px, oy + r * px, px, px);
                cursorX += 4 * px;
            }

            // Mini neon EQ bars right of LCD
            const int eqX0 = lcd.getRight() + 5;
            const int eqW  = leftPane.getRight() - eqX0 - 4;
            const int eqBot = lcd.getBottom();
            static constexpr int kEqHeights[8] = { 4, 8, 11, 7, 10, 6, 9, 5 };
            if (eqW > 12)
            {
                const int barCount = juce::jlimit (4, 8, eqW / 6);
                const int step = juce::jmax (4, eqW / barCount);
                for (int b = 0; b < barCount; ++b)
                {
                    const int bh = juce::jmin (lcd.getHeight(), kEqHeights[b]);
                    g.setColour ((b % 2 == 0) ? neonPink : neonCyan);
                    g.fillRect (eqX0 + b * step, eqBot - bh, juce::jmax (2, step - 2), bh);
                }
            }

            // Transport pixel squares along bottom of Winamp deck
            const int trY = leftPane.getBottom() - 6;
            for (int t = 0; t < 5; ++t)
            {
                g.setColour (t == 1 ? neonPink : neonSoft.withAlpha (0.7f));
                g.fillRect (leftPane.getX() + 4 + t * 8, trY, 5, 3);
            }

            // Right: MilkDrop concentric pixel frames + horizon bars
            g.setColour (device ? crtBg : juce::Colour (0xff120824));
            g.fillRect (rightPane);
            g.setColour (lineDim);
            g.drawRect (rightPane, 1);

            const int rcx = rightPane.getCentreX();
            const int rcy = rightPane.getCentreY() - 2;
            const int maxR = juce::jmax (4, juce::jmin (rightPane.getWidth() / 2 - 4, rightPane.getHeight() / 2 - 3));
            const juce::Colour ringCols[3] = { neonPink, neonCyan, neonSoft };
            for (int k = 0; k < 3; ++k)
            {
                const int rw = juce::jmax (4, (maxR * (3 - k)) / 3 + k * 4);
                const int rh = juce::jmax (3, (maxR * (3 - k)) / 4 + 2);
                g.setColour (ringCols[k]);
                g.drawRect (rcx - rw, rcy - rh, rw * 2, rh * 2, 1);
            }
            // Mini bottom spectrum strip inside MilkDrop pane
            for (int sx = rightPane.getX() + 3, idx = 0; sx < rightPane.getRight() - 4; sx += 5, ++idx)
            {
                const int sh = 2 + ((idx * 5 + 3) % 7);
                g.setColour ((idx & 1) ? neonPink : neonCyan);
                g.fillRect (sx, rightPane.getBottom() - 2 - sh, 3, sh);
            }
            break;
        }

        case Scenario::pixelPet:
        {
            // Retro desktop sky + bottom taskbar + dancing pixel VirtuPet + music notes
            g.setColour (device ? crtBg : juce::Colour (0xff23132b));
            g.fillRect (inner);
            // Subtle pixel starfield dots
            g.setColour (neonSoft.withAlpha (0.45f));
            for (int s = 0; s < 9; ++s)
                g.fillRect (ix + 10 + (s * 37) % juce::jmax (20, iw - 20),
                            iy + 4 + (s * 13) % juce::jmax (8, ih - 18), 2, 2);

            // Mini desktop taskbar at bottom
            const int tbH = 9;
            auto taskBar = juce::Rectangle<int> (ix, iy + ih - tbH, iw, tbH);
            g.setColour (PinkXP::face);
            g.fillRect (taskBar);
            g.setColour (PinkXP::hl);
            g.fillRect (taskBar.getX(), taskBar.getY(), taskBar.getWidth(), 1);
            // Start button block
            g.setColour (neonPink);
            g.fillRect (taskBar.getX() + 2, taskBar.getY() + 2, 18, 5);
            // Taskbar clock box
            g.setColour (PinkXP::shdw);
            g.drawRect (taskBar.getRight() - 22, taskBar.getY() + 2, 20, 6, 1);
            g.setColour (PinkXP::ink);
            g.fillRect (taskBar.getRight() - 18, taskBar.getY() + 4, 12, 2);

            // Pixel VirtuPet sprite sitting above taskbar
            static const char* const kPet[9] = {
                ".##......##.",
                "#PP#....#PP#",
                "#PPPP##PPPP#",
                "#PPPPPPPPPP#",
                "#P#PPPPPP#P#",
                "#PRPPPPPPPR#",
                "#PPPP##PPPP#",
                ".#PPPPPPPP#.",
                "..##....##.."
            };
            const int px = 2;
            const int petW = 12 * px;
            const int petH = 9 * px;
            const int petX = ix + iw / 3 - petW / 2;
            const int petY = taskBar.getY() - petH - 2;
            for (int r = 0; r < 9; ++r)
            {
                for (int c = 0; c < 12; ++c)
                {
                    const char ch = kPet[r][c];
                    if (ch == '.') continue;
                    g.setColour (ch == '#' ? (device ? crtPanel : juce::Colour (0xff12040d))
                               : ch == 'R' ? neonPink
                                           : neonSoft);
                    g.fillRect (petX + c * px, petY + r * px, px, px);
                }
            }

            // Floating pixel music note & heart beside pet
            const int nx = petX + petW + 10;
            const int ny = petY + 3;
            g.setColour (neonCyan);
            g.fillRect (nx, ny + 6, 4, 3);
            g.fillRect (nx + 3, ny, 2, 8);
            g.fillRect (nx + 3, ny, 6, 2);
            g.fillRect (nx + 7, ny + 4, 4, 3);
            g.fillRect (nx + 9, ny, 2, 6);

            // Mini audio reactive bounce bars under notes
            const int bx0 = nx + 24;
            static constexpr int kPetBars[6] = { 5, 11, 8, 14, 9, 6 };
            for (int b = 0; b < 6 && bx0 + b * 6 < ix + iw - 44; ++b)
            {
                g.setColour ((b % 2 == 0) ? neonPink : neonGreen);
                g.fillRect (bx0 + b * 6, taskBar.getY() - 2 - kPetBars[b], 4, kPetBars[b]);
            }

            // Right dashed click-through box badge
            const auto badge = juce::Rectangle<int> (ix + iw - 54, iy + 6, 48, 15);
            g.setColour (crtPanel);
            g.fillRect (badge);
            g.setColour (neonPink);
            g.drawRect (badge, 1);
            g.setColour (neonSoft);
            g.setFont (PinkXP::SymbolGlyphs::iconFont (7.0f, juce::Font::bold));
            g.drawText ("Ctrl+P", badge, juce::Justification::centred, false);
            break;
        }

        case Scenario::proAudio:
        {
            // 3-bay studio dashboard: LUFS meters | Spectrum + Gear | Piano Roll + Phase
            const int bay1W = (iw * 22) / 100;
            const int bay2W = (iw * 44) / 100;
            auto bay1 = juce::Rectangle<int> (ix + 2, iy + 2, bay1W - 3, ih - 4);
            auto bay2 = juce::Rectangle<int> (bay1.getRight() + 2, iy + 2, bay2W - 2, ih - 4);
            auto bay3 = juce::Rectangle<int> (bay2.getRight() + 2, iy + 2, ix + iw - bay2.getRight() - 4, ih - 4);

            for (const auto& bay : { bay1, bay2, bay3 })
            {
                g.setColour (crtPanel);
                g.fillRect (bay);
                g.setColour (lineDim);
                g.drawRect (bay, 1);
            }

            // Bay 1: 3 vertical segmented LUFS / TruePeak meters
            const int mW = juce::jmax (4, (bay1.getWidth() - 12) / 3);
            const int levels[3] = { 78, 86, 68 };
            for (int m = 0; m < 3; ++m)
            {
                const int mx = bay1.getX() + 3 + m * (mW + 3);
                const int usableH = bay1.getHeight() - 6;
                const int fillH = (usableH * levels[m]) / 100;
                for (int y = 0; y < fillH; y += 3)
                {
                    const float ratio = (float) y / (float) juce::jmax (1, usableH);
                    g.setColour (ratio > 0.80f ? neonPink : (ratio > 0.58f ? neonYellow : neonGreen));
                    g.fillRect (mx, bay1.getBottom() - 3 - y - 2, mW, 2);
                }
            }
            // -14 LUFS target line
            g.setColour (neonCyan);
            g.fillRect (bay1.getX() + 2, bay1.getY() + bay1.getHeight() / 3, bay1.getWidth() - 4, 1);

            // Bay 2: Multi-band FFT spectrum + peak dots + top-right gear square
            const int numBars = juce::jlimit (8, 16, (bay2.getWidth() - 8) / 5);
            const int step = juce::jmax (4, (bay2.getWidth() - 8) / numBars);
            static constexpr int kSpec[16] = { 35, 58, 82, 90, 74, 65, 80, 70, 52, 62, 48, 38, 44, 30, 24, 18 };
            const int maxBH = bay2.getHeight() - 8;
            for (int b = 0; b < numBars; ++b)
            {
                const int bh = juce::jmax (2, (maxBH * kSpec[b % 16]) / 100);
                const int bx = bay2.getX() + 4 + b * step;
                const juce::Rectangle<int> bin (bx, bay2.getBottom() - 3 - bh, juce::jmax (2, step - 2), bh);
                if (device)
                    PinkXP::Millennium::drawCell (g, bin, neonPink, true);
                else
                {
                    g.setColour (neonPink);
                    g.fillRect (bin);
                }
                g.setColour (neonSoft);
                g.fillRect (bx, bay2.getBottom() - 5 - bh, juce::jmax (2, step - 2), 1);
            }
            // Mini gear button in top-right of bay2
            g.setColour (neonCyan);
            g.drawRect (bay2.getRight() - 9, bay2.getY() + 3, 6, 6, 1);
            g.fillRect (bay2.getRight() - 7, bay2.getY() + 5, 2, 2);

            // Bay 3: Piano-roll transcriber bricks + mini stereo diamond
            const int laneH = juce::jmax (4, (bay3.getHeight() - 8) / 4);
            for (int l = 0; l < 4; ++l)
            {
                const int ly = bay3.getY() + 3 + l * laneH;
                g.setColour (lineDim.withAlpha (0.35f));
                g.fillRect (bay3.getX() + 2, ly + laneH - 1, bay3.getWidth() - 4, 1);
            }
            const int prX = bay3.getX() + 4;
            g.setColour (neonCyan);
            g.fillRect (prX,      bay3.getY() + 4,             12, 3);
            g.fillRect (prX + 18, bay3.getY() + 4 + laneH,     16, 3);
            g.setColour (neonPink);
            g.fillRect (prX + 8,  bay3.getY() + 4 + laneH * 2, 18, 3);
            g.fillRect (prX + 26, bay3.getY() + 4 + laneH * 3, 14, 3);
            break;
        }

        case Scenario::streamOverlay:
        {
            // Pixel transparency checkerboard + horizontal OBS strip (VU + Spec + Wave + Polar)
            const int cell = 5;
            for (int y = iy; y < iy + ih; y += cell)
            {
                for (int x = ix; x < ix + iw; x += cell)
                {
                    const bool odd = (((x - ix) / cell) + ((y - iy) / cell)) & 1;
                    g.setColour (device ? (odd ? crtBg : crtBg.interpolatedWith (neonSoft, .10f))
                                        : (odd ? juce::Colour (0xff271d29) : juce::Colour (0xff1a121c)));
                    g.fillRect (x, y, cell, cell);
                }
            }

            // Crisp #00FF00 green-screen chroma swatch strip on left edge
            g.setColour (juce::Colour (0xff00e040));
            g.fillRect (ix + 3, iy + 4, 6, ih - 8);
            g.setColour (juce::Colour (0xff0a2e12));
            g.drawRect (ix + 3, iy + 4, 6, ih - 8, 1);

            // Centered horizontal OBS audio bar
            auto bar = juce::Rectangle<int> (ix + 13, iy + 5, iw - 17, ih - 10);
            g.setColour (device ? crtPanel : juce::Colour (0xff140914));
            g.fillRect (bar);
            g.setColour (neonPink);
            g.drawRect (bar, 1);

            const int segW = juce::jmax (16, (bar.getWidth() - 10) / 4);
            // 1) Mini analog VU
            auto s1 = juce::Rectangle<int> (bar.getX() + 3, bar.getY() + 3, segW - 2, bar.getHeight() - 6);
            g.setColour (crtPanel);
            g.fillRect (s1);
            g.setColour (neonYellow);
            g.fillRect (s1.getX() + 3, s1.getY() + 3, s1.getWidth() - 6, 2);
            g.setColour (neonPink);
            g.drawLine ((float) s1.getCentreX(), (float) (s1.getBottom() - 2),
                        (float) (s1.getRight() - 5), (float) (s1.getY() + 4), 1.5f);

            // 2) Mini Spectrum
            auto s2 = juce::Rectangle<int> (s1.getRight() + 2, s1.getY(), segW - 2, s1.getHeight());
            g.setColour (crtPanel);
            g.fillRect (s2);
            static constexpr int kObsSpec[7] = { 4, 9, 13, 11, 8, 12, 6 };
            for (int k = 0; k < 7 && s2.getX() + 3 + k * 6 < s2.getRight() - 2; ++k)
            {
                const int bh = juce::jmin (s2.getHeight() - 4, kObsSpec[k]);
                g.setColour ((k & 1) ? neonCyan : neonPink);
                g.fillRect (s2.getX() + 3 + k * 6, s2.getBottom() - 2 - bh, 4, bh);
            }

            // 3) Mini Waveform
            auto s3 = juce::Rectangle<int> (s2.getRight() + 2, s2.getY(), segW - 2, s2.getHeight());
            g.setColour (crtPanel);
            g.fillRect (s3);
            const int midY = s3.getCentreY();
            static constexpr int kWave[10] = { 0, -4, 6, -7, 5, -3, 7, -6, 3, 0 };
            g.setColour (neonGreen);
            for (int k = 0; k < 10 && s3.getX() + 2 + k * 5 < s3.getRight() - 2; ++k)
            {
                const int wy = midY + kWave[k];
                const int top = juce::jmin (midY, wy);
                g.fillRect (s3.getX() + 2 + k * 5, top, 3, juce::jmax (2, std::abs (kWave[k]) + 1));
            }

            // 4) Mini Polar Radar
            auto s4 = juce::Rectangle<int> (s3.getRight() + 2, s3.getY(), bar.getRight() - s3.getRight() - 5, s3.getHeight());
            g.setColour (crtPanel);
            g.fillRect (s4);
            const int pcx = s4.getCentreX();
            const int pcy = s4.getCentreY();
            const int pr  = juce::jmax (3, juce::jmin (s4.getWidth(), s4.getHeight()) / 2 - 3);
            g.setColour (lineDim);
            g.fillRect (pcx - pr, pcy, pr * 2, 1);
            g.fillRect (pcx, pcy - pr, 1, pr * 2);
            g.setColour (neonCyan);
            g.drawRect (pcx - pr, pcy - pr, pr * 2, pr * 2, 1);
            g.setColour (neonPink);
            g.drawRect (pcx - pr / 2, pcy - pr / 2, pr, pr, 1);
            break;
        }

        case Scenario::dawRecording:
        {
            // 左侧 DAW 钢琴卷帘底纹 + 右上 TrackCard 铭牌（BAR / 丝印）+ 右下粉红频谱
            const int leftW = juce::jmax (44, (iw * 46) / 100);
            auto piano = juce::Rectangle<int> (ix + 3, iy + 3, leftW, ih - 6);
            g.setColour (crtPanel);
            g.fillRect (piano);
            g.setColour (lineDim);
            g.drawRect (piano, 1);

            const int laneH = juce::jmax (5, (piano.getHeight() - 4) / 4);
            for (int r = 1; r < 4; ++r)
                g.fillRect (piano.getX() + 1, piano.getY() + r * laneH, piano.getWidth() - 2, 1);
            g.setColour (neonPink);
            g.fillRect (piano.getX() + 4,  piano.getY() + 3,             14, 3);
            g.fillRect (piano.getX() + 22, piano.getY() + 3 + laneH * 2, 18, 3);
            g.setColour (neonCyan);
            g.fillRect (piano.getX() + 10, piano.getY() + 3 + laneH,     16, 3);
            g.fillRect (piano.getX() + 6,  piano.getY() + 3 + laneH * 3, 20, 3);

            const int rx = piano.getRight() + 4;
            const int rw = juce::jmax (36, ix + iw - rx - 3);
            const int cardH = juce::jmax (16, (ih - 8) * 56 / 100);
            auto tc = juce::Rectangle<int> (rx, iy + 3, rw, cardH);
            g.setColour (device ? crtPanel : juce::Colour (0xff140914));
            g.fillRect (tc);
            g.setColour (neonPink);
            g.drawRect (tc, 1);

            const int covSz = juce::jmax (10, tc.getHeight() - 6);
            g.setColour (neonYellow);
            g.fillRect (tc.getX() + 3, tc.getY() + 3, covSz, covSz / 2);
            g.setColour (neonPink);
            g.fillRect (tc.getX() + 3, tc.getY() + 3 + covSz / 2, covSz, covSz - covSz / 2);

            const int tx = tc.getX() + covSz + 6;
            const int tw = juce::jmax (12, tc.getRight() - tx - 3);
            g.setColour (neonGreen);
            g.fillRect (tx, tc.getY() + 3, juce::jmin (tw, 24), 3);
            g.setColour (device ? neonSoft : juce::Colours::white);
            g.fillRect (tx, tc.getY() + 8, juce::jmin (tw, 42), 2);
            g.setColour (neonSoft);
            g.fillRect (tc.getRight() - juce::jmin (tw, 26) - 2, tc.getBottom() - 5, juce::jmin (tw, 26), 2);

            auto bot = juce::Rectangle<int> (rx, tc.getBottom() + 2, rw, (iy + ih - 3) - (tc.getBottom() + 2));
            if (bot.getHeight() >= 6)
            {
                g.setColour (crtPanel);
                g.fillRect (bot);
                g.setColour (lineDim);
                g.drawRect (bot, 1);
                static constexpr int kDawSpec[8] = { 3, 7, 10, 6, 9, 11, 5, 4 };
                for (int k = 0; k < 8 && bot.getX() + 3 + k * 6 < bot.getRight() - 2; ++k)
                {
                    const int bh = juce::jmin (bot.getHeight() - 3, kDawSpec[k]);
                    g.setColour ((k & 1) ? neonPink : neonCyan);
                    g.fillRect (bot.getX() + 3 + k * 6, bot.getBottom() - 2 - bh, 4, bh);
                }
            }
            break;
        }

        case Scenario::none:
        default:
            break;
    }
}

// ==========================================================
// OnboardingChooserContent —— 4 选 1 场景卡片主视图
// ==========================================================

OnboardingChooserContent::OnboardingChooserContent (bool isSteamBuild, bool showAutostartOption)
    : isSteamBuild_ (isSteamBuild),
      showAutostartOption_ (showAutostartOption),
      autostartChecked_ (defaultAutostartForScenario (kOrderedScenarios[0]))
{
    setOpaque (true);
    setWantsKeyboardFocus (true);
    setLookAndFeel (&getPinkXPLookAndFeel());
    getProperties().set ("toy.optOut", true);

    langCombo_.onLanguageSelected = [this] (const juce::String&)
    {
        if (auto cb = onLanguageCycled)
            cb();
        repaint();
    };
    addAndMakeVisible (langCombo_);
}

OnboardingChooserContent::~OnboardingChooserContent()
{
    setLookAndFeel (nullptr);
}

void OnboardingChooserContent::setInitialAutostartState (bool enabled, bool userOverridden)
{
    autostartChecked_        = enabled;
    autostartUserOverridden_ = userOverridden;
    repaint();
}

void OnboardingChooserContent::syncContextAutostartForIndex (int cardIndex)
{
    if (autostartUserOverridden_ || cardIndex < 0 || cardIndex >= kScenarioCount)
        return;
    autostartChecked_ = defaultAutostartForScenario (kOrderedScenarios[(size_t) cardIndex]);
}

namespace
{
struct CardTagRowLayout
{
    juce::Font font;
    int        visibleCount = 0;
    std::array<juce::Rectangle<int>, 3> rects {};
    std::array<juce::String, 3>         labels {};
};

CardTagRowLayout computeCardTagRowLayout (Scenario scenario,
                                          bool isSteamBuild,
                                          juce::Rectangle<int> tagsRow)
{
    struct CachedTagRow
    {
        Scenario             scenario     = Scenario::none;
        bool                 isSteamBuild = false;
        juce::Rectangle<int> tagsRow;
        juce::uint32         appGen       = 0;
        juce::uint32         fontGen      = 0;
        juce::uint32         langGen      = 0;
        float                uiSc         = 0.0f;
        CardTagRowLayout     layout;
        bool                 valid        = false;
    };
    thread_local std::array<CachedTagRow, 8> sTagCache {};
    thread_local size_t sNextSlot = 0;

    const juce::uint32 appGen  = PinkXP::getAppearanceGeneration();
    const juce::uint32 fontGen = PinkXP::getFontGeneration();
    const juce::uint32 langGen = y2k::i18n::getGeneration();
    const float        uiSc    = PinkXP::uiScale();
    for (const auto& c : sTagCache)
    {
        if (c.valid && c.scenario == scenario && c.isSteamBuild == isSteamBuild
            && c.tagsRow == tagsRow && c.appGen == appGen && c.fontGen == fontGen
            && c.langGen == langGen && c.uiSc == uiSc)
        {
            return c.layout;
        }
    }

    auto storeAndReturn = [&] (const CardTagRowLayout& out) -> CardTagRowLayout
    {
        auto& dst        = sTagCache[sNextSlot];
        sNextSlot        = (sNextSlot + 1) % sTagCache.size();
        dst.scenario     = scenario;
        dst.isSteamBuild = isSteamBuild;
        dst.tagsRow      = tagsRow;
        dst.appGen       = appGen;
        dst.fontGen      = fontGen;
        dst.langGen      = langGen;
        dst.uiSc         = uiSc;
        dst.layout       = out;
        dst.valid        = true;
        return out;
    };

    CardTagRowLayout best;
    const auto tagKeys = scenarioTagKeys (scenario, isSteamBuild);
    std::array<juce::String, 3> trLabels {};
    int nonEmptyCount = 0;
    for (size_t i = 0; i < 3; ++i)
    {
        trLabels[i] = y2k::tr (tagKeys[i]);
        if (trLabels[i].isNotEmpty())
            ++nonEmptyCount;
    }

    struct Tier { float fontPt; int padPx; int gapPx; };
    const Tier tiers[4] = {
        { 8.0f, PinkXP::ui (10), PinkXP::ui (5) },
        { 8.0f, PinkXP::ui (6),  PinkXP::ui (3) },
        { 7.4f, PinkXP::ui (4),  PinkXP::ui (2) },
        { 6.8f, PinkXP::ui (3),  PinkXP::ui (2) }
    };

    const int tagH = tagsRow.getHeight();
    for (const auto& t : tiers)
    {
        CardTagRowLayout cur;
        cur.font = PinkXP::getFont (t.fontPt, juce::Font::bold);
        int tx = tagsRow.getX();
        int shown = 0;
        for (size_t i = 0; i < 3; ++i)
        {
            if (trLabels[i].isEmpty())
                continue;
            const int tw = measureSingleLineWidth (trLabels[i], cur.font) + t.padPx;
            if (tx + tw > tagsRow.getRight())
                break;
            cur.rects[(size_t) shown]  = { tx, tagsRow.getY() + 1, tw, juce::jmax (10, tagH - 2) };
            cur.labels[(size_t) shown] = trLabels[i];
            ++shown;
            tx += tw + t.gapPx;
        }
        cur.visibleCount = shown;
        if (shown >= nonEmptyCount)
            return storeAndReturn (cur);
        if (shown > best.visibleCount)
            best = cur;
    }
    return storeAndReturn (best);
}
} // namespace

juce::Point<int> OnboardingChooserContent::computeRequiredSize() const
{
    const int pad       = PinkXP::ui (14);
    const int tbH       = PinkXP::ui (28);
    const int headerH   = PinkXP::ui (46);
    const int previewH  = PinkXP::ui (44);
    const int optRowH   = showAutostartOption_ ? PinkXP::ui (26) : 0;
    const int footerH   = PinkXP::ui (38);
    const int gridGap   = PinkXP::ui (10);

    const auto titleFont = PinkXP::getFont (10.0f, juce::Font::bold);
    const auto subFont   = PinkXP::getFont (8.5f,  juce::Font::plain);
    const auto tagFont   = PinkXP::getFont (8.0f,  juce::Font::bold);
    const int  goW       = juce::jmax (PinkXP::ui (42),
                                       measureSingleLineWidth (y2k::tr ("GO >"), tagFont) + PinkXP::ui (12));

    // 同时核验上排 3 卡的标题宽与「3 特性标签 + GO >」总宽，确保中英双语零碰撞、总宽仍 <= 960（100% DPI）
    int topCardW = PinkXP::ui (272);
    for (int i = 0; i < 3; ++i)
    {
        const auto s = kOrderedScenarios[(size_t) i];
        const int titleW = PinkXP::ui (36) + measureSingleLineWidth (y2k::tr (scenarioTitleKey (s)), titleFont) + PinkXP::ui (42);
        int tagsRowW = PinkXP::ui (20) + goW + PinkXP::ui (4);
        int tagIdx = 0;
        for (const char* tagKey : scenarioTagKeys (s, isSteamBuild_))
        {
            const auto lbl = y2k::tr (tagKey);
            if (lbl.isEmpty()) continue;
            tagsRowW += measureSingleLineWidth (lbl, tagFont) + PinkXP::ui (8) + (tagIdx > 0 ? PinkXP::ui (4) : 0);
            ++tagIdx;
        }
        topCardW = juce::jmax (topCardW, juce::jmax (titleW, tagsRowW));
    }
    topCardW = juce::jlimit (PinkXP::ui (264), PinkXP::ui (304), topCardW);

    const int gridWFor3 = topCardW * 3 + gridGap * 2;
    const int botCardW  = (gridWFor3 - gridGap) / 2;

    int maxCardH = PinkXP::ui (172);
    for (int i = 0; i < kScenarioCount; ++i)
    {
        const auto s     = kOrderedScenarios[(size_t) i];
        const int  cW    = (i < 3) ? topCardW : botCardW;
        const int  textW = cW - PinkXP::ui (20);
        const auto tl    = buildWrappedTextLayout (y2k::tr (scenarioSubtitleKey (s)), subFont, PinkXP::ink, textW);
        const int  descH = (int) std::ceil (tl.getHeight()) + PinkXP::ui (6);
        const int  cardH = PinkXP::ui (8) + PinkXP::ui (28) + PinkXP::ui (5)
                         + previewH + PinkXP::ui (5) + descH + PinkXP::ui (4)
                         + PinkXP::ui (22) + PinkXP::ui (8);
        maxCardH = juce::jmax (maxCardH, cardH);
    }

    int minFooterW = PinkXP::ui (560);
    if (isSteamBuild_)
    {
        const auto wsLabel   = y2k::tr ("Or browse Workshop presets ->");
        const auto skipLabel = y2k::tr ("Skip (Keep Default)");
        const auto btnFont   = PinkXP::SymbolGlyphs::buttonFont (wsLabel, 9.0f, juce::Font::bold);
        const auto skipFont  = PinkXP::SymbolGlyphs::buttonFont (skipLabel, 9.0f, juce::Font::bold);
        minFooterW = pad * 2
                   + measureSingleLineWidth (wsLabel, btnFont) + PinkXP::ui (26)
                   + PinkXP::ui (18)
                   + measureSingleLineWidth (skipLabel, skipFont) + PinkXP::ui (26);
    }

    const int totalW = juce::jmax (minFooterW, pad * 2 + gridWFor3);
    const int totalH = tbH + 1 + pad + headerH + maxCardH * 2 + gridGap
                     + (showAutostartOption_ ? (PinkXP::ui (8) + optRowH) : 0)
                     + PinkXP::ui (10) + footerH + PinkXP::ui (10);

    return { juce::jmax (PinkXP::ui (828), totalW),
             juce::jmax (PinkXP::ui (508), totalH) };
}

void OnboardingChooserContent::refreshLanguageAndTheme()
{
    langCombo_.syncFromCurrentLanguage();
    resized();
}

int OnboardingChooserContent::countVisibleTagsOnCardForTest (int index) const
{
    if (index < 0 || index >= kScenarioCount)
        return 0;
    const auto card  = getCardBounds (index);
    auto inner       = card.reduced (PinkXP::ui (10), PinkXP::ui (9));
    auto tagsRow     = inner.removeFromBottom (PinkXP::ui (22));
    const auto tagFont = PinkXP::getFont (8.0f, juce::Font::bold);
    const auto goText  = y2k::tr ("GO >");
    const int  goW     = juce::jmax (PinkXP::ui (42), measureSingleLineWidth (goText, tagFont) + PinkXP::ui (12));
    tagsRow.removeFromRight (goW + PinkXP::ui (4));
    return computeCardTagRowLayout (kOrderedScenarios[(size_t) index], isSteamBuild_, tagsRow).visibleCount;
}

juce::Rectangle<int> OnboardingChooserContent::getTitleBarBounds() const
{
    return getLocalBounds().withHeight (PinkXP::ui (28));
}

juce::Rectangle<int> OnboardingChooserContent::getCloseButtonBounds() const
{
    return PinkXP::computeTitleBarCloseButtonBounds (getTitleBarBounds());
}

juce::Rectangle<int> OnboardingChooserContent::getLangButtonBounds() const
{
    const auto cb   = getCloseButtonBounds();
    const auto tb   = getTitleBarBounds();
    const int  btnW = PinkXP::ui (108);
    const int  btnH = juce::jmax (cb.getHeight(), PinkXP::ui (20));
    return { cb.getX() - PinkXP::ui (6) - btnW, tb.getCentreY() - btnH / 2, btnW, btnH };
}

juce::Rectangle<int> OnboardingChooserContent::getHeaderBounds() const
{
    const int pad = PinkXP::ui (14);
    const int top = getTitleBarBounds().getBottom() + 1 + PinkXP::ui (9);
    return { pad, top, getWidth() - pad * 2, PinkXP::ui (46) };
}

juce::Rectangle<int> OnboardingChooserContent::getFooterBounds() const
{
    const int pad     = PinkXP::ui (14);
    const int footerH = PinkXP::ui (36);
    return { pad, getHeight() - PinkXP::ui (10) - footerH, getWidth() - pad * 2, footerH };
}

juce::Rectangle<int> OnboardingChooserContent::getAutostartRowBounds() const
{
    if (! showAutostartOption_)
        return {};
    const int pad  = PinkXP::ui (14);
    const int rowH = PinkXP::ui (24);
    const int y    = getFooterBounds().getY() - PinkXP::ui (10) - rowH;
    return { pad, y, getWidth() - pad * 2, rowH };
}

juce::Rectangle<int> OnboardingChooserContent::getAutostartHitBounds() const
{
    const auto row = getAutostartRowBounds();
    if (row.isEmpty())
        return {};
    const auto label = y2k::tr ("Start Y2K Meter at login (can disable anytime in System Tray)");
    const auto font  = PinkXP::getFont (8.5f, juce::Font::plain);
    const int boxSz  = PinkXP::ui (14);
    const int hitW   = juce::jmin (row.getWidth(), boxSz + PinkXP::ui (8) + measureSingleLineWidth (label, font) + PinkXP::ui (8));
    return { row.getX(), row.getY(), hitW, row.getHeight() };
}

juce::Rectangle<int> OnboardingChooserContent::getCardsGridBounds() const
{
    const int pad    = PinkXP::ui (14);
    const int top    = getHeaderBounds().getBottom() + PinkXP::ui (6);
    const int bottom = showAutostartOption_
                           ? (getAutostartRowBounds().getY() - PinkXP::ui (8))
                           : (getFooterBounds().getY() - PinkXP::ui (10));
    return { pad, top, getWidth() - pad * 2, juce::jmax (160, bottom - top) };
}

juce::Rectangle<int> OnboardingChooserContent::getCardBounds (int index) const
{
    if (index < 0 || index >= kScenarioCount)
        return {};
    const auto grid = getCardsGridBounds();
    const int  gap  = PinkXP::ui (10);
    const int  rowH = (grid.getHeight() - gap) / 2;

    if (index < 3)
    {
        // 上排 3 卡等宽铺满（[1] 听歌桌搭 / [2] 电子宠物 / [3] 专业混音）
        const int cw = (grid.getWidth() - gap * 2) / 3;
        const int x  = grid.getX() + index * (cw + gap);
        const int w  = (index == 2) ? (grid.getRight() - x) : cw;
        return { x, grid.getY(), w, rowH };
    }

    // 下排 2 卡等宽铺满（[4] 主播直播 OBS / [5] 制作工程录屏）
    const int col = index - 3;
    const int cw  = (grid.getWidth() - gap) / 2;
    const int x   = grid.getX() + col * (cw + gap);
    const int y   = grid.getY() + rowH + gap;
    const int w   = (col == 1) ? (grid.getRight() - x) : cw;
    return { x, y, w, grid.getBottom() - y };
}

juce::Rectangle<int> OnboardingChooserContent::getWorkshopButtonBounds() const
{
    if (! isSteamBuild_)
        return {};
    const auto footer = getFooterBounds();
    const auto skip   = getSkipButtonBounds();
    const auto label  = y2k::tr ("Or browse Workshop presets ->");
    const auto font   = PinkXP::SymbolGlyphs::buttonFont (label, 8.5f, juce::Font::bold);
    const int  maxW   = juce::jmax (PinkXP::ui (160), skip.getX() - footer.getX() - PinkXP::ui (12));
    const int  btnW   = juce::jmin (maxW, juce::jmax (PinkXP::ui (210), measureSingleLineWidth (label, font) + PinkXP::ui (24)));
    const int  btnH   = juce::jmin (footer.getHeight() - 4, PinkXP::ui (28));
    return { footer.getX(), footer.getCentreY() - btnH / 2, btnW, btnH };
}

juce::Rectangle<int> OnboardingChooserContent::getSkipButtonBounds() const
{
    const auto footer = getFooterBounds();
    const auto label  = y2k::tr ("Skip (Keep Default)");
    const auto font   = PinkXP::SymbolGlyphs::buttonFont (label, 9.0f, juce::Font::bold);
    const int  btnW   = juce::jmax (PinkXP::ui (142), measureSingleLineWidth (label, font) + PinkXP::ui (24));
    const int  btnH   = juce::jmin (footer.getHeight() - 4, PinkXP::ui (28));
    return { footer.getRight() - btnW, footer.getCentreY() - btnH / 2, btnW, btnH };
}

void OnboardingChooserContent::enableReturnToStyles (std::function<void()> callback)
{
    styleBack_.setComponentID ("scene-back-to-styles");
    styleBack_.onClick = std::move (callback);
    addAndMakeVisible (styleBack_);
    resized();
}

void OnboardingChooserContent::resized()
{
    langCombo_.setBounds (getLangButtonBounds());
    if (styleBack_.isVisible())
    {
        styleBack_.setButtonText (y2k::tr ("Back to styles"));
        auto row = getHeaderBounds().withHeight (PinkXP::ui (23));
        styleBack_.setBounds (row.removeFromRight (juce::jmin (row.getWidth() / 3, PinkXP::ui (186))));
    }
    repaint();
}

void OnboardingChooserContent::paint (juce::Graphics& g)
{
    const auto b = getLocalBounds();
    PinkXP::drawRaised (g, b, PinkXP::face);

    // 1) 顶部 PinkXP 标题栏
    const auto tb = getTitleBarBounds();
    {
        juce::Graphics::ScopedSaveState titleClip (g);
        auto run = tb;
        if (PinkXP::Millennium::enabled())
        {
            // Match the preceding WelcomePanel pages without cutting the band
            // at the left edge of the language selector.
            PinkXP::Millennium::drawBand (g, tb, false, 0);
            g.reduceClipRegion (tb.withRight (langCombo_.getX() - PinkXP::ui (4)));
            run.setRight (langCombo_.getX() + PinkXP::ui (18));
        }
        PinkXP::drawPinkTitleBar (g, run, y2k::tr ("Y2K METER // QUICK SETUP"), 10.5f);
    }
    g.setColour (PinkXP::titleBarDividerColour());
    g.fillRect (b.getX() + 2, tb.getBottom(), b.getWidth() - 4, 1);

    // 语言选择下拉框由子组件 langCombo_ 绘制（标题栏右侧，× 左边）
    // 关闭按钮 ×（统一走 PinkXP::drawTitleBarCloseButton）
    PinkXP::drawTitleBarCloseButton (g, getCloseButtonBounds(), closeHovered_, false);

    // 2) 头部引导标题 + 副标题
    {
        const auto hdr = getHeaderBounds();
        auto headlineRow = hdr.withHeight (PinkXP::ui (24));
        auto subRow      = hdr.withTrimmedTop (PinkXP::ui (24));

        g.setColour (PinkXP::ink);
        PinkXP::SymbolGlyphs::drawText (
            g, styleBack_.isVisible() ? "03 / 03    " + y2k::tr ("Choose your layout") : y2k::tr ("Pick your desk in 5 seconds"),
            styleBack_.isVisible() ? headlineRow.withRight (styleBack_.getX() - 6) : headlineRow,
            juce::Justification::centredLeft,
            PinkXP::getFont (12.0f, juce::Font::bold));

        g.setColour (PinkXP::ink.withAlpha (0.80f));
        PinkXP::SymbolGlyphs::drawText (
            g, y2k::tr ("Reopen Quick Setup from Settings or the system tray."),
            subRow, juce::Justification::centredLeft,
            PinkXP::getFont (8.5f, juce::Font::plain));
    }

    // 3) 上 3 下 2 均衡 5 场景选择卡片
    const auto titleFont = PinkXP::getFont (10.0f, juce::Font::bold);
    const auto subFont   = PinkXP::getFont (8.5f,  juce::Font::plain);
    const auto tagFont   = PinkXP::getFont (8.0f,  juce::Font::bold);
    const auto keyFont   = PinkXP::SymbolGlyphs::iconFont (8.5f, juce::Font::bold);

    for (int i = 0; i < kScenarioCount; ++i)
    {
        const auto scenario = kOrderedScenarios[(size_t) i];
        const auto card     = getCardBounds (i);
        if (! g.clipRegionIntersects (card.expanded (6)))
            continue;
        const bool hovered  = (hoveredCard_ == i);
        const bool focused  = (focusedCard_ == i && hoveredCard_ < 0);
        const bool pressed  = (pressedCard_ == i);
        const bool active   = hovered || focused;

        const auto cardBg = pressed ? PinkXP::pink200
                          : (hovered ? PinkXP::pink100 : PinkXP::content);
        if (PinkXP::Liquid::enabled())
            PinkXP::Liquid::drawPopupPanel (g, card, cardBg, active ? PinkXP::sel : PinkXP::accent2, active ? 2 : 0);
        else if (PinkXP::Millennium::enabled())
        {
            const auto surface = active ? cardBg.interpolatedWith (PinkXP::sel, .14f) : cardBg;
            PinkXP::Millennium::drawKey (g, card, surface, pressed ? PinkXP::Millennium::Relief::pressed
                                                                 : PinkXP::Millennium::Relief::raised);
        }
        else
        {
            PinkXP::drawDialogButton (g, card, cardBg, PinkXP::sel, active ? 2 : 0, pressed,
                                      active && ! pressed ? 3 : 0);
            if (active)
                PinkXP::drawPixelCorners (g, card.reduced (3), PinkXP::sel, 5, 2);
        }

        auto inner = card.reduced (PinkXP::ui (10), PinkXP::ui (9));

        // 顶部行：28×28 像素图标框 + 场景名 + 右上角 [1]..[4] 快捷键徽章
        auto topRow = inner.removeFromTop (PinkXP::ui (28));
        const int iconBoxSz = PinkXP::ui (28);
        auto iconBox = topRow.removeFromLeft (iconBoxSz);
        PinkXP::drawSunken (g, iconBox, active ? PinkXP::pink50 : PinkXP::face);
        drawScenarioPixelIcon (g, iconBox.reduced (2), scenario, active);

        topRow.removeFromLeft (PinkXP::ui (8));

        const int badgeW = PinkXP::ui (24);
        const int badgeH = PinkXP::ui (18);
        auto keyBadge = juce::Rectangle<int> (topRow.getRight() - badgeW,
                                              topRow.getCentreY() - badgeH / 2,
                                              badgeW, badgeH);
        topRow.removeFromRight (badgeW + PinkXP::ui (6));

        y2k::ui::devicePanel::panel (g, keyBadge, active ? PinkXP::sel : PinkXP::face, PinkXP::dark,
                                     1, PinkXP::Millennium::Relief::raised);
        g.setColour (active ? PinkXP::selInk : PinkXP::ink);
        PinkXP::SymbolGlyphs::drawText (g, "[" + juce::String (i + 1) + "]", keyBadge,
                                        juce::Justification::centred, keyFont);

        g.setColour (PinkXP::ink);
        PinkXP::SymbolGlyphs::drawText (g, y2k::tr (scenarioTitleKey (scenario)),
                                        topRow, juce::Justification::centredLeft, titleFont);

        inner.removeFromTop (PinkXP::ui (5));

        // 迷你像素工作区视觉预览条（硬 2px/1px 边框，零渐变零圆角）
        const int previewH = juce::jmin (PinkXP::ui (46), juce::jmax (24, inner.getHeight() - PinkXP::ui (54)));
        if (previewH >= 24)
        {
            auto previewBox = inner.removeFromTop (previewH);
            drawScenarioMiniPreview (g, previewBox, scenario, active);
            inner.removeFromTop (PinkXP::ui (5));
        }

        // 底部标签行先切出，中间剩余全给描述文本
        auto tagsRow = inner.removeFromBottom (PinkXP::ui (22));
        inner.removeFromBottom (PinkXP::ui (4));

        // 描述正文（多行折行）
        const auto tl = buildWrappedTextLayout (y2k::tr (scenarioSubtitleKey (scenario)),
                                                subFont, PinkXP::ink.withAlpha (0.88f),
                                                inner.getWidth());
        {
            juce::Graphics::ScopedSaveState save (g);
            g.reduceClipRegion (inner);
            tl.draw (g, inner.toFloat());
        }

        // 右下角 GO > 行动提示（悬停/焦点高亮）
        const auto goText = y2k::tr ("GO >");
        const int  goW    = juce::jmax (PinkXP::ui (42), measureSingleLineWidth (goText, tagFont) + PinkXP::ui (12));
        auto goBox = tagsRow.removeFromRight (goW);
        tagsRow.removeFromRight (PinkXP::ui (4));

        y2k::ui::devicePanel::panel (g, goBox, active ? PinkXP::sel : PinkXP::btnFace,
                                     active ? PinkXP::dark : PinkXP::shdw, 1,
                                     pressed ? PinkXP::Millennium::Relief::pressed : PinkXP::Millennium::Relief::raised);
        g.setColour (active ? PinkXP::selInk : PinkXP::ink);
        PinkXP::SymbolGlyphs::drawText (g, goText, goBox, juce::Justification::centred, tagFont);

        // 左侧 3 个硬边框特性标签（根据卡片实测余宽自适配间距，杜绝英/中文 150% DPI 裁切或挤碰 GO >）
        const auto tagLayout = computeCardTagRowLayout (scenario, isSteamBuild_, tagsRow);
        for (int ti = 0; ti < tagLayout.visibleCount; ++ti)
        {
            const auto& chip  = tagLayout.rects[(size_t) ti];
            const auto& label = tagLayout.labels[(size_t) ti];
            const auto chipBase = active ? PinkXP::face : PinkXP::pink50;
            y2k::ui::devicePanel::panel (g, chip, chipBase, PinkXP::shdw);
            g.setColour (PinkXP::Millennium::enabled() ? PinkXP::readableInkOn (chipBase) : PinkXP::ink);
            PinkXP::SymbolGlyphs::drawText (g, label, chip, juce::Justification::centred, tagLayout.font);
        }
    }

    // 3.5) 场景感知「开机自动启动」真实系统选项行（无虚假承诺）
    if (showAutostartOption_)
    {
        const auto optRow = getAutostartRowBounds();
        const auto hitBox = getAutostartHitBounds();
        const int boxSz   = PinkXP::ui (15);
        const juce::Rectangle<int> checkBox (optRow.getX(),
                                             optRow.getCentreY() - boxSz / 2,
                                             boxSz, boxSz);

        if (PinkXP::Millennium::enabled())
            y2k::ui::devicePanel::checkBox (g, checkBox, autostartChecked_, autostartHovered_);
        else if (autostartChecked_)
        {
            // 高对比实心主题色勾选盒 + 粗体 2px 高反差硬边缘像素对勾（100% & 150% DPI 均一眼可辨）
            g.setColour (autostartHovered_ ? PinkXP::pink400 : PinkXP::sel);
            g.fillRect (checkBox);
            g.setColour (PinkXP::dark);
            g.drawRect (checkBox, 2);

            g.setColour (PinkXP::selInk);
            const int unit = juce::jmax (1, boxSz / 8);
            const int cx   = checkBox.getX() + (boxSz - unit * 6) / 2;
            const int cy   = checkBox.getCentreY();
            g.fillRect (cx,            cy,            unit, unit * 2);
            g.fillRect (cx + unit,     cy + unit,     unit, unit * 2);
            g.fillRect (cx + unit * 2, cy + unit,     unit, unit * 2);
            g.fillRect (cx + unit * 3, cy,            unit, unit * 2);
            g.fillRect (cx + unit * 4, cy - unit,     unit, unit * 2);
            g.fillRect (cx + unit * 5, cy - unit * 2, unit, unit * 2);
        }
        else
        {
            PinkXP::drawSunken (g, checkBox, autostartHovered_ ? PinkXP::pink100 : PinkXP::content);
            g.setColour (PinkXP::dark);
            g.drawRect (checkBox, 1);
        }

        auto labelArea = optRow.withTrimmedLeft (boxSz + PinkXP::ui (7));
        const int  labelNeedW  = juce::jmax (0, hitBox.getWidth() - boxSz - PinkXP::ui (7));
        const auto keyHintText = y2k::tr ("Keys 1-5: Instant Start  |  Esc: Skip");
        const auto keyHintFont = PinkXP::getFont (8.0f, juce::Font::plain);
        const int  keyHintW    = measureSingleLineWidth (keyHintText, keyHintFont) + PinkXP::ui (10);
        if (isSteamBuild_ && labelArea.getWidth() >= labelNeedW + keyHintW + PinkXP::ui (12))
        {
            auto hintArea = labelArea.removeFromRight (keyHintW);
            g.setColour (PinkXP::ink.withAlpha (0.76f));
            PinkXP::SymbolGlyphs::drawText (g, keyHintText, hintArea,
                                            juce::Justification::centredRight, keyHintFont);
            labelArea.removeFromRight (PinkXP::ui (8));
        }

        g.setColour (autostartHovered_ ? PinkXP::sel : PinkXP::ink);
        PinkXP::SymbolGlyphs::drawText (
            g, y2k::tr ("Start Y2K Meter at login (can disable anytime in System Tray)"),
            labelArea, juce::Justification::centredLeft,
            PinkXP::getFont (8.5f, juce::Font::plain));
    }

    // 4) 底部操作区：Steam 专属创意工坊入口（仅 Steam 版） / 键盘提示（非 Steam 版） + Skip 按钮
    {
        const auto footer  = getFooterBounds();
        const auto skipBtn = getSkipButtonBounds();

        // 分割线
        g.setColour (PinkXP::shdw);
        g.fillRect (footer.getX(), footer.getY() - PinkXP::ui (5), footer.getWidth(), 1);
        g.setColour (PinkXP::hl);
        g.fillRect (footer.getX(), footer.getY() - PinkXP::ui (4), footer.getWidth(), 1);

        if (isSteamBuild_)
        {
            const auto wsBtn = getWorkshopButtonBounds();
            if (PinkXP::Millennium::enabled())
                drawMillenniumAction (g, wsBtn, workshopHovered_);
            else
            {
                PinkXP::drawDialogButton (g, wsBtn, workshopHovered_ ? PinkXP::pink200 : PinkXP::pink100,
                                          PinkXP::sel, workshopHovered_ ? 2 : 1, false, workshopHovered_ ? 2 : 0);
                g.setColour (PinkXP::ink);
            }
            const auto wsLabel = y2k::tr ("Or browse Workshop presets ->");
            PinkXP::SymbolGlyphs::drawText (g, wsLabel, wsBtn,
                                            juce::Justification::centred,
                                            PinkXP::SymbolGlyphs::buttonFont (wsLabel, 8.5f, juce::Font::bold));
        }
        else
        {
            auto hintArea = footer.withRight (skipBtn.getX() - PinkXP::ui (10));
            g.setColour (PinkXP::ink.withAlpha (0.76f));
            PinkXP::SymbolGlyphs::drawText (
                g, y2k::tr ("Keys 1-5: Instant Start  |  Esc: Skip"),
                hintArea, juce::Justification::centredLeft,
                PinkXP::getFont (8.0f, juce::Font::plain));
        }

        PinkXP::drawRaised (g, skipBtn, skipHovered_ ? PinkXP::pink200 : PinkXP::btnFace);
        g.setColour (PinkXP::ink);
        const auto skipLabel = y2k::tr ("Skip (Keep Default)");
        PinkXP::SymbolGlyphs::drawText (g, skipLabel, skipBtn,
                                        juce::Justification::centred,
                                        PinkXP::SymbolGlyphs::buttonFont (skipLabel, 9.0f, juce::Font::bold));
    }
}

void OnboardingChooserContent::mouseMove (const juce::MouseEvent& e)
{
    const auto p = e.getPosition();

    int newCard = -1;
    for (int i = 0; i < kScenarioCount; ++i)
    {
        if (getCardBounds (i).contains (p))
        {
            newCard = i;
            break;
        }
    }
    const bool newAuto  = showAutostartOption_ && getAutostartHitBounds().contains (p);
    const bool newWs    = isSteamBuild_ && getWorkshopButtonBounds().contains (p);
    const bool newSkip  = getSkipButtonBounds().contains (p);
    const bool newLang  = getLangButtonBounds().contains (p);
    const bool newClose = getCloseButtonBounds().contains (p);

    if (newCard != hoveredCard_ || newAuto != autostartHovered_ || newWs != workshopHovered_
        || newSkip != skipHovered_ || newLang != langHovered_ || newClose != closeHovered_)
    {
        hoveredCard_ = newCard;
        if (newCard >= 0)
        {
            focusedCard_ = newCard;
            if (newCard < 3)
                lastTopRowCol_ = newCard;
            syncContextAutostartForIndex (newCard);
        }
        autostartHovered_ = newAuto;
        workshopHovered_  = newWs;
        skipHovered_      = newSkip;
        langHovered_      = newLang;
        closeHovered_     = newClose;
        repaint();
    }
}

void OnboardingChooserContent::mouseExit (const juce::MouseEvent&)
{
    if (hoveredCard_ != -1 || autostartHovered_ || workshopHovered_
        || skipHovered_ || langHovered_ || closeHovered_)
    {
        hoveredCard_      = -1;
        autostartHovered_ = false;
        workshopHovered_  = false;
        skipHovered_      = false;
        langHovered_      = false;
        closeHovered_     = false;
        repaint();
    }
}

void OnboardingChooserContent::mouseDown (const juce::MouseEvent& e)
{
    if (! e.mods.isLeftButtonDown())
        return;

    const auto p = e.getPosition();

    if (getLangButtonBounds().contains (p))
        return;

    if (showAutostartOption_ && getAutostartHitBounds().contains (p))
    {
        autostartChecked_        = ! autostartChecked_;
        autostartUserOverridden_ = true;
        repaint();
        return;
    }

    if (isSteamBuild_ && getWorkshopButtonBounds().contains (p))
    {
        invokeWorkshop();
        return;
    }

    if (getCloseButtonBounds().contains (p) || getSkipButtonBounds().contains (p))
    {
        invokeSkip();
        return;
    }

    for (int i = 0; i < kScenarioCount; ++i)
    {
        if (getCardBounds (i).contains (p))
        {
            pressedCard_ = i;
            focusedCard_ = i;
            if (i < 3)
                lastTopRowCol_ = i;
            syncContextAutostartForIndex (i);
            repaint();
            return;
        }
    }

    if (getTitleBarBounds().contains (p))
    {
        draggingTitleBar_ = true;
        if (onTitleDragStart)
            onTitleDragStart (e);
    }
}

void OnboardingChooserContent::mouseDrag (const juce::MouseEvent& e)
{
    if (draggingTitleBar_ && onTitleDragMove)
        onTitleDragMove (e);
}

void OnboardingChooserContent::mouseUp (const juce::MouseEvent& e)
{
    draggingTitleBar_ = false;
    if (pressedCard_ >= 0)
    {
        const int idx = pressedCard_;
        pressedCard_ = -1;
        repaint();
        if (idx < kScenarioCount && getCardBounds (idx).contains (e.getPosition()))
            invokeChoose (kOrderedScenarios[(size_t) idx]);
    }
}

bool OnboardingChooserContent::keyPressed (const juce::KeyPress& key)
{
    const auto code = key.getKeyCode();
    const auto ch   = key.getTextCharacter();

    if (key == juce::KeyPress::escapeKey)
    {
        invokeSkip();
        return true;
    }
    if (ch == '1' || code == '1' || code == juce::KeyPress::numberPad1)
    {
        invokeChoose (Scenario::musicDesk);
        return true;
    }
    if (ch == '2' || code == '2' || code == juce::KeyPress::numberPad2)
    {
        invokeChoose (Scenario::pixelPet);
        return true;
    }
    if (ch == '3' || code == '3' || code == juce::KeyPress::numberPad3)
    {
        invokeChoose (Scenario::proAudio);
        return true;
    }
    if (ch == '4' || code == '4' || code == juce::KeyPress::numberPad4)
    {
        invokeChoose (Scenario::streamOverlay);
        return true;
    }
    if (ch == '5' || code == '5' || code == juce::KeyPress::numberPad5)
    {
        invokeChoose (Scenario::dawRecording);
        return true;
    }
    if (key == juce::KeyPress::leftKey)
    {
        if (focusedCard_ < 3)
        {
            focusedCard_   = (focusedCard_ + 2) % 3;
            lastTopRowCol_ = focusedCard_;
        }
        else
        {
            focusedCard_   = (focusedCard_ == 3) ? 4 : 3;
            lastTopRowCol_ = (focusedCard_ == 3) ? 0 : 2;
        }
        hoveredCard_ = -1;
        syncContextAutostartForIndex (focusedCard_);
        repaint();
        return true;
    }
    if (key == juce::KeyPress::rightKey)
    {
        if (focusedCard_ < 3)
        {
            focusedCard_   = (focusedCard_ + 1) % 3;
            lastTopRowCol_ = focusedCard_;
        }
        else
        {
            focusedCard_   = (focusedCard_ == 3) ? 4 : 3;
            lastTopRowCol_ = (focusedCard_ == 3) ? 0 : 2;
        }
        hoveredCard_ = -1;
        syncContextAutostartForIndex (focusedCard_);
        repaint();
        return true;
    }
    if (key == juce::KeyPress::upKey || key == juce::KeyPress::downKey)
    {
        if (focusedCard_ < 3)
        {
            lastTopRowCol_ = focusedCard_;
            focusedCard_   = (focusedCard_ <= 1) ? 3 : 4;
        }
        else if (focusedCard_ == 3)
        {
            focusedCard_ = (lastTopRowCol_ == 1) ? 1 : 0;
        }
        else
        {
            focusedCard_ = (lastTopRowCol_ == 1) ? 1 : 2;
        }
        hoveredCard_ = -1;
        syncContextAutostartForIndex (focusedCard_);
        repaint();
        return true;
    }
    if (key == juce::KeyPress::returnKey || key == juce::KeyPress::spaceKey)
    {
        const int idx = juce::jlimit (0, kScenarioCount - 1, focusedCard_);
        invokeChoose (kOrderedScenarios[(size_t) idx]);
        return true;
    }
    return false;
}

juce::String OnboardingChooserContent::getTooltip()
{
    if (langHovered_)
        return y2k::help::make ("Language", "Switch the interface language (English / Chinese).");
    if (autostartHovered_)
        return y2k::help::make ("Start with System", "Launch Y2K Meter automatically at login so your music desk is always ready.");
    if (workshopHovered_)
        return y2k::help::make ("Browse Workshop", "Explore community layouts and custom palettes in the Workshop.");
    if (skipHovered_)
        return y2k::help::make ("Skip Setup", "Close this chooser and start directly with the default workspace.");
    if (hoveredCard_ >= 0 && hoveredCard_ < kScenarioCount)
    {
        const auto sc = kOrderedScenarios[(size_t) hoveredCard_];
        return y2k::help::make (scenarioTitleKey (sc), scenarioSubtitleKey (sc));
    }
    return {};
}

void OnboardingChooserContent::invokeChoose (Scenario s)
{
    const bool finalAutostart = autostartUserOverridden_
                                    ? autostartChecked_
                                    : defaultAutostartForScenario (s);
    autostartChecked_ = finalAutostart;
    auto cbWithOpt = onScenarioChosenWithAutostart;
    auto cbLegacy  = onScenarioChosen;
    if (cbWithOpt)
        cbWithOpt (s, finalAutostart);
    else if (cbLegacy)
        cbLegacy (s);
}

void OnboardingChooserContent::invokeWorkshop()
{
    if (! isSteamBuild_)
        return;
    if (auto cb = onWorkshopChosen)
        cb();
}

void OnboardingChooserContent::invokeSkip()
{
    if (auto cb = onSkipChosen)
        cb();
}

// ==========================================================
// OnboardingChooserDialog —— 顶层居中窗口
// ==========================================================

OnboardingChooserDialog::OnboardingChooserDialog (juce::Rectangle<int> anchorScreenBounds,
                                                  bool isSteamBuild,
                                                  std::function<void (Scenario)> onScenarioChosen,
                                                  std::function<void ()> onSkipChosen,
                                                  std::function<void ()> onWorkshopChosen,
                                                  std::function<void (bool)> onAutostartApply,
                                                  bool showAutostartOption)
    : juce::DocumentWindow (y2k::tr ("Y2K METER // QUICK SETUP"),
                            PinkXP::face,
                            0,
                            false /*addToDesktop*/),
      anchorScreenBounds_ (anchorScreenBounds),
      onScenarioChosen_ (std::move (onScenarioChosen)),
      onSkipChosen_ (std::move (onSkipChosen)),
      onWorkshopChosen_ (std::move (onWorkshopChosen)),
      onAutostartApply_ (std::move (onAutostartApply))
{
    setUsingNativeTitleBar (false);
    setTitleBarHeight (0);
    setResizable (false, false);
    setDropShadowEnabled (false);
    setOpaque (true);
    setAlwaysOnTop (true);

    content_ = new OnboardingChooserContent (isSteamBuild, showAutostartOption);
    content_->onTitleDragStart = [this] (const juce::MouseEvent& e)
    {
        dragger_.startDraggingComponent (this, e.getEventRelativeTo (this));
    };
    content_->onTitleDragMove = [this] (const juce::MouseEvent& e)
    {
        dragger_.dragComponent (this, e.getEventRelativeTo (this), nullptr);
    };
    if (showAutostartOption && onAutostartApply_)
    {
        // Respect installer and previous user choices even when hovering another scenario.
        initialAutostart_ = y2k::standalone::isLaunchAtLoginEnabled();
        content_->setInitialAutostartState (initialAutostart_, true);
    }
    content_->onScenarioChosenWithAutostart = [this] (Scenario s, bool)
    {
        finish ([cb = std::move (onScenarioChosen_), s] { if (cb) cb (s); });
    };
    content_->onWorkshopChosen = [this] { finish (std::move (onWorkshopChosen_)); };
    content_->onSkipChosen = [this] { closeButtonPressed(); };
    content_->onLanguageCycled = [this]()
    {
        refreshLanguageAndTheme();
    };

    setContentOwned (content_, true);
    recenterInAnchorDisplay (anchorScreenBounds_);

    addToDesktop();
   #if JUCE_WINDOWS
    if (auto* peer = getPeer())
        if (peer->getAvailableRenderingEngines().size() > 1)
            peer->setCurrentRenderingEngine (0); // 0 = Software Renderer（规避 AMD D2D 死锁）
   #endif

    setVisible (true);
    recenterInAnchorDisplay (anchorScreenBounds_);
    toFront (true);
    if (content_ != nullptr)
    {
        tooltipWindow_ = std::make_unique<Y2KTooltipWindow> (content_);
        content_->grabKeyboardFocus();
    }
}

OnboardingChooserDialog::~OnboardingChooserDialog()
{
    tooltipWindow_.reset();
    setLookAndFeel (nullptr);
}

void OnboardingChooserDialog::recenterInAnchorDisplay (juce::Rectangle<int> anchorScreenBounds)
{
    if (content_ == nullptr)
        return;

    const auto req = content_->computeRequiredSize();
    const auto targetMon = y2k::ui::popup_guard::placeTopLevelWindowOnSingleMonitor (
        *this, req.x, req.y, anchorScreenBounds, nullptr, false, 14);
    if (isOnDesktop())
        y2k::ui::popup_guard::finalizeTopLevelPopupPlacement (*this, targetMon, false, 10);
}

void OnboardingChooserDialog::refreshLanguageAndTheme()
{
    setName (y2k::tr ("Y2K METER // QUICK SETUP"));
    setBackgroundColour (PinkXP::face);
    if (content_ != nullptr)
    {
        const auto curBounds = getBounds();
        const auto req       = content_->computeRequiredSize();
        const auto targetMon = y2k::ui::popup_guard::placeTopLevelWindowOnSingleMonitor (
            *this, req.x, req.y, curBounds, this, true /*centerAroundAnchor*/, 10);
        y2k::ui::popup_guard::finalizeTopLevelPopupPlacement (*this, targetMon, false, 8);
        content_->refreshLanguageAndTheme();
    }
    repaint();
}

void OnboardingChooserDialog::closeButtonPressed()
{
    finish (std::move (onSkipChosen_));
}

void OnboardingChooserDialog::finish (std::function<void()> destination)
{
    if (finished_)
        return;
    finished_ = true;
    const bool checked = content_->isAutostartChecked();
    const bool changed = content_->isAutostartOptionVisible() && checked != initialAutostart_;
    auto apply = std::move (onAutostartApply_);
    onScenarioChosen_ = nullptr;
    onWorkshopChosen_ = nullptr;
    onSkipChosen_ = nullptr;
    // Callbacks may destroy the dialog, so keep everything we need on the stack.
    if (changed && apply)
        apply (checked);
    if (destination)
        destination();
}

// ==========================================================
// OnboardingCoachOverlay —— 四赛道交互式聚光灯引导覆盖层
// ==========================================================

OnboardingCoachOverlay::OnboardingCoachOverlay()
{
    setOpaque (false);
    setWantsKeyboardFocus (true);
    // Toybox：新手引导期间整层静默
    getProperties().set ("toy.optOut", true);

    langCombo_.onLanguageSelected = [this] (const juce::String&)
    {
        refreshLanguageAndTheme();
    };
    addChildComponent (langCombo_);
}

OnboardingCoachOverlay::~OnboardingCoachOverlay()
{
    setLookAndFeel (nullptr);
}

void OnboardingCoachOverlay::showStep (const StepDescriptor& desc,
                                       const juce::Rectangle<int>& spotlightAreaInEditor)
{
    descriptor_         = desc;
    highlightArea_      = spotlightAreaInEditor;
    active_             = (desc.scenario != Scenario::none);
    confirmSkipVisible_ = false;
    hoveredControl_     = 0;

    setAlwaysOnTop (true);
    setInterceptsMouseClicks (true, true);
    setVisible (active_);
    layoutLangCombo();
    repaint();
}

void OnboardingCoachOverlay::updateSpotlight (const juce::Rectangle<int>& spotlightAreaInEditor)
{
    if (highlightArea_ != spotlightAreaInEditor)
    {
        highlightArea_ = spotlightAreaInEditor;
        layoutLangCombo();
        repaint();
    }
}

void OnboardingCoachOverlay::setPassThroughArea (const juce::Rectangle<int>& passThroughInEditor)
{
    passThroughArea_ = passThroughInEditor;
}

void OnboardingCoachOverlay::updateDescriptor (const StepDescriptor& desc)
{
    descriptor_ = desc;
    layoutLangCombo();
    repaint();
}

void OnboardingCoachOverlay::hide()
{
    active_             = false;
    highlightArea_      = {};
    passThroughArea_    = {};
    confirmSkipVisible_ = false;
    hoveredControl_     = 0;
    langCombo_.setVisible (false);
    setVisible (false);
    setAlwaysOnTop (false);
    setInterceptsMouseClicks (false, false);
}

void OnboardingCoachOverlay::resized()
{
    layoutLangCombo();
}

void OnboardingCoachOverlay::layoutLangCombo()
{
    if (! active_ || confirmSkipVisible_)
    {
        langCombo_.setVisible (false);
        return;
    }
    const auto lb = getLangButtonBounds();
    langCombo_.setBounds (lb);
    langCombo_.setVisible (! lb.isEmpty());
}

bool OnboardingCoachOverlay::hitTest (int x, int y)
{
    if (! active_)
        return false;
    if (confirmSkipVisible_)
        return true;

    const juce::Point<int> pt (x, y);
    // 引导气泡本体始终优先接收交互（按钮、切语言、跳过）
    if (getBubbleBounds().contains (pt))
        return true;

    // 放行当前打开的齿轮设置抽屉 / 调色台 / 电子宠物互动区 / 高亮工具栏控件，让用户可实时体验
    if (! passThroughArea_.isEmpty() && passThroughArea_.contains (pt))
        return false;

    return true;
}

void OnboardingCoachOverlay::refreshLanguageAndTheme()
{
    langCombo_.syncFromCurrentLanguage();
    layoutLangCombo();
    if (active_)
        repaint();
}

juce::Point<int> OnboardingCoachOverlay::computeBubbleSize (int maxW, int maxH) const
{
    struct CachedBubbleSize
    {
        int              maxW        = 0;
        int              maxH        = 0;
        int              stepIndex   = -1;
        int              totalSteps  = -1;
        ActionKind       action      = ActionKind::none;
        juce::String     titleKey;
        juce::String     bodyKey;
        juce::String     actionKey;
        juce::uint32     appGen      = 0;
        juce::uint32     fontGen     = 0;
        juce::uint32     langGen     = 0;
        float            uiSc        = 0.0f;
        juce::Point<int> size;
        bool             valid       = false;
    };
    thread_local CachedBubbleSize sBubbleCache;

    const juce::uint32 appGen    = PinkXP::getAppearanceGeneration();
    const juce::uint32 fontGen   = PinkXP::getFontGeneration();
    const juce::uint32 langGen   = y2k::i18n::getGeneration();
    const float        uiSc      = PinkXP::uiScale();
    const juce::String titleKey  (descriptor_.titleKey != nullptr ? descriptor_.titleKey : "");
    const juce::String bodyKey   (descriptor_.bodyKey  != nullptr ? descriptor_.bodyKey  : "");
    const juce::String actionKey (descriptor_.actionButtonKey != nullptr ? descriptor_.actionButtonKey : "");

    if (sBubbleCache.valid && sBubbleCache.maxW == maxW && sBubbleCache.maxH == maxH
        && sBubbleCache.stepIndex == descriptor_.stepIndex && sBubbleCache.totalSteps == descriptor_.totalSteps
        && sBubbleCache.action == descriptor_.action && sBubbleCache.appGen == appGen && sBubbleCache.fontGen == fontGen
        && sBubbleCache.langGen == langGen && sBubbleCache.uiSc == uiSc
        && sBubbleCache.titleKey == titleKey && sBubbleCache.bodyKey == bodyKey
        && sBubbleCache.actionKey == actionKey)
    {
        return sBubbleCache.size;
    }

    const bool isLast    = (descriptor_.stepIndex + 1 >= descriptor_.totalSteps);
    const auto modesTxt  = y2k::tr ("< Modes");
    const auto nextTxt   = y2k::tr (isLast ? "Done!" : "Next >");
    const auto actionTxt = (descriptor_.action != ActionKind::none && descriptor_.actionButtonKey[0] != '\0')
                               ? y2k::tr (descriptor_.actionButtonKey)
                               : juce::String();

    const auto modesFont  = PinkXP::SymbolGlyphs::buttonFont (modesTxt, 8.5f, juce::Font::bold);
    const auto nextFont   = PinkXP::SymbolGlyphs::buttonFont (nextTxt,  8.5f, juce::Font::bold);
    const auto actionFont = actionTxt.isNotEmpty()
                                ? PinkXP::SymbolGlyphs::buttonFont (actionTxt, 8.5f, juce::Font::bold)
                                : nextFont;
    const int  modesW     = juce::jmax (PinkXP::ui (68), measureSingleLineWidth (modesTxt,  modesFont)  + PinkXP::ui (14));
    const int  nextW      = juce::jmax (PinkXP::ui (62), measureSingleLineWidth (nextTxt,   nextFont)   + PinkXP::ui (16));
    const int  actionW    = actionTxt.isNotEmpty()
                                ? juce::jmax (PinkXP::ui (92), measureSingleLineWidth (actionTxt, actionFont) + PinkXP::ui (18))
                                : 0;

    const int buttonsMinW = PinkXP::ui (16) + modesW + PinkXP::ui (10)
                          + (actionW > 0 ? actionW + PinkXP::ui (6) : 0) + nextW + PinkXP::ui (16);

    const auto titleTxt  = y2k::tr (descriptor_.titleKey);
    const auto titleFont = PinkXP::getFont (9.5f, juce::Font::bold);
    const int  titleMinW = PinkXP::ui (20) + measureSingleLineWidth (titleTxt, titleFont)
                         + PinkXP::ui (52) /*progress pips (up to 4)*/ + PinkXP::ui (102) /*lang dropdown*/ + PinkXP::ui (24) /*x*/ + PinkXP::ui (18);

    const int desiredW = juce::jmax (PinkXP::ui (340), juce::jmax (buttonsMinW, titleMinW));
    const int w        = juce::jlimit (juce::jmin (260, maxW), juce::jmax (260, juce::jmin (PinkXP::ui (520), maxW)), desiredW);

    const int bodyTextW = juce::jmax (140, w - PinkXP::ui (28));
    const auto bodyFont = PinkXP::getFont (8.5f, juce::Font::plain);
    const auto tl       = buildWrappedTextLayout (y2k::tr (descriptor_.bodyKey), bodyFont, PinkXP::ink, bodyTextW);

    const int titleH  = PinkXP::ui (22);
    const int bodyH   = juce::jmax (PinkXP::ui (36), (int) std::ceil (tl.getHeight()) + PinkXP::ui (12));
    const int footerH = PinkXP::ui (26);
    const int rawH    = PinkXP::ui (12) + titleH + PinkXP::ui (6) + bodyH + PinkXP::ui (8) + footerH + PinkXP::ui (10);

    const int h = juce::jlimit (juce::jmin (104, maxH), juce::jmax (104, maxH), rawH);
    const juce::Point<int> out { w, h };
    sBubbleCache.maxW       = maxW;
    sBubbleCache.maxH       = maxH;
    sBubbleCache.stepIndex  = descriptor_.stepIndex;
    sBubbleCache.totalSteps = descriptor_.totalSteps;
    sBubbleCache.action     = descriptor_.action;
    sBubbleCache.titleKey   = titleKey;
    sBubbleCache.bodyKey    = bodyKey;
    sBubbleCache.actionKey  = actionKey;
    sBubbleCache.appGen     = appGen;
    sBubbleCache.fontGen    = fontGen;
    sBubbleCache.langGen    = langGen;
    sBubbleCache.uiSc       = uiSc;
    sBubbleCache.size       = out;
    sBubbleCache.valid      = true;
    return out;
}

juce::Rectangle<int> OnboardingCoachOverlay::getBubbleBounds() const
{
    const auto ed = getLocalBounds();
    if (ed.isEmpty())
        return {};
    const auto sz = computeBubbleSize (juce::jmax (220, ed.getWidth() - 16),
                                       juce::jmax (100, ed.getHeight() - 16));
    return computeCoachBubbleBounds (ed, highlightArea_, sz.x, sz.y, descriptor_.preferSideOfSpotlight);
}

juce::Rectangle<int> OnboardingCoachOverlay::getCloseButtonBounds() const
{
    const auto bubble = getBubbleBounds();
    const int  btnSz  = PinkXP::ui (18);
    const int  pad    = PinkXP::ui (5);
    return { bubble.getRight() - pad - btnSz, bubble.getY() + PinkXP::ui (5), btnSz, btnSz };
}

juce::Rectangle<int> OnboardingCoachOverlay::getLangButtonBounds() const
{
    const auto cb   = getCloseButtonBounds();
    const int  btnW = PinkXP::ui (96);
    return { cb.getX() - PinkXP::ui (4) - btnW, cb.getY(), btnW, cb.getHeight() };
}

juce::Rectangle<int> OnboardingCoachOverlay::getModesButtonBounds() const
{
    const auto bubble = getBubbleBounds();
    const auto txt    = y2k::tr ("< Modes");
    const auto font   = PinkXP::SymbolGlyphs::buttonFont (txt, 8.5f, juce::Font::bold);
    const int  btnW   = juce::jmax (PinkXP::ui (64), measureSingleLineWidth (txt, font) + PinkXP::ui (14));
    const int  btnH   = PinkXP::ui (22);
    return { bubble.getX() + PinkXP::ui (8), bubble.getBottom() - PinkXP::ui (8) - btnH, btnW, btnH };
}

juce::Rectangle<int> OnboardingCoachOverlay::getNextButtonBounds() const
{
    const auto bubble = getBubbleBounds();
    const bool isLast = (descriptor_.stepIndex + 1 >= descriptor_.totalSteps);
    const auto txt    = y2k::tr (isLast ? "Done!" : "Next >");
    const auto font   = PinkXP::SymbolGlyphs::buttonFont (txt, 8.5f, juce::Font::bold);
    const int  btnW   = juce::jmax (PinkXP::ui (62), measureSingleLineWidth (txt, font) + PinkXP::ui (16));
    const int  btnH   = PinkXP::ui (22);
    return { bubble.getRight() - PinkXP::ui (8) - btnW, bubble.getBottom() - PinkXP::ui (8) - btnH, btnW, btnH };
}

juce::Rectangle<int> OnboardingCoachOverlay::getActionButtonBounds() const
{
    if (descriptor_.action == ActionKind::none || descriptor_.actionButtonKey[0] == '\0')
        return {};
    const auto nextBtn  = getNextButtonBounds();
    const auto modesBtn = getModesButtonBounds();
    const auto txt      = y2k::tr (descriptor_.actionButtonKey);
    const auto font     = PinkXP::SymbolGlyphs::buttonFont (txt, 8.5f, juce::Font::bold);
    const int  availW   = nextBtn.getX() - modesBtn.getRight() - PinkXP::ui (12);
    if (availW < PinkXP::ui (56))
        return {};
    const int btnW = juce::jmin (availW, juce::jmax (PinkXP::ui (84), measureSingleLineWidth (txt, font) + PinkXP::ui (16)));
    return { nextBtn.getX() - PinkXP::ui (6) - btnW, nextBtn.getY(), btnW, nextBtn.getHeight() };
}

juce::Rectangle<int> OnboardingCoachOverlay::getConfirmDialogBounds() const
{
    const int dlgW = juce::jmin (PinkXP::ui (300), juce::jmax (220, getWidth() - 16));
    const int dlgH = juce::jmin (PinkXP::ui (116), juce::jmax (96,  getHeight() - 16));
    return { getWidth() / 2 - dlgW / 2, getHeight() / 2 - dlgH / 2, dlgW, dlgH };
}

juce::Rectangle<int> OnboardingCoachOverlay::getConfirmBtnBounds (int idx) const
{
    const auto dlg = getConfirmDialogBounds();
    auto inner = dlg.reduced (PinkXP::ui (8));
    const int btnH = PinkXP::ui (22);
    const int btnW = juce::jmin (PinkXP::ui (86), (inner.getWidth() - PinkXP::ui (12)) / 2);
    const int gap  = PinkXP::ui (10);
    const int y    = inner.getBottom() - btnH;
    if (idx == 0)
        return { inner.getCentreX() - btnW - gap / 2, y, btnW, btnH };
    return { inner.getCentreX() + gap / 2, y, btnW, btnH };
}

int OnboardingCoachOverlay::hitTestControl (juce::Point<int> pos) const
{
    if (confirmSkipVisible_)
    {
        if (getConfirmBtnBounds (0).contains (pos)) return 6;
        if (getConfirmBtnBounds (1).contains (pos)) return 7;
        return 0;
    }
    if (getCloseButtonBounds().contains (pos))  return 1;
    if (getLangButtonBounds().contains (pos))   return 2;
    if (getModesButtonBounds().contains (pos))  return 3;
    if (getActionButtonBounds().contains (pos)) return 4;
    if (getNextButtonBounds().contains (pos))   return 5;
    return 0;
}

void OnboardingCoachOverlay::paint (juce::Graphics& g)
{
    if (! active_)
        return;

    drawSpotlight (g);
    drawSpeechBubble (g);

    if (confirmSkipVisible_)
        drawConfirmSkipDialog (g);
}

void OnboardingCoachOverlay::drawSpotlight (juce::Graphics& g) const
{
    const auto full = getLocalBounds();
    {
        juce::Graphics::ScopedSaveState save (g);
        if (! highlightArea_.isEmpty())
            g.excludeClipRegion (highlightArea_);
        g.setColour (juce::Colours::black.withAlpha (0.58f));
        g.fillRect (full);
    }

    if (! highlightArea_.isEmpty())
    {
        const auto hl = highlightArea_.getIntersection (full);
        if (! hl.isEmpty())
        {
            g.setColour (PinkXP::sel);
            const float dash[] = { 5.0f, 3.0f };
            const float x0 = (float) hl.getX() + 0.5f;
            const float y0 = (float) hl.getY() + 0.5f;
            const float x1 = (float) hl.getRight() - 0.5f;
            const float y1 = (float) hl.getBottom() - 0.5f;
            g.drawDashedLine ({ x0, y0, x1, y0 }, dash, 2, 2.0f);
            g.drawDashedLine ({ x1, y0, x1, y1 }, dash, 2, 2.0f);
            g.drawDashedLine ({ x1, y1, x0, y1 }, dash, 2, 2.0f);
            g.drawDashedLine ({ x0, y1, x0, y0 }, dash, 2, 2.0f);

            if (PinkXP::Millennium::enabled() && hl.getWidth() >= 24 && hl.getHeight() >= 24)
                PinkXP::Millennium::drawFrame (g, hl.reduced (1), PinkXP::face, PinkXP::Millennium::Relief::raised);
            else if (hl.getWidth() >= 24 && hl.getHeight() >= 24)
                PinkXP::drawPixelCorners (g, hl.reduced (1), PinkXP::pink300, 6, 2);
        }
    }
}

void OnboardingCoachOverlay::drawSpeechBubble (juce::Graphics& g) const
{
    const auto bubble = getBubbleBounds();
    if (bubble.isEmpty())
        return;

    PinkXP::drawFloatingCard (g, bubble, PinkXP::btnFace, 4);

    auto inner = bubble.reduced (PinkXP::ui (5));
    if (inner.getHeight() < 48)
        return;

    // 1) 标题行（含进度小方块 + 语言按钮 + ×）
    const auto cb = getCloseButtonBounds();
    const auto lb = getLangButtonBounds();
    auto titleRow = juce::Rectangle<int> (inner.getX(), inner.getY(),
                                          inner.getWidth(), juce::jmax (PinkXP::ui (20), cb.getHeight() + 2));
    const auto device = PinkXP::Millennium::enabled();
    if (device)
        PinkXP::Millennium::drawBand (g, titleRow, false, titleRow.getWidth());
    else
    {
        g.setColour (PinkXP::sel);
        g.fillRect (titleRow);
    }
    g.setColour (PinkXP::dark);
    g.fillRect (titleRow.getX(), titleRow.getBottom(), titleRow.getWidth(), 1);

    // 进度格（3 枚 6×6 硬方格，紧挨语言按钮左侧）
    const int pipSz  = PinkXP::ui (6);
    const int pipGap = PinkXP::ui (3);
    const int pipCnt = juce::jmax (1, descriptor_.totalSteps);
    const int pipsW  = pipCnt * pipSz + (pipCnt - 1) * pipGap;
    const int pipsX  = lb.getX() - PinkXP::ui (8) - pipsW;
    const int pipsY  = titleRow.getCentreY() - pipSz / 2;

    for (int i = 0; i < pipCnt; ++i)
    {
        const juce::Rectangle<int> pip (pipsX + i * (pipSz + pipGap), pipsY, pipSz, pipSz);
        if (device)
        {
            PinkXP::Millennium::drawCell (g, pip, PinkXP::Millennium::titleInk(), i <= descriptor_.stepIndex);
            continue;
        }
        g.setColour (i <= descriptor_.stepIndex ? PinkXP::selInk : PinkXP::sel.darker (0.35f));
        g.fillRect (pip);
        g.setColour (PinkXP::dark);
        g.drawRect (pip, 1);
    }

    auto titleTextArea = titleRow.withRight (pipsX - PinkXP::ui (6)).reduced (PinkXP::ui (4), 0);
    g.setColour (device ? PinkXP::Millennium::titleInk() : PinkXP::selInk);
    PinkXP::SymbolGlyphs::drawText (g, y2k::tr (descriptor_.titleKey), titleTextArea,
                                    juce::Justification::centredLeft,
                                    PinkXP::getFont (9.5f, juce::Font::bold));

    // 语言选择下拉框由子组件 langCombo_ 绘制
    // Paper's idle glyph has no fill. This title is painted with the selection
    // colour instead of the paper surface, so use its contrasting ink.
    if (PinkXP::Paper::enabled() && hoveredControl_ != 1)
        PinkXP::Liquid::drawGlyph (g, { cb, PinkXP::Liquid::Glyph::close, false, false },
                                  PinkXP::readableInkOn (PinkXP::sel));
    else
        PinkXP::drawTitleBarCloseButton (g, cb, hoveredControl_ == 1, false);

    // 2) 中间正文凹槽卡
    const auto modesBtn  = getModesButtonBounds();
    const auto nextBtn   = getNextButtonBounds();
    const auto actionBtn = getActionButtonBounds();

    const int bodyTop    = titleRow.getBottom() + PinkXP::ui (5);
    const int bodyBottom = modesBtn.getY() - PinkXP::ui (6);
    if (bodyBottom > bodyTop + 12)
    {
        const juce::Rectangle<int> bodyCard (inner.getX() + 2, bodyTop,
                                             inner.getWidth() - 4, bodyBottom - bodyTop);
        PinkXP::drawSunken (g, bodyCard, PinkXP::content);
        const auto textArea = bodyCard.reduced (PinkXP::ui (7), PinkXP::ui (4));
        const auto tl = buildWrappedTextLayout (y2k::tr (descriptor_.bodyKey),
                                                PinkXP::getFont (8.5f, juce::Font::plain),
                                                PinkXP::ink,
                                                textArea.getWidth());
        juce::Graphics::ScopedSaveState save (g);
        g.reduceClipRegion (textArea);
        tl.draw (g, textArea.toFloat());
    }

    // 3) 底部按钮行
    auto drawBtn = [&] (juce::Rectangle<int> r, const juce::String& label, bool hovered, bool primary)
    {
        if (r.isEmpty())
            return;
        if (primary && PinkXP::Millennium::enabled())
            drawMillenniumAction (g, r, hovered);
        else
        {
            const auto bg = primary
                                ? (hovered ? PinkXP::pink300 : PinkXP::pink200)
                                : (hovered ? PinkXP::pink100 : PinkXP::btnFace);
            PinkXP::drawDialogButton (g, r, bg, PinkXP::sel, primary ? 2 : 0, false);
            g.setColour (PinkXP::ink);
        }
        PinkXP::SymbolGlyphs::drawText (g, label, r, juce::Justification::centred,
                                        PinkXP::SymbolGlyphs::buttonFont (label, 8.5f, juce::Font::bold));
    };

    const bool isLast = (descriptor_.stepIndex + 1 >= descriptor_.totalSteps);
    drawBtn (modesBtn, y2k::tr ("< Modes"), hoveredControl_ == 3, false);
    if (! actionBtn.isEmpty())
        drawBtn (actionBtn, y2k::tr (descriptor_.actionButtonKey), hoveredControl_ == 4, true);
    drawBtn (nextBtn, y2k::tr (isLast ? "Done!" : "Next >"), hoveredControl_ == 5, actionBtn.isEmpty());
}

void OnboardingCoachOverlay::drawConfirmSkipDialog (juce::Graphics& g) const
{
    const auto dlg = getConfirmDialogBounds();

    g.setColour (juce::Colours::black.withAlpha (0.40f));
    g.fillRect (getLocalBounds());

    PinkXP::drawFloatingCard (g, dlg, PinkXP::btnFace, 4);

    auto inner    = dlg.reduced (PinkXP::ui (6));
    auto titleRow = inner.removeFromTop (PinkXP::ui (20));
    if (PinkXP::Millennium::enabled())
        PinkXP::drawPinkTitleBar (g, titleRow, y2k::tr ("SKIP GUIDE?"), 9.5f);
    else
    {
        g.setColour (PinkXP::sel);
        g.fillRect (titleRow);
        g.setColour (PinkXP::dark);
        g.fillRect (titleRow.getX(), titleRow.getBottom(), titleRow.getWidth(), 1);
        g.setColour (PinkXP::selInk);
        PinkXP::SymbolGlyphs::drawText (g, y2k::tr ("SKIP GUIDE?"), titleRow.reduced (PinkXP::ui (4), 0),
                                        juce::Justification::centredLeft,
                                        PinkXP::getFont (9.5f, juce::Font::bold));
    }

    auto cancelBtn = getConfirmBtnBounds (0);
    auto skipBtn   = getConfirmBtnBounds (1);
    auto textArea  = juce::Rectangle<int> (inner.getX() + 2, titleRow.getBottom() + 4,
                                           inner.getWidth() - 4,
                                           juce::jmax (24, cancelBtn.getY() - titleRow.getBottom() - 8));

    const auto tl = buildWrappedTextLayout (
        y2k::tr ("Reopen Quick Setup from Settings or the system tray."),
        PinkXP::getFont (8.5f, juce::Font::plain),
        PinkXP::ink, textArea.getWidth(), juce::Justification::centred);
    {
        juce::Graphics::ScopedSaveState save (g);
        g.reduceClipRegion (textArea);
        tl.draw (g, textArea.toFloat());
    }

    PinkXP::drawRaised (g, cancelBtn, hoveredControl_ == 6 ? PinkXP::pink100 : PinkXP::btnFace);
    g.setColour (PinkXP::ink);
    PinkXP::SymbolGlyphs::drawText (g, y2k::tr ("Cancel"), cancelBtn, juce::Justification::centred,
                                    PinkXP::SymbolGlyphs::buttonFont (y2k::tr ("Cancel"), 8.5f, juce::Font::bold));

    PinkXP::drawRaised (g, skipBtn, hoveredControl_ == 7 ? PinkXP::pink300 : PinkXP::pink200);
    g.setColour (PinkXP::ink);
    PinkXP::SymbolGlyphs::drawText (g, y2k::tr ("Skip"), skipBtn, juce::Justification::centred,
                                    PinkXP::SymbolGlyphs::buttonFont (y2k::tr ("Skip"), 8.5f, juce::Font::bold));
}

void OnboardingCoachOverlay::mouseDown (const juce::MouseEvent& e)
{
    if (! active_)
        return;
    const auto pos = e.getPosition();

    if (confirmSkipVisible_)
    {
        if (e.mods.isLeftButtonDown())
        {
            const auto dlg = getConfirmDialogBounds();
            if (! dlg.contains (pos))
            {
                confirmSkipVisible_ = false;
                hoveredControl_ = 0;
                repaint();
                return;
            }
            if (getConfirmBtnBounds (1).contains (pos))
            {
                confirmSkipVisible_ = false;
                auto cb = onSkipRequested;
                hide();
                if (cb)
                    cb();
                return;
            }
            confirmSkipVisible_ = false;
            hoveredControl_ = 0;
            layoutLangCombo();
            repaint();
        }
        return;
    }

    if (e.mods.isLeftButtonDown())
    {
        const int hit = hitTestControl (pos);
        if (hit == 1) // Close → Confirm Skip
        {
            confirmSkipVisible_ = true;
            hoveredControl_ = 0;
            layoutLangCombo();
            repaint();
            return;
        }
        if (hit == 2) // Language dropdown handles its own clicks directly
            return;
        if (hit == 3) // < Modes
        {
            if (auto cb = onChangeModeRequested)
                cb();
            return;
        }
        if (hit == 4) // Track Action button
        {
            const auto act = descriptor_.action;
            if (auto cb = onActionRequested)
                cb (act);
            return;
        }
        if (hit == 5) // Next > / Done!
        {
            if (auto cb = onNextRequested)
                cb();
            return;
        }
    }

    // VirtuPet 第 1 步支持直接在聚光灯画布内右键唤出添加菜单
    if (descriptor_.allowCanvasRightClickForPet && e.mods.isRightButtonDown())
    {
        if (highlightArea_.contains (pos))
        {
            if (auto cb = onRightClickHighlight)
                cb (pos);
        }
    }
}

void OnboardingCoachOverlay::mouseMove (const juce::MouseEvent& e)
{
    if (! active_)
        return;
    const int hit = hitTestControl (e.getPosition());
    if (hit != hoveredControl_)
    {
        hoveredControl_ = hit;
        repaint();
    }
}

void OnboardingCoachOverlay::mouseExit (const juce::MouseEvent&)
{
    if (hoveredControl_ != 0)
    {
        hoveredControl_ = 0;
        repaint();
    }
}

bool OnboardingCoachOverlay::keyPressed (const juce::KeyPress& key)
{
    if (! active_)
        return false;

    if (confirmSkipVisible_)
    {
        if (key == juce::KeyPress::escapeKey)
        {
            confirmSkipVisible_ = false;
            layoutLangCombo();
            repaint();
            return true;
        }
        if (key == juce::KeyPress::returnKey)
        {
            confirmSkipVisible_ = false;
            auto cb = onSkipRequested;
            hide();
            if (cb)
                cb();
            return true;
        }
        return true;
    }

    if (key == juce::KeyPress::escapeKey)
    {
        confirmSkipVisible_ = true;
        hoveredControl_ = 0;
        layoutLangCombo();
        repaint();
        return true;
    }
    if (key == juce::KeyPress::returnKey || key == juce::KeyPress::spaceKey)
    {
        if (auto cb = onNextRequested)
            cb();
        return true;
    }
    return false;
}

} // namespace y2k::onboarding
