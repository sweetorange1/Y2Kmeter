#include "source/ui/CanvasGrid.h"
#include "source/ui/ModuleGeometry.h"
#include "source/ui/palette/PaletteSelection.h"
#include "source/ui/LiquidGlass.h"
#include "source/ui/PopupChrome.h"
#include "source/ui/ModuleWorkspace.h"
#include "source/ui/CanvasAddPlacement.h"
#include "source/ui/CanvasFillPlan.h"
#include "source/ui/AcidMetal.h"
#include "source/ui/PixelDesktop.h"
#include "source/ui/Paper.h"
#include "source/ui/SignalChrome.h"
#include "source/ui/ResponsiveLayoutSolver.h"
#include "source/ui/ModuleStickyBackup.h"
#include "source/ui/ModuleZOrder.h"
#include "source/ui/PerlerBeadRaster.h"
#include "source/ui/WinWicImageLoader.h"
#include "source/ui/PinkXPStyle.h"
#include "source/ui/SingleMonitorPopupGuard.h"
#include "source/ui/BackdropMenuWidgets.h"
#include "source/ui/SkinVariantMenu.h"
#include "source/ui/palette/SkinPalettes.h"
#include "source/ui/SkinCraft.h"
#include "source/ui/MillenniumGlyphs.h"
#include "source/ui/modules/MillenniumModuleIcons.h"
#include "source/ui/toys/ToyKit.h"
#include "source/ui/modules/VirtuPetModule.h"
#include "source/ui/modules/MilkdropModule.h"
#include "source/ui/modules/TrackCardModule.h"
#include "source/ui/modules/UtilityModule.h"
#include "source/perf/FramePerfLog.h"
#include "source/ui/palette/PaletteGenerator.h"
#include "source/ui/palette/PalettePanel.h"
#include "source/ui/palette/ThemeLibrary.h"
#include "source/Y2KLogging.h"
#include "source/diag/Y2KDiagLog.h"
#include "source/ui/HoverHelp.h"
#include "source/i18n/Localisation.h"
#include "source/audio/SupportedAudioFormats.h"
#include "source/ui/RememberedFolder.h"
#include "source/standalone/AppAudioTargets.h"
#include <cmath>
#include <functional>
#include <map>
#include <unordered_map>

// ==========================================================
// FPS 按钮专用的 mini LookAndFeel
//   只覆盖 getTextButtonFont，把"30FPS/60FPS/120FPS/∞FPS"的字号下调几 pt，
//   让按钮里多个字母/符号不挤在一起。其它绘制（背景/文字颜色/
//   hover/pressed 等）完全沿用 PinkXP 风格。
// ==========================================================
namespace
{
    // 悬停提示开关：右键菜单开关的菜单项 ID（远离模块项 1..N）
    constexpr int kHoverTipsMenuItemId        = 0x7100;
    constexpr int kAlignmentGuidesMenuItemId  = 0x7101;

    // 按 ModuleWorkspace 实例管理透明背景模式下的工具栏显隐同步与 ChromaReveal 订阅
    //   · 独立存放于翻译单元内，不修改 ModuleWorkspace.h 类布局。
    struct WorkspaceChromaState
    {
        int revealSubToken = -1;
        std::function<void()> syncTransparentChrome;
    };

    std::unordered_map<const ModuleWorkspace*, WorkspaceChromaState>& workspaceChromaStates()
    {
        static std::unordered_map<const ModuleWorkspace*, WorkspaceChromaState> states;
        return states;
    }

    void runWorkspaceTransparentSync (const ModuleWorkspace* ws)
    {
        auto& states = workspaceChromaStates();
        if (auto it = states.find (ws); it != states.end() && it->second.syncTransparentChrome)
            it->second.syncTransparentChrome();
    }

    // 软件默认 settings 文件的实际磁盘路径（与 Y2KStandaloneApp 构造 PropertiesFile
    //   时的存储参数完全一致）。Save/Load 预设弹窗默认定位到这里，避免默认打开"文档"目录。
    juce::File getDefaultSettingsFile()
    {
        juce::PropertiesFile::Options opt;
        opt.applicationName     = juce::CharPointer_UTF8 (JucePlugin_Name);
        opt.filenameSuffix      = ".settings";
        opt.osxLibrarySubFolder = "Application Support";
       #if JUCE_LINUX || JUCE_BSD
        opt.folderName          = "~/.config";
       #else
        opt.folderName          = "";
       #endif
        return opt.getDefaultFile();
    }

    // 「点别处 → 收起 VirtuPet 的聚焦视觉（HUD / 删除按钮）」。
    //   except 语义与 clearMilkdropFocus 完全一致：被点击的那块（含点子组件
    //   触发的置顶）必须保留自己的 focus。VirtuPet 目前没有子控件，这条 except
    //   暂时等价于旧行为；但只要将来给它加任何子组件，无条件的清理就会复现
    //   v3.4.5 修掉的"Milkdrop 控制台点一下就消失"。
    void clearVirtuPetFocusVisuals (juce::OwnedArray<ModulePanel>& modules,
                                    const ModulePanel* except = nullptr)
    {
        for (auto* m : modules)
        {
            if (m == nullptr || m == except || m->getModuleType() != ModuleType::virtuPet)
                continue;

            if (auto* virtuPet = dynamic_cast<VirtuPetModule*> (m))
                virtuPet->setFocusVisual (false);
        }
    }

    // 「点别处 → 收起 Milkdrop 控制台」。
    //   except = 刚被置顶的那块模块（它自己刚点开的控制台必须保留）。
    //   ★ v3.4.5 修复：onBroughtToFront 里无条件清掉**所有** Milkdrop 的 focus，
    //     会连带清掉刚刚被点击的那一块 —— v3.4.1 的 ChildClickToFront 深层鼠标
    //     监听在目标 mouseDown 之后才触发，于是"点击控制栏按钮"这个动作会先
    //     置 pressedOverlayBtn_、再立刻被 setFocusVisual(false) 清空并隐藏控制台，
    //     表现为"控制台弹一下就消失 / 按钮点不动"。所以必须跳过调用者自己。
    void clearMilkdropFocus (juce::OwnedArray<ModulePanel>& modules,
                             const ModulePanel* except = nullptr)
    {
        for (auto* m : modules)
        {
            if (m == nullptr || m == except || m->getModuleType() != ModuleType::milkdrop)
                continue;

            if (auto* milkdrop = dynamic_cast<MilkdropModule*> (m))
                milkdrop->setFocusVisual (false);
        }
    }

    void drawSkinToolbarDivider (juce::Graphics& g, int x, int y1, int y2)
    {
        if (x < 0 || y2 <= y1)
            return;

        const auto& tokens = PinkXP::getSkinTokens();
        const int h = y2 - y1;
        if (PinkXP::Millennium::enabled())
            return PinkXP::Millennium::drawDivider (g, {x,y1,2,h}, PinkXP::btnFace);
        switch (tokens.frameStyle)
        {
            case PinkXP::FrameStyle::pixelBevel:
                // 经典 Win95/XP 2px 蚀刻竖分隔线
                g.setColour (PinkXP::shdw);
                g.fillRect (x,     y1, 1, h);
                g.setColour (PinkXP::hl);
                g.fillRect (x + 1, y1, 1, h);
                break;

            case PinkXP::FrameStyle::machinedChrome:
            {
                // Millennium Chrome：2px 机加工蚀刻金属竖槽（1px 暗槽 + 1px 亮铬反光沿，深浅主题均衡）
                const bool isDarkBar = PinkXP::btnFace.getPerceivedBrightness() < 0.45f;
                g.setColour (PinkXP::dark.withAlpha (isDarkBar ? 0.78f : 0.56f));
                g.fillRect (x,     y1, 1, h);
                g.setColour (PinkXP::hl.interpolatedWith (juce::Colours::white, 0.55f)
                                       .withAlpha (isDarkBar ? 0.34f : 0.80f));
                g.fillRect (x + 1, y1, 1, h);
                break;
            }

            case PinkXP::FrameStyle::frostedGlass:
            {
                // Frosted Glass：半透明明暗双细线分隔符
                const bool isDarkBar = PinkXP::btnFace.getPerceivedBrightness() < 0.45f;
                g.setColour (PinkXP::dark.withAlpha (isDarkBar ? 0.34f : 0.20f));
                g.fillRect (x,     y1 + 1, 1, juce::jmax (1, h - 2));
                g.setColour (juce::Colours::white.withAlpha (isDarkBar ? 0.20f : 0.72f));
                g.fillRect (x + 1, y1 + 1, 1, juce::jmax (1, h - 2));
                break;
            }

            case PinkXP::FrameStyle::neonTube:
                // Neon Cyber：发光霓虹激光竖隔线（亮芯 + 柔光晕）
                g.setColour (PinkXP::sel.interpolatedWith (juce::Colours::white, 0.22f).withAlpha (0.78f));
                g.fillRect (x,     y1, 1, h);
                g.setColour (PinkXP::sel.withAlpha (0.24f));
                g.fillRect (x + 1, y1, 1, h);
                break;

            case PinkXP::FrameStyle::crtPhosphor:
                // CRT Terminal：锐利荧光刻度竖线（两端刻度点 + 清晰虚点段）
                g.setColour (PinkXP::sel.withAlpha (0.72f));
                for (int py = y1; py < y2; py += 3)
                    g.fillRect (x, py, 1, juce::jmin (2, y2 - py));
                break;

            case PinkXP::FrameStyle::modernStudio:
            default:
                g.setColour (PinkXP::skinHairlineOn (PinkXP::btnFace, 0.17f));
                g.fillRect (x, y1 + 2, 1, juce::jmax (1, h - 4));
                break;
        }
    }

    // The bevel and rounded ends have to be accounted for both in the
    // main strip and in the overflow row. Reserve the same width for
    // both metal finishes so switching between them never moves buttons.
    int toolbarInset (int height)
    {
        return PinkXP::Metal::enabled() || PinkXP::Liquid::enabled()
            ? PinkXP::Metal::readoutInset (height) : 0;
    }

    class FpsMiniLookAndFeel : public PinkXPLookAndFeel

    {
    public:
        juce::Font getTextButtonFont (juce::TextButton& button, int buttonHeight) override
        {
            // 基线：min(14, h*0.55)；这里再 × 0.78 得到一个更紧凑的字号
            const float base = juce::jmin (14.0f, buttonHeight * 0.55f);
            return PinkXP::SymbolGlyphs::buttonFont (y2k::tr (button.getButtonText()),
                                                     base * 0.78f, juce::Font::bold);
        }

        // 完全自绘文字（不经过 findColour 颜色链）：恒用主题 ink——
        //   fpsBtn 此前 dark 下未按下态文字颜色异常，查不出是颜色链哪一环
        //   被污染，直接在这里硬编码 ink 一劳永逸。
        //   字号与 GRID 等同级按钮一致（基类 drawButtonText 的 12px bold）。
        void drawButtonText (juce::Graphics& g, juce::TextButton& button,
                             bool, bool shouldDrawButtonAsDown) override
        {
            const juce::String shown = y2k::tr (button.getButtonText());

            auto area = button.getLocalBounds();
            if (shouldDrawButtonAsDown || button.getToggleState())
                area.translate (1, 1);

            constexpr float kTextHeight = 12.0f;   // 与 GRID 等同级按钮一致

            // 各档文案宽度差别很大（"30FPS" / "120FPS" / "no limit"），按钮宽度固定：
            //   放不下时按比例收紧字号，避免被裁剪（中文"不限制"很短，不受影响）。
            float textHeight = kTextHeight;
            const float availW   = float (area.getWidth() - 2 * juce::jmax (2, toolbarInset (area.getHeight())));
            const float naturalW = PinkXP::SymbolGlyphs::getTextWidth (
                shown, PinkXP::SymbolGlyphs::buttonFont (shown, kTextHeight, juce::Font::bold));

            if (availW > 0.0f && naturalW > availW)
                textHeight = juce::jmax (8.0f, kTextHeight * availW / naturalW);

            PinkXP::drawCachedSymbolText (g, shown, area, juce::Justification::centred,
                                          textHeight, juce::Font::bold, PinkXP::ink,
                                          PinkXP::StaticTextFont::button,
                                          juce::Colours::transparentBlack, false);
        }
    };

    // ======================================================
    // AddMenuItemComponent —— "添加模块"弹出菜单的自定义菜单项
    //   · JUCE 的 PopupMenu 本身没有 hover 回调，但它的 CustomComponent
    //     机制会在 item 被鼠标高亮时调用 setHighlighted(true)；切走时
    //     再调用 setHighlighted(false) —— 这正是我们想捕捉的 hover 事件。
    //   · 本类还承担原 item 的视觉绘制：调用当前 LookAndFeel 的
    //     drawPopupMenuItemWithOptions 完整复刻 PinkXP 风格的菜单条目；
    //     点击由基类 CustomComponent 的默认逻辑负责（点击 → dismiss +
    //     返回 item id 给 showMenuAsync 的回调）。
    // ======================================================
    class AddMenuItemComponent : public juce::PopupMenu::CustomComponent, private juce::AsyncUpdater
    {
    public:
        AddMenuItemComponent (ModuleWorkspace& ws, ModuleType t, juce::String name,
                              bool enabled = true)
            : juce::PopupMenu::CustomComponent (true /*triggeredAutomatically*/),
              workspace (&ws), moduleType (t), displayName (std::move (name)),
              itemEnabled (enabled)
        {
            // 禁用时让 JUCE 不把点击当作"选中该项"
            setEnabled (enabled);
        }

        void getIdealSize (int& idealWidth, int& idealHeight) override
        {
            int w = 180, h = 22;
            getLookAndFeel().getIdealPopupMenuItemSize (displayName, false, /*standardHeight*/ 22, w, h);
            idealWidth  = juce::jmax (w, 160);
            idealHeight = juce::jmax (h, 22);
        }

        void paint (juce::Graphics& g) override
        {
            // Arrow-key navigation also highlights custom rows. Bake on the
            // message thread, never in paint or on the GL thread.
            if (itemEnabled && isItemHighlighted()) triggerAsyncUpdate();
            juce::PopupMenu::Item item (displayName);
            item.itemID = getItem() != nullptr ? getItem()->itemID : 0;

            getLookAndFeel().drawPopupMenuItem (g, getLocalBounds(),
                                                /*isSeparator*/ false,
                                                /*isActive*/    itemEnabled,
                                                /*isHighlighted*/ isItemHighlighted() && itemEnabled,
                                                /*isTicked*/    false,
                                                /*hasSubMenu*/  false,
                                                displayName,
                                                /*shortcutKey*/ juce::String(),
                                                /*icon*/        nullptr,
                                                /*textColour*/  nullptr);
            {
                const bool hot = itemEnabled && isItemHighlighted();
                const auto base = PinkXP::Desktop::enabled()
                    ? (hot ? PinkXP::Desktop::menuHighlight() : PinkXP::Desktop::menuPaper())
                    : hot ? PinkXP::sel : PinkXP::btnFace;
                const auto fg = PinkXP::readableInkOn (base);
                const int side = juce::jmin (16, getHeight()-4);
                if (!itemEnabled) g.beginTransparencyLayer (.48f);
                const juce::Rectangle<int> slot (4, (getHeight()-side)/2, side, side);
                if (PinkXP::Desktop::enabled() || PinkXP::getCurrentSkin() == PinkXP::SkinId::pixelClassic)
                    PinkXP::Desktop::drawModuleMark (g, slot, moduleType);
                else if (PinkXP::Metal::enabled() || PinkXP::Paper::enabled() || PinkXP::Liquid::enabled())
                    PinkXP::Liquid::drawSignalMark (g, slot, moduleType, fg);
                else
                    PinkXP::Millennium::drawModuleMark (g, slot, moduleType, fg, base);
                if (!itemEnabled) g.endTransparencyLayer();
            }
        }

        void mouseEnter (const juce::MouseEvent&) override
        {
            if (! itemEnabled) return;
            if (auto* ws = workspace.getComponent())
                ws->setAddMenuHoverPreview (true, moduleType);
        }

        void mouseExit (const juce::MouseEvent&) override
        {
            if (! itemEnabled) return;
            if (auto* ws = workspace.getComponent())
                ws->setAddMenuHoverPreview (false, moduleType);
        }

    private:
        void handleAsyncUpdate() override
        {
            if (auto* ws = workspace.getComponent())
                if (itemEnabled && isItemHighlighted())
                    ws->setAddMenuHoverPreview (true, moduleType);
        }
        juce::Component::SafePointer<ModuleWorkspace> workspace;
        ModuleType       moduleType;
        juce::String     displayName;
        bool             itemEnabled = true;
    };
}

// ==========================================================
// 类型 ↔ 字符串（布局持久化用）
// ==========================================================
juce::String moduleTypeToString(ModuleType t)
{
    switch (t)
    {
        case ModuleType::loudness:          return "loudness";
        case ModuleType::oscilloscope:      return "oscilloscope";
        case ModuleType::spectrum:          return "spectrum";
        case ModuleType::phase:             return "phase";
        case ModuleType::dynamics:          return "dynamics";

        case ModuleType::lufsRealtime:      return "lufs_realtime";
        case ModuleType::truePeak:          return "true_peak";
        case ModuleType::oscilloscopeWave:  return "oscilloscope_wave";
        case ModuleType::phaseCorrelation:  return "phase_correlation";
        case ModuleType::phaseBalance:      return "phase_balance";
        case ModuleType::dynamicsMeters:    return "dynamics_meters";
        case ModuleType::dynamicsDr:        return "dynamics_dr";
        case ModuleType::dynamicsCrest:     return "dynamics_crest";
        case ModuleType::waveform:          return "waveform";
        case ModuleType::vuMeter:           return "vu_meter";
        case ModuleType::spectrogram:       return "spectrogram";
        case ModuleType::spectrogram3d:    return "spectrogram3d";
        case ModuleType::stereoField:       return "stereo_field";
        case ModuleType::stereoMap:         return "stereo_map";
        case ModuleType::virtuPet:        return "virtuPet";
        case ModuleType::milkdrop:         return "milkdrop";
        case ModuleType::tempoKey:         return "tempo_key";
        case ModuleType::recorder:          return "recorder";
        case ModuleType::systemMonitor:     return "system_monitor";
        case ModuleType::utility:           return "utility";
        case ModuleType::wovenScope:        return "woven_scope";
        case ModuleType::harmonicRoll:      return "harmonic_roll";
        case ModuleType::visualStage:       return "visual_stage";
        case ModuleType::winampPlayer:      return "winamp_player";
        case ModuleType::trackCard:         return "track_card";
        case ModuleType::liquidChrome:      return "liquid_chrome";
        case ModuleType::stereoSpeakers:    return "stereo_speakers";
    }

    return "unknown";
}

ModuleType stringToModuleType(const juce::String& s, bool* ok)
{
    struct KV { const char* k; ModuleType v; };
    static const KV kv[] = {
        { "loudness",           ModuleType::loudness },
        { "oscilloscope",       ModuleType::oscilloscope },
        { "spectrum",           ModuleType::spectrum },
        { "phase",              ModuleType::phase },
        { "dynamics",           ModuleType::dynamics },

        { "lufs_realtime",      ModuleType::lufsRealtime },
        { "true_peak",          ModuleType::truePeak },
        { "oscilloscope_wave",  ModuleType::oscilloscopeWave },
        // 向后兼容：旧版存档中的 oscilloscope_left / oscilloscope_right 映射到新类型
        { "oscilloscope_left",  ModuleType::oscilloscopeWave },
        { "oscilloscope_right", ModuleType::oscilloscopeWave },
        { "phase_correlation",  ModuleType::phaseCorrelation },
        { "phase_balance",      ModuleType::phaseBalance },
        { "dynamics_meters",    ModuleType::dynamicsMeters },
        { "dynamics_dr",        ModuleType::dynamicsDr },
        { "dynamics_crest",     ModuleType::dynamicsCrest },
        { "waveform",           ModuleType::waveform },
        { "vu_meter",           ModuleType::vuMeter },
        { "spectrogram",        ModuleType::spectrogram },
        { "spectrogram3d",     ModuleType::spectrogram3d },
        { "stereo_field",      ModuleType::stereoField },
        { "stereo_map",        ModuleType::stereoMap },
        { "virtuPet",         ModuleType::virtuPet },
        { "milkdrop",          ModuleType::milkdrop },
        { "tempo_key",         ModuleType::tempoKey },
        { "recorder",          ModuleType::recorder },
        { "system_monitor",    ModuleType::systemMonitor },
        { "utility",           ModuleType::utility },
        { "woven_scope",       ModuleType::wovenScope },
        { "harmonic_roll",     ModuleType::harmonicRoll },
        { "visual_stage",      ModuleType::visualStage },
        // Seamless alias for earlier lab saves
        { "polar_radar",       ModuleType::visualStage },
        { "retro_deck",        ModuleType::visualStage },
        { "beat_matrix",       ModuleType::visualStage },
        { "glyph_matrix",      ModuleType::visualStage },
        { "winamp_player",     ModuleType::winampPlayer },
        { "winamp",            ModuleType::winampPlayer },
        { "track_card",        ModuleType::trackCard },
        { "trackcard",         ModuleType::trackCard },
        { "liquid_chrome",     ModuleType::liquidChrome },
        { "stereo_speakers",   ModuleType::stereoSpeakers },
    };
    for (auto& p : kv)
        if (s == p.k)
        {
            if (ok) *ok = true;
            return p.v;
        }
    if (ok) *ok = false;
    // 未知/已移除类型（如旧存档中的 "eq"）：调用方根据 ok==false 跳过；
    //   返回合法枚举值作兜底。
    return ModuleType::spectrum;
}

// ==========================================================
// 退役类型 → 存活类型 + 外观种子（v3.1 参数系统重构）
//   种子里的键 = 存活模块 restoreModuleSpecificState 认的键，缺省键保持模块
//   构造默认值（= 存活类型自己的旧外观）。键名约定见各模块的 buildParamDefs。
// ==========================================================
bool isRetiredModuleType (ModuleType t) noexcept
{
    switch (t)
    {
        case ModuleType::lufsRealtime:
        case ModuleType::truePeak:
        case ModuleType::oscilloscopeWave:
        case ModuleType::phaseCorrelation:
        case ModuleType::phaseBalance:
        case ModuleType::dynamicsMeters:
        case ModuleType::dynamicsDr:
        case ModuleType::dynamicsCrest:
            return true;
        default:
            return false;
    }
}

ModuleType resolveRetiredModuleType (ModuleType t, juce::ValueTree& seedOut)
{
    auto seed = [&] (std::initializer_list<std::pair<const char*, juce::var>> kv)
    {
        seedOut = juce::ValueTree ("state");
        for (const auto& p : kv)
            seedOut.setProperty (p.first, p.second, nullptr);
    };

    switch (t)
    {
        // ---- 响度类 → loudness ----
        case ModuleType::lufsRealtime:
            seed ({ { "style", 1 }, { "itemM", true }, { "itemS", true }, { "itemI", true },
                    { "itemTp", false }, { "itemRms", false } });
            return ModuleType::loudness;
        case ModuleType::truePeak:
            seed ({ { "style", 1 }, { "itemM", false }, { "itemS", false }, { "itemI", false },
                    { "itemTp", true }, { "itemRms", true } });
            return ModuleType::loudness;

        // ---- 示波器类 → oscilloscope ----
        case ModuleType::oscilloscopeWave:
            seed ({ { "displayMode", 0 }, { "waveChannel", 2 } });
            return ModuleType::oscilloscope;

        // ---- 相位类 → phase ----
        case ModuleType::phaseCorrelation:
            seed ({ { "itemGonio", false }, { "itemCorr", true }, { "itemWidth", false },
                    { "itemBal", false } });
            return ModuleType::phase;
        case ModuleType::phaseBalance:
            seed ({ { "itemGonio", false }, { "itemCorr", false }, { "itemWidth", true },
                    { "itemBal", true }, { "barStyle", 1 } });
            return ModuleType::phase;

        // ---- 动态类 → dynamics ----
        case ModuleType::dynamicsMeters:
            seed ({ { "itemPeak", true }, { "itemRms", true }, { "itemDrShort", false },
                    { "itemDrInt", false }, { "itemCrest", false }, { "itemHist", false } });
            return ModuleType::dynamics;
        case ModuleType::dynamicsDr:
            seed ({ { "itemPeak", false }, { "itemRms", false }, { "itemDrShort", true },
                    { "itemDrInt", true }, { "itemCrest", true }, { "itemHist", false },
                    { "style", 1 } });
            return ModuleType::dynamics;
        case ModuleType::dynamicsCrest:
            seed ({ { "itemPeak", false }, { "itemRms", false }, { "itemDrShort", false },
                    { "itemDrInt", false }, { "itemCrest", false }, { "itemHist", true },
                    { "histSpan", 20.0 } });
            return ModuleType::dynamics;

        default:
            seedOut = {};
            return t;
    }
}

// ==========================================================
// PerlerImageLayer —— 每张拼豆贴画对应一个子 Component
//   · 与 ModulePanel 平级参与 z-order，从而实现"图片与模块平级的图层关系"
//   · 鼠标事件由 layer 拦截（setInterceptsMouseClicks(true, false)），
//     然后统一转发回 ModuleWorkspace 处理 —— 这样即使图片盖在模块之上，
//     点击图片 / 装饰区也**不会**被下方的模块子组件抢走；同时 workspace
//     里原有的 hit-test / drag / resize / focus 逻辑无需任何改动。
//   · bounds 在非聚焦态下 = 图片矩形；聚焦态下 = 装饰外包框（含左侧
//     cellSize 滑条、右侧 opacity 滑条、下方复选框、手柄、×按钮等）；
//     由 workspace 通过 syncPerlerLayerBounds / updateFocusedPerlerLayerBounds
//     动态维护。
//   · paint 时用 g.setOrigin(-getX(), -getY()) 把 Graphics 原点对齐到
//     workspace 坐标系，从而复用 workspace 里既有的绘制代码，不用改算法。
// ==========================================================
class ModuleWorkspace::PerlerImageLayer : public juce::Component
{
public:
    PerlerImageLayer (ModuleWorkspace& ws, PerlerImage& imgRef) noexcept
        : workspace (ws), img (&imgRef)
    {
        // 拦截点击（但不向子组件派发 —— 我们没有子组件）
        //   这是修复"点击图片时事件被下方模块抢走"的关键：layer 自己消费
        //   mouseDown，然后 forwardMouseXxx 转给 workspace。
        setInterceptsMouseClicks (true, false);
        setWantsKeyboardFocus (false);
        setOpaque (false);
    }

    // 数据指针可能在批量重建时被重设（目前未使用，但保留接口以防后用）
    void retarget (PerlerImage& imgRef) noexcept { img = &imgRef; }

    void paint (juce::Graphics& g) override
    {
        if (img == nullptr || img->pixelImage.isNull()) return;

        // 绿幕 / 透明（未勾选保留「画布底纹与贴画」）：桌面贴画同属"非数据"内容，不画
        if (PinkXP::shouldHideCanvasBackdrop()) return;

        // 把 Graphics 原点临时平移到 workspace 坐标系（layer 在父坐标系里
        //   的位置等于 getX()/getY()；setOrigin(-x,-y) 后 g 的 (0,0)
        //   就对应 workspace 的 (0,0)）→ 复用 workspace 已有的绘制代码。
        juce::Graphics::ScopedSaveState save (g);
        g.setOrigin (-getX(), -getY());

        // 全局不透明度（右侧 opacity 滑条控制；默认 1.0）
        const float alpha = juce::jlimit (0.0f, 1.0f, img->opacity);

        if (img->perlerBeadsMode)
        {
            // 圆环模式：opacity 必须乘进每个 bead 的颜色 alpha，
            //   因为 drawPerlerImageAsBeads 内部会调 g.setColour(col)，
            //   这会覆盖 g.setOpacity 的效果，导致透明度调节无效。
            workspace.drawPerlerImageAsBeads (g, *img, alpha);
        }
        else
        {
            // 实心模式：g.setOpacity 对 drawImageAt 有效
            g.setOpacity (alpha);
            g.drawImageAt (img->pixelImage, img->topLeft.x, img->topLeft.y);
        }

    }

    // --------------------------------------------------------
    // 鼠标事件：转发到 workspace（把位置换到 workspace 坐标系）
    //   · JUCE 的 MouseEvent::getEventRelativeTo 即可完成坐标转换
    //   · workspace 原有 mouseDown/Drag/Up/Move/Exit 实现完全不用改
    // --------------------------------------------------------
    void mouseDown       (const juce::MouseEvent& e) override { workspace.mouseDown       (e.getEventRelativeTo (&workspace)); }
    void mouseDrag       (const juce::MouseEvent& e) override { workspace.mouseDrag       (e.getEventRelativeTo (&workspace)); }
    void mouseUp         (const juce::MouseEvent& e) override { workspace.mouseUp         (e.getEventRelativeTo (&workspace)); }
    void mouseMove       (const juce::MouseEvent& e) override { workspace.mouseMove       (e.getEventRelativeTo (&workspace)); }
    void mouseExit       (const juce::MouseEvent& e) override { workspace.mouseExit       (e.getEventRelativeTo (&workspace)); }
    // 注：mouseDoubleClick 不转发 —— workspace 的双击会走 showAddMenu 弹"添加
    //   模块"菜单，在图片/装饰区双击没必要触发这个行为。

private:
    ModuleWorkspace& workspace;
    PerlerImage*     img = nullptr;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (PerlerImageLayer)
};

// ==========================================================
// Layout, style and clipboard prompts occupy the same slot over the meters.
// Browsing is transient: only a deliberate menu/arrow selection starts it.
class ModuleWorkspace::PresetRestoreBanner final : public juce::Component
{
    using Rect = juce::Rectangle<int>;
    using Text = PinkXP::SymbolGlyphs;
    enum class Action { previous, next, restore, close };

    struct StyleVisit
    {
        PinkXP::SkinId skin = PinkXP::getCurrentSkin();
        int pixel = PinkXP::getSkinVariant (PinkXP::SkinId::pinkXP);
        int metal = PinkXP::getSkinVariant (PinkXP::SkinId::chrome);
        PalettePanel::SavedPalette palette = PalettePanel::currentPalette();
        bool paletteSaved = false;

        void restore() const
        {
            PinkXP::restoreSkin (skin, pixel, metal);
            if (paletteSaved)
                PalettePanel::restorePalette (palette, true);
        }
    };

    class Control final : public juce::Button
    {
    public:
        Control (PresetRestoreBanner& banner, Action action)
            : juce::Button (""), banner_ (banner), action_ (action)
        {
            setMouseCursor (juce::MouseCursor::PointingHandCursor);
            setWantsKeyboardFocus (false);
            onClick = [this] { banner_.activate (action_); };
        }

        void describe (const juce::String& id, const juce::String& title)
        {
            setComponentID (id);
            setName (title);
            setTitle (title);
            setTooltip (title);
        }

        void paintButton (juce::Graphics& g, bool hover, bool down) override
        {
            if (banner_.shouldDraw())
                banner_.paintControl (g, getLocalBounds(), action_, hover, down);
        }

    private:
        PresetRestoreBanner& banner_;
        const Action action_;
    };

public:
    enum class Mode { restorePrePreset, restoreStyle, importShortCode, undoCanvas };

    explicit PresetRestoreBanner (ModuleWorkspace& owner) : owner_ (owner)
    {
        for (auto* c : { &previous_, &next_, &restore_, &close_ })
            addAndMakeVisible (*c);
        setWantsKeyboardFocus (false);
        getProperties().set ("toy.optOut", true);
        y2k::ui::setGlSafeImageCache (*this, true);
    }

    StyleVisit beginVisit (bool preview) const
    {
        // Arrows, menu choices and strip swatches all share the original snapshot.
        // A fresh choice after the timed banner ends starts a separate visit.
        if ((isVisible() || (preview && stripPreview_)) && canRestoreStyle()) return *visit_;
        return {};
    }

    void showVisit (StyleVisit visit, bool preview)
    {
        visit_ = std::move (visit);
        stripPreview_ = preview;
        displayedChoice_ = y2k::ui::skinMenu::currentChoice();
        displayedEdit_ = PinkXP::getStyleEditGeneration();
        // Keep the controls usable throughout a daily picker visit. First-run
        // setup and programmatic previews remain quiet until they finish.
        const bool live = preview && owner_.quickStylePicker_ != nullptr && ! owner_.minimalMode_;
        if (preview && ! live) owner_.hidePresetRestoreBanner();
        setContent (Mode::restoreStyle, {}, {});
        if (! preview || live) owner_.presentRestoreBanner (live ? 0 : 8500);
    }

    bool chooseStyle (int choice, bool preview = false)
    {
        namespace menu = y2k::ui::skinMenu;
        if (choice == menu::currentChoice() || (choice == menu::matchColoursItem && menu::themePaletteSelected()))
            return menu::applyChoice (choice);

        auto visit = beginVisit (preview);
        {
            const juce::ScopedValueSetter<bool> applying (applyingStyle_, true);
            if (! menu::applyChoice (choice, &visit.paletteSaved)) return false;
        }
        showVisit (std::move (visit), preview);
        return true;
    }

    bool previewPalette (PinkXP::ThemeId id)
    {
        if (id == PinkXP::ThemeId::custom || y2kpal::findBuiltinPresetSpec ((int) id) == nullptr)
            return false;
        if (! y2k::ui::skinMenu::matchColours() && id == PinkXP::getCurrentThemeId()) return true;
        auto visit = beginVisit (true);
        if (! visit.paletteSaved)
        {
            PalettePanel::capturePreviousPaletteSnapshot();
            visit.paletteSaved = true;
        }
        {
            const juce::ScopedValueSetter<bool> applying (applyingStyle_, true);
            y2k::ui::skinMenu::setMatchColours (false);
            if (id != PinkXP::getCurrentThemeId())
                PinkXP::restorePresetDecor (id, -1, PinkXP::getCurrentThemeSpec().titleIcon);
            PinkXP::applyTheme (id);
        }
        showVisit (std::move (visit), true);
        return true;
    }

    void finishPreview()
    {
        if (! stripPreview_) return;
        stripPreview_ = false;
        if (canRestoreStyle() && ! owner_.minimalMode_)
            owner_.presentRestoreBanner (8500);
    }

    bool canRestoreStyle() const noexcept
    {
        return ! applyingStyle_ && visit_.has_value() && displayedEdit_ == PinkXP::getStyleEditGeneration();
    }

    bool restoreStyle()
    {
        if (! canRestoreStyle()) return false;
        const auto visit = *visit_;
        owner_.discardStyleVisit();
        visit.restore();
        return true;
    }

    void appearanceChanged()
    {
        if (owner_.appearancePreview_ == nullptr && ! applyingStyle_ && visit_ && ! canRestoreStyle())
            owner_.discardStyleVisit();
    }

    void resumeAfterCancelledPreview() noexcept
    {
        if (visit_) displayedEdit_ = PinkXP::getStyleEditGeneration();
    }

    void setContent (Mode mode, const juce::String& name, const juce::String& token)
    {
        ++serial_;
        mode_ = mode;
        if (! isStyle()) clearVisit();
        presetName_ = name.trim();
        shortCodeToken_ = token.trim();
        const juce::String prefix = isStyle() ? "style-" : "layout-";
        setComponentID (prefix + "restore-banner");
        previous_.describe (prefix + "previous", y2k::tr (isStyle() ? "Previous style" : "Previous preset"));
        next_.describe (prefix + "next", y2k::tr (isStyle() ? "Next style" : "Next preset"));
        restore_.describe (prefix + "restore", y2k::tr (restoreLabel()));
        close_.describe (prefix + "close", y2k::tr ("Close"));
        resized();
        repaint();
    }

    void clearVisit()
    {
        ++serial_;
        visit_.reset();
        stripPreview_ = false;
    }

    Mode getMode() const noexcept { return mode_; }
    bool isStyle() const noexcept { return mode_ == Mode::restoreStyle; }
    bool isPrompt() const noexcept { return mode_ == Mode::importShortCode; }
    bool isCanvasUndo() const noexcept { return mode_ == Mode::undoCanvas; }

    bool canStepLayout() const noexcept
    {
        return mode_ == Mode::restorePrePreset && owner_.activeLayoutPresetId_ > 0
               && owner_.layoutPresetUiVisible && ! owner_.pureMeterMode_;
    }

    bool canStep() const noexcept { return canRestoreStyle() || canStepLayout(); }

    bool shouldDraw() const
    {
        return ! owner_.hideRestoreBannerForCapture_
            && (! PinkXP::isChromaKeySkin() || PinkXP::isChromaRevealed (owner_));
    }

    bool hitTest (int x, int y) override
    {
        return shouldDraw() && plate().contains (x, y);
    }

    Rect plate() const
    {
        const int pad = PinkXP::ui (getHeight() < PinkXP::ui (60) ? 3 : 10);
        return getLocalBounds().reduced (pad);
    }

    void resized() override
    {
        if (getLocalBounds().isEmpty()) return;
        const auto unit = [] (int n) { return PinkXP::ui (n); };
        const auto body = plate();
        const int inset = PinkXP::Liquid::enabled() ? juce::jmax (unit (9), body.getHeight() / 4) : unit (9);
        auto inner = body.reduced (inset, unit (5));
        const bool browse = canStep();
        const bool split = getWidth() < unit (300) && inner.getHeight() >= unit (52);
        const int gap = unit (5);
        auto controls = split ? inner.removeFromBottom (unit (27)) : inner;
        if (split) inner.removeFromBottom (unit (3));
        const int closeSize = juce::jmin (unit (21), inner.getHeight());
        close_.setBounds (inner.removeFromRight (closeSize).withSizeKeepingCentre (closeSize, closeSize));
        inner.removeFromRight (gap);
        if (! split) controls = inner;
        const int h = juce::jmin (unit (30), controls.getHeight());
        const int arrow = juce::jmin (h, unit (getWidth() < unit (345) ? 25 : 32));
        const int navW = browse ? 2 * (arrow + gap) : 0;
        const int natural = unit (getWidth() < unit (390) ? 72 : 124);
        const int reserve = split ? 0 : juce::jmin (unit (88), controls.getWidth() / 3);
        const int w = juce::jlimit (0, juce::jmax (0, controls.getWidth() - navW),
                                    split ? controls.getWidth() - navW
                                          : juce::jmin (natural, controls.getWidth() - navW - reserve));
        restore_.setBounds (controls.removeFromRight (w).withSizeKeepingCentre (w, h));
        controls.removeFromRight (gap);
        for (auto* step : { &next_, &previous_ })
        {
            step->setVisible (browse);
            if (! browse) continue;
            auto slot = controls.removeFromRight (arrow);
            step->setBounds (slot.withSizeKeepingCentre (slot.getWidth(), h));
            controls.removeFromRight (gap);
        }
        textRc_ = split ? inner : controls;
    }

    void paint (juce::Graphics& g) override
    {
        if (! shouldDraw() || getLocalBounds().isEmpty()) return;
        const auto b = plate();
        const auto ink = paintPlate (g, b);
        auto text = textRc_.withTrimmedLeft (PinkXP::ui (3));
        if (text.isEmpty()) return;
        if (! isPrompt() && text.getHeight() >= PinkXP::ui (33))
        {
            auto line = text.removeFromTop (PinkXP::ui (15));
            auto heading = y2k::tr (isStyle() ? "Visual Style" : "Layout Preset");
            if (isStyle())
            {
                const auto& ids = y2k::ui::skinMenu::browseOrder();
                const auto it = std::find (ids.begin(), ids.end(), displayedChoice_);
                if (it != ids.end())
                    heading << "   " << juce::String ((int) (it - ids.begin()) + 1)
                            << " / " << juce::String ((int) ids.size());
            }
            fitText (g, line, heading, PinkXP::getNoteFont (12.3f * PinkXP::uiScale(), juce::Font::plain),
                     ink.withMultipliedAlpha (.82f), false);
        }
        auto name = isStyle() ? y2k::ui::skinMenu::currentName()
                  : isPrompt() ? (presetName_.isEmpty() ? y2k::tr ("Desk code detected in clipboard")
                                                       : y2k::trf ("Desk code: {0}", presetName_))
                  : presetName_.isEmpty() ? y2k::tr ("Preset applied") : y2k::tr (presetName_);
        fitText (g, text, name, PinkXP::getNoteFont ((isPrompt() ? 13.5f : 16.3f) * PinkXP::uiScale(), juce::Font::bold),
                 ink, false);
    }

private:
    const char* restoreLabel() const
    {
        if (isCanvasUndo()) return "Undo";
        return isPrompt() ? "Apply Now" : isStyle() ? "Restore style and colors" : "Restore Previous Layout";
    }
    static void fitText (juce::Graphics& g, Rect rc, juce::String s, juce::Font font,
                         juce::Colour ink, bool centre)
    {
        if (rc.isEmpty()) return;
        const float w = Text::getTextWidth (s, font);
        if (w > rc.getWidth())
        {
            if (w * .82f <= rc.getWidth())
                font.setHorizontalScale (font.getHorizontalScale() * (float) rc.getWidth() / w);
            else
            {
                while (s.isNotEmpty() && Text::getTextWidth (s + "...", font) > rc.getWidth())
                    s = s.dropLastCharacters (1);
                s = s.trimEnd() + "...";
            }
        }
        juce::Graphics::ScopedSaveState state (g);
        g.reduceClipRegion (rc);
        g.setColour (ink);
        Text::drawText (g, s, rc, centre ? juce::Justification::centred : juce::Justification::centredLeft, font);
    }

    juce::Colour paintPlate (juce::Graphics& g, Rect b) const
    {
        using namespace PinkXP;
        const bool glass = Liquid::enabled(), metal = Metal::enabled();
        const bool retro = PinkXP::Desktop::enabled(), modern = Paper::enabled();
        if (Millennium::enabled())
        {
            drawHardShadow (g, b, ui (3));
            Millennium::drawKey (g, b, face, Millennium::Relief::raised);
            g.setColour (Millennium::edgeInk (face));
            g.fillRect (b.reduced (ui (3)).withWidth (ui (3)));
            return readableInkOn (face);
        }
        if (getCurrentSkin() == SkinId::pixelClassic)
        {
            drawHardShadow (g, b, ui (3));
            drawRaised (g, b, face);
            g.setColour (dark);
            g.drawRect (b, 2);
            g.setColour (sel);
            g.fillRect (b.reduced (ui (3)).withWidth (ui (4)));
            return readableInkOn (face);
        }
        const bool terminal = getCurrentSkin() == SkinId::crt;
        const bool neon = getCurrentSkin() == SkinId::neon;
        const float rad = glass ? b.getHeight() * .5f : neon ? (float) ui (4) : 0.f;
        const auto key = modern ? Paper::accent() : metal ? accent2 : glass || neon ? sel : chartAnchor;
        const auto shape = [&] (Rect box, juce::Colour colour, float radius)
        {
            g.setColour (colour);
            if (radius > 0.f) g.fillRoundedRectangle (box.toFloat(), radius);
            else g.fillRect (box);
        };

        // Fixed layers rather than a blur filter or a continuously pulsing overlay.
        const int reach = b.getY();
        if (retro || modern)
        {
            shape (b.translated (ui (3), ui (4)), juce::Colours::black.withAlpha (retro ? .59f : .32f), 0);
            shape (b.expanded (1), juce::Colours::black.withAlpha (.87f), 0);
        }
        else
        {
            for (int i = reach; i > 0; i -= 2)
            {
                const float t = 1.f - (float) i / (float) reach;
                const float radius = rad > 0 ? rad + i : 0;
                shape (b.expanded (i).translated (0, 2), juce::Colours::black.withAlpha (.04f + t * .13f), radius);
                shape (b.expanded (i), key.withAlpha (.025f + t * (neon || terminal ? .22f : .15f)), radius);
            }
            shape (b.expanded (1), juce::Colours::black.withAlpha (.80f), rad > 0 ? rad + 1 : 0);
        }

        if (glass)
        {
            Liquid::drawFloatingPlate (g, b);
            return Liquid::textColour();
        }
        if (retro)
        {
            PinkXP::Desktop::drawBar (g, b);
            g.setColour (PinkXP::Desktop::dialogPaper());
            g.drawRect (b, juce::jmax (1, ui (2)));
            g.setColour (juce::Colours::white.withAlpha (.84f));
            g.fillRect (b.withHeight (1));
            return PinkXP::Desktop::textColour();
        }
        if (metal)
        {
            Metal::drawPlate (g, b);
            g.setColour (accent2);
            g.fillRect (b.withSizeKeepingCentre (ui (3), b.getHeight() / 2).withX (b.getX() + ui (4)));
            return Metal::textColour();
        }
        if (modern)
        {
            shape (b, Paper::paper(), 0);
            g.setColour (Paper::ruleColour());
            g.drawRect (b);
            shape (b.withWidth (ui (5)), Paper::accent(), 0);
            return Paper::textColour();
        }
        const auto body = face.interpolatedWith (content, .42f);
        shape (b, body, rad);
        g.setColour (key);
        if (neon)
        {
            g.drawRoundedRectangle (b.toFloat().reduced (1), rad, 1.7f);
            g.setColour (accent2);
            g.fillRect (b.withHeight (ui (2)).withWidth (b.getWidth() / 3).translated (ui (6), 0));
        }
        else
        {
            g.drawRect (b, ui (2));
            if (terminal) g.drawRect (b.reduced (ui (4)));
        }
        return readableInkOn (body);
    }

    void paintControl (juce::Graphics& g, Rect rc, Action action, bool hover, bool down)
    {
        using namespace PinkXP;
        if (action == Action::close)
        {
            drawTitleBarCloseButton (g, rc, hover, down);
            return;
        }
        if (action == Action::restore)
        {
            const auto font = getNoteFont (14.3f * uiScale(), juce::Font::bold);
            auto title = y2k::tr (restoreLabel());
            if (! isPrompt() && Text::getTextWidth (title, font) > rc.getWidth() - ui (8))
                title = y2k::tr ("Revert");
            auto fill = hover || down ? sel : btnFace;
            if (Liquid::enabled())
            {
                if (! hover && ! down) fill = Liquid::textColour();
                g.setColour (down ? fill.darker (.16f) : fill);
                g.fillRoundedRectangle (rc.toFloat(), rc.getHeight() * .5f);
            }
            else if (PinkXP::Desktop::enabled())
            {
                fill = PinkXP::Desktop::dialogPaper();
                PinkXP::Desktop::drawControl (g, rc, fill, down, hover);
            }
            else if (Metal::enabled())
            {
                fill = btnFace;
                Metal::drawControl (g, rc, fill, down, hover);
            }
            else if (Paper::enabled())
            {
                fill = sel;
                Paper::drawControl (g, rc, fill, down, hover, true);
            }
            else if (down) drawPressed (g, rc, fill);
            else           drawRaised (g, rc, fill);
            fitText (g, rc.reduced (ui (3), 0), title, font,
                     PinkXP::Desktop::enabled() ? PinkXP::Desktop::bodyInk() : readableInkOn (fill), true);
            return;
        }

        const int direction = action == Action::previous ? -1 : 1;
        using Glyph = Liquid::Glyph;
        if (Liquid::enabled() || PinkXP::Desktop::enabled() || Metal::enabled() || Paper::enabled() || SignalChrome::enabled())
        {
            const auto draw = PinkXP::Desktop::enabled() ? PinkXP::Desktop::drawAction : Metal::enabled() ? Metal::drawAction
                            : Paper::enabled() ? Paper::drawAction : SignalChrome::enabled() ? SignalChrome::drawAction : Liquid::drawAction;
            draw (g, { rc, direction < 0 ? Glyph::previous : Glyph::next, hover, down });
            return;
        }
        const auto fill = hover || down ? sel : btnFace;
        if (down) drawPressed (g, rc, fill);
        else      drawRaised (g, rc, fill);
        if (Millennium::enabled())
        {
            const int s = juce::jmin (ui (13),rc.getHeight()-6);
            const auto icon = direction < 0 ? Millennium::Glyph::previous : Millennium::Glyph::next;
            const auto c = readableInkOn (fill);
            return Millennium::drawGlyph (g,rc.withSizeKeepingCentre (s,s),icon,c,c);
        }
        const auto centre = rc.toFloat().getCentre();
        const float dy = rc.getHeight() * .21f, dx = direction * dy * .8f;
        juce::Path arrow;
        arrow.addTriangle (centre.x + dx, centre.y, centre.x - dx, centre.y - dy, centre.x - dx, centre.y + dy);
        g.setColour (hover || down ? selInk : readableInkOn (fill));
        g.fillPath (arrow);
    }

    void activate (Action action)
    {
        if (! isVisible() || ! shouldDraw()) return;
        if (action == Action::previous || action == Action::next)
        {
            if (! canStep()) return;
            const int offset = action == Action::previous ? -1 : 1;
            if (canStepLayout()) return owner_.stepLayoutPreset (offset);
            const auto& ids = y2k::ui::skinMenu::browseOrder();
            const auto it = std::find (ids.begin(), ids.end(), displayedChoice_);
            if (it == ids.end()) return;
            const int count = (int) ids.size();
            chooseStyle (ids[(size_t) (((int) (it - ids.begin()) + count + offset) % count)], stripPreview_);
            return;
        }
        if (action == Action::close)
        {
            const bool prompt = isPrompt();
            const auto token = shortCodeToken_;
            stripPreview_ = false; // Finish must not resurrect a dismissed banner.
            owner_.hidePresetRestoreBanner();
            if (prompt && owner_.onDismissShortCodeBannerClicked)
                owner_.onDismissShortCodeBannerClicked (token);
            return;
        }
        // Restore can replace all modules. Ignore a delayed click if the banner
        // has meanwhile been replaced by a clipboard prompt or another preview.
        juce::Component::SafePointer<PresetRestoreBanner> safe (this);
        juce::MessageManager::callAsync ([safe, serial = serial_]
        {
            if (safe == nullptr || ! safe->isVisible() || safe->serial_ != serial) return;
            auto& owner = safe->owner_;
            if (safe->isStyle())
            {
                safe->restoreStyle();
                return;
            }
            const auto mode = safe->mode_;
            const auto token = safe->shortCodeToken_;
            owner.hidePresetRestoreBanner();
            if (mode == Mode::importShortCode)
            {
                if (owner.onApplyShortCodeBannerClicked) owner.onApplyShortCodeBannerClicked (token);
            }
            else if (mode == Mode::undoCanvas)
            {
                if (owner.canUndoCanvasCommand()) owner.undo();
            }
            else if (owner.onRestorePrePresetLayoutClicked)
                owner.onRestorePrePresetLayoutClicked();
        });
    }

    ModuleWorkspace& owner_;
    Control previous_ { *this, Action::previous }, next_ { *this, Action::next };
    Control restore_ { *this, Action::restore }, close_ { *this, Action::close };
    Mode mode_ = Mode::restorePrePreset;
    std::optional<StyleVisit> visit_;
    int displayedChoice_ = -1;
    juce::uint32 displayedEdit_ = 0;
    bool applyingStyle_ = false;
    bool stripPreview_ = false;
    unsigned serial_ = 0;
    juce::String presetName_, shortCodeToken_;
    Rect textRc_;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (PresetRestoreBanner)
};

// ==========================================================
// ModuleWorkspace
// ==========================================================
std::vector<juce::Rectangle<int>> ModuleWorkspace::canvasObstacles (bool forButton) const
{
    y2k::canvas::Regions obstacles;
    collectCanvasObstacles (forButton, obstacles);
    return obstacles;
}

void ModuleWorkspace::collectCanvasObstacles (bool forButton, y2k::canvas::Regions& obstacles) const
{
    obstacles.clear();
    const int margin = forButton ? PinkXP::ui (6) : 0;
    for (auto* panel : modules)
        if (panel->isVisible() && ! panel->isFloating())
            obstacles.push_back (panel->getBounds().expanded (margin));
    for (auto* layer : perlerLayers)
        if (layer->isVisible())
            obstacles.push_back (layer->getBounds().expanded (margin));
    if (forButton)
    {
        for (auto r : hitTestHoles) obstacles.push_back (r);
        if (presetRestoreBanner_ && presetRestoreBanner_->isVisible() && presetRestoreBanner_->shouldDraw())
            obstacles.push_back (presetRestoreBanner_->getBounds());
        if (! overlayPassThroughRect.isEmpty()) obstacles.push_back (overlayPassThroughRect);
    }
}

// One real button, never a canvas-wide click listener. When idle it stays in
// the Tab order but neither paints nor intercepts a click outside the gap.
class ModuleWorkspace::CanvasAddButton final : public juce::Button, private juce::Timer,
                                               private juce::ComponentMovementWatcher
{
public:
    explicit CanvasAddButton (ModuleWorkspace& w)
        : juce::Button ("Add Module"), juce::ComponentMovementWatcher (&w), ws (w)
    {
        setComponentID ("canvasAddModule");
        setMouseCursor (juce::MouseCursor::PointingHandCursor);
        setMouseClickGrabsKeyboardFocus (false);
        onClick = [this]
        {
            if (! allowed() || ! showingButton() || ! stillFree()) return;
            const auto at = getBounds().contains (releasePoint) ? releasePoint : getBounds().getCentre();
            ws.showAddMenu (AddPlacement::fillAtPoint, ws.localPointToGlobal (at), at);
        };
        if (ws.isShowing()) startTimer (activeMs);
    }

    bool showingButton() const { return isVisible() && (revealed || hasKeyboardFocus (false)); }

    bool hitTest (int, int) override
    {
        return showingButton() && allowed() && stillFree();
    }

    bool keyPressed (const juce::KeyPress& key) override
    {
        if (key.isKeyCode (juce::KeyPress::spaceKey) && hasKeyboardFocus (false))
        {
            triggerClick();
            return true;
        }
        return juce::Button::keyPressed (key);
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        if (e.mods.isPopupMenu())
        {
            const auto at = e.getEventRelativeTo (&ws).getPosition();
            if (allowed() && stillFree()) ws.showAddMenu (e.getScreenPosition(), at);
            return;
        }
        juce::Button::mouseDown (e);
    }

    void mouseUp (const juce::MouseEvent& e) override
    {
        // Button::mouseUp invokes onClick synchronously. Keyboard activation
        // has no pointer, so it keeps the button centre as its anchor.
        const juce::ScopedValueSetter<juce::Point<int>> at (releasePoint, e.getEventRelativeTo (&ws).getPosition());
        juce::Button::mouseUp (e);
    }

    void paintButton (juce::Graphics& g, bool over, bool down) override
    {
        if (! showingButton() || ! normalCanvas()) return;
        const auto r = getLocalBounds();
        const bool hot = over || down || hasKeyboardFocus (false);
        // Keep the logo or a custom canvas image from showing through the text.
        // A theme's pink300 can itself be dark (e.g. Black Pink).
        const auto paper = PinkXP::content.withAlpha (1.0f);
        const auto fill = hot ? PinkXP::sel.withAlpha (1.0f) : paper;
        const auto accent = PinkXP::Craft::readableAccentOn (PinkXP::sel, paper, 7.0f);
        if (PinkXP::Millennium::enabled())
        {
            using namespace PinkXP::Millennium;
            drawKey (g, r, fill, down ? Relief::pressed : Relief::raised);
            const auto c = hot ? PinkXP::readableInkOn (fill) : accent;
            const int side = PinkXP::ui (15);
            drawGlyph (g,r.withSizeKeepingCentre (side,side).withX (PinkXP::ui (10)),Glyph::expand,c,c);
            g.setColour (c);
            PinkXP::SymbolGlyphs::drawText (g,getButtonText(),
                r.withTrimmedLeft (PinkXP::ui (30)).withTrimmedRight (PinkXP::ui (9)),
                juce::Justification::centred,labelFont());
            return;
        }
        g.fillAll (fill);
        g.setColour (hot ? PinkXP::readableInkOn (fill) : accent);
        if (! hot)
        {
            const int step = PinkXP::ui (8), dash = PinkXP::ui (5);
            for (int x = 0; x < getWidth(); x += step)
            {
                g.fillRect (x, 0, dash, 2);
                g.fillRect (x, getHeight() - 2, dash, 2);
            }
            for (int y = 0; y < getHeight(); y += step)
            {
                g.fillRect (0, y, 2, dash);
                g.fillRect (getWidth() - 2, y, 2, dash);
            }
        }
        const int cx = PinkXP::ui (20), cy = getHeight() / 2;
        const int arm = PinkXP::ui (6), half = PinkXP::ui (2);
        g.fillRect (cx - half, cy - arm, 2 * half, 2 * arm);
        g.fillRect (cx - arm, cy - half, 2 * arm, 2 * half);
        PinkXP::SymbolGlyphs::drawText (g, getButtonText(),
            r.withTrimmedLeft (PinkXP::ui (31)).withTrimmedRight (PinkXP::ui (9)),
            juce::Justification::centred, labelFont());
    }

    void refresh()
    {
        if (isTimerRunning())
        {
            const int desired = normalCanvas() ? activeMs : idleMs;
            if (getTimerInterval() != desired) startTimer (desired);
        }
        if (! allowed() || (juce::ModifierKeys::getCurrentModifiers().isAnyMouseButtonDown() && ! isDown()))
        {
            setVisible (false);
            return;
        }
        const auto canvas = ws.getCanvasArea();
        ws.collectCanvasObstacles (true, scratch);
        bool changed = canvas != lastCanvas || scratch != obstacles;
        if (changed)
        {
            obstacles.swap (scratch);
            lastCanvas = canvas;
            regions = y2k::canvas::spaces (canvas, obstacles);
            region = {};
        }
        if (language != y2k::i18n::getGeneration() || fontGeneration != PinkXP::getFontGeneration()
            || scale != PinkXP::uiScale())
        {
            const auto label = y2k::tr ("Add Module");
            setButtonText (label);
            setTitle (label);
            fontGeneration = PinkXP::getFontGeneration();
            scale = PinkXP::uiScale();
            language = y2k::i18n::getGeneration();
            height = PinkXP::ui (36);
            const auto font = labelFont();
            width = juce::jmax (PinkXP::ui (126), (int) std::ceil (PinkXP::SymbolGlyphs::getTextWidth (label, font)) + PinkXP::ui (48));
            region = {};
            changed = true;
        }
        // A failed search already tried every free rectangle. A moving
        // pointer cannot create space on a tightly packed canvas.
        if (! changed && region.isEmpty()) { setVisible (false); return; }
        const bool empty = obstacles.empty();
        const auto gap = PinkXP::ui (12);
        const y2k::canvas::Point minSize { width + gap * 2, height + gap * 2 };
        const bool over = ws.isMouseOver (true);
        const auto cursor = over ? ws.getMouseXYRelative() : juce::Point<int>();
        const bool hover = over && ws.isEmptyCanvasPoint (cursor);
        // Keep the same centre throughout the hovered gap, even on an L-shaped desk.
        if (region.isEmpty() || (! hasKeyboardFocus (false) && hover && ! region.contains (cursor)))
        {
            region = y2k::canvas::buttonRegion (regions, minSize, cursor, hover);
            if (hover && region.isEmpty())
                region = y2k::canvas::buttonRegion (regions, minSize, {}, false);
        }
        if (region.isEmpty()) { setVisible (false); return; }
        if (! empty && ! noticed)
        {
            noticed = true;
            hintUntil = juce::Time::getMillisecondCounterHiRes() + 2700.0;
        }
        const bool reveal = empty || (hover && region.contains (cursor))
                           || juce::Time::getMillisecondCounterHiRes() < hintUntil;
        if (revealed != reveal) { revealed = reveal; repaint(); }
        setBounds (region.withSizeKeepingCentre (width, height));
        setVisible (true);
    }

private:
    static constexpr int activeMs = 80, idleMs = 450;
    // Watch the workspace and its parents, not this button: the button is
    // normally invisible on a full canvas, even in an active editor.
    void componentMovedOrResized (bool, bool) override {}
    void componentPeerChanged() override { componentVisibilityChanged(); }
    void componentVisibilityChanged() override
    {
        if (ws.isShowing()) startTimer (activeMs);
        else { stopTimer(); setVisible (false); }
    }
    void timerCallback() override
    {
        if (! ws.isShowing())
        {
            // A native peer may be mid-transition before JUCE notifies us.
            if (getTimerInterval() != idleMs) startTimer (idleMs);
            setVisible (false);
            return;
        }
        refresh();
    }
    juce::Font labelFont() const
    {
        return PinkXP::controlLabelFont (getButtonText(), PinkXP::getFont (13.0f, juce::Font::bold));
    }
    bool normalCanvas() const
    {
        return ws.chromeVisible && ! ws.chromeTransitionActive && ! ws.minimalMode_
            && ! ws.hideRestoreBannerForCapture_ && ! ws.isLayoutLocked()
            && ! PinkXP::isWallpaperRuntimeActive() && PinkXP::getBackdropMode() == PinkXP::BackdropMode::normal;
    }
    bool allowed() const
    {
        if (! normalCanvas() || ws.canvasFileDrag_ || ws.hasDragPreview || ws.addMenuOpen_
            || ws.hasActiveCanvasDragOrOverlay()
            || ws.isCurrentlyBlockedByAnotherModalComponent()
            || (ws.isWallpaperModeActiveQuery && ws.isWallpaperModeActiveQuery())) return false;
        for (auto* m : ws.modules)
            if (m->isControlPanelOpen() || m->isPanelChromePointerActive()) return false;
        return true;
    }
    bool stillFree()
    {
        const auto safe = getBounds().expanded (PinkXP::ui (12));
        if (! ws.getCanvasArea().contains (safe)) return false;
        ws.collectCanvasObstacles (true, scratch);
        for (auto r : scratch)
            if (r.intersects (safe)) return false;
        return true;
    }
    ModuleWorkspace& ws;
    juce::Point<int> releasePoint { -1, -1 };
    y2k::canvas::Regions obstacles, scratch, regions;
    y2k::canvas::Rect lastCanvas, region;
    bool revealed = false, noticed = false;
    double hintUntil = 0.0;
    int width = 0, height = 0;
    juce::uint32 fontGeneration = 0, language = 0;
    float scale = 0.f;
};

ModuleWorkspace::ModuleWorkspace()
{
    Y2K_LOG ("[boot] ModuleWorkspace ctor begin");
    canvasAddButton_ = std::make_unique<CanvasAddButton> (*this);
    addChildComponent (*canvasAddButton_);

    // 工作区自身接收鼠标事件（用于双击/右键添加模块）
    setInterceptsMouseClicks(true, true);
    // 支持键盘焦点：聚焦拼豆图片后按 Delete 删除
    setWantsKeyboardFocus(true);

    // 底部工具栏：主题选择器（XP 画图调色板样式）
    addAndMakeVisible(themeBar);
    Y2K_LOG ("[boot] themeBar added");

    themeBar.onPreferredWidthChanged = [this]()
    {
        if (! getLocalBounds().isEmpty() && isToolbarShown())
        {
            layoutFooter();
            repaint (getToolbarArea());
        }
    };

    // 首次点击预览色、调色或配色名时再构造完整面板。
    themeBar.onPreviewClicked = [this]()
    {
        if (palettePanel != nullptr && palettePanel->isShowing())
        {
            palettePanel->dismiss();
            return;
        }
        openPaletteForOnboarding();
    };

    // 底部工具栏中部：音频信号源下拉（默认只放一个占位项 "System Output (Loopback)"，
    // 由 Standalone App 在启动时通过 setAudioSourceItems() 替换为真实设备列表）
    audioSourceLabel.setText ("Source", juce::dontSendNotification);
    audioSourceLabel.getProperties().set ("y2k.toolbarReadout", true);
    audioSourceLabel.setJustificationType (juce::Justification::centredRight);
    audioSourceLabel.setBorderSize (juce::BorderSize<int> (0, 2, 0, 2));
    audioSourceLabel.setFont (PinkXP::getFont (11.0f, juce::Font::bold));
    audioSourceLabel.setColour (juce::Label::textColourId, PinkXP::ink);
    addAndMakeVisible (audioSourceLabel);

    audioSourceItems.clear();
    audioSourceItems.add ({ "System Output (Loopback)", "loopback:default", true });
    audioSourceBox.clear (juce::dontSendNotification);
    audioSourceBox.addItem (audioSourceItems[0].displayName, 1);
    audioSourceBox.setSelectedId (1, juce::dontSendNotification);
    juce::String sourceTipBody =
        "What Y2Kmeter listens to. Output meters everything your computer plays; "
        "Microphone meters your input device.";
    // 按运行时能力判断是否附带 App Audio Capture 说明（仅 Windows 10 2004+，旧系统与 macOS 不显示该子菜单）
    if (y2k::appaudio::isProcessLoopbackSupported())
    {
        sourceTipBody
            << "\nApp Audio Capture lists the apps that are playing audio right now; "
               "pick one to meter only that app's sound. "
               "Apps that are silent at the moment are under All Apps at the end of that list."
            << "\nIf the chosen app quits, Y2Kmeter waits for it to come back.";
    }
    audioSourceBox.setTooltip (y2k::help::make ("Audio source", sourceTipBody));
    audioSourceLabel.setTooltip (audioSourceBox.getTooltip());

    // 显式挂 Pink XP LookAndFeel —— 保证下拉框 / 弹出菜单的配色与主题统一
    //（否则 ComboBox 会使用 LookAndFeel_V4 的默认浅蓝色，跟粉色主题格格不入）
    audioSourceBox.setLookAndFeel (&getPinkXPLookAndFeel());

    // 完整下拉框弹出前刷新全部设备和程序。
    audioSourceBox.onAboutToShowPopup = [this]()
    {
        if (onAudioSourceListRequested)
            onAudioSourceListRequested ({});
    };

    audioSourceBox.onChange = [this]()
    {
        // 条目 ID = audioSourceItems 下标 + 1（见 setAudioSourceItems）：
        //   直接用 ID 反查，顶层条目与子菜单里的条目走同一条路。
        const int idx = audioSourceBox.getSelectedId() - 1;
        if (idx < 0 || idx >= audioSourceItems.size()) return;
        const auto sourceId  = audioSourceItems.getReference (idx).sourceId;
        const auto isLoopback = audioSourceItems.getReference (idx).isLoopback;

        // 异步派发切换：让下拉框先完成关闭动画 / 下一帧重绘，再在消息队列
        // 下一个 tick 里执行重建音频设备的重活（WASAPI loopback init /
        // setAudioDeviceSetup 都是阻塞调用，耗时 50~200ms，同步在
        // onChange 里执行会让 UI 卡一下，用户点一下感觉"僵住"）。
        juce::Component::SafePointer<ModuleWorkspace> safe (this);
        juce::MessageManager::callAsync ([safe, sourceId, isLoopback]()
        {
            if (safe == nullptr) return;
            if (safe->onAudioSourceChanged)
                safe->onAudioSourceChanged (sourceId, isLoopback);
        });
    };
    addAndMakeVisible (audioSourceBox);
    audioSourceBox.addMouseListener (&audioSourceProbe, true);

    // 右上角 Hide 按钮：默认"显示态"不透明；按下进入纯仪表隐藏态（隐藏所有非仪表部分、放大模块内部仪表并锁定大小）
    hideBtn.setButtonText("Focus");
    hideBtn.setDimWhenIdle(false);
    hideBtn.setPureMeterActive(false);
    hideBtn.setTooltip (y2k::help::make ("Focus / Show",
        "Focus: hide all non-meter UI (window bar, toolbar, module headers & borders), "
        "expand every meter to cover its header, and lock all module sizes. "
        "Right-click anywhere, press Esc, or click Show in the top-right corner to exit.\n"
        "Show: restore headers, controls and unlock module resizing."));
    hideBtn.onClick = [this]()
    {
        // Pure-Meter Mode：点击在「正常编辑态 ↔ 纯仪表锁定态」之间一次干净翻转。
        const bool enteringHide = chromeVisible;
        setChromeVisible (! chromeVisible);
        if (enteringHide && pureMeterMode_)
            showStatusToast (y2k::tr ("Focus Mode - Right-click, press Esc, or click Show in the top-right corner to exit"),
                             2600u);
    };
    addAndMakeVisible(hideBtn);

    // Full-width and compact footers share the exact same actions.
    toolbarOverflowBtn.setButtonText ("...");
    toolbarOverflowBtn.setComponentID ("footer-more");
    toolbarOverflowBtn.onClick = [this]
    {
        showFooterActions (toolbarOverflowBtn, workshopUiVisible, ! isPluginHostMode(), isPluginHostMode());
    };
    shareCardBtn.setButtonText ("Share");
    shareCardBtn.setComponentID ("footer-share");
    shareCardBtn.onClick = [this] { showFooterActions (shareCardBtn, false, true, false); };
    workshopBtn_.setButtonText ("Workshop");
    workshopBtn_.setComponentID ("footer-workshop");
    workshopBtn_.onClick = [this] { showFooterActions (workshopBtn_, true, false, false); };
    pluginViewBtn_.setButtonText ("View");
    pluginViewBtn_.setComponentID ("footer-view");
    pluginViewBtn_.onClick = [this] { showFooterActions (pluginViewBtn_, false, false, true); };
   #if defined(Y2K_PETJAM_INTEGRATED)
    petStorageBtn_.setComponentID ("footer-pets");
    petStorageBtn_.onClick = [this]
    {
        if (onOpenPetStorage && ! isPluginHostMode()) onOpenPetStorage (petStorageBtn_);
    };
    petStorageBtn_.setWantsKeyboardFocus (true);
    addChildComponent (petStorageBtn_);
   #endif
    for (auto* button : { &toolbarOverflowBtn, &shareCardBtn, &workshopBtn_, &pluginViewBtn_ })
    {
        addChildComponent (*button);
        button->setWantsKeyboardFocus (true);
    }

    // 左下角：FPS 限制按钮 + 实时 FPS 标签
    //   · 按钮文案循环："30FPS" → "60FPS" → "120FPS" → "no limit"（中文：不限制）
    fpsBtn.setButtonText ("120FPS");
    fpsBtn.setTooltip    (y2k::help::make ("Frame rate cap",
        "Click to cycle 30 / 60 / 120 / Unlimited FPS. Lower values save CPU and GPU; "
        "the number on the right is the real frame rate."));
    fpsBtn.onClick = [this]()
    {
        int next;
        if      (fpsLimit == 30)  next = 60;
        else if (fpsLimit == 60)  next = 120;
        else if (fpsLimit == 120) next = 0;
        else                      next = 30;
        setFpsLimit (next);
        if (onFpsLimitChanged) onFpsLimitChanged (fpsLimit);
    };
    // 专用 mini LookAndFeel：把 "30FPS/60FPS/120FPS/no limit" 渲染得更紧凑（仅影响此按钮）
    fpsMiniLnf = std::make_unique<FpsMiniLookAndFeel>();
    fpsBtn.setLookAndFeel (fpsMiniLnf.get());
    // 文字色显式跟随主题 ink（与其他 toolbar 按钮一致，dark 下浅字可读）
    fpsBtn.setColour (juce::TextButton::textColourOffId, PinkXP::ink);
    fpsBtn.setColour (juce::TextButton::textColourOnId,  PinkXP::ink);
    addAndMakeVisible (fpsBtn);

    // Toybox 档位切换按钮已移除：档位改由 ToyDirector 按连续互动自动升级。

    // gain：输入增益按钮（位于 hide 左侧）
    gainBtn.setComponentID ("source-gain");
    gainBtn.setWantsKeyboardFocus (true);
    refreshAudioReadout();
    gainBtn.onClick = [this]()
    {
        setGainPopupVisible (! gainPopupVisible);
    };
    addAndMakeVisible (gainBtn);

    // gain 弹出控制条（默认隐藏）
    gainSlider.setSliderStyle (juce::Slider::LinearHorizontal);
    gainSlider.setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
    gainSlider.setRange (-4.0, 18.0, 0.1);
    gainSlider.setColour (juce::Slider::trackColourId, PinkXP::sel);
    gainSlider.setColour (juce::Slider::thumbColourId, PinkXP::btnFace);
    gainSlider.setTextValueSuffix (" dB");
    gainSlider.setDoubleClickReturnValue (true, 0.0);
    gainSlider.setTooltip (y2k::help::make ("Input gain",
        "Drag to set the analysis gain. Snaps to 0 dB near the centre; double-click to reset."));
    gainSlider.setValue ((double) inputGainDb, juce::dontSendNotification);
    gainSlider.onValueChange = [this]()
    {
        float db = (float) gainSlider.getValue();

        // 0 dB 吸附：靠近零点时自动吸到 0.0，便于快速回到基准增益
        constexpr float zeroSnapThresholdDb = 0.30f;
        if (std::abs (db) <= zeroSnapThresholdDb)
        {
            db = 0.0f;
            if (std::abs ((float) gainSlider.getValue()) > 0.0001f)
                gainSlider.setValue ((double) db, juce::dontSendNotification);
        }

        if (std::abs (db - inputGainDb) < 0.0001f)
            return;

        inputGainDb = db;
        // 拖动过程中不刷新 tooltip：tooltip 在拖拽时本就不可见，逐帧 setTooltip
        //   会给 TooltipWindow 制造大量无谓的失效与重算。
        refreshAudioReadout();
        if (onInputGainChanged)
            onInputGainChanged (inputGainDb);

        if (gainSliderDragging)
        {
            gainDragDirty_ = true;
        }
        else
        {
            notifyLayoutChanged();
            commitUndoFromBaseline (y2k::tr ("Input gain"), "workspace:inputGain", false,
                                    {}, "workspace:inputGain");
        }
        repaint();
    };
    // 拖拽生命周期：拖动期间禁止隐藏弹窗 / 重设 bounds（见头文件 gainSliderDragging 注释），
    //   同时仅在 onDragStart 捕获一次变更前快照、onDragEnd 统一提交 1 条撤回记录，避免逐帧全工作区快照。
    gainSlider.onDragStart = [this]()
    {
        gainSliderDragging = true;
        gainDragDirty_     = false;
        if (! undoSuspended_ && ! suspendNotifications)
            gainDragPreChangeTree_ = saveLayoutTree();
        else
            gainDragPreChangeTree_ = juce::ValueTree();
    };
    gainSlider.onDragEnd = [this]()
    {
        const bool wasDragging = gainSliderDragging;
        const bool changed     = gainDragDirty_;
        auto preTree           = gainDragPreChangeTree_;
        gainSliderDragging     = false;
        gainDragDirty_         = false;
        gainDragPreChangeTree_ = juce::ValueTree();

        if (wasDragging && changed)
        {
            notifyLayoutChanged();
            if (! undoSuspended_ && ! suspendNotifications)
            {
                if (preTree.isValid())
                    recordUndoStep (preTree, saveLayoutTree(), y2k::tr ("Input gain"), {}, false,
                                    {}, {}, {}, "workspace:inputGain");
                else
                    commitUndoFromBaseline (y2k::tr ("Input gain"), {}, false,
                                            {}, "workspace:inputGain");
            }
        }

        breakUndoCoalesce();

        // 拖动中被延后的关闭请求在这里补齐：若此刻工具栏本就不该显示，收起弹窗。
        if (! isToolbarShown())
            setGainPopupVisible (false);

        refreshAudioReadout();
        if (gainPopupVisible) positionAudioPanel();
    };
    gainSlider.setComponentID ("meter-gain");

    fpsLabel.setText ("-- fps", juce::dontSendNotification);
    fpsLabel.getProperties().set ("y2k.toolbarReadout", true);
    fpsLabel.setTooltip (y2k::help::make ("Real frame rate",
        "Frames actually drawn per second. If it stays well below the cap, try a lower "
        "cap, a smaller window or fewer heavy modules (3D / Milkdrop)."));
    fpsLabel.setJustificationType (juce::Justification::centredLeft);
    fpsLabel.setBorderSize (juce::BorderSize<int> (0, 2, 0, 2));
    fpsLabel.setFont (PinkXP::getFont (11.0f, juce::Font::bold));
    fpsLabel.setColour (juce::Label::textColourId, PinkXP::ink);
    addAndMakeVisible (fpsLabel);

    // 界面语言选择下拉框（FPS 区右侧，分割线之后）
    langBox.syncFromCurrentLanguage();
    addAndMakeVisible (langBox);

    // Alignment aids are toggled from the canvas context menu, not the toolbar.

    // 统一预设按钮（点击弹出单展开手风琴预设菜单 PresetAccordionPopup，零长列表溢出）
    layoutPresetBox.setTextWhenNothingSelected ("preset");
    layoutPresetBox.setLookAndFeel (&getPinkXPLookAndFeel());
    layoutPresetBox.onShowAccordionPopup = [this]()
    {
        openPresetAccordionPopup();
    };
    rebuildLayoutPresetItems();
    layoutPresetBox.onChange = [this]()
    {
        const int id = layoutPresetBox.getSelectedId();
        if (id <= 0) return;
        layoutPresetBox.setSelectedId (0, juce::dontSendNotification);
        handlePresetAccordionAction (id);
    };
    addAndMakeVisible (layoutPresetBox);
    layoutPresetBox.addMouseListener (&layoutPresetProbe, true);

#if JUCE_WINDOWS
    // stick 模式按钮（Windows 专属：AppBar 硬 stick 驻留，支持顶/底/左/右四边）
    //   · STICK：进入 stick（未激活时显示）
    //   · X：退出 stick；Top/Bot/Left/Right：当前边指示按钮，点击弹出四边选择菜单
    stickBtn.setButtonText ("Stick");
    stickBtn.setTooltip (y2k::help::make ("Stick",
        "Dock Y2Kmeter as a bar on the top, bottom, left or right screen edge like a second taskbar: "
        "other windows make room for it. Each edge keeps its own layout."));
    stickBtn.onClick = [this]()
    {
        if (onStickClicked) onStickClicked();
    };
    addAndMakeVisible (stickBtn);

    stickExitBtn.setButtonText ("X");
    stickExitBtn.setTooltip (y2k::help::make ("Leave stick mode",
        "Undock the bar and restore your previous window and layout."));
    stickExitBtn.onClick = [this]()
    {
        if (onStickExitClicked) onStickExitClicked();
    };
    addChildComponent (stickExitBtn);

    stickToggleBtn.setTooltip (y2k::help::make ("Dock edge",
        "Choose which screen edge to dock to (Top, Bottom, Left, or Right). "
        "Each edge remembers its own layout and size."));
    stickToggleBtn.setLookAndFeel (&getPinkXPLookAndFeel());
    stickToggleBtn.addItem ("Dock T", 1);
    stickToggleBtn.addItem ("Dock B", 2);
    stickToggleBtn.addItem ("Dock L", 3);
    stickToggleBtn.addItem ("Dock R", 4);
    stickToggleBtn.setSelectedId (1, juce::dontSendNotification);
    stickToggleBtn.onChange = [this]()
    {
        const int id = stickToggleBtn.getSelectedId();
        if (id < 1 || id > 4)
            return;
        const int nextEdge = id - 1;
        if (nextEdge == stickEdge)
            return;
        juce::Component::SafePointer<ModuleWorkspace> safe (this);
        juce::MessageManager::callAsync ([safe, nextEdge]()
        {
            if (safe == nullptr)
                return;
            if (safe->onStickEdgeSelected)
                safe->onStickEdgeSelected (nextEdge);
        });
    };
    addChildComponent (stickToggleBtn);

    wallpaperBtn.setButtonText ("Wallpaper");
    wallpaperBtn.setTooltip (y2k::help::make ("Wallpaper",
        "Embed Y2Kmeter as a live audio wallpaper below your desktop icons and open the floating Wallpaper Console."));
    wallpaperBtn.onClick = [this]()
    {
        if (onWallpaperModeRequested)
            onWallpaperModeRequested (true);
    };
    addAndMakeVisible (wallpaperBtn);
#endif

    // 底部工具栏独立背景板子组件：始终位于所有模块与贴画之上、所有工具栏控件之下，
    // 防止用户向上拖窄窗口下边缘或点击模块时，任何模块画面或鼠标事件盖住底部控制栏。
    toolbarBackdrop = std::make_unique<ToolbarOverlayBackdrop> (*this);
    addChildComponent (*toolbarBackdrop);

    // 订阅主题变更：切换主题后 PinkXP::ink 已改变，但 Label 的 textColour
    //   是缓存值（JUCE Label 用存储的 Colour 绘制），必须显式刷新，否则
    //   在暗色主题下 Label 仍显示"bubblegum 的深色 ink"，在黑底上看不清。
    //   同理 audioSourceBox 的 label 颜色由 LookAndFeel 缓存决定，这里
    //   用 sendLookAndFeelChange() 触发 JUCE 的 colourChanged() 从 LookAndFeel
    //   重新取色（PinkXPStyle::applyTheme 已经刷新了 LnF 的 ColourScheme 缓存）。
    {
        auto& st = workspaceChromaStates()[this];
        juce::Component::SafePointer<ModuleWorkspace> safe (this);

        st.syncTransparentChrome = [safe]()
        {
            auto* self = safe.getComponent();
            if (self == nullptr)
                return;

            const bool transparent = PinkXP::isTransparentBackdrop();
            if (transparent)
            {
                if (self->isOpaque())
                    self->setOpaque (false);
                if (self->toolbarBackdrop != nullptr && self->toolbarBackdrop->isOpaque())
                    self->toolbarBackdrop->setOpaque (false);
                if (self->gainPopupBackdrop != nullptr && self->gainPopupBackdrop->isOpaque())
                    self->gainPopupBackdrop->setOpaque (false);
            }

            const bool hideToolbar = transparent && PinkXP::shouldHideBottomToolbar (*self);
            const float targetAlpha = hideToolbar ? 0.0f : 1.0f;

            bool anyChanged = false;
            auto syncAlpha = [&] (juce::Component* c, float a)
            {
                if (c != nullptr && std::abs (c->getAlpha() - a) > 0.001f)
                {
                    c->setAlpha (a);
                    anyChanged = true;
                }
            };

            juce::Component* toolbarComps[] = {
                &self->themeBar, &self->audioSourceLabel, &self->audioSourceBox,
                &self->fpsLabel, &self->fpsBtn, &self->langBox,
                &self->shareCardBtn, &self->workshopBtn_, &self->pluginViewBtn_,
               #if defined(Y2K_PETJAM_INTEGRATED)
                &self->petStorageBtn_,
               #endif
                &self->layoutPresetBox,
                &self->wallpaperBtn,
                &self->stickBtn, &self->stickExitBtn, &self->stickToggleBtn,
                &self->toolbarOverflowBtn, &self->gainBtn, &self->gainSlider,
                self->toolbarBackdrop.get(),
                self->gainPopupBackdrop.get()
            };
            for (auto* c : toolbarComps)
                syncAlpha (c, targetAlpha);

            const float hideBtnAlpha = (self->pureMeterMode_ && self->cornerShowRevealed_)
                                           ? 1.0f
                                           : targetAlpha;
            syncAlpha (&self->hideBtn, hideBtnAlpha);

            if (anyChanged)
            {
                const auto tb = self->getToolbarArea();
                self->repaint (tb);
                if (auto* parent = self->getParentComponent())
                    parent->repaint (tb + self->getPosition());
            }
        };

        st.revealSubToken = PinkXP::subscribeChromaRevealChanged ([safe] (juce::Component* prev, juce::Component* next)
        {
            auto* self = safe.getComponent();
            if (self == nullptr)
                return;

            const bool relevant = (prev == nullptr && next == nullptr)
                               || prev == self || next == self
                               || (prev != nullptr && prev->isParentOf (self))
                               || (next != nullptr && next->isParentOf (self));
            if (! relevant)
                return;

            runWorkspaceTransparentSync (self);
            const auto tb = self->getToolbarArea();
            self->repaint (tb);
            if (auto* parent = self->getParentComponent())
                parent->repaint (tb + self->getPosition());
        });
    }

    lastThemeLayoutSkin_     = (int) PinkXP::getCurrentSkin();
    lastThemeLayoutBackdrop_ = (int) PinkXP::getBackdropMode();
    lastThemeLayoutFontGen_  = PinkXP::getFontGeneration();

    themeSubToken = PinkXP::subscribeThemeChanged ([this]()
    {
        if (!PinkXP::isThemeLivePreviewActive()) themeBar.refreshLabels();
        if (presetRestoreBanner_ != nullptr)
            presetRestoreBanner_->appearanceChanged();
        const auto invalidatePreviews = [this]
        {
            hoverPreviewCache.clear();
            if (! addMenuOpen_ || ! hoverPreviewActive) return;
            // A stationary pointer won't re-enter the menu item. Rebuild on
            // the message thread after theme listeners finish, never in paint.
            const juce::Component::SafePointer<ModuleWorkspace> ws (this);
            juce::MessageManager::callAsync ([ws]
            {
                if (ws == nullptr || ! ws->addMenuOpen_ || ! ws->hoverPreviewActive
                    || ws->findCachedHoverPreviewImage (ws->hoverPreviewType).isValid()) return;
                const auto old = ws->hoverPreviewBounds_;
                (void) ws->getHoverPreviewImage (ws->hoverPreviewType);
                ws->repaint (old.getUnion (ws->hoverPreviewBounds_).expanded (4));
            });
        };
        if (PinkXP::isSkinVariantChange())
        {
            invalidatePreviews();
            if (toolbarBackdrop != nullptr) toolbarBackdrop->repaint();
            repaint();
            return;
        }
        const bool livePreview = PinkXP::isThemeLivePreviewActive();

        fpsLabel.setColour (juce::Label::textColourId, PinkXP::ink);
        fpsLabel.repaint();

        audioSourceLabel.setColour (juce::Label::textColourId, PinkXP::ink);
        audioSourceLabel.repaint();

        // 实时同步全部 ComboBox 文本色（ComboBox::colourChanged 零分配直接刷新内部 Label，
        // 色环拖动期也能 0ms 跟随明暗切换；非拖动期再走 sendLookAndFeelChange 刷新下拉菜单字体与外观）。
        const auto comboFg = PinkXP::readableInkOn (PinkXP::btnFace);
        audioSourceBox.setColour  (juce::ComboBox::textColourId, comboFg);
        langBox.setColour         (juce::ComboBox::textColourId, comboFg);
        layoutPresetBox.setColour (juce::ComboBox::textColourId, comboFg);
       #if JUCE_WINDOWS
        stickToggleBtn.setColour  (juce::ComboBox::textColourId, comboFg);
       #endif
        if (! livePreview)
        {
            audioSourceBox.sendLookAndFeelChange();
            langBox.sendLookAndFeelChange();
            layoutPresetBox.sendLookAndFeelChange();
           #if JUCE_WINDOWS
            stickToggleBtn.sendLookAndFeelChange();
           #endif
        }
        audioSourceBox.repaint();
        langBox.repaint();
        layoutPresetBox.repaint();
       #if JUCE_WINDOWS
        stickToggleBtn.repaint();
       #endif

        // 背景模式 / 视觉风格 / 字体切换时才需要重排工具栏与同步透明态；
        // 纯颜色调整不会改变字体与控件宽度，跳过 relayoutToolbarOnly() 避免每次主题变动
        // 都重跑整个 resized() 与 ~10 次 GlyphArrangement 文本宽度测量。
        canvasBgCacheDirty = true;
        const int          curSkin     = (int) PinkXP::getCurrentSkin();
        const int          curBackdrop = (int) PinkXP::getBackdropMode();
        const juce::uint32 curFontGen  = PinkXP::getFontGeneration();
        const bool layoutNeedsRefresh = (curSkin != lastThemeLayoutSkin_)
                                     || (curBackdrop != lastThemeLayoutBackdrop_)
                                     || (curFontGen != lastThemeLayoutFontGen_);
        // Continuous colour edits can reuse a preview. A new shell cannot.
        if (! livePreview || layoutNeedsRefresh)
            invalidatePreviews();
        const bool backdropChanged    = (curBackdrop != lastThemeLayoutBackdrop_);
        lastThemeLayoutSkin_     = curSkin;
        lastThemeLayoutBackdrop_ = curBackdrop;
        lastThemeLayoutFontGen_  = curFontGen;

        if (layoutNeedsRefresh && getWidth() > 0 && getHeight() > 0 && isToolbarShown())
            relayoutToolbarOnly();
        if (layoutNeedsRefresh)
            layoutPresetRestoreBanner();
        if (backdropChanged)
            runWorkspaceTransparentSync (this);
        if (toolbarBackdrop != nullptr && toolbarBackdrop->isVisible())
            toolbarBackdrop->repaint();
        repaint();
        if (! livePreview)
            if (auto* parent = getParentComponent())
                parent->repaint (getBoundsInParent());
    });
    // 构造时全局调色板可能尚未被 PluginEditor 的 applyTheme 覆盖，
    //   先按当前值设一次；即便日后再切主题，上面的订阅也会刷新。
    fpsLabel.setColour (juce::Label::textColourId, PinkXP::ink);
    audioSourceLabel.setColour (juce::Label::textColourId, PinkXP::ink);

    for (juce::Component* tbCtrl : {
             static_cast<juce::Component*> (&audioSourceLabel),
             static_cast<juce::Component*> (&audioSourceBox),
             static_cast<juce::Component*> (&fpsLabel),
             static_cast<juce::Component*> (&fpsBtn),
             static_cast<juce::Component*> (&langBox),
             static_cast<juce::Component*> (&workshopBtn_),
             static_cast<juce::Component*> (&pluginViewBtn_),
            #if defined(Y2K_PETJAM_INTEGRATED)
             static_cast<juce::Component*> (&petStorageBtn_),
            #endif
             static_cast<juce::Component*> (&layoutPresetBox),
             static_cast<juce::Component*> (&wallpaperBtn),
             static_cast<juce::Component*> (&stickBtn),
             static_cast<juce::Component*> (&stickExitBtn),
             static_cast<juce::Component*> (&stickToggleBtn),
             static_cast<juce::Component*> (&toolbarOverflowBtn),
             static_cast<juce::Component*> (&shareCardBtn),
             static_cast<juce::Component*> (&gainBtn),
             static_cast<juce::Component*> (&hideBtn) })
    {
        y2k::ui::setGlSafeImageCache (*tbCtrl, true);
    }

    runWorkspaceTransparentSync (this);
}

ModuleWorkspace::~ModuleWorkspace()
{
    canvasAddButton_.reset();
    {
        auto& states = workspaceChromaStates();
        if (auto it = states.find (this); it != states.end())
        {
            if (it->second.revealSubToken > 0)
                PinkXP::unsubscribeChromaRevealChanged (it->second.revealSubToken);
            states.erase (it);
        }
    }

    // P4：停止 debounce 计时器，防止析构后 timer 回调到已销毁对象。
    //   不再在此处 flush 待决的 onLayoutChanged —— Editor 析构已在 dock 操作
    //   前显式保存最终布局并清零 onLayoutChanged，此处的 flush 是多余的且可能
    //   因 getChildren() 在销毁途中状态不一致导致崩溃。
    //   注：stopTimer 仍必须调用，否则 timer 可能在析构中途回调到已销毁的 this。
    layoutChangeCoalescer.stopTimer();
    layoutChangePending = false;
    wheelResizeUndoTimer_.stopTimer();
    wheelResizeUndoPending_ = false;
    toastTimer_.stopTimer();
    presetRestoreBannerTimer_.stopTimer();
    presetRestoreBanner_.reset();
    activeFileChooser_.reset();
    if (palettePanel != nullptr)
        palettePanel->dismiss();
    closeFloatingAudioPanel();
    audioSourceBox.removeMouseListener (&audioSourceProbe);
    layoutPresetBox.removeMouseListener (&layoutPresetProbe);

    // 如果析构时 gainPopup 仍处打开态（监听器还挂在 topLevel），必须先摘下来，
    // 否则后续 mouseDown 会回调到已销毁的 this → 崩溃。
    // 注意：这里用保存的 gainPopupListenerHost 做 detach，因为到了析构阶段
    //   getTopLevelComponent() 可能已返回 nullptr 或其他父级，无法正确找回当初
    //   attach 的宿主。
    if (gainPopupListenerAttached)
    {
        if (gainPopupListenerHost != nullptr)
        {
            gainPopupListenerHost->removeMouseListener (&gainPopupDismissListener);
            gainPopupListenerHost->removeComponentListener (&gainPopupDismissListener);
        }
        gainPopupListenerHost = nullptr;
        gainPopupListenerAttached = false;
    }

    // 显式解绑 LookAndFeel：audioSourceBox 生命周期随本对象，
    // 但 getPinkXPLookAndFeel() 是进程级单例；在某些宿主卸载顺序下
    // （先析构 Component 再释放 LookAndFeel）不解绑也行，但显式解绑
    // 能消除 JUCE 在 assertAllComponentsMustReleaseLF 的兼容性隐患。
    audioSourceBox.setLookAndFeel (nullptr);

    // 关闭可能打开的手风琴预设弹窗
    closePresetAccordionPopup();

    // layoutPresetBox / stickToggleBtn 同 audioSourceBox 一样挂了 PinkXP LookAndFeel 单例，这里显式解绑
    layoutPresetBox.setLookAndFeel (nullptr);
    stickToggleBtn.setLookAndFeel (nullptr);

    // fpsBtn 绑定的是本对象持有的 fpsMiniLnf（unique_ptr）。
    // 必须先解绑，再让 unique_ptr 自行析构，否则 Button 在析构时会访问已销毁的 LnF。
    fpsBtn.setLookAndFeel (nullptr);

    // 解绑主题订阅，避免析构后 gThemeSubs 仍回调到已销毁的 this
    if (themeSubToken >= 0)
    {
        PinkXP::unsubscribeThemeChanged (themeSubToken);
        themeSubToken = -1;
    }

    // 析构成员按声明逆序进行：undoStack_ / pendingPreChangeTree_ 会先于 modules / gainSlider 销毁，
    // 在进入成员析构前解绑滑块与面板撤回回调，防止析构期回调访问已销毁的撤回状态。
    undoSuspended_         = true;
    gainSliderDragging     = false;
    gainDragDirty_         = false;
    pendingPreChangeTree_  = juce::ValueTree();
    gainDragPreChangeTree_ = juce::ValueTree();
    gainSlider.onDragStart   = nullptr;
    gainSlider.onValueChange = nullptr;
    gainSlider.onDragEnd     = nullptr;
    for (auto* m : modules)
    {
        if (m != nullptr)
        {
            m->onWillChangeParamByUser = nullptr;
            m->onParamChangedByUser    = nullptr;
            m->onParamGestureEnded     = nullptr;
        }
    }
}

// ----------------------------------------------------------
// gain 弹出控制条 —— 可见性切换 + 点击外部关闭
//
// P3-1 改动（2026-05 性能修复）：
//   旧实现用 juce::Desktop::addGlobalMouseListener 监听"系统范围内所有鼠标事件"，
//   该路径在 macOS 上会触发 NSEvent 全局监视器：每次 mouseMove/mouseDown 都要
//   跨进程（ViewServer/WindowServer → App）来回，并遍历 Desktop 上所有监听器
//   派发 —— popup 即使不可见也要先判一次 gainPopupVisible，属于常态开销。
//   新实现：挂到 getTopLevelComponent()，配合 wantsEventsForAllNestedChildComponents
//     == true，即可拿到"本窗口内任何子组件的 mouseDown 冒泡"，且完全不走
//     Desktop 全局监视器路径，macOS 上尤其显著降低后台常驻成本。
//   行为回归：
//     · 窗口内任何位置（包括模块、标题栏按钮）点击 → 依旧会关闭 popup；
//     · 唯一差异是"点到本窗口外部"无法自动关闭 —— 但此时本窗口已失焦，
//       再次点回窗口的那一下会冒泡到 topLevel 触发关闭，体感等价。
// ----------------------------------------------------------
juce::String ModuleWorkspace::selectedSourceLabel() const
{
    if (! audioSourceUiVisible) return {};
    const auto idx = audioSourceBox.getSelectedId() - 1;
    if (idx < 0 || idx >= audioSourceItems.size()) return y2k::tr ("Source");
    const auto& item = audioSourceItems.getReference (idx);
    // 默认设备在菜单里写作 "Default (设备名)"，按钮上仍用来源的名字；指定的设备直接用设备名
    if (item.sourceId == "input:default") return y2k::tr (kMicSourceMenu);
    if (item.sourceId.contains (":device:")) return item.displayName;
    if (item.sourceId == "loopback:default"
        && (! item.submenuPath.isEmpty() || item.displayName == "Output" || item.displayName == y2k::tr ("Output") || item.displayName == "System Output (Loopback)"))
        return y2k::tr ("System output");
    return item.sourceId.startsWith ("app:") ? item.displayName : y2k::tr (item.displayName);
}

juce::String ModuleWorkspace::gainReadout() const
{
    return (inputGainDb > 0.0f ? juce::String ("+") : juce::String()) + juce::String (inputGainDb, 1) + " dB";
}

void ModuleWorkspace::refreshAudioReadout()
{
    gainBtn.repaint();
    if (gainPopupBackdrop != nullptr) gainPopupBackdrop->repaint();
    if (gainSliderDragging) return;
    const auto title = audioSourceUiVisible ? y2k::tr ("Source and gain") + "  " + selectedSourceLabel()
                                            : y2k::tr ("Meter gain");
    gainBtn.setTitle (title + "  " + gainReadout());
    gainBtn.setTooltip (y2k::help::make (gainBtn.getTitle(), y2k::tr ("Only meters change. Playback and recording stay untouched.")));
}

void ModuleWorkspace::AudioButton::paintButton (juce::Graphics& g, bool over, bool down)
{
    const auto rc = getLocalBounds();
    const bool selected = down || owner.gainPopupVisible;
    const auto fill = selected ? PinkXP::sel : over ? PinkXP::btnFace.interpolatedWith (PinkXP::sel, .2f) : PinkXP::btnFace;
    if (selected) PinkXP::drawPressed (g, rc, fill);
    else PinkXP::drawRaised (g, rc, fill);
    const auto ink = PinkXP::readableInkOn (fill);
    const auto accent = PinkXP::sel.getPerceivedBrightness();
    const auto detail = std::abs (accent - fill.getPerceivedBrightness()) > .38f ? PinkXP::sel : ink;
    auto line = rc.reduced (juce::jmax (PinkXP::ui (7), toolbarInset (rc.getHeight())), 2);
    y2k::ui::drawNavigationFocus (g, *this, ink);
    const int u = PinkXP::ui (2);
    g.setColour (detail);
    const bool iconOnly = line.getWidth() < PinkXP::ui (76);
    int x = iconOnly ? rc.getCentreX() - 4 * u : line.getX();
    if (PinkXP::Millennium::enabled())
    {
        const auto b = rc.withSizeKeepingCentre (8*u,8*u).withX (x);
        PinkXP::Millennium::drawGlyph (g,b,PinkXP::Millennium::Glyph::gain,ink,detail);
    }
    else for (int n : { 3, 6, 8, 4, 2 })
    {
        g.fillRect (x, rc.getCentreY() - u*n/2, u, u*n);
        x += 2*u;
    }
    if (iconOnly) return;
    line.removeFromLeft (PinkXP::ui (22));
    if (rc.getWidth() >= PinkXP::ui (150))
    {
        const auto p = line.removeFromRight (PinkXP::ui (12)).getCentre();
        g.setColour (ink);
        if (PinkXP::Millennium::enabled())
        {
            using namespace PinkXP::Millennium;
            drawGlyph (g,Box (5*u,5*u).withCentre (p),selected ? Glyph::up : Glyph::down,ink,detail);
        }
        else for (int n = 0; n < 3; ++n)
            g.fillRect (p.x - n*u, p.y + (selected ? 1-n : n-1)*u, (n*2+1)*u, u);
    }
    auto text = [&g] (const juce::String& s, juce::Rectangle<int> r, juce::Colour c, juce::Justification j)
    {
        if (r.isEmpty()) return;
        g.setColour (c);
        g.setFont (PinkXP::SymbolGlyphs::buttonFont (s, 12.f, juce::Font::bold));
        g.drawFittedText (s, r, j, 1, .85f);
    };
    const int numeric = juce::jmin (line.getWidth(), PinkXP::ui (rc.getWidth() >= PinkXP::ui (260) ? 69 : 63));
    text (owner.gainReadout(), line.removeFromRight (numeric), detail, juce::Justification::centred);
    const bool labelled = rc.getWidth() >= PinkXP::ui (260);
    if (labelled || (!owner.audioSourceUiVisible && line.getWidth() >= PinkXP::ui (32)))
        text (y2k::tr ("gain"), line.removeFromRight (PinkXP::ui (44)), detail, juce::Justification::centred);
    if (owner.audioSourceUiVisible && line.getWidth() > PinkXP::ui (18))
    {
        line.removeFromRight (PinkXP::ui (4));
        g.setColour (ink.withAlpha (.4f));
        g.fillRect (line.getRight(), line.getY() + 2, 1, line.getHeight() - 4);
        const auto source = owner.selectedSourceLabel();
        const auto name = labelled ? y2k::tr ("Source") + "  " + source : source;
        const auto font = PinkXP::SymbolGlyphs::buttonFont (name, 12.f, juce::Font::bold);
        const bool fits = PinkXP::SymbolGlyphs::getTextWidth (name, font) * .85f <= (float) line.getWidth();
        text (fits ? name : source, line, ink, juce::Justification::centredLeft);
    }
}

void ModuleWorkspace::requestAudioSource (const juce::String& id)
{
    // Copy the stable ID before leaving the message turn. A device refresh may
    // reorder or destroy the menu entries while the OS changes capture devices.
    for (const auto& item : audioSourceItems)
    {
        if (item.sourceId != id || id.isEmpty()) continue;
        juce::Component::SafePointer<ModuleWorkspace> safe (this);
        juce::MessageManager::callAsync ([safe, id, loopback = item.isLoopback]
        {
            if (safe == nullptr || ! safe->onAudioSourceChanged) return;
            auto fn = safe->onAudioSourceChanged;
            fn (id, loopback);
            if (safe != nullptr) safe->refreshAudioReadout();
        });
        break;
    }
}

ModuleWorkspace::GainPopupBackdrop::GainPopupBackdrop (ModuleWorkspace& ws) : owner (ws)
{
    setComponentID ("source-gain-panel");
    // Keep the area outside the glass rim transparent even when this component
    // is promoted from an in-canvas overlay to a temporary desktop window.
    setOpaque (false);
    setInterceptsMouseClicks (true, true);
    setFocusContainerType (juce::Component::FocusContainerType::keyboardFocusContainer);
    closeBtn.setComponentID ("source-gain-close");
    closeBtn.onClick = [this] { owner.dismissAudioPanel(); };
    resetBtn.setButtonText ("Reset gain");
    resetBtn.onClick = [this] { owner.gainSlider.setValue (0., juce::sendNotificationSync); };
    outputBtn.onClick = [this] { owner.requestAudioSource ("loopback:default"); };
    micBtn.onClick = [this] { owner.requestAudioSource ("input:default"); };
    outputMenuBtn.onClick = [this] { owner.showSourceMenu (outputMenuBtn, kOutputSourceMenu); };
    micMenuBtn.onClick = [this] { owner.showSourceMenu (micMenuBtn, kMicSourceMenu); };
    // Report the checked source to accessibility tools. The host owns selection.
    for (auto* row : { &outputBtn, &micBtn, &appsBtn }) row->setToggleable (true);
    appsBtn.opensMenu = true;
    appsBtn.onClick = [this] { owner.showSourceMenu (appsBtn, kAppSourceMenu); };
    permissionsBtn.onClick = [this] { owner.requestAudioSource ("mac:settings"); };
    retryBtn.onClick = [this] { owner.requestAudioSource ("mac:retry"); };
    for (auto* b : std::array<juce::Button*, 9> { &closeBtn, &outputBtn, &outputMenuBtn, &micBtn, &micMenuBtn,
                                                &appsBtn, &permissionsBtn, &retryBtn, &resetBtn })
    {
        addAndMakeVisible (*b);
        b->setWantsKeyboardFocus (true);
    }
    outputBtn.setComponentID ("source-output");
    outputMenuBtn.setComponentID ("source-output-menu");
    micBtn.setComponentID ("source-mic");
    micMenuBtn.setComponentID ("source-mic-menu");
    outputMenuBtn.setButtonText (">");
    micMenuBtn.setButtonText (">");
    appsBtn.setComponentID ("source-app");
    resetBtn.setComponentID ("gain-reset");
    permissionsBtn.setButtonText ("Open System Settings");
    retryBtn.setButtonText ("Retry");
    addAndMakeVisible (owner.gainSlider);
    owner.gainSlider.setWantsKeyboardFocus (true);
    sync();
}

void ModuleWorkspace::GainPopupBackdrop::DeviceMenuButton::paintButton (juce::Graphics& g, bool over, bool down)
{
    juce::TextButton::paintButton (g, over, down);
    y2k::ui::drawNavigationFocus (g, *this, PinkXP::readableInkOn (PinkXP::btnFace));
}

void ModuleWorkspace::GainPopupBackdrop::Choice::paintButton (juce::Graphics& g, bool over, bool down)
{
    const bool checked = getToggleState();
    const bool glass = PinkXP::Liquid::enabled();
    const auto fill = checked ? PinkXP::sel : over ? PinkXP::btnFace.interpolatedWith (PinkXP::sel, .2f) : PinkXP::btnFace;
    if (glass) PinkXP::Liquid::drawControl (g, getLocalBounds(), fill, down, over, checked);
    else if (checked || down) PinkXP::drawPressed (g, getLocalBounds(), fill);
    else PinkXP::drawRaised (g, getLocalBounds(), fill);
    y2k::ui::drawNavigationFocus (g, *this, PinkXP::readableInkOn (fill));
    g.setColour (PinkXP::readableInkOn (fill));
    auto line = getLocalBounds().reduced (juce::jmax (toolbarInset (getHeight()), PinkXP::ui (10)), 2);
    const auto mark = line.removeFromLeft (PinkXP::ui (13)).withSizeKeepingCentre (PinkXP::ui (11), PinkXP::ui (11));
    if (PinkXP::Millennium::enabled())
    {
        using namespace PinkXP::Millennium;
        const auto c = PinkXP::readableInkOn (fill);
        if (checked) drawGlyph (g, mark, Glyph::tick, c, c);
        else drawFrame (g, mark, fill, Relief::recessed);
    }
    else if (glass)
    {
        g.drawEllipse (mark.toFloat(), 1.25f);
        if (checked) g.fillEllipse (mark.reduced (PinkXP::ui (3)).toFloat());
    }
    else
    {
        g.drawRect (mark);
        if (checked) g.fillRect (mark.reduced (PinkXP::ui (3)));
    }
    line.removeFromLeft (PinkXP::ui (8));
    const auto font = PinkXP::SymbolGlyphs::buttonFont (label, 13.f, juce::Font::bold);
    const int width = (int) std::ceil (PinkXP::SymbolGlyphs::getTextWidth (label, font));
    auto lhs = line.removeFromLeft (juce::jmin (line.getWidth() * 2 / 3, width + PinkXP::ui (4)));
    g.setFont (font);
    g.drawFittedText (label, lhs, juce::Justification::centredLeft, 1, .72f);
    line.removeFromLeft (PinkXP::ui (6));
    if (opensMenu)
    {
        const auto arrowFont = PinkXP::SymbolGlyphs::buttonFont (">", 12.f, juce::Font::plain);
        const int arrowWidth = (int) std::ceil (PinkXP::SymbolGlyphs::getTextWidth (">", arrowFont)) + 1;
        g.setFont (arrowFont);
        g.drawText (">", line.removeFromRight (arrowWidth), juce::Justification::centredRight, false);
        line.removeFromRight (PinkXP::ui (6));
    }
    g.setFont (PinkXP::SymbolGlyphs::buttonFont (detail, 12.f, juce::Font::plain));
    g.drawFittedText (detail, line, juce::Justification::centredRight, 1, .78f);
}

void ModuleWorkspace::GainPopupBackdrop::sync()
{
    const auto selected = owner.getSelectedAudioSourceId();
    const bool source = owner.audioSourceUiVisible;
    const bool apps = owner.firstSourceInMenu (kAppSourceMenu) >= 0;
    bool mic = false, output = false, settings = false, retry = false;
    auto outputName = y2k::tr ("System output");
    for (auto& item : owner.audioSourceItems)
    {
        if (item.sourceId == "input:default") mic = true;
        if (item.sourceId == "loopback:default")
        {
            output = true;
            if (item.displayName.contains (y2k::tr ("Output (permission needed)")))
                outputName = item.displayName;
        }
        if (item.sourceId == "mac:settings") settings = true;
        if (item.sourceId == "mac:retry") retry = true;
    }
    auto sourceButton = [source] (Choice& b, bool exists, bool checked,
                                  const juce::String& name, const juce::String& description)
    {
        b.setVisible (source && exists);
        b.label = name;
        b.detail = description;
        b.setButtonText (name + "    " + description + (b.opensMenu ? "  >" : ""));
        b.setTitle (name);
        b.setDescription (description);
        b.setTooltip (b.getButtonText());
        b.setToggleState (checked, juce::dontSendNotification);
    };
    // 右侧说明：选了指定设备就写设备名，否则写默认来源的说明
    auto deviceDetail = [this, &selected] (const char* devicePrefix, const char* defaultText)
    {
        return selected.startsWith (devicePrefix) ? owner.selectedSourceLabel() : y2k::tr (defaultText);
    };
    sourceButton (outputBtn, output, selected.startsWith ("loopback:"), outputName,
                  deviceDetail ("loopback:device:", "All computer audio"));
    sourceButton (micBtn, mic, selected.startsWith ("input:"), y2k::tr (kMicSourceMenu),
                  deviceDetail ("input:device:", "Default input"));
    const bool app = selected.startsWith ("app:");
    sourceButton (appsBtn, apps, app, y2k::tr ("App audio"), app ? owner.selectedSourceLabel() : juce::String());

    auto deviceMenu = [this] (Choice& row, DeviceMenuButton& menu, const char* menuName,
                              const char* defaultAction, const char* menuAction)
    {
        menu.setVisible (row.isVisible() && owner.firstSourceInMenu (menuName) >= 0);
        if (! menu.isVisible()) return;
        row.setTitle (y2k::tr (defaultAction));
        row.setTooltip (row.getTitle());
        menu.setTitle (y2k::tr (menuAction));
        menu.setTooltip (menu.getTitle());
    };
    deviceMenu (outputBtn, outputMenuBtn, kOutputSourceMenu, "Use default playback device", "Choose playback device");
    deviceMenu (micBtn, micMenuBtn, kMicSourceMenu, "Use default input device", "Choose input device");
    permissionsBtn.setVisible (source && settings);
    retryBtn.setVisible (source && retry);
    setTitle (y2k::tr (source ? "Source and gain" : "Meter gain"));
    closeBtn.setTitle (y2k::tr ("Close"));
    closeBtn.setTooltip (closeBtn.getTitle());
    resized();
    repaint();
}

int ModuleWorkspace::GainPopupBackdrop::desiredHeight() const
{
    int rows = 0;
    for (auto* b : std::array<const juce::TextButton*, 5> { &outputBtn, &micBtn, &appsBtn, &permissionsBtn, &retryBtn })
        if (b->isVisible()) ++rows;
    // Reserve the source section even while the system is enumerating devices.
    return 4 + PinkXP::meterTitleHeight() + PinkXP::ui (6)
        + (owner.audioSourceUiVisible ? PinkXP::ui (28) + PinkXP::ui (38) : 0)
        + rows * PinkXP::ui (36) + 2 * PinkXP::ui (28) + PinkXP::ui (18) + PinkXP::ui (44);
}

void ModuleWorkspace::GainPopupBackdrop::resized()
{
    if (getLocalBounds().isEmpty() || owner.gainSliderDragging) return;
    const auto title = y2k::ui::popup::layoutTitle (getLocalBounds().reduced (2), closeBtn);
    auto area = getLocalBounds().reduced (PinkXP::ui (12), 2).withTop (title.getBottom());
    const int unit = PinkXP::ui (28);
    area.removeFromTop (PinkXP::ui (6));
    meterRow = area.removeFromTop (owner.audioSourceUiVisible ? PinkXP::ui (28) : 0);
    auto placeRow = [&area] (juce::TextButton& body, DeviceMenuButton* menu = nullptr)
    {
        if (! body.isVisible()) return;
        auto row = area.removeFromTop (PinkXP::ui (36)).reduced (0, PinkXP::ui (2));
        if (menu != nullptr && menu->isVisible())
        {
            menu->setBounds (row.removeFromRight (row.getHeight()));
            row.removeFromRight (PinkXP::ui (2));
        }
        body.setBounds (row);
    };
    placeRow (outputBtn, &outputMenuBtn);
    placeRow (micBtn, &micMenuBtn);
    placeRow (appsBtn);
    placeRow (permissionsBtn);
    placeRow (retryBtn);
    sourceHint = area.removeFromTop (owner.audioSourceUiVisible ? PinkXP::ui (38) : 0);
    gainRow = area.removeFromTop (unit);
    resetBtn.setBounds (gainRow.withTrimmedLeft (juce::jmax (0, gainRow.getWidth() - PinkXP::ui (106))));
    owner.gainSlider.setBounds (area.removeFromTop (unit));
}

bool ModuleWorkspace::GainPopupBackdrop::keyPressed (const juce::KeyPress& key)
{
    if (key == juce::KeyPress::escapeKey) return owner.dismissAudioPanel();
    return false;
}

void ModuleWorkspace::GainPopupBackdrop::paint (juce::Graphics& g)
{
    const auto ink = PinkXP::readableInkOn (PinkXP::btnFace);
    const auto header = getLocalBounds().reduced (2).removeFromTop (PinkXP::meterTitleHeight());
    if (PinkXP::Liquid::enabled())
        PinkXP::Liquid::drawPopupPanel (g, getLocalBounds(), PinkXP::btnFace, PinkXP::accent2);
    else
        PinkXP::drawRaised (g, getLocalBounds(), PinkXP::btnFace);
    juce::Graphics::ScopedSaveState clip (g);
    if (PinkXP::Liquid::enabled()) PinkXP::Liquid::clipPopupInterior (g, getLocalBounds());
    y2k::ui::popup::drawTitle (g, header, getTitle());
    auto line = [&g] (const juce::String& value, juce::Rectangle<int> box, juce::Colour colour, float size, int rows = 1)
    {
        if (box.isEmpty()) return;
        g.setColour (colour);
        g.setFont (PinkXP::SymbolGlyphs::buttonFont (value, size, juce::Font::plain));
        g.drawFittedText (value, box, juce::Justification::centredLeft, rows, .75f);
    };
    if (owner.audioSourceUiVisible)
    {
        line (y2k::tr ("Meter source"), meterRow, ink, 13.f);
        line (y2k::tr ("Changing source does not control playback."), sourceHint, ink, 11.f, 2);
        g.setColour (ink.withAlpha (.4f));
        g.fillRect (sourceHint.getX(), sourceHint.getBottom() - 3, sourceHint.getWidth(), 1);
    }
    auto label = gainRow.withRight (resetBtn.getX());
    line (owner.gainReadout(), label.removeFromRight (PinkXP::ui (80)), ink, 13.f);
    line (y2k::tr ("Meter gain"), label, ink, 13.f);
    auto ticks = owner.gainSlider.getBounds().translated (0, owner.gainSlider.getHeight()).withHeight (PinkXP::ui (18));
    line ("-4", ticks, ink, 10.f);
    line ("+18 dB", ticks.withLeft (ticks.getRight() - PinkXP::ui (47)), ink, 10.f);
    line ("0", ticks.withLeft (ticks.getX() + juce::roundToInt (owner.gainSlider.getPositionOfValue (0.)) - 3), ink, 10.f);
    line (y2k::tr ("Only meters change. Playback and recording stay untouched."),
          getLocalBounds().reduced (PinkXP::ui (12), 3).withTop (ticks.getBottom()), ink, 11.f, 2);
}

void ModuleWorkspace::closeFloatingAudioPanel()
{
    if (gainPopupBackdrop == nullptr || ! gainPopupBackdrop->external) return;
    auto& panel = *gainPopupBackdrop;
    panel.setVisible (false);
    panel.removeFromDesktop();
    panel.setLookAndFeel (nullptr);
    panel.external = false;
}

void ModuleWorkspace::positionAudioPanel()
{
    if (!gainPopupVisible || gainPopupBackdrop == nullptr || gainSliderDragging) return;
    auto& panel = *gainPopupBackdrop;
    auto target = getToolbarArea();
    const int gap = PinkXP::ui (6);
    const int panelW = PinkXP::ui (344), panelH = panel.desiredHeight();
    const bool outside = (getWidth() < panelW + gap * 2 || target.getY() < panelH + gap * 2)
                         && isShowing() && getPeer() != nullptr;
    if (outside)
    {
        auto anchor = gainBtn.getScreenBounds();
        const auto work = y2k::ui::popup_guard::resolveAnchor (&gainBtn, anchor).logicalWorkArea;
        int y = anchor.getY() - panelH - gap;
        if (y < work.getY() && anchor.getBottom() + panelH + gap <= work.getBottom())
            y = anchor.getBottom() + gap;
        const auto bounds = y2k::ui::popup_guard::clampRectToSingleMonitorWorkArea (
            { anchor.getRight() - panelW, y, panelW, panelH }, work, 2);
        if (!panel.external)
        {
            panel.setVisible (false);
            panel.setLookAndFeel (&getPinkXPLookAndFeel());
            panel.external = true;
            panel.setBounds (bounds);
            panel.addToDesktop (juce::ComponentPeer::windowIsTemporary);
           #if JUCE_WINDOWS
            if (auto* peer = panel.getPeer())
                if (peer->getAvailableRenderingEngines().size() > 1) peer->setCurrentRenderingEngine (0);
           #endif
            if (auto* main = getTopLevelComponent()) panel.setAlwaysOnTop (main->isAlwaysOnTop());
        }
        panel.setBounds (bounds);
    }
    else
    {
        closeFloatingAudioPanel();
        if (panel.getParentComponent() != this) addChildComponent (panel);
        panel.setBounds (juce::jmax (0, getWidth() - panelW - gap), juce::jmax (0, target.getY() - panelH - gap),
                         panelW, panelH);
    }
    panel.setVisible (true);
    panel.toFront (false);
}

bool ModuleWorkspace::dismissAudioPanel()
{
    if (!gainPopupVisible) return false;
    setGainPopupVisible (false);
    if (!gainSliderDragging && gainBtn.isShowing()) gainBtn.grabKeyboardFocus();
    return true;
}

void ModuleWorkspace::setGainPopupVisible (bool visible)
{
    if (gainSliderDragging || visible == gainPopupVisible) return;
    if (visible)
    {
        if (!isToolbarShown()) return;
        if (palettePanel != nullptr && palettePanel->isShowing()) palettePanel->dismiss();
        closePresetAccordionPopup();
        if (gainPopupBackdrop == nullptr) gainPopupBackdrop = std::make_unique<GainPopupBackdrop> (*this);
        gainPopupVisible = true;
        gainPopupBackdrop->sync();
        positionAudioPanel();
        if (auto* top = getTopLevelComponent())
        {
            top->addMouseListener (&gainPopupDismissListener, true);
            top->addComponentListener (&gainPopupDismissListener);
            gainPopupListenerHost = top;
            gainPopupListenerAttached = true;
        }
        if (gainPopupBackdrop->isShowing())
        {
            if (gainPopupBackdrop->outputBtn.isShowing()) gainPopupBackdrop->outputBtn.grabKeyboardFocus();
            else gainSlider.grabKeyboardFocus();
        }
    }
    else
    {
        gainPopupVisible = false;
        if (gainPopupListenerHost != nullptr)
        {
            gainPopupListenerHost->removeMouseListener (&gainPopupDismissListener);
            gainPopupListenerHost->removeComponentListener (&gainPopupDismissListener);
        }
        gainPopupListenerHost = nullptr;
        gainPopupListenerAttached = false;
        if (gainPopupBackdrop != nullptr) gainPopupBackdrop->setVisible (false);
        closeFloatingAudioPanel();
    }
    runWorkspaceTransparentSync (this);
    repaint();
}

void ModuleWorkspace::GainPopupDismissListener::mouseDown (const juce::MouseEvent& e)
{
    if (!owner.gainPopupVisible || owner.gainSliderDragging) return;
    const auto p = e.getScreenPosition();
    if (owner.gainBtn.getScreenBounds().contains (p)) return;
    if (owner.gainPopupBackdrop != nullptr && owner.gainPopupBackdrop->getScreenBounds().contains (p)) return;
    owner.setGainPopupVisible (false);
}

void ModuleWorkspace::GainPopupDismissListener::componentMovedOrResized (juce::Component&, bool moved, bool)
{
    if (moved && owner.gainPopupBackdrop != nullptr && owner.gainPopupBackdrop->external)
        owner.positionAudioPanel();
}

void ModuleWorkspace::GainPopupDismissListener::componentVisibilityChanged (juce::Component& c)
{
    if (!c.isShowing()) owner.setGainPopupVisible (false);
}

// ----------------------------------------------------------
// 下拉框点击探针：记录 mouseDown 时刻（与 showPopup 时间戳做差）
// ----------------------------------------------------------
void ModuleWorkspace::ComboPopupProbe::mouseDown (const juce::MouseEvent&)
{
    Y2K_DIAG ("UIPOPUP", "combo mouseDown: " + name_);
}

// ----------------------------------------------------------
// 区域计算
// ----------------------------------------------------------
juce::Rectangle<int> ModuleWorkspace::getCanvasArea() const
{
    // chrome 隐藏 / 极简模式时，canvas 满铺（不再留 toolbar 空间）
    auto r = getLocalBounds();
    if (chromeVisible && ! minimalMode_)
        r = r.withTrimmedBottom (getToolbarHeightPx());
    return r.reduced(margin);
}

juce::Rectangle<int> ModuleWorkspace::getToolbarArea() const
{
    if (minimalMode_)
        return {};
    auto r = getLocalBounds();
    return r.removeFromBottom (getToolbarHeightPx());
}

bool ModuleWorkspace::isPointInToolbarOverlay (juce::Point<int> wsLocal) const noexcept
{
    const auto tb = getToolbarArea();
    if (! tb.isEmpty() && tb.contains (wsLocal))
        return true;

    if (gainPopupVisible && gainPopupBackdrop != nullptr && gainPopupBackdrop->isVisible()
        && !gainPopupBackdrop->external && gainPopupBackdrop->getBounds().contains (wsLocal))
        return true;

    if (palettePanel != nullptr && palettePanel->isShowing() && ! palettePanel->isFloating()
        && palettePanel->getBounds().contains (wsLocal))
        return true;

    return false;
}

bool ModuleWorkspace::isPointOnInteractiveCanvasItem (juce::Point<int> wsLocal) const noexcept
{
    if (chromeVisible)
    {
        if (isPointInToolbarOverlay (wsLocal))
            return true;
    }
    else
    {
        if (getCornerShowHotspotBounds().contains (wsLocal))
            return true;
        if (cornerShowRevealed_ && getCornerShowButtonBounds().contains (wsLocal))
            return true;
        if (gainPopupVisible && gainPopupBackdrop != nullptr && gainPopupBackdrop->isVisible()
            && !gainPopupBackdrop->external && gainPopupBackdrop->getBounds().contains (wsLocal))
            return true;
        if (palettePanel != nullptr && palettePanel->isShowing() && ! palettePanel->isFloating()
            && palettePanel->getBounds().contains (wsLocal))
            return true;
    }

    if (presetRestoreBanner_ != nullptr && presetRestoreBanner_->isVisible()
        && presetRestoreBanner_->getBounds().contains (wsLocal))
        return true;

    for (int i = 0; i < getNumChildComponents(); ++i)
    {
        if (auto* child = getChildComponent (i))
            if (child->isVisible() && dynamic_cast<const VirtuPetConfirmOverlay*> (child) != nullptr)
                return true;
    }

    for (auto* m : modules)
    {
        if (m != nullptr && m->isVisible() && m->getBounds().expanded (4).contains (wsLocal))
            return true;
    }

    for (auto* layer : perlerLayers)
    {
        if (layer != nullptr && layer->isVisible() && layer->getBounds().expanded (6).contains (wsLocal))
            return true;
    }

    return false;
}

bool ModuleWorkspace::hasActiveCanvasDragOrOverlay() const noexcept
{
    if (gainSliderDragging || gainPopupVisible
        || isPalettePanelShowing()
        || draggingPerlerIdx >= 0 || resizingPerlerIdx >= 0
        || cellSizeDraggingIdx >= 0 || opacityDraggingIdx >= 0)
        return true;

    for (int i = 0; i < getNumChildComponents(); ++i)
    {
        if (auto* child = getChildComponent (i))
            if (child->isVisible() && dynamic_cast<const VirtuPetConfirmOverlay*> (child) != nullptr)
                return true;
    }

    return false;
}

// ----------------------------------------------------------
// 调色面板定位（调色板重构 · 小窗口适配）
//
//   用户把软件窗口拉小后，Palette Studio 面板（宽 660 × 高 300~664）会超出
//   窗口可用区域被裁掉。这里的策略：
//     ① 窗口内放得下 → 维持老行为：内嵌在左下角、工具栏正上方；
//     ② 放不下 → 把面板提升为**独立桌面窗口**（PalettePanel::setFloating），
//        使其可以延展到软件窗口之外完整显示；
//     ③ 展开方向按屏幕空间决定：上方空间够就向上（底边贴住工具栏上沿），
//        否则向下挂在软件窗口下沿之外 —— 软件放在屏幕上半部时也能完整打开。
// ----------------------------------------------------------
void ModuleWorkspace::ensurePalettePanel()
{
    if (palettePanel != nullptr)
        return;

    palettePanel = std::make_unique<PalettePanel>();
    addChildComponent (*palettePanel);
    if (workshopUiVisible && onPaletteWorkshopClicked)
    {
        palettePanel->onOpenWorkshopPalette = [this]()
        {
            if (onPaletteWorkshopClicked)
                onPaletteWorkshopClicked();
        };
    }
    palettePanel->onHeightChanged = [this]() { updatePalettePanelPlacement(); };
    palettePanel->onClosed = [this]()
    {
        if (palettePanel != nullptr)
            palettePanel->setVisible (false);
    };
}

bool ModuleWorkspace::isPalettePanelShowing() const noexcept
{
    return palettePanel != nullptr && palettePanel->isShowing();
}

void ModuleWorkspace::dismissTransientOverlays()
{
    if (appearancePreview_ != nullptr)
        closePaletteForOnboarding();
    if (palettePanel != nullptr)
    {
        if (palettePanel->isFloating())
            palettePanel->setFloating (false, nullptr);
        palettePanel->setVisible (false);
    }
    setGainPopupVisible (false);
    hidePresetRestoreBanner();
    ModulePanel::closeOpenControlDrawers (this, { -10000, -10000 });
}

void ModuleWorkspace::updatePalettePanelPlacement()
{
    if (palettePanel == nullptr)
        return;

    const int panelW = palettePanel->getWidth();
    const int panelH = palettePanel->getHeight();
    const int edgeX  = 8;    // 与工具栏左侧留白一致
    const int gap    = 6;

    // 锚点：工具栏上沿再往上 gap（老行为下面板底边所在的那条线）
    const int anchorBottom = getHeight() - getToolbarHeightPx() - gap;
    const int insideY      = anchorBottom - panelH;

    // ---- ① 窗口内完整放得下：保持内嵌 ----
    if (insideY >= 0 && edgeX + panelW <= getWidth())
    {
        if (palettePanel->isFloating())
            palettePanel->setFloating(false);

        palettePanel->setTopLeftPosition(edgeX, insideY);
        return;
    }

    // Resolve the toolbar edge, not the centre of a potentially spanning workspace.
    auto anchor = localAreaToGlobal (juce::Rectangle<int> (edgeX, anchorBottom + gap, 1, getToolbarHeightPx()));
    const auto targetMon = y2k::ui::popup_guard::resolveAnchor (this, anchor);
    const auto bounds = palettePanel->floatingBoundsFor (anchor, targetMon.logicalWorkArea);
    palettePanel->setFloating (true, getTopLevelComponent(), bounds, &targetMon);
}

// ----------------------------------------------------------
// Toybox（v3.0.0）
// ----------------------------------------------------------
bool ModuleWorkspace::isEmptyCanvasPoint (juce::Point<int> canvasPos) const
{
    if (! getCanvasArea().contains (canvasPos))
        return false;

    // 模块遮挡（尊重自定义无框模块的 L 形 / 异形 hitTest）
    for (auto* m : modules)
        if (m->isVisible() && m->getBounds().contains (canvasPos)
            && m->hitTest (canvasPos.x - m->getX(), canvasPos.y - m->getY()))
            return false;

    // 拼豆贴画遮挡
    if (hitTestPerlerImageAt (canvasPos) >= 0)
        return false;

    // hit-test 挖洞（chrome 隐藏态顶部交互）
    for (const auto& hole : hitTestHoles)
        if (hole.contains (canvasPos))
            return false;

    return true;
}

bool ModuleWorkspace::isFpsLabel (juce::Component* c) const noexcept
{
    return c == &fpsLabel;
}

void ModuleWorkspace::setToyLevel (int level)
{
    // 档位由 ToyDirector 自动变化后同步到这里；Off 已下线，钳制到 1..3。
    // 仅用于「非 Off 档禁用双击添加模块菜单」的判断，不再有按钮文字。
    toyLevel = juce::jlimit ((int) ToyLevel::Chill, (int) ToyLevel::Party, level);
}

// ----------------------------------------------------------
// 网格吸附
// ----------------------------------------------------------
juce::Rectangle<int> ModuleWorkspace::snapRect(juce::Rectangle<int> r) const
{
    auto snap = [](int v) { return ((v + gridSize / 2) / gridSize) * gridSize; };
    const int x = snap(r.getX());
    const int y = snap(r.getY());
    const int w = juce::jmax(gridSize, snap(r.getWidth()));
    const int h = juce::jmax(gridSize, snap(r.getHeight()));
    return juce::Rectangle<int>(x, y, w, h);
}

void ModuleWorkspace::snapToGrid(ModulePanel& panel)
{
    auto canvas = getCanvasArea();

    // 1) 先做网格对齐（自定义无框集群严禁把 w/h 四舍五入到 gridSize=8，仅对齐左上角）
    juce::Rectangle<int> snapped;
    if (panel.usesCustomFramelessChrome())
    {
        auto b = panel.getBounds();
        const int sx = juce::roundToInt ((double) b.getX() / (double) gridSize) * gridSize;
        const int sy = juce::roundToInt ((double) b.getY() / (double) gridSize) * gridSize;
        snapped = b.withPosition (sx, sy);
    }
    else
    {
        snapped = snapRect(panel.getBounds());
    }

    // 2) 与邻居吸附（边缘贴齐），guides 在这里不用，仅最终 commit
    juce::Array<int> dummyV, dummyH;
    snapped = snapToNeighbours(snapped, &panel, dummyV, dummyH);

    // 3) 不越界
    snapped.setX(juce::jlimit(canvas.getX(), juce::jmax(canvas.getX(),
                              canvas.getRight()  - snapped.getWidth()),  snapped.getX()));
    snapped.setY(juce::jlimit(canvas.getY(), juce::jmax(canvas.getY(),
                              canvas.getBottom() - snapped.getHeight()), snapped.getY()));

    panel.setBounds(snapped);
}

// ==========================================================
// v3.0.1：抬头双击最大化（嵌入式）
// ==========================================================
juce::Rectangle<int> ModuleWorkspace::computeMaximizedBoundsFor (ModulePanel& panel) const
{
    const auto canvas = getCanvasArea();
    if (canvas.isEmpty())
        return {};

    auto r = panel.getBounds().getIntersection (canvas);
    if (r.isEmpty())
        r = panel.getBounds();

    // 其它可见、非浮动态模块（浮动态是独立窗口，不参与遮挡判定）
    juce::Array<juce::Rectangle<int>> others;
    for (auto* m : modules)
        if (m != nullptr && m != &panel && m->isVisible() && ! m->isFloating())
            others.add (m->getBounds());

    // ---- 1) 当前已经压住别的模块 → 直接占满整个模块显示区 ----
    for (const auto& o : others)
        if (o.intersects (r))
            return canvas;

    // ---- 2) 未压住任何模块 → 贪心四向扩张 ----
    //   v3.0.2 修复：旧实现每轮把左/右/上/下四个边界**同时**一步到位 —— 斜对角的
    //   邻居（如"右上方的模块"）与当前矩形既无垂直交叠也无水平交叠，四个方向都拦
    //   不住它，矩形会直接扩过它把它吞掉；之后语言切换等触发 reapplyMaximizeIfNeeded
    //   时，又命中"已压住其它模块"分支被放大成全屏卡死。
    //   新实现按"上 → 下 → 左 → 右"依次**单边扩张、立即生效**：每一边只扩到"与当前
    //   矩形在该方向上最近的障碍边 / canvas 边缘"，扩展后的矩形绝不覆盖任何模块；
    //   对角障碍会在后续方向的判定中自然参与（如右上方的模块会在矩形先向上扩满后
    //   挡住向右的扩张）。单边只增不减，一轮内必然收敛。
    for (int iter = 0; iter < 4; ++iter)
    {
        bool moved = false;

        // 上：与当前矩形水平交叠、且整体在其上方的模块挡住上边缘
        {
            int top = canvas.getY();
            for (const auto& o : others)
                if (o.getRight() > r.getX() && o.getX() < r.getRight()
                    && o.getBottom() <= r.getY())
                    top = juce::jmax (top, o.getBottom());
            if (top < r.getY()) { r.setY (top); moved = true; }
        }
        // 下
        {
            int bottom = canvas.getBottom();
            for (const auto& o : others)
                if (o.getRight() > r.getX() && o.getX() < r.getRight()
                    && o.getY() >= r.getBottom())
                    bottom = juce::jmin (bottom, o.getY());
            if (bottom > r.getBottom()) { r.setBottom (bottom); moved = true; }
        }
        // 左：与当前矩形垂直交叠、且整体在其左侧的模块挡住左边缘
        {
            int left = canvas.getX();
            for (const auto& o : others)
                if (o.getBottom() > r.getY() && o.getY() < r.getBottom()
                    && o.getRight() <= r.getX())
                    left = juce::jmax (left, o.getRight());
            if (left < r.getX()) { r.setX (left); moved = true; }
        }
        // 右
        {
            int right = canvas.getRight();
            for (const auto& o : others)
                if (o.getBottom() > r.getY() && o.getY() < r.getBottom()
                    && o.getX() >= r.getRight())
                    right = juce::jmin (right, o.getX());
            if (right > r.getRight()) { r.setRight (right); moved = true; }
        }

        if (! moved)
            break;
    }

    // ---- 3) 向内吸附 8px 网格 ----
    //   向内取整（左/上 ceil、右/下 floor）保证吸附后仍然不会压到邻居；
    //   极端窄缝里吸附反而变小的话，就保持原 bounds 不动。
    const auto snapped = y2k::canvas::snapInwards (r, gridSize);

    const auto original = panel.getBounds();
    if (snapped.getWidth() < original.getWidth() || snapped.getHeight() < original.getHeight())
        return original;

    // 兜底夹回 canvas（吸附公式理论上已保证，防御性处理）
    return snapped.getIntersection (canvas).isEmpty() ? original
                                                      : snapped.getIntersection (canvas);
}

bool ModuleWorkspace::hasOpaqueMaximizedModuleCovering (const ModulePanel& panel) const noexcept
{
    const auto* maxP = maximizedPanel.getComponent();
    if (maxP == nullptr || maxP == &panel || maxP->isFloating() || ! maxP->isVisible() || ! maxP->isOpaque())
        return false;
    if (! maxP->coversContentBoundsOpaquely (maxP->getContentBounds()))
        return false;
    if (! maxP->getBounds().contains (panel.getBounds()))
        return false;

    for (int i = getNumChildComponents() - 1; i >= 0; --i)
    {
        const auto* c = getChildComponent (i);
        if (c == &panel)
            return false; // panel is stacked above maxP
        if (c == maxP)
            return true;  // maxP is stacked above panel and covers its bounds opaquely
    }
    return false;
}

void ModuleWorkspace::toggleModuleMaximize (ModulePanel& panel)
{
    if (panel.isFloating() || panel.usesCustomFramelessChrome())
        return;   // 浮动态由 Editor 处理；自定义无框模块（如 Winamp）双击抬头用于子窗折叠，不走工作区最大化

    // ---- 再次双击 → 恢复 ----
    if (maximizedPanel.getComponent() == &panel)
    {
        const auto restore = maximizedRestoreBounds;
        maximizedPanel = nullptr;
        panel.setBounds (restore);
        panel.repaint();
        for (auto* m : modules)
            if (m != nullptr && m != &panel && m->isVisible())
                m->repaint();
        captureResizeReference();
        notifyLayoutChanged();
        commitUndoFromBaseline (y2k::trf ("Restore {0}", y2k::tr (panel.getTitleText())), {}, true);
        return;
    }

    // ---- L 布局锁定 / 纯仪表隐藏锁定：禁止进入最大化（但上面已允许从最大化恢复）----
    if (isLayoutLocked())
        return;

    // ---- 已有别的模块处于最大化 → 先恢复它，再重新计算目标 ----
    if (auto* other = maximizedPanel.getComponent())
    {
        const auto restore = maximizedRestoreBounds;
        maximizedPanel = nullptr;
        other->setBounds (restore);
        other->repaint();
        for (auto* m : modules)
            if (m != nullptr && m != other && m->isVisible())
                m->repaint();
    }

    auto target = computeMaximizedBoundsFor (panel);
    if (target.isEmpty() || target == panel.getBounds())
        return;

    const auto canvas      = getCanvasArea();
    maximizedRestoreBounds = panel.getBounds();
    maximizedAppliedSize   = { target.getWidth(), target.getHeight() };
    maximizedCanvasSize    = { canvas.getWidth(), canvas.getHeight() };
    panel.setBounds (target);
    panel.toFront (false);      // 提到最前，但不抢键盘焦点
    maximizedPanel = &panel;
    panel.repaint();
    captureResizeReference();
    notifyLayoutChanged();
    commitUndoFromBaseline (y2k::trf ("Maximize {0}", y2k::tr (panel.getTitleText())), {}, true);
}

// ==========================================================
// v3.0.1 诊断：z-order / 重绘统计
// ==========================================================
juce::String ModuleWorkspace::diagDescribeZOrder() const
{
    juce::String s;

    for (auto* c : getChildren())
    {
        if (c == nullptr)
            continue;

        juce::String tag;

        if (auto* mp = dynamic_cast<ModulePanel*> (c))
        {
            tag = moduleTypeToString (mp->getModuleType());
            if (mp->isFloating())
                tag << "(float)";
        }
        else if (perlerLayers.contains (c))
        {
            // 注意：PerlerImageLayer 在本文件里可能只有前向声明，
            //   不能用 dynamic_cast（不完整类型），直接用成员数组比对指针。
            tag = "IMG";
        }
        else
        {
            continue;   // 按钮 / 标签 / 下拉等 chrome 不参与 z 序判定
        }

        if (s.isNotEmpty())
            s << " > ";
        s << tag;
    }

    return s.isEmpty() ? juce::String ("(empty)") : s;
}

juce::String ModuleWorkspace::diagTakePaintStats()
{
    juce::String s;

    for (auto* m : modules)
    {
        if (m == nullptr)
            continue;

        const auto c = m->diagTakePaintCounters();

        if (s.isNotEmpty())
            s << " ";

        // 格式：Type[p合成/i请求/c合并/s跳过]
        s << moduleTypeToString (m->getModuleType())
          << "[p" << (int) c.paints
          << "/i" << (int) c.issued
          << "/c" << (int) c.coalesced
          << "/s" << (int) c.skipped << "/" << juce::String (c.paintMs, 0) << "ms]";
    }

    return s.isEmpty() ? juce::String ("(none)") : s;
}

// 窗口尺寸变化后重算：保证"最大化"的模块继续贴合新的 canvas。
void ModuleWorkspace::reapplyMaximizeIfNeeded()
{
    auto* p = maximizedPanel.getComponent();
    if (p == nullptr)
        return;

    // v3.0.2 修复：语言切换、主题刷新等会触发一次"画布尺寸没有变化"的 resized()。
    // 此时不应重算模块几何 —— 否则一旦最大化模块与邻居相碰（或旧 bug 遗留的
    // "覆盖邻居"状态），computeMaximizedBoundsFor 的"已压住其它模块 → 直接占满
    // canvas"分支会把它放大成全屏卡死。只有 canvas 尺寸真的变化（窗口/预设尺寸
    // 调整）时才重新贴合。
    const auto canvas = getCanvasArea();
    if (juce::Point<int> (canvas.getWidth(), canvas.getHeight()) == maximizedCanvasSize)
        return;

    auto target = computeMaximizedBoundsFor (*p);
    maximizedCanvasSize = { canvas.getWidth(), canvas.getHeight() };
    if (! target.isEmpty() && target != p->getBounds())
    {
        maximizedAppliedSize = { target.getWidth(), target.getHeight() };
        p->setBounds (target);
    }
}

// ----------------------------------------------------------
// Phase E —— 邻居吸附（snap-to-edge）
//   对 r 的每条边（左/右/上/下）与其他模块的对应边做距离判断，
//   若 <= snapThreshold，则对齐并把对齐坐标塞入 outGuides。
// ----------------------------------------------------------
juce::Rectangle<int> ModuleWorkspace::snapToNeighbours(juce::Rectangle<int> r,
                                                       const ModulePanel* except,
                                                       juce::Array<int>& outVGuides,
                                                       juce::Array<int>& outHGuides,
                                                       const std::vector<juce::Rectangle<int>>& extraNeighbours) const
{
    constexpr int snapThreshold = 6;

    const int rLeft  = r.getX();
    const int rRight = r.getRight();
    const int rTop   = r.getY();
    const int rBot   = r.getBottom();

    int bestDxLeft  = snapThreshold + 1, bestXShift = 0, bestVGuide = 0; bool hitV = false;
    int bestDyTop   = snapThreshold + 1, bestYShift = 0, bestHGuide = 0; bool hitH = false;

    auto tryXAlign = [&](int candidate, int targetGuide)
    {
        const int dL = std::abs(candidate - rLeft);
        if (dL < bestDxLeft)       { bestDxLeft = dL; bestXShift = candidate - rLeft;       bestVGuide = targetGuide; hitV = true; }
        const int dR = std::abs(candidate - rRight);
        if (dR < bestDxLeft)       { bestDxLeft = dR; bestXShift = candidate - rRight;      bestVGuide = targetGuide; hitV = true; }
    };
    auto tryYAlign = [&](int candidate, int targetGuide)
    {
        const int dT = std::abs(candidate - rTop);
        if (dT < bestDyTop)        { bestDyTop = dT; bestYShift = candidate - rTop;         bestHGuide = targetGuide; hitH = true; }
        const int dB = std::abs(candidate - rBot);
        if (dB < bestDyTop)        { bestDyTop = dB; bestYShift = candidate - rBot;         bestHGuide = targetGuide; hitH = true; }
    };

    // 工作区边界也作为对齐目标
    const auto canvas = getCanvasArea();
    tryXAlign(canvas.getX(),     canvas.getX());
    tryXAlign(canvas.getRight(), canvas.getRight());
    tryYAlign(canvas.getY(),      canvas.getY());
    tryYAlign(canvas.getBottom(), canvas.getBottom());

    // 邻居模块的边（嵌入态模块 + 可选其他重叠在画布上的独立浮窗）
    for (auto* other : modules)
    {
        if (other == nullptr || other == except || ! other->isVisible()) continue;
        const auto b = other->getBounds();
        tryXAlign(b.getX(),      b.getX());
        tryXAlign(b.getRight(),  b.getRight());
        tryYAlign(b.getY(),      b.getY());
        tryYAlign(b.getBottom(), b.getBottom());
    }
    for (const auto& b : extraNeighbours)
    {
        if (b.isEmpty()) continue;
        tryXAlign(b.getX(),      b.getX());
        tryXAlign(b.getRight(),  b.getRight());
        tryYAlign(b.getY(),      b.getY());
        tryYAlign(b.getBottom(), b.getBottom());
    }

    if (hitV && bestDxLeft <= snapThreshold)
    {
        r.translate(bestXShift, 0);
        outVGuides.add(bestVGuide);
    }
    if (hitH && bestDyTop <= snapThreshold)
    {
        r.translate(0, bestYShift);
        outHGuides.add(bestHGuide);
    }
    return r;
}

// ----------------------------------------------------------
// 找空位置（简单流式：从左到右，行高取当前行最高）
// ----------------------------------------------------------
juce::Rectangle<int> ModuleWorkspace::findNextSlot(int w, int h) const
{
    auto canvas = getCanvasArea();
    if (w > canvas.getWidth())  w = canvas.getWidth();
    if (h > canvas.getHeight()) h = canvas.getHeight();

    int curX = canvas.getX();
    int curY = canvas.getY();
    int rowMaxBottom = curY;

    // 粗糙的无重叠贪心：对已有模块按 Y 升序扫描，每放一个移动 curX
    // 这里采用更简单的策略：从左上到右下以 gridSize 步长搜索首个不重叠矩形
    for (int y = canvas.getY(); y + h <= canvas.getBottom(); y += gridSize)
    {
        for (int x = canvas.getX(); x + w <= canvas.getRight(); x += gridSize)
        {
            juce::Rectangle<int> test(x, y, w, h);
            bool overlap = false;
            for (int i = 0; i < modules.size(); ++i)
            {
                if (test.intersects(modules.getUnchecked(i)->getBounds()))
                {
                    overlap = true;
                    break;
                }
            }
            if (!overlap)
                return test;
        }
    }

    // 实在找不到，返回左上角（允许重叠）
    juce::ignoreUnused(curX, curY, rowMaxBottom);
    return juce::Rectangle<int>(canvas.getX(), canvas.getY(), w, h);
}

// ----------------------------------------------------------
// 添加 / 移除模块
// ----------------------------------------------------------
void ModuleWorkspace::hookPanel(ModulePanel& panel)
{
    panel.onBoundsChangedByUser = [this](ModulePanel& p)
    {
        // v3.0.1：最大化态的特殊处理
        //   · 只是被点了一下 / 轻微抖动（尺寸没变）→ 直接返回：不吸附、不通知、
        //     也**不能清掉最大化状态**，否则第二次双击无法恢复（外网反馈的 bug）；
        //   · 用户真的缩放了模块（尺寸变了）→ 退出最大化态，把当前几何当作新基准。
        if (maximizedPanel.getComponent() == &p)
        {
            const bool sizeChanged = (p.getWidth()  != maximizedAppliedSize.x
                                   || p.getHeight() != maximizedAppliedSize.y);
            if (! sizeChanged)
                return;

            maximizedPanel = nullptr;
        }

        if (! p.isFloating())
            snapToGrid(p);
        clearDragPreview();
        // Toybox：模块几何变化（缩放/移动）后，取消该面板的 actor（§7.1 步骤 5）
        if (toyDirector != nullptr)
            toyDirector->clock->cancelPanel (p);
        captureResizeReference();
        notifyLayoutChanged();
        commitUndoFromBaseline (y2k::trf ("Move / resize {0}", y2k::tr (p.getTitleText())), {}, true);
    };
    panel.onBoundsWheelResized = [this](ModulePanel& p)
    {
        if (maximizedPanel.getComponent() == &p)
            maximizedPanel = nullptr;

        clearDragPreview();
        if (toyDirector != nullptr)
            toyDirector->clock->cancelPanel (p);
        captureResizeReference();
        notifyLayoutChanged();

        // Coalesce rapid Ctrl+Wheel resize notches so saveLayoutTree() runs once after wheel settles
        // instead of traversing all modules on every single wheel tick (flushed synchronously before any undo/edit).
        const auto nextKey = "module:wheelResize:" + p.getModuleId();
        if (wheelResizeUndoPending_ && wheelResizeUndoKey_ != nextKey)
            flushPendingWheelResizeUndo();
        wheelResizeUndoDesc_     = y2k::trf ("Resize {0}", y2k::tr (p.getTitleText()));
        wheelResizeUndoKey_      = nextKey;
        wheelResizeUndoModuleId_ = p.getModuleId();
        wheelResizeUndoPending_  = true;
        wheelResizeUndoTimer_.startTimer (250);
    };
    panel.onBoundsDragging = [this](ModulePanel& p)
    {
        updateDragPreview(p);
    };
    panel.onCloseClicked   = [this](ModulePanel& p) { removeModule(p); };
    panel.onWillChangeParamByUser = [this](ModulePanel& p)
    {
        if (undoSuspended_ || suspendNotifications)
            return;
        // 非 Milkdrop 模块的状态已实时同步在 undoBaselineTree_ 中，直接复用，
        // 避免高频点击设置控件时每步两次全量 saveLayoutTree() 遍历 25 个模块。
        if (undoBaselineTree_.isValid() && p.getModuleType() != ModuleType::milkdrop)
        {
            pendingPreChangeTree_ = undoBaselineTree_;
            return;
        }
        pendingPreChangeTree_ = saveLayoutTree();
    };
    panel.onParamChangedByUser = [this](ModulePanel& p)
    {
        notifyLayoutChanged();
        const juce::String desc = p.getLastChangedParamActionLabel().isNotEmpty()
                                      ? p.getLastChangedParamActionLabel()
                                      : y2k::trf ("{0} settings", y2k::tr (p.getTitleText()));
        const juce::String targetId   = p.getModuleId();
        const juce::String focusHint  = p.getLastChangedParamFocusHint();
        if (pendingPreChangeTree_.isValid())
        {
            auto before = pendingPreChangeTree_;
            pendingPreChangeTree_ = juce::ValueTree();
            if (! undoSuspended_ && ! suspendNotifications)
                recordUndoStep (before, saveLayoutTree(), desc, p.getLastChangedParamCoalesceKey(), false,
                                {}, {}, targetId, focusHint);
        }
        else
        {
            commitUndoFromBaseline (desc, p.getLastChangedParamCoalesceKey(), false,
                                    targetId, focusHint);
        }
    };
    panel.onParamGestureEnded = [this](ModulePanel&)
    {
        pendingPreChangeTree_ = juce::ValueTree();
        breakUndoCoalesce();
    };
    // v3.0.1：抬头双击 —— 浮动态交给 Editor（浮动窗口伪全屏），嵌入式就地最大化
    panel.onTitleDoubleClicked = [this](ModulePanel& p)
    {
        if (p.isFloating())
        {
            if (onFloatingTitleDoubleClicked)
                onFloatingTitleDoubleClicked (p);
            return;
        }
        toggleModuleMaximize (p);
    };
    // 弹出按钮：永久脱离态模块禁止停靠切换；其余模块回调到 popOutModule（标记为主动脱离）
    if (panel.requiresAlwaysFloating())
    {
        panel.onPopOutClicked = nullptr;
        panel.onDragOutDetachRequested = nullptr;
        panel.setPopOutEnabled (false);
    }
    else
    {
        panel.onPopOutClicked = [this](ModulePanel& p) { popOutModule (p, /*manuallyDetached=*/true); };
        panel.onDragOutDetachRequested = [this](ModulePanel& p, juce::Point<int> grabOffset, juce::Point<int> mouseScreen)
        {
            if (onModuleDragOutDetachRequested)
                onModuleDragOutDetachRequested (&p, grabOffset, mouseScreen);
        };
        // 同步当前弹出功能开关（插件模式下 popOutEnabled_=false 会隐藏所有按钮）
        panel.setPopOutEnabled(popOutEnabled_);
    }
    // 同步当前纯仪表隐藏态（新建 / 加载 / 停靠回工作区的模块立即保持一致）
    if (! panel.usesCustomFramelessChrome())
        panel.setMeterOnlyMode (pureMeterMode_);

    // 模块上任意位置右键：
    //   · 纯仪表隐藏态：在点击处弹出「解除隐藏模式」（脱离态模块额外附带「删除此模块」）与「导出音乐视频」菜单；
    //   · 常规态脱离浮窗：弹出「删除此模块」与「导出音乐视频」菜单；
    //   · 常规态嵌入模块：弹出"添加模块"菜单。
    if (panel.usesCustomFramelessChrome())
        panel.onPopulateBackdropMenu = [safe = juce::Component::SafePointer<ModuleWorkspace> (this)] (juce::PopupMenu& menu)
        {
            if (safe != nullptr)
                safe->addRestoreInterfaceItem (menu);
        };
    panel.onRightClick = [this](ModulePanel& p, juce::Point<int> localPos)
    {
        const auto screenPos = p.localPointToGlobal (localPos);
        if (pureMeterMode_)
        {
            showPureMeterContextMenu (screenPos, &p);
            return;
        }
        if (p.isFloating())
        {
            showFloatingModuleContextMenu (screenPos, p);
            return;
        }
        if (isLayoutLocked() || minimalMode_)
        {
            showRestoreInterfaceMenu (screenPos);
            return;
        }
        const auto canvasPos = p.getBounds().getTopLeft() + localPos;
        showAddMenu (screenPos, canvasPos, {}, {}, &p);
    };
    // bug2：点击任何模块（无论标题栏 / 内容区 / 缩放边缘）都取消图片聚焦
    //   · ModulePanel::mouseDown 最开头就会 toFront(true) + onBroughtToFront(*this)，
    //     因此这里能拦住"点击子模块"这条事件路径（父 ModuleWorkspace 的 mouseDown
    //     本来只响应 canvas 空白区，点到子模块时根本收不到 mouseDown）
    //   · 仅在 focusedPerlerIdx 有效时执行 repaint，避免无聚焦时的无谓刷新
    panel.onBroughtToFront = [this](ModulePanel& p)
    {
        clearOtherFocusVisuals (p);

        // 图片层 / VirtuPet 始终在模块之上：
        //   · 图片：模块是"不透明洞"（见 raisePerlerLayersAboveModules 的注释），
        //     图片一旦落到模块下面会被 JUCE 的遮挡裁剪直接吞掉；
        //   · VirtuPet：宠物永远不被其他模块遮挡。
        raisePerlerLayersAboveModules();

        // v2.9.6：已移除旧的"macOS Milkdrop 强制置顶"逻辑。
        //   旧原因（NSOpenGLView 物理层级高于 CG 绘制）已不存在——Milkdrop
        //   嵌入态现在由 Editor GL 按组件树 z 序合成（FBO blit），与 Windows
        //   一致；保留强制置顶反而会把 Milkdrop 反复冒回顶层、覆盖其他模块。

        // 工具栏始终在所有模块之上（正常态）；纯仪表态仅置顶右上角单颗 Show 按钮
        if (isToolbarShown())
            raiseToolbarOverlay();
        else if (cornerShowRevealed_ && hideBtn.isVisible())
            hideBtn.toFront (false);
    };

}

// ----------------------------------------------------------
// 拼豆图片层永远保持在模块之上
//
//   背景（外网 v3.0.1 反馈："Milkdrop 视频永久压住图片，图片拖上去也不显示"）：
//     · Milkdrop / GL 直渲染模块的内容区是"透明洞"——靠后缓冲里的 GL 内容填充；
//     · 它们同时又必须标 setOpaque(true)：JUCE 的 clipObscuredRegions 会把
//       "不透明子组件"的区域从父级 paint 的 clip 里剔除，正是这一点让工作区底图
//       不会盖住洞（否则视频/可视化会直接被底图挡住）；
//     · 但 opaque 还有副作用（juce_Component.cpp paintComponentAndChildren）：
//       对第 i 个 child，会把 j>i 的 opaque 兄弟从 clip 里 exclude 掉 —— 
//       即"被不透明模块压住的下层兄弟根本不会被绘制"。
//   → 图片一旦落到模块下面，就既被裁掉、又看不到（洞里透出的是视频），
//     表现为"视频强制置顶、图片无法显示"。
//   根治：图片是贴纸语义，永远保持在模块之上（与 VirtuPet 同一策略）；
//   不要去放宽 opaque 标记（那会让 GL 内容被工作区底图覆盖，视频直接消失）。
// ----------------------------------------------------------
void ModuleWorkspace::raisePerlerLayersAboveModules()
{
    for (auto* layer : perlerLayers)
        if (layer != nullptr && layer->isVisible())
            layer->toFront (false);

    // VirtuPet 仍然在常规模块与贴画之上
    for (auto* m : modules)
        if (m != nullptr && m->getModuleType() == ModuleType::virtuPet)
            m->toFront (false);

    // 底部工具栏层永远在所有模块、贴画与 VirtuPet 之上（拖小窗口下边缘时绝不被盖住）
    if (isToolbarShown())
        raiseToolbarOverlay();
}

void ModuleWorkspace::clearOtherFocusVisuals (const ModulePanel& except)
{
    // 只收"别人"的聚焦视觉：被点击的这块（含点子组件触发的置顶）必须保留
    // 自己刚打开的 HUD / 控制台，否则会出现"点一下就消失"。
    clearVirtuPetFocusVisuals (modules, &except);
    clearMilkdropFocus (modules, &except);

    if (focusedPerlerIdx >= 0)
    {
        const int oldFocus  = focusedPerlerIdx;
        focusedPerlerIdx    = -1;
        draggingPerlerIdx   = -1;
        resizingPerlerIdx   = -1;
        cellSizeDraggingIdx = -1;
        pendingCellSize     = -1;
        opacityDraggingIdx  = -1;
        activeResizeHandle  = ResizeHandle::none;
        deleteBtnHovered    = false;
        deleteBtnPressed    = false;
        syncPerlerLayerBounds (oldFocus);
        repaint();
    }
}

bool ModuleWorkspace::isModuleTopmostAmongModules (const ModulePanel& panel) const noexcept
{
    if (panel.getModuleType() == ModuleType::virtuPet || panel.getParentComponent() != this)
        return false;

    for (int i = getNumChildComponents() - 1; i >= 0; --i)
    {
        const auto* child = getChildComponent (i);
        if (child == &panel)
            return true;

        if (const auto* mp = dynamic_cast<const ModulePanel*> (child))
        {
            if (mp->getModuleType() != ModuleType::virtuPet)
                return false;
        }
    }

    return false;
}

void ModuleWorkspace::collectToyExclusionRects (const juce::Component& targetSpace,
                                                std::vector<juce::Rectangle<int>>& out) const
{
    auto pushLocal = [&] (const juce::Rectangle<int>& localRect)
    {
        if (localRect.isEmpty())
            return;
        const auto mapped = targetSpace.getLocalArea (this, localRect);
        if (! mapped.isEmpty())
            out.push_back (mapped);
    };

    if (palettePanel != nullptr && palettePanel->isVisible()
        && ! palettePanel->isFloating()
        && palettePanel->getParentComponent() == this)
    {
        pushLocal (palettePanel->getBounds());
    }

    if (toolbarBackdrop != nullptr && toolbarBackdrop->isVisible())
        pushLocal (toolbarBackdrop->getBounds());

    if (gainPopupBackdrop != nullptr && gainPopupBackdrop->isVisible() && !gainPopupBackdrop->external)
        pushLocal (gainPopupBackdrop->getBounds());

    for (int i = 0; i < getNumChildComponents(); ++i)
    {
        const auto* child = getChildComponent (i);
        if (child != nullptr && child->isVisible()
            && dynamic_cast<const VirtuPetConfirmOverlay*> (child) != nullptr)
        {
            pushLocal (child->getBounds());
        }
    }
}

ModulePanel& ModuleWorkspace::addModule(std::unique_ptr<ModulePanel> panel, bool autoPosition)
{
    return insertModule (std::move (panel), autoPosition, autoPosition);
}

ModulePanel& ModuleWorkspace::insertModule (std::unique_ptr<ModulePanel> panel, bool autoPosition,
                                            bool floatIfRequired)
{
    jassert(panel != nullptr);
    auto* raw = panel.get();
    const bool autoPopOutNow = raw->requiresAlwaysFloating()
                               && floatIfRequired
                               && onModulePopOutRequested != nullptr;
    const juce::ValueTree beforeUndo = (! suspendNotifications && ! undoSuspended_ && ! autoPopOutNow)
                                           ? saveLayoutTree() : juce::ValueTree();

    if (raw->getModuleId().isEmpty())
        raw->setModuleId(juce::String(nextIdCounter++));

    addAndMakeVisible(*raw);
    hookPanel(*raw);

    if (autoPosition || raw->getBounds().isEmpty())
    {
        // 优先使用具体模块在构造函数里声明的默认大小
        //   (setDefaultSize)，而非全局统一的 320×220；这样每种模块第一次
        //   被加入就能回复到用户期望的尺寸（比如 Spectrum 6×4 大格→384×256）。
        const int w = juce::jmax(raw->getMinWidth(),  raw->getDefaultWidth());
        const int h = juce::jmax(raw->getMinHeight(), raw->getDefaultHeight());
        auto slot = findNextSlot(w, h);
        if (raw->usesCustomFramelessChrome())
        {
            auto canvas = getCanvasArea();
            const int sx = juce::roundToInt ((double) slot.getX() / (double) gridSize) * gridSize;
            const int sy = juce::roundToInt ((double) slot.getY() / (double) gridSize) * gridSize;
            const int cx = juce::jlimit (canvas.getX(), juce::jmax (canvas.getX(), canvas.getRight()  - w), sx);
            const int cy = juce::jlimit (canvas.getY(), juce::jmax (canvas.getY(), canvas.getBottom() - h), sy);
            raw->setBounds ({ cx, cy, w, h });
        }
        else
        {
            raw->setBounds(snapRect(slot));
        }
    }

    modules.add(panel.release());
    raw->toFront(false);

    // 新模块会冒到最顶，把图片/宠物抬回来（图片永远在模块之上）
    raisePerlerLayersAboveModules();

    if (autoPopOutNow)
    {
        // 永久脱离态模块（如 Winamp）：插入瞬间直接以独立置顶浮窗弹出，绝不留在主工作区
        popOutModule (*raw);
        if (onModuleAdded)
            onModuleAdded (*raw);
        return *raw;
    }

    captureResizeReference();
    notifyLayoutChanged();
    if (beforeUndo.isValid())
        recordUndoStep (beforeUndo, saveLayoutTree(),
                        y2k::trf ("Add {0}", y2k::tr (raw->getTitleText())), {}, true);

    // 通知外部订阅者（如新手引导检测 VirtuPet 模块已添加）
    if (onModuleAdded)
        onModuleAdded (*raw);

    return *raw;
}

ModulePanel* ModuleWorkspace::addModuleByType(ModuleType t)
{
    if (factory == nullptr)
    {
        jassertfalse;
        return nullptr;
    }
    auto panel = factory(t);
    if (panel == nullptr)
        return nullptr;
    return &addModule(std::move(panel));
}

void ModuleWorkspace::removeModule(ModulePanel& panel)
{
    for (int i = modules.size(); --i >= 0;)
    {
        if (modules.getUnchecked(i) == &panel)
        {
            // 若该模块控制面板正处于滑块拖拽中，在面板仍完整存活时先关闭以安全落盘/清理拖拽态
            panel.setControlPanelOpen (false);

            const juce::ValueTree beforeUndo = (! suspendNotifications && ! undoSuspended_)
                                                   ? saveLayoutTree() : juce::ValueTree();
            const juce::String title = panel.getTitleText();
            const bool hadFocus = panel.hasKeyboardFocus (true);

            pureMeterStretch_.moduleBounds.erase (&panel);
            modules.remove(i);  // OwnedArray 会自动 delete
            captureResizeReference();
            repaint();
            notifyLayoutChanged();

            if (beforeUndo.isValid())
                recordUndoStep (beforeUndo, saveLayoutTree(),
                                y2k::trf ("Delete {0}", y2k::tr (title)), {}, true);

            // 若被删模块刚持有焦点，将焦点收回到工作区，确保立刻按 Ctrl+Z 即可撤回
            if ((hadFocus || juce::Component::getCurrentlyFocusedComponent() == nullptr) && isShowing())
                grabKeyboardFocus();
            return;
        }
    }
}

// ----------------------------------------------------------
// 模块弹出 / 停靠
// ----------------------------------------------------------
void ModuleWorkspace::setPopOutEnabled(bool enabled)
{
    if (popOutEnabled_ == enabled)
        return;
    popOutEnabled_ = enabled;
    // 同步更新所有已存在模块的按钮可见性
    for (auto* m : modules)
        m->setPopOutEnabled(enabled);
}

ModulePanel* ModuleWorkspace::popOutModule(ModulePanel& panel, bool manuallyDetached)
{
    for (int i = modules.size(); --i >= 0;)
    {
        if (modules.getUnchecked(i) == &panel)
        {
            if (maximizedPanel.getComponent() == &panel)
                maximizedPanel = nullptr;

            // 保存模块在 workspace 中的原始位置（供 dockModule 还原；隐藏态下优先取未拉伸的常规坐标）
            auto savedBounds = panel.getBounds();
            if (pureMeterStretch_.active)
            {
                auto it = pureMeterStretch_.moduleBounds.find (&panel);
                if (it != pureMeterStretch_.moduleBounds.end())
                {
                    savedBounds = it->second;
                    pureMeterStretch_.moduleBounds.erase (it);
                }
            }
            // 从 OwnedArray 取出但不 delete
            auto* raw = modules.removeAndReturn(i);
            jassert(raw == &panel);
            juce::ignoreUnused(raw);

            const bool effectiveManual = panel.requiresAlwaysFloating() ? true : manuallyDetached;
            panel.setManuallyDetached (effectiveManual);

            // ★ 记录脱离态（含模块类型与脱离来源），供 saveFloatingModulesTree 持久化。
            // 若这是布局恢复流程中的再次 popOut，同一 moduleId 的 screenBounds
            // 已由 loadFloatingModulesFromTree 读入；这里必须保留它，不能用脱离瞬间的
            // workspace bounds 覆盖掉用户上次退出前的浮动窗口屏幕坐标。
            auto existingState = floatingModuleStates_.find(panel.getModuleId());
            juce::Rectangle<int> existingScreenBounds;
            juce::ValueTree existingModuleState;
            bool existingAlwaysOnTop = true;
            if (existingState != floatingModuleStates_.end())
            {
                existingScreenBounds = existingState->second.screenBounds;
                existingModuleState  = existingState->second.moduleState;
                existingAlwaysOnTop  = existingState->second.alwaysOnTop;
            }
            if (panel.requiresAlwaysFloating())
                existingAlwaysOnTop = true;
            if (!existingModuleState.isValid())
                existingModuleState = panel.savePersistentState();
            floatingModuleStates_[panel.getModuleId()] = {
                panel.getModuleType(), savedBounds, existingScreenBounds, existingModuleState, effectiveManual, existingAlwaysOnTop };

            captureResizeReference();
            repaint();
            notifyLayoutChanged();
            syncUndoBaseline();

            // 通知 Editor 创建浮动窗口
            if (onModulePopOutRequested)
                onModulePopOutRequested(&panel, savedBounds);

            return &panel;
        }
    }
    jassertfalse;  // 模块不在 modules 中
    return nullptr;
}

void ModuleWorkspace::dockModule(ModulePanel& panel, juce::Rectangle<int> savedBounds)
{
    // 永久脱离态模块（如 Winamp）严禁停靠回主工作区，纵深防御直接拦截
    if (panel.requiresAlwaysFloating())
        return;

    // 重新挂载到 workspace 子组件树
    addAndMakeVisible(panel);
    hookPanel(panel);

    // 恢复原始位置与尺寸，并 clamp 到当前 canvas 内（防止窗口大小变化后越界）
    auto canvas = getCanvasArea();
    auto clamped = savedBounds;
    if (panel.usesCustomFramelessChrome() && panel.getWidth() > 0 && panel.getHeight() > 0)
        clamped.setSize (panel.getWidth(), panel.getHeight());
    else if (! canvas.isEmpty())
    {
        if (clamped.getWidth() > canvas.getWidth())
            clamped.setWidth (juce::jmax (1, canvas.getWidth()));
        if (clamped.getHeight() > canvas.getHeight())
            clamped.setHeight (juce::jmax (1, canvas.getHeight()));
    }
    if (clamped.getRight() > canvas.getRight())
        clamped.setX(juce::jmax(canvas.getX(), canvas.getRight() - clamped.getWidth()));
    if (clamped.getBottom() > canvas.getBottom())
        clamped.setY(juce::jmax(canvas.getY(), canvas.getBottom() - clamped.getHeight()));
    clamped.setX(juce::jmax(canvas.getX(), clamped.getX()));
    clamped.setY(juce::jmax(canvas.getY(), clamped.getY()));
    if (panel.usesCustomFramelessChrome())
    {
        const int sx = juce::roundToInt ((double) clamped.getX() / (double) gridSize) * gridSize;
        const int sy = juce::roundToInt ((double) clamped.getY() / (double) gridSize) * gridSize;
        clamped.setPosition (juce::jlimit (canvas.getX(), juce::jmax (canvas.getX(), canvas.getRight()  - clamped.getWidth()),  sx),
                             juce::jlimit (canvas.getY(), juce::jmax (canvas.getY(), canvas.getBottom() - clamped.getHeight()), sy));
        panel.setBounds (clamped);
    }
    else if (clamped == savedBounds)
    {
        // 已在画布内的预吸附目标（例如拖入自动停靠或未越界的原槽位）保持逐像素精确落位
        panel.setBounds (clamped);
    }
    else
    {
        auto snapped = snapRect (clamped);
        if (! canvas.isEmpty())
        {
            snapped.setWidth  (juce::jmin (snapped.getWidth(),  juce::jmax (1, canvas.getWidth())));
            snapped.setHeight (juce::jmin (snapped.getHeight(), juce::jmax (1, canvas.getHeight())));
            snapped.setX (juce::jlimit (canvas.getX(), juce::jmax (canvas.getX(), canvas.getRight()  - snapped.getWidth()),  snapped.getX()));
            snapped.setY (juce::jlimit (canvas.getY(), juce::jmax (canvas.getY(), canvas.getBottom() - snapped.getHeight()), snapped.getY()));
        }
        panel.setBounds (snapped);
    }

    modules.add(&panel);
    panel.toFront(false);

    // dock 回来的模块会冒到最顶，把图片/宠物抬回来
    raisePerlerLayersAboveModules();

    // dock 后模块回到嵌入态，更新按钮外观与脱离来源标记
    panel.onFloatingDragMove = nullptr;
    panel.onFloatingDragEnd  = nullptr;
    panel.setManuallyDetached (false);
    panel.setFloating(false);
    panel.setPopOutEnabled(popOutEnabled_);

    // ★ Bug3修复：从脱离态记录中移除
    floatingModuleStates_.erase(panel.getModuleId());

    // v2.9.6：dock 后不再强制置顶 Milkdrop（Editor GL 按 z 序合成，旧 hack 已移除）。

    captureResizeReference();
    repaint();
    notifyLayoutChanged();
    syncUndoBaseline();
}

// ----------------------------------------------------------
// 清空所有模块 + 拼豆贴画（用于布局预设切换）
//   · 不触发 onLayoutChanged：切换过程由外部负责重新填充，避免中间态
//     把"空布局"错误写回 Processor 的 savedLayoutXml
// ----------------------------------------------------------
void ModuleWorkspace::clearAllModules()
{
    pendingPreChangeTree_ = juce::ValueTree();
    clearPureMeterStretchBackup();
    invalidateResizeReference();

    // OwnedArray 析构时会自动 delete 每个 ModulePanel；先在面板仍存活时静默收起抽屉，避免析构中途触发提交
    {
        const juce::ScopedValueSetter<bool> suspendUndo (undoSuspended_, true);
        for (int i = modules.size(); --i >= 0;)
        {
            if (auto* m = modules.getUnchecked (i))
                m->setControlPanelOpen (false);
            modules.remove (i);
        }
    }

    // 注意：不清空 floatingModuleStates_。
    //   脱离态模块独立于布局管理 —— stick 切换 / 预设重建 canvas 时，
    //   浮动窗口必须继续存在，不能因为清空 canvas 就把它们的记录一并丢掉。

    // 同步清理拼豆贴画：先清 layer（子 Component）再清数据结构，避免 layer->img 野指针
    perlerLayers.clear();
    perlerImages.clear();
    focusedPerlerIdx   = -1;
    draggingPerlerIdx  = -1;
    resizingPerlerIdx  = -1;
    activeResizeHandle = ResizeHandle::none;
    repaint();
}

// ----------------------------------------------------------
// 自动流式布局（按 2 列）
// ----------------------------------------------------------
void ModuleWorkspace::autoLayout()
{
    auto canvas = getCanvasArea();
    const int cols = 2;
    const int colGap = gridSize;
    const int rowGap = gridSize;
    const int cellW = (canvas.getWidth() - colGap * (cols - 1)) / cols;

    int row = 0;
    int col = 0;
    int rowTop = canvas.getY();
    int currentRowHeight = 0;

    for (auto* m : modules)
    {
        const int w = juce::jmax(m->getMinWidth(), cellW);
        // 模块高度优先走自己的 default，既保留各模块的设计比例
        //  （如 Phase 6×3 vs Spectrum 6×4），又避免统一高度造成视觉高矮不一。
        const int h = juce::jmax(m->getMinHeight(), m->getDefaultHeight());

        if (col >= cols)
        {
            col = 0;
            ++row;
            rowTop += currentRowHeight + rowGap;
            currentRowHeight = 0;
        }

        int x = canvas.getX() + col * (cellW + colGap);
        int y = rowTop;
        m->setBounds(snapRect({ x, y, w, h }));

        currentRowHeight = juce::jmax(currentRowHeight, h);
        ++col;
    }
    captureResizeReference();
}

// ----------------------------------------------------------
// 添加模块菜单（双击 / 右键空白区触发）
// ----------------------------------------------------------
void ModuleWorkspace::showAddMenu(juce::Point<int> anchorScreenPos,
                                   juce::Point<int> placeAtCanvasPos,
                                   const juce::Array<ModuleType>& enabledOnlyTypes,
                                   std::function<void()> onMenuClosed,
                                   ModulePanel* sourcePanel)
{
    const auto placement = placeAtCanvasPos == juce::Point<int> (-1, -1)
                         ? AddPlacement::fillLargest : AddPlacement::atPoint;
    showAddMenu (placement, anchorScreenPos, placeAtCanvasPos, enabledOnlyTypes, std::move (onMenuClosed), sourcePanel);
}

void ModuleWorkspace::showAddMenu (AddPlacement placement, juce::Point<int> anchorScreenPos,
                                   juce::Point<int> placeAtCanvasPos,
                                   const juce::Array<ModuleType>& enabledOnlyTypes,
                                   std::function<void()> onMenuClosed,
                                   ModulePanel* sourcePanel)
{
    juce::PopupMenu m;
    const bool hasRestore = enabledOnlyTypes.isEmpty() && addRestoreInterfaceItem (m);
    if (sourcePanel && sourcePanel->getModuleType() == ModuleType::milkdrop)
    {
        if (auto* md = dynamic_cast<MilkdropModule*> (sourcePanel))
            md->addWaveStyleMenu (m);
        sourcePanel->addAccentMenu (m);
        m.addSeparator();
    }
    m.setLookAndFeel(&getLookAndFeel());

    if (isLayoutLocked() || minimalMode_ || addMenuOpen_ || getCanvasArea().isEmpty())
    {
        if (onMenuClosed) onMenuClosed();
        return;
    }
    addMenuOpen_ = true;
    hoverPreviewBounds_ = {};
    if (canvasAddButton_ && canvasAddButton_->hasKeyboardFocus (false))
    {
        juce::Component::SafePointer<CanvasAddButton> button (canvasAddButton_.get());
        onMenuClosed = [button, onMenuClosed]
        {
            if (onMenuClosed) onMenuClosed();
            if (button == nullptr) return;
            button->refresh();
            if (button->isShowing()) button->grabKeyboardFocus();
        };
    }
    if (canvasAddButton_) canvasAddButton_->setVisible (false);
    const auto canvas = getCanvasArea();
    fillAvailableSpace_ = placement != AddPlacement::atPoint;
    hoverPreviewPos = placeAtCanvasPos;
    juce::Rectangle<int> reference;
    if (placement == AddPlacement::fillLargest)
    {
        const auto spaces = y2k::canvas::spaces (canvas, canvasObstacles (false));
        const auto room = y2k::canvas::buttonRegion (spaces, { 1, 1 }, {}, false);
        hoverPreviewPos = (room.isEmpty() ? canvas : room).getCentre();
        reference = y2k::canvas::place (canvas, spaces, hoverPreviewPos,
            getDefaultSizeForType (ModuleType::spectrum), { 128, 96 }, gridSize).bounds;
    }

    // 预测量菜单宽度：沿用 AddMenuItemComponent::getIdealSize 的 LookAndFeel 路径，
    //   对每个条目算一次理想宽度取最大，再加上 popup 左右 border 与 minimumWidth 兜底。
    //   这样我们就能精准把菜单的某个角钉在鼠标点上。
    auto& lfRef            = getLookAndFeel();
    const int menuMinWidth = 160;
    int maxItemW = menuMinWidth;
    if (hasRestore)
    {
        int iw = 0, ih = 0;
        lfRef.getIdealPopupMenuItemSize (y2k::tr ("Restore Interface"), false, 22, iw, ih);
        maxItemW = juce::jmax (maxItemW, iw);
    }

    // The menu is asynchronous. Recheck instance limits on commit.
    // ------------------------------------------------------------
    // VST3 运行时限制：电子宠物与 Winamp 播放器模块仅在 Standalone 中可用，
    //   在 VST3/AU 插件形态下从菜单中排除。
    //   使用运行时检测而非编译期 #if，因为 JUCE NMake 共享代码
    //   同时定义 JucePlugin_Build_VST3=1 和
    //   JucePlugin_Build_Standalone=1，编译期宏无法区分。
    // ------------------------------------------------------------
    const bool isPluginHost = !juce::JUCEApplicationBase::isStandaloneApp();

    auto isTypeAllowedInCurrentHost = [isPluginHost](ModuleType t) -> bool
    {
        if (t == ModuleType::virtuPet || t == ModuleType::winampPlayer)
            return !isPluginHost;
        return true;
    };

    for (int i = 0; i < availableTypes.size(); ++i)
    {
        const auto t = availableTypes[i];
        if (!isTypeAllowedInCurrentHost(t))
            continue;
        const bool passesWhitelist = enabledOnlyTypes.isEmpty()
                                  || enabledOnlyTypes.contains (t);
        const bool underInstanceLimit = canAddType (t);
        const bool itemOk = passesWhitelist && underInstanceLimit;

        juce::PopupMenu::Item item (getModuleDisplayName (t));
        item.itemID = i + 1;
        item.isEnabled = itemOk;
        item.customComponent = new AddMenuItemComponent (*this, t, getModuleDisplayName (t), itemOk);
        m.addItem (std::move (item));

        int iw = 180, ih = 22;
        lfRef.getIdealPopupMenuItemSize (getModuleDisplayName (t), false, 22, iw, ih);
        maxItemW = juce::jmax (maxItemW, iw);
    }

    // 悬停提示总开关 + 恢复原布局 + 导出音乐视频入口（新手引导的白名单菜单里不出现，避免干扰引导步骤）
    static constexpr int kExportVideoMenuItemId      = 9997;
    static constexpr int kRestorePrePresetMenuItemId = 9995;
    if (enabledOnlyTypes.isEmpty())
    {
        const bool canRestorePrePreset = (onCanRestorePrePresetLayout && onCanRestorePrePresetLayout()
                                          && onRestorePrePresetLayoutClicked != nullptr);
        if (canRestorePrePreset || onOpenExportVideoClicked)
            m.addSeparator();

        if (canRestorePrePreset)
        {
            const juce::String restoreText = y2k::tr ("Restore Pre-Preset Layout");
            juce::PopupMenu::Item restoreItem (restoreText);
            restoreItem.itemID = kRestorePrePresetMenuItemId;
            m.addItem (std::move (restoreItem));

            int iw = 180, ih = 22;
            lfRef.getIdealPopupMenuItemSize (restoreText, false, 22, iw, ih);
            maxItemW = juce::jmax (maxItemW, iw);
        }

        if (onOpenExportVideoClicked)
        {
            const juce::String exportText = y2k::tr ("Export Video (MP4)...");
            juce::PopupMenu::Item exportItem (exportText);
            exportItem.itemID = kExportVideoMenuItemId;
            m.addItem (std::move (exportItem));

            int iw = 180, ih = 22;
            lfRef.getIdealPopupMenuItemSize (exportText, false, 22, iw, ih);
            maxItemW = juce::jmax (maxItemW, iw);
        }

        const juce::String tipsText ("Show Hover Tips");
        m.addSeparator();
        m.addItem (kAlignmentGuidesMenuItemId, y2k::tr ("Show alignment guides"), true, gridOverlayVisible);
        {
            juce::PopupMenu::Item tipsItem (tipsText);
            tipsItem.itemID   = kHoverTipsMenuItemId;
            tipsItem.isTicked = y2k::help::isEnabled();
            m.addItem (std::move (tipsItem));

            int iw = 180, ih = 22;
            lfRef.getIdealPopupMenuItemSize (tipsText, false, 22, iw, ih);
            maxItemW = juce::jmax (maxItemW, iw);
        }
    }

    auto options = juce::PopupMenu::Options()
        .withMinimumWidth (menuMinWidth)
        // 目标组件用 workspace 自身（而不是顶层窗口）：
        //   · 与 workspace 同级/同屏，菜单的 DPI 缩放与锚点都更自然；
        //   · 让 PinkXP::getInWindowMenuHost 能从它一路向上找到 Editor 的 GL 表面，
        //     伪全屏铺满整屏时把菜单挂进窗口内绘制（避免被主窗口表面压住）。
        //   targetArea 紧接着会被 withTargetScreenArea 覆盖，不受影响。
        .withTargetComponent (*this);

    // Popup 左右边框（LookAndFeel 会把它加在菜单宽度两侧）
    const int popupBorder = lfRef.getPopupMenuBorderSizeWithOptions (options);
    // 估算菜单总宽度（保守地多留 4px，避免极端字体下四舍五入偏差）
    const int estimatedMenuW = juce::jmax (menuMinWidth, maxItemW + popupBorder * 2) + 4;

    // A canvas click always anchors the menu, even when the module will
    // fill that gap. Only Presets has no canvas anchor and can move aside.
    auto edge = anchorScreenPos;
    bool menuOnLeft = hoverPreviewPos.x > canvas.getCentreX();
    if (placement == AddPlacement::fillLargest)
    {
        edge = localPointToGlobal (hoverPreviewPos);
        const auto target = reference.isEmpty() ? canvas : reference;
        const int left = target.getX() - canvas.getX();
        const int right = canvas.getRight() - target.getRight();
        if (juce::jmax (left, right) >= estimatedMenuW)
        {
            menuOnLeft = left > right;
            edge = localPointToGlobal (juce::Point<int> (menuOnLeft ? target.getX() : target.getRight(), target.getCentreY()));
        }
    }
    const juce::Rectangle<int> targetArea {
        menuOnLeft ? edge.x - estimatedMenuW : edge.x, edge.y - 1, estimatedMenuW, 1 };

    // The preview avoidance offset can put the target rectangle on another
    // display. Select the display from the actual click before positioning.
    options = PinkXP::withFullScreenMenuArea (
        options.withDisplayAnchor ({ anchorScreenPos.x, anchorScreenPos.y, 1, 1 })
               .withTargetScreenArea (targetArea)
               .withDeletionCheck (*this), *this);
    juce::Component::SafePointer<ModuleWorkspace> safeWs (this);

    // Keep the actual clicked panel, even if the preview is snapped to
    // another panel or the workspace moves while the popup is open.
    juce::Component::SafePointer<ModulePanel> origin (sourcePanel);
    const auto localPoint = origin ? origin->getLocalPoint (nullptr, anchorScreenPos) : juce::Point<int>();
    m.showMenuAsync(options, [safeWs, enabledOnlyTypes, onMenuClosed, origin, localPoint](int result)
    {
        auto* self = safeWs.getComponent();
        if (self == nullptr)
            return;

        self->addMenuOpen_ = false;
        // 无论用户是选中了某项还是取消菜单，都清除 hover 预览
        if (self->hoverPreviewActive)
        {
            self->hoverPreviewActive = false;
            self->repaint();
        }

        if (result <= 0)
        {
            if (onMenuClosed) onMenuClosed();
            return;
        }

        if (result == kRestorePrePresetMenuItemId)
        {
            if (self->onRestorePrePresetLayoutClicked)
                self->onRestorePrePresetLayoutClicked();
            return;
        }

        if (result == kExportVideoMenuItemId)
        {
            if (self->onOpenExportVideoClicked)
                self->onOpenExportVideoClicked();
            return;
        }

        if (result == kAlignmentGuidesMenuItemId)
        {
            self->setGridOverlayVisible (! self->isGridOverlayVisible());
            return;
        }
        if (result == kHoverTipsMenuItemId)
        {
            y2k::help::setEnabled (! y2k::help::isEnabled());
            return;
        }

        const int idx = result - 1;
        if (idx < 0 || idx >= self->availableTypes.size())
            return;

        const auto type = self->availableTypes[idx];
        if (! enabledOnlyTypes.isEmpty() && ! enabledOnlyTypes.contains (type))
        {
            if (onMenuClosed) onMenuClosed();
            return;
        }
        const auto preview = self->hoverPreviewType == type ? self->hoverPreviewBounds_ : juce::Rectangle<int>();
        self->commitCanvasAdd (type, preview, onMenuClosed, origin.getComponent(), localPoint);
    });
}

bool ModuleWorkspace::canAddType (ModuleType t) const
{
    if (isLayoutLocked() || minimalMode_ || factory == nullptr || ! availableTypes.contains (t))
        return false;
    if ((isPluginHostMode() || ! juce::JUCEApplicationBase::isStandaloneApp())
        && (t == ModuleType::virtuPet || t == ModuleType::winampPlayer))
        return false;
    // A second projectM GL context is unsafe. Detached players count, too.
    if (t == ModuleType::milkdrop || t == ModuleType::winampPlayer)
    {
        for (auto* panel : modules)
            if (panel->getModuleType() == t) return false;
        for (const auto& entry : floatingModuleStates_)
            if (entry.second.type == t) return false;
    }
    return true;
}

void ModuleWorkspace::layoutAddPreview (ModuleType t)
{
    hoverPreviewType = t;
    hoverPreviewBounds_ = {};
    const auto minIt = hoverMinSize_.find ((int) t);
    if (minIt == hoverMinSize_.end()) return;
    const auto size = getDefaultSizeForType (t);
    const auto canvas = getCanvasArea();
    const bool stage = t == ModuleType::virtuPet || t == ModuleType::winampPlayer;
    if (stage && onModulePopOutRequested)
    {
        // An independent pet/player window never needs to displace a meter.
        auto r = juce::Rectangle<int> (size.x, size.y).withCentre (hoverPreviewPos);
        const auto snapped = snapRect (r);
        r.setPosition (juce::jlimit (canvas.getX(), juce::jmax (canvas.getX(), canvas.getRight() - size.x), snapped.getX()),
                       juce::jlimit (canvas.getY(), juce::jmax (canvas.getY(), canvas.getBottom() - size.y), snapped.getY()));
        hoverPreviewBounds_ = r;
        return;
    }
    if (fillAvailableSpace_)
        hoverPreviewBounds_ = y2k::canvas::place (canvas, y2k::canvas::spaces (canvas, canvasObstacles (false)),
            hoverPreviewPos, size, minIt->second, gridSize, stage).bounds;
    else
        hoverPreviewBounds_ = y2k::canvas::placeAtPoint (canvas, hoverPreviewPos, size, minIt->second, gridSize, stage);
}

void ModuleWorkspace::commitCanvasAdd (ModuleType t, juce::Rectangle<int> expected,
                                       const std::function<void()>& onCancel,
                                       ModulePanel* source, juce::Point<int> localPoint)
{
    if (! canAddType (t)) { if (onCancel) onCancel(); return; }
    // The guarded snapshot factory gives us exact defaults and minima even
    // when choosing with the keyboard without first hovering a menu item.
    (void) getHoverPreviewImage (t);
    const auto box = hoverPreviewBounds_;
    // A resize or a layout change while the popup was open must never
    // silently place a module somewhere other than the previewed bounds.
    if (box.isEmpty() || (! expected.isEmpty() && box != expected))
    {
        if (box.isEmpty()) showStatusToast (y2k::tr ("Enlarge the window to fit this module."));
        if (onCancel) onCancel();
        return;
    }
    // Commit the preview without any second placement search or confirmation.
    auto panel = factory (t);
    if (! panel) { if (onCancel) onCancel(); return; }
   #if defined(Y2K_PETJAM_INTEGRATED)
    if (source && source->getModuleType() != ModuleType::virtuPet)
        if (auto* pet = dynamic_cast<VirtuPetModule*> (panel.get()); pet && pet->isInEggPhase())
            pet->eggPlacement = { source, localPoint };
   #else
    juce::ignoreUnused (source, localPoint);
   #endif
    panel->setBounds (box);
    insertModule (std::move (panel), false, true);
}

// ----------------------------------------------------------
// getDefaultSizeForType —— 纯静态表查取各模块默认尺寸（零构造、零副作用、
//   可安全在绘制/悬停脏区计算路径调用；缓存中若已由消息线程快照写入精确尺寸则优先复用）
// ----------------------------------------------------------
juce::Point<int> ModuleWorkspace::getDefaultSizeForType (ModuleType t)
{
    const int key = (int) t;

    auto it = hoverPreviewSizeCache.find (key);
    if (it != hoverPreviewSizeCache.end())
        return it->second;

    juce::Point<int> sz { 320, 220 };
    switch (t)
    {
        case ModuleType::loudness:         sz = { 320, 256 }; break;
        case ModuleType::oscilloscope:     sz = { 384, 256 }; break;
        case ModuleType::spectrum:         sz = { 384, 256 }; break;
        case ModuleType::phase:            sz = { 320, 192 }; break;
        case ModuleType::dynamics:         sz = { 384, 256 }; break;
        case ModuleType::lufsRealtime:
        case ModuleType::truePeak:
        case ModuleType::oscilloscopeWave:
        case ModuleType::phaseCorrelation:
        case ModuleType::phaseBalance:
        case ModuleType::dynamicsMeters:
        case ModuleType::dynamicsDr:
        case ModuleType::dynamicsCrest:    sz = { 320, 224 }; break;
        case ModuleType::waveform:         sz = { 384, 256 }; break;
        case ModuleType::vuMeter:          sz = { 320, 220 }; break;
        case ModuleType::spectrogram:      sz = { 384, 224 }; break;
        case ModuleType::spectrogram3d:    sz = { 384, 256 }; break;
        case ModuleType::stereoField:      sz = { 320, 220 }; break;
        case ModuleType::stereoMap:        sz = { 384, 240 }; break;
        case ModuleType::virtuPet:         sz = VirtuPetModule::computeStageSizeForScale (1); break;
        case ModuleType::milkdrop:         sz = { 400, 300 }; break;
        case ModuleType::tempoKey:         sz = { 352, 200 }; break;
        case ModuleType::recorder:         sz = { 300, 228 }; break;
        case ModuleType::systemMonitor:    sz = { 384, 240 }; break;
        case ModuleType::utility:          sz = { 304, 288 }; break;
        case ModuleType::wovenScope:       sz = { 460, 150 }; break;
        case ModuleType::harmonicRoll:     sz = { 600, 300 }; break;
        case ModuleType::visualStage:      sz = { 420, 320 }; break;
        case ModuleType::winampPlayer:     sz = { 275, 348 }; break;
        case ModuleType::trackCard:        sz = { 420, 146 }; break;
        case ModuleType::liquidChrome:
        case ModuleType::stereoSpeakers:   sz = { 460, 258 }; break;
        default:                           sz = { 320, 220 }; break;
    }

    return sz;
}

const juce::Image& ModuleWorkspace::findCachedHoverPreviewImage (ModuleType t) const noexcept
{
    static const juce::Image emptyImg;
    auto it = hoverPreviewCache.find ((int) t);
    if (it != hoverPreviewCache.end() && it->second.isValid())
        return it->second;
    return emptyImg;
}

// ----------------------------------------------------------
// getHoverPreviewImage —— 仅在消息线程按需构造纯软件（SoftwareImageType）
//   空态快照并缓存：
//   · 严禁在 OpenGL 渲染线程内调用 factory 或 Direct2D createComponentSnapshot
//     （否则在无 COM 的 GL 线程构造 Winamp/Milkdrop/Direct2DImageType 会偶发崩溃）；
//   · 显式分配 juce::SoftwareImageType() 并 paintEntireComponent，100% 避开 Direct2D。
// ----------------------------------------------------------
const juce::Image& ModuleWorkspace::getHoverPreviewImage (ModuleType t)
{
    static const juce::Image emptyImg;

    if (factory == nullptr) return emptyImg;

    const int key = (int) t;

    // 仅允许消息线程执行模块构造与快照烘焙；GL 渲染线程仅读缓存
    auto* mm = juce::MessageManager::getInstanceWithoutCreating();
    if (mm == nullptr || ! mm->isThisTheMessageThread())
        return emptyImg;

    // Lay out the temporary panel at the final size. Stretching a thumbnail
    // of its default size would also stretch its title and controls. Only
    // scale the raster uniformly on larger displays, up to a 2 MP buffer.
    const auto rasterSize = [] (juce::Rectangle<int> bounds)
    {
        const auto area = (double) bounds.getWidth() * bounds.getHeight();
        const auto scale = area > 2073600.0 ? std::sqrt (2073600.0 / area) : 1.0;
        return juce::Point<int> (juce::jmax (1, juce::roundToInt (bounds.getWidth() * scale)),
                                 juce::jmax (1, juce::roundToInt (bounds.getHeight() * scale)));
    };
    layoutAddPreview (t);
    auto it = hoverPreviewCache.find (key);
    if (it != hoverPreviewCache.end() && it->second.isValid()
        && it->second.getBounds().getBottomRight() == rasterSize (hoverPreviewBounds_))
        return it->second;

    // 懒构造（带 buildingHoverPreview_ 与 ScopedSuppress 守卫，跳过 Milkdrop 全局置位、
    // Winamp 磁盘配置/自动播、以及 TrackCard/Notes 粘性备份主实例注册与读写）
    const juce::ScopedValueSetter<bool> previewGuard (buildingHoverPreview_, true);
    y2k::ui::ModuleStickyBackup::ScopedSuppress stickyPreviewSuppress;
    auto panel = factory (t);
    if (panel == nullptr) return emptyImg;

    hoverPreviewSizeCache[key] = { juce::jmax (1, panel->getDefaultWidth()),
                                   juce::jmax (1, panel->getDefaultHeight()) };
    hoverMinSize_[key] = { panel->getMinWidth(), panel->getMinHeight() };
    layoutAddPreview (t);
    if (hoverPreviewBounds_.isEmpty()) return emptyImg;
    const auto imageSize = rasterSize (hoverPreviewBounds_);
    const int w = hoverPreviewBounds_.getWidth();
    const int h = hoverPreviewBounds_.getHeight();

    if (panel->getModuleId().isEmpty())
        panel->setModuleId ("preview");

    panel->setLookAndFeel (&getPinkXPLookAndFeel());
    panel->setBounds (0, 0, w, h);
    panel->sendLookAndFeelChange();

    // 显式创建纯 CPU SoftwareImageType 位图并递归绘制：
    //   严禁调用省略 ImageType 的 createComponentSnapshot（Windows JUCE 8 默认走 Direct2DImageType，
    //   不仅慢且在 GL 合成回读时可能触发 Direct2DPixelData 空指针崩溃）。
    panel->setSoftwarePaintTarget (true);
    juce::Image snapshot (juce::Image::ARGB, imageSize.x, imageSize.y, true, juce::SoftwareImageType());
    {
        juce::Graphics sg (snapshot);
        if (imageSize.x != w || imageSize.y != h)
            sg.addTransform (juce::AffineTransform::scale ((float) imageSize.x / w, (float) imageSize.y / h));
        panel->paintEntireComponent (sg, true);
    }
    panel->setSoftwarePaintTarget (false);

    panel->setLookAndFeel (nullptr);

    // Keep at most one large preview across all module types.
    if (imageSize.x * imageSize.y > 256 * 1024)
        for (auto prev = hoverPreviewCache.begin(); prev != hoverPreviewCache.end();)
        {
            if (prev->second.getWidth() * prev->second.getHeight() > 256 * 1024)
                prev = hoverPreviewCache.erase (prev);
            else
                ++prev;
        }
    return hoverPreviewCache.insert_or_assign (key, std::move (snapshot)).first->second;
}

// ----------------------------------------------------------
// 添加模块菜单 hover 预览状态更新
//   由 AddMenuItemComponent::mouseEnter/mouseExit 在消息线程调用。
//   · active=true  → 先在消息线程预烘焙纯软件快照缓存，再触发局部 repaint
//   · active=false → 清除预览
// ----------------------------------------------------------
void ModuleWorkspace::setAddMenuHoverPreview (bool active, ModuleType t)
{
    if (! addMenuOpen_) return;
    if (active && hoverPreviewActive && hoverPreviewType == t) return;
    if (active && ! canAddType (t)) return;
    if (! active && (! hoverPreviewActive || hoverPreviewType != t)) return;
    const auto previous = hoverPreviewActive ? hoverPreviewBounds_ : juce::Rectangle<int> {};
    if (active) (void) getHoverPreviewImage (t);
    hoverPreviewActive = active && ! hoverPreviewBounds_.isEmpty();
    if (! previous.isEmpty()) repaint (previous.expanded (4));
    if (hoverPreviewActive) repaint (hoverPreviewBounds_.expanded (4));
}

// ----------------------------------------------------------
// 双击 / 右键空白区 → 弹出添加菜单
// ----------------------------------------------------------
void ModuleWorkspace::mouseDown(const juce::MouseEvent& e)
{
    // 仅在画布内的空白处响应（点到子模块上时事件会被子组件吞掉，不会走到这里）
    if (! getCanvasArea().contains(e.getPosition()))
        return;

    // 纯仪表隐藏态下右键画布任意空白区 → 弹出「解除隐藏模式」菜单
    if (pureMeterMode_ && e.mods.isPopupMenu())
    {
        showPureMeterContextMenu (e.getScreenPosition());
        return;
    }

    // Keep layout editing locked, but leave a way out of an imported overlay.
    if (isLayoutLocked() || minimalMode_)
    {
        if (e.mods.isPopupMenu())
            showRestoreInterfaceMenu (e.getScreenPosition());
        return;
    }

    clearVirtuPetFocusVisuals (modules);
    clearMilkdropFocus (modules);

    // 事件来源区分：workspace 原生 / layer 转发
    //   · layer 转发过来的事件指向图片 / 装饰区域，此时右键不应弹"添加模块"菜单；
    //     直接落到下面的"图片命中 / 装饰命中"分支去聚焦/操作图片即可。
    const bool fromLayer = (e.eventComponent != nullptr && e.eventComponent != this);

    // 1) 右键：优先弹出"添加模块"菜单（保留原有行为；但不响应来自 layer 的右键）
    if (e.mods.isPopupMenu() && ! fromLayer)
    {
        showAddMenu(e.getScreenPosition(), e.getPosition());
        return;
    }

    // 2) 左键：优先检查是否在已聚焦图片的 × 按钮/缩放手柄上（按住 Alt 时跳过装饰控件直接平移贴画）
    if (e.mods.isLeftButtonDown())
    {
        if (! e.mods.isAltDown() && ! PinkXP::isChromaKeySkin() && focusedPerlerIdx >= 0 && focusedPerlerIdx < perlerImages.size())
        {
            auto* fimg = perlerImages.getUnchecked (focusedPerlerIdx);
            const auto fb = fimg->getBounds();

            // 2a) 右上角 × → 删除
            if (getDeleteBtnRect (fb).contains (e.getPosition()))
            {
                deleteBtnPressed = true;
                deleteFocusedPerlerImage();
                return;
            }

            // 2a'') 图片下方 "PerlerBeads" 复选框 → 切换圆环渲染模式
            //   · 整行命中（方框 + 文字均可点）
            //   · 只切 flag + repaint 图片范围 + 复选框行范围，不触发重量化
            if (getPerlerBeadsCheckboxBounds (fb).contains (e.getPosition()))
            {
                fimg->perlerBeadsMode = ! fimg->perlerBeadsMode;
                if (! fimg->perlerBeadsMode)
                    fimg->invalidateBeadsCache();
                auto dirty = fb;
                dirty = dirty.getUnion (getPerlerBeadsCheckboxBounds (fb).expanded (2));
                repaint (dirty);
                notifyLayoutChanged();
                commitUndoFromBaseline (y2k::tr ("Edit sticker"), {}, true);
                return;
            }

            // 2a') 左侧 cellSize 滑块 → 进入 cellSize 拖动态
            //   Bug4：拖动过程中只记录 pendingCellSize，mouseUp 才真正 rebuild
            //   —— rebuild 很重（重量化整张图），拖动时重算会卡
            if (getCellSizeSliderBounds (fb).contains (e.getPosition()))
            {
                cellSizeDraggingIdx = focusedPerlerIdx;
                pendingCellSize     = cellSizeFromSliderY (fb, e.getPosition().y);
                // 仅重绘聚焦装饰范围（滑块 + 单位标签）
                const auto sliderArea = getCellSizeSliderBounds (fb)
                                            .expanded (cellSizeSliderW + 42, 8);
                repaint (sliderArea);
                return;
            }

            // 2a''') 右侧 opacity 滑块 → 进入 opacity 拖动态
            //   · 直接写入 PerlerImage::opacity（无 rebuild 负担），实时反馈
            if (getOpacitySliderBounds (fb).contains (e.getPosition()))
            {
                opacityDraggingIdx = focusedPerlerIdx;
                fimg->opacity = opacityFromSliderY (fb, e.getPosition().y);
                // 重绘：装饰滑条区域 + 图片本体（透明度改变会影响贴画外观）
                const auto sliderArea = getOpacitySliderBounds (fb).expanded (cellSizeSliderW + 4, 8);
                repaint (sliderArea.getUnion (fb));
                if (auto* layer = perlerLayers[focusedPerlerIdx]) layer->repaint();
                return;
            }

            // 2b) 缩放手柄→进入缩放态
            const auto handle = hitTestHandle (fb, e.getPosition());
            if (handle != ResizeHandle::none)
            {
                resizingPerlerIdx   = focusedPerlerIdx;
                activeResizeHandle  = handle;
                resizeStartRect     = fb;
                resizeStartCellsW   = fimg->cellsW;
                resizeStartCellsH   = fimg->cellsH;
                resizePreviewRect   = fb;
                resizePreviewCellsW = fimg->cellsW;
                resizePreviewCellsH = fimg->cellsH;
                // Bug2：新一轮缩放开始，清空累积脏区
                resizeDirtyUnion    = {};

                switch (handle)
                {
                    case ResizeHandle::topLeft:     resizeAnchorPos = fb.getBottomRight(); break;
                    case ResizeHandle::top:         resizeAnchorPos = fb.getBottomLeft();  break;
                    case ResizeHandle::topRight:    resizeAnchorPos = fb.getBottomLeft();  break;
                    case ResizeHandle::left:        resizeAnchorPos = fb.getTopRight();    break;
                    case ResizeHandle::right:       resizeAnchorPos = fb.getTopLeft();     break;
                    case ResizeHandle::bottomLeft:  resizeAnchorPos = fb.getTopRight();    break;
                    case ResizeHandle::bottom:      resizeAnchorPos = fb.getTopLeft();     break;
                    case ResizeHandle::bottomRight: resizeAnchorPos = fb.getTopLeft();     break;
                    default: break;
                }
                return;
            }
        }

        // 2c) 命中图片：进入平移拖动态 + 设为聚焦
        const int idx = hitTestPerlerImageAt (e.getPosition());
        if (idx >= 0)
        {
            draggingPerlerIdx = idx;
            auto* img = perlerImages.getUnchecked (idx);
            perlerDragOffset   = e.getPosition() - img->topLeft;
            perlerDragStartRect = img->getBounds();

            // 提到最前（让最后点击的图片视觉位于顶层）
            //   · 先同步 perlerImages + perlerLayers 数组的顺序（保证索引对应）
            //   · 再调 layer->toFront(true) 把子 Component 冒到 JUCE z-order 最上层
            //     —— 这是"图片与模块平级 z-order，聚焦图片冒到最上"的关键
            if (idx != perlerImages.size() - 1)
            {
                perlerImages.move (idx, perlerImages.size() - 1);
                perlerLayers.move (idx, perlerLayers.size() - 1);
                draggingPerlerIdx = perlerImages.size() - 1;
                repaint (perlerDragStartRect);
            }
            if (auto* focusedLayer = perlerLayers[draggingPerlerIdx])
                focusedLayer->toFront (true);
            // VirtuPet / 其它图片层保持相对顺序：把宠物再抬回最顶
            //   （图片层之间的顺序由上面的 toFront 决定，这里不动它们）
            for (auto* m : modules)
            {
                if (m->getModuleType() == ModuleType::virtuPet)
                    m->toFront (false);
            }
            // 设为聚焦 + 请求键盘焦点，以监听 Delete
            const int oldFocus = focusedPerlerIdx;
            focusedPerlerIdx = draggingPerlerIdx;
            // 聚焦切换：旧聚焦 layer 收回 bounds，新聚焦 layer 扩大 bounds
            //   · syncPerlerLayerBounds 内部按 focusedPerlerIdx 决定用
            //     decoratedBounds 还是 imgBounds。必须先赋 focusedPerlerIdx 再调用
            if (oldFocus >= 0 && oldFocus != focusedPerlerIdx)
                syncPerlerLayerBounds (oldFocus);
            syncPerlerLayerBounds (focusedPerlerIdx);
            grabKeyboardFocus();
            if (oldFocus != focusedPerlerIdx) repaint();

            setMouseCursor (juce::MouseCursor::DraggingHandCursor);
        }
        else
        {
            // 点击空白区 → 取消聚焦
            //   · 但要区分事件来源：若事件从 layer 转发而来（fromLayer），说明
            //     鼠标实际落在装饰外包框的空白区，此时**不应**失焦（误触保护）；
            //     只有真正点到 canvas 空白时才失焦。
            if (! fromLayer && focusedPerlerIdx >= 0)
            {
                const int oldFocus = focusedPerlerIdx;
                focusedPerlerIdx = -1;
                // 旧聚焦 layer 的 bounds 收回到图片本体矩形
                syncPerlerLayerBounds (oldFocus);
                repaint();
            }
        }
    }
}

void ModuleWorkspace::mouseDoubleClick(const juce::MouseEvent& e)
{
    if (e.mods.isPopupMenu() || ! getCanvasArea().contains(e.getPosition()))
        return;
    // 锁定态 / 纯仪表隐藏态：禁止双击弹"添加模块"菜单。
    if (isLayoutLocked())
        return;
    // Toybox（反馈 A5）：连续点击画布是互动节奏，双击弹"添加模块"菜单与
    //   连击玩法冲突 —— 档位非 Off 时禁用双击弹菜单（右键菜单入口保留）。
    if (toyDirector != nullptr && toyLevel != 0)
        return;
    showAddMenu (AddPlacement::fillAtPoint, e.getScreenPosition(), e.getPosition());
}

// ----------------------------------------------------------
// 绘制 & 布局
// ----------------------------------------------------------

// P7 · 画布背景缓存重建：
//   在 chromeVisible 状态下，将 drawSunken(canvasOuter) + 网格点阵 + Grid 叠加线
//   烘焙到一张离屏 Image（尺寸 = canvasOuter 大小）。缓存仅在下列情况失效重建：
//     · canvasOuter 尺寸变化（resize）
//     · gridOverlayVisible 切换
//     · 主题切换（PinkXP 内联配色变量更新）
//   paint() 中仅需一次 drawImageAt，将每帧 13000+ 次 fillRect(1,1) 缩减为 1 次 blit。
void ModuleWorkspace::rebuildCanvasBgCacheIfNeeded()
{
    auto canvasOuter = minimalMode_ ? getLocalBounds()
                                    : getLocalBounds().withTrimmedBottom (getToolbarHeightPx());
    const int w = canvasOuter.getWidth();
    const int h = canvasOuter.getHeight();
    if (w <= 0 || h <= 0)
        return;

    // 缓存 key 直接绑定外观代次（主题 / 皮肤 / 背景模式 / 自定义参数任一变化即 +1），
    //   避免自定义主题调节 bgTint / neon / Surface 覆盖时画布背景残留旧缓存。
    const int themeKey = static_cast<int> (PinkXP::getAppearanceGeneration());

    if (! canvasBgCacheDirty
        && canvasBgCache.isValid()
        && canvasBgCache.getWidth()  == w
        && canvasBgCache.getHeight() == h
        && canvasBgCacheKey == themeKey)
        return;

    canvasBgCache = juce::Image (juce::Image::ARGB, w, h, true, juce::SoftwareImageType());

    // 背景模式：
    //   · 绿幕（greenScreen）：整块纯绿（不画凹槽 / 网格点阵）；
    //   · 透明（transparent）：保持 ARGB 纯透明（alpha=0，不画凹槽 / 网格点阵 / 绿底）；
    //   · 非绿幕（normal）：常规 drawSunken + 网格点阵。
    //   用户主动打开的 Grid 叠加线在三种模式下均保留（布局辅助，可随时关掉）。
    const bool hideCanvasBg = PinkXP::shouldHideCanvasBackdrop();
    const bool greenScreen  = PinkXP::isGreenScreenBackdrop() && hideCanvasBg;
    const bool transparent  = PinkXP::isTransparentBackdrop() && hideCanvasBg;
    const bool chromaKey    = greenScreen || transparent;
    {
        juce::Graphics cg (canvasBgCache);
        if (greenScreen)
        {
            cg.setColour (PinkXP::chromaKeyGreen());
            cg.fillAll();
        }
        else if (! transparent)
        {
            // 1) drawSunken —— Image-local 坐标 (0,0,w,h)
            PinkXP::drawSunken (cg, juce::Rectangle<int>(0, 0, w, h),
                                PinkXP::content.withAlpha (0.70f));
        }
    }

    // 2) 网格点阵 —— 直接 BitmapData 像素混合（与 cg.fillRect(x,y,1,1) 逐像素等价，消除 26,000+ 次 fillRect 调用）
    auto canvas = getCanvasArea();
    auto localCanvas = juce::Rectangle<int>(
        canvas.getX() - canvasOuter.getX(),
        canvas.getY() - canvasOuter.getY(),
        canvas.getWidth(),
        canvas.getHeight());

    if (! chromaKey)
        PinkXP::drawGridDots (canvasBgCache, localCanvas, gridSize);

    // 3) Grid 叠加线
    if (gridOverlayVisible)
    {
        juce::Graphics cg (canvasBgCache);
        const int major = gridSize * 8;

        cg.setColour (PinkXP::pink300.withAlpha (0.22f));
        for (int x = localCanvas.getX(); x <= localCanvas.getRight(); x += gridSize)
            cg.fillRect (x, localCanvas.getY(), 1, localCanvas.getHeight());
        for (int y = localCanvas.getY(); y <= localCanvas.getBottom(); y += gridSize)
            cg.fillRect (localCanvas.getX(), y, localCanvas.getWidth(), 1);

        cg.setColour (PinkXP::pink500.withAlpha (0.30f));
        for (int x = localCanvas.getX(); x <= localCanvas.getRight(); x += major)
            cg.fillRect (x, localCanvas.getY(), 1, localCanvas.getHeight());
        for (int y = localCanvas.getY(); y <= localCanvas.getBottom(); y += major)
            cg.fillRect (localCanvas.getX(), y, localCanvas.getWidth(), 1);
    }

    canvasBgCacheDirty = false;
    canvasBgCacheKey   = themeKey;
}

// ----------------------------------------------------------
// 工具栏背景（常驻态在 paint() 里画；Hide 浮层态由 toolbarBackdrop 画在模块之上）
// ----------------------------------------------------------
void ModuleWorkspace::paintToolbarBackground (juce::Graphics& g, juce::Rectangle<int> tb)
{
    if (tb.isEmpty())
        return;
    if (PinkXP::Millennium::enabled())
    {
        g.setColour (PinkXP::btnFace);
        g.fillRect (tb);
        PinkXP::Millennium::drawFrame (g,tb,PinkXP::btnFace,PinkXP::Millennium::Relief::raised);
        return;
    }
    if (PinkXP::Paper::enabled())
    {
        PinkXP::Paper::drawBar (g, tb, true);
        return;
    }
    if (PinkXP::Metal::enabled())
    {
        PinkXP::Metal::drawBar (g, tb, true);
        return;
    }
    if (PinkXP::Liquid::enabled())
    {
        PinkXP::Liquid::drawBar (g, tb, true);
        return;
    }

    PinkXP::drawRaised (g, tb, PinkXP::btnFace);

    // 底部工具栏材质收边（仅作用于 Glass / Neon / CRT，不触碰 Pixel XP / Modern / Chrome）
    {
        const auto& tbTokens = PinkXP::getSkinTokens();
        const bool isDarkBar = PinkXP::btnFace.getPerceivedBrightness() < 0.45f;
        if (tbTokens.frameStyle == PinkXP::FrameStyle::frostedGlass && tb.getHeight() >= 8)
        {
            auto dome = tb.withHeight (juce::jmax (4, tb.getHeight() * 40 / 100));
            juce::ColourGradient sheen (juce::Colours::white.withAlpha (isDarkBar ? 0.10f : 0.24f),
                                        0.0f, (float) dome.getY(),
                                        juce::Colours::white.withAlpha (0.01f),
                                        0.0f, (float) dome.getBottom(), false);
            g.setGradientFill (sheen);
            g.fillRect (dome);
            g.setColour (juce::Colours::white.withAlpha (isDarkBar ? 0.26f : 0.72f));
            g.fillRect (tb.getX(), tb.getY() + 1, tb.getWidth(), 1);
        }
        else if (tbTokens.frameStyle == PinkXP::FrameStyle::neonTube)
        {
            // 暗烟熏霓虹灯箱工具栏：顶/底双通道霓虹亮轨
            g.setColour (PinkXP::sel.withAlpha (0.24f));
            g.fillRect (tb.getX(), tb.getY(), tb.getWidth(), 2);
            g.setColour (PinkXP::sel.interpolatedWith (juce::Colours::white, 0.28f).withAlpha (0.82f));
            g.fillRect (tb.getX(), tb.getY(), tb.getWidth(), 1);
            g.setColour (PinkXP::sel.withAlpha (0.58f));
            g.fillRect (tb.getX(), tb.getBottom() - 1, tb.getWidth(), 1);
        }
        else if (tbTokens.frameStyle == PinkXP::FrameStyle::crtPhosphor)
        {
            // CRT 荧光终端工具栏：柔和 2px 水平扫描线 + 顶部 1px 荧光边线
            g.setColour (juce::Colours::black.withAlpha (0.08f));
            for (int py = tb.getY() + 2; py < tb.getBottom() - 1; py += 2)
                g.fillRect (tb.getX(), py, tb.getWidth(), 1);
            g.setColour (PinkXP::sel.withAlpha (0.72f));
            g.fillRect (tb.getX(), tb.getY(), tb.getWidth(), 1);
        }
    }

    // Toolbar 内的小竖线分隔符（随 SkinTokens 切换质感：Pixel XP 经典 2px 蚀刻，Modern 1px 细线等）
    const int y1 = tb.getY()      + 6;
    const int y2 = tb.getBottom() - 6;
    for (int x : toolbarDividerXs)
        drawSkinToolbarDivider (g, x, y1, y2);
}

void ModuleWorkspace::ToolbarOverlayBackdrop::paint (juce::Graphics& g)
{
    const bool hideToolbar = PinkXP::shouldHideBottomToolbar (owner);
    if (PinkXP::isTransparentBackdrop() && hideToolbar)
        return;

    if (PinkXP::isGreenScreenBackdrop() && hideToolbar)
    {
        g.setColour (PinkXP::chromaKeyGreen());
        g.fillRect (getLocalBounds());
        return;
    }

    // 非透明模式下，圆角工具栏先铺实底。Neon 在窄窗下也会走 modernRounded。
    const auto frameStyle = PinkXP::getSkinTokens().frameStyle;
    if (! PinkXP::isTransparentBackdrop()
        && (PinkXP::Paper::enabled()
            || PinkXP::Liquid::enabled()
            || frameStyle == PinkXP::FrameStyle::modernStudio
            || frameStyle == PinkXP::FrameStyle::frostedGlass
            || (frameStyle == PinkXP::FrameStyle::neonTube && getWidth() <= 320)))
    {
        g.setColour (PinkXP::face);
        g.fillRect (getLocalBounds());
    }

    // backdrop 与 workspace 坐标原点不同：分隔线 x 是 workspace 坐标，平移到本地
    g.addTransform (juce::AffineTransform::translation ((float) -getX(), (float) -getY()));
    owner.paintToolbarBackground (g, getBounds());
}

bool ModuleWorkspace::addRestoreInterfaceItem (juce::PopupMenu& menu) const
{
    if (! onRestoreInterface || ! PinkXP::isInteractiveOverlay (PinkXP::getBackdropMode())
        || (isWallpaperModeActiveQuery && isWallpaperModeActiveQuery()))
        return false;

    menu.addItem (y2k::tr ("Restore Interface"), onRestoreInterface);
    menu.addSeparator();
    return true;
}

void ModuleWorkspace::showRestoreInterfaceMenu (juce::Point<int> screenPos)
{
    juce::PopupMenu menu;
    if (! addRestoreInterfaceItem (menu))
        return;

    menu.setLookAndFeel (&getPinkXPLookAndFeel());
    auto opts = juce::PopupMenu::Options().withTargetComponent (*this)
                    .withTargetScreenArea ({ screenPos.x, screenPos.y, 1, 1 })
                    .withDeletionCheck (*this);
    menu.showMenuAsync (PinkXP::withFullScreenMenuArea (opts, *this));
}

void ModuleWorkspace::showPureMeterContextMenu (juce::Point<int> screenPos, ModulePanel* sourcePanel)
{
    if (! pureMeterMode_)
        return;

    // 防嵌套子控件与父面板同一点击重复弹窗
    const auto nowMs = juce::Time::getMillisecondCounter();
    if (lastPureMeterMenuMs_ != 0 && (nowMs - lastPureMeterMenuMs_) < 80u)
        return;
    lastPureMeterMenuMs_ = juce::jmax ((juce::uint32) 1, nowMs);

    if (onPureMeterContextMenuRequested)
    {
        onPureMeterContextMenuRequested (screenPos, sourcePanel);
        return;
    }

    // 兜底（无 Editor 宿主的独立工作区）：直接弹单条目菜单退出纯仪表隐藏模式
    juce::PopupMenu menu;
    menu.setLookAndFeel (&getPinkXPLookAndFeel());
    menu.addItem (1, y2k::tr ("Exit Focus Mode   [Esc]"));

    auto opts = juce::PopupMenu::Options()
                    .withTargetComponent (*this)
                    .withTargetScreenArea ({ screenPos.x, screenPos.y, 1, 1 })
                    .withDeletionCheck (*this);
    opts = PinkXP::withFullScreenMenuArea (opts, *this);

    juce::Component::SafePointer<ModuleWorkspace> safeThis (this);
    menu.showMenuAsync (opts, [safeThis] (int result)
    {
        if (auto* self = safeThis.getComponent())
            if (result == 1)
                self->setChromeVisible (true);
    });
}

void ModuleWorkspace::showFloatingModuleContextMenu (juce::Point<int> screenPos, ModulePanel& sourcePanel)
{
    // 防嵌套子控件与父面板同一点击重复弹窗
    const auto nowMs = juce::Time::getMillisecondCounter();
    if (lastPureMeterMenuMs_ != 0 && (nowMs - lastPureMeterMenuMs_) < 80u)
        return;
    lastPureMeterMenuMs_ = juce::jmax ((juce::uint32) 1, nowMs);

    if (onFloatingModuleContextMenuRequested)
        onFloatingModuleContextMenuRequested (screenPos, &sourcePanel);
}

juce::Rectangle<int> ModuleWorkspace::getCornerShowButtonBounds() const noexcept
{
    const int margin = PinkXP::ui (6);
    const int btnW   = PinkXP::ui (54);
    const int btnH   = PinkXP::ui (24);
    const int w = juce::jmin (btnW, juce::jmax (1, getWidth()));
    const int h = juce::jmin (btnH, juce::jmax (1, getHeight()));
    const int x = juce::jmax (0, getWidth()  - margin - w);
    // Keep the restore affordance in the same corner as the title tools.
    // Small plug-in windows must still contain the entire target.
    const int y = juce::jlimit (0, juce::jmax (0, getHeight() - h), margin);
    return { x, y, w, h };
}

juce::Rectangle<int> ModuleWorkspace::getCornerShowHotspotBounds() const noexcept
{
    return getCornerShowButtonBounds().expanded (PinkXP::ui (8), PinkXP::ui (8))
                                      .getIntersection (getLocalBounds());
}

void ModuleWorkspace::setCornerShowButtonRevealed (bool revealed)
{
    if (chromeVisible || minimalMode_ || ! pureMeterMode_)
        revealed = false;

    if (cornerShowRevealed_ == revealed)
        return;

    cornerShowRevealed_ = revealed;
    const auto dirty = getCornerShowButtonBounds().expanded (4);
    // Toast and hover hint are painted over children. Clear their previous
    // footprint on both transitions, including in narrow plug-in windows.
    if (! lastPureMeterHoverHintBounds_.isEmpty())
        repaint (lastPureMeterHoverHintBounds_);
    if (isStatusToastActive() && ! lastToastBounds_.isEmpty())
        repaint (lastToastBounds_.expanded (3));

    if (cornerShowRevealed_)
    {
        hideBtn.setButtonText ("Show");
        hideBtn.setPureMeterActive (true);
        hideBtn.setDimWhenIdle (false);
        hideBtn.setAlpha (1.0f);
        hideBtn.setBounds (getCornerShowButtonBounds());
        hideBtn.setVisible (true);
        hideBtn.toFront (false);
    }
    else
    {
        hideBtn.setVisible (false);
    }

    repaint (dirty);
}

void ModuleWorkspace::setToolbarOverlayRevealed (bool revealed)
{
    // 常驻态、极简模式与纯仪表隐藏态均不再弹出底部完整工具栏浮层
    if (chromeVisible || minimalMode_ || pureMeterMode_)
        revealed = false;

    if (toolbarOverlayRevealed == revealed)
        return;

    toolbarOverlayRevealed = revealed;

    if (toolbarBackdrop == nullptr)
    {
        toolbarBackdrop = std::make_unique<ToolbarOverlayBackdrop> (*this);
        addChildComponent (*toolbarBackdrop);
    }

    if (! revealed)
    {
        setGainPopupVisible (false);
        if (palettePanel != nullptr && palettePanel->isShowing())
            palettePanel->dismiss();
    }

    // canvas 不受影响（只看 chromeVisible），仅重排工具栏，绝不移动/夹紧任何模块
    relayoutToolbarOnly();
    repaint (getToolbarArea());
}

void ModuleWorkspace::raiseToolbarOverlay()
{
    if (! isToolbarShown() || toolbarBackdrop == nullptr)
        return;

    // 底部工具栏本体控件（不含 gainSlider：gainSlider 必须位于 gainPopupBackdrop 之上）
    juce::Component* toolbarComps[] = {
        &themeBar, &audioSourceLabel, &audioSourceBox, &fpsLabel, &fpsBtn, &langBox,
        &workshopBtn_, &pluginViewBtn_, &layoutPresetBox, &wallpaperBtn,
       #if defined(Y2K_PETJAM_INTEGRATED)
        &petStorageBtn_,
       #endif
        &stickBtn, &stickExitBtn, &stickToggleBtn,
        &toolbarOverflowBtn, &shareCardBtn, &gainBtn, &hideBtn
    };

    const bool hasPopupOrOverlay = (gainPopupBackdrop != nullptr && gainPopupBackdrop->isVisible())
        || (palettePanel != nullptr && palettePanel->isShowing() && ! palettePanel->isFloating())
        || (presetRestoreBanner_ != nullptr && presetRestoreBanner_->isVisible());

    if (! hasPopupOrOverlay)
    {
        // 快速路径：确认 backdrop 高于全部模块与贴画，且全部工具栏控件均高于 backdrop 时零重排返回
        const int backdropIdx = getIndexOfChildComponent (toolbarBackdrop.get());
        if (backdropIdx >= 0)
        {
            const int n = getNumChildComponents();
            bool ordered = true;
            for (int i = backdropIdx + 1; i < n; ++i)
            {
                auto* ch = getChildComponent (i);
                if (dynamic_cast<ModulePanel*> (ch) != nullptr
                    || perlerLayers.contains (ch))
                {
                    ordered = false;
                    break;
                }
            }
            if (ordered)
            {
                for (auto* c : toolbarComps)
                {
                    if (c->isVisible() && getIndexOfChildComponent (c) < backdropIdx)
                    {
                        ordered = false;
                        break;
                    }
                }
            }
            if (ordered)
                return;
        }
    }

    if (presetRestoreBanner_ != nullptr && presetRestoreBanner_->isVisible())
        presetRestoreBanner_->toFront (false);

    toolbarBackdrop->toFront (false);

    for (auto* c : toolbarComps)
        c->toFront (false);

    // 内嵌声音面板位于主工具栏之上。
    if (gainPopupBackdrop != nullptr && gainPopupBackdrop->isVisible() && !gainPopupBackdrop->external)
        gainPopupBackdrop->toFront (false);

    if (palettePanel != nullptr && palettePanel->isShowing() && ! palettePanel->isFloating())
        palettePanel->toFront (false);

    // 模态确认浮层始终维持在最顶层
    for (int i = 0; i < getNumChildComponents(); ++i)
        if (auto* confirm = dynamic_cast<VirtuPetConfirmOverlay*> (getChildComponent (i)))
            if (confirm->isVisible())
                confirm->toFront (false);
}

namespace
{
    int previewRadius (juce::Rectangle<int> box)
    {
        return PinkXP::ModuleGeometry::needsUnderlay()
            ? PinkXP::ModuleGeometry::radius (PinkXP::getCurrentSkin(), box) : 0;
    }

    void drawModuleDropPreview (juce::Graphics& g, juce::Rectangle<int> box,
                                juce::Colour fill, juce::Colour edge, int thickness)
    {
        if (box.isEmpty() || ! g.clipRegionIntersects (box)) return;
        int radius = previewRadius (box);
        // A detached player is outside the workspace's module list. JUCE
        // keeps mouse capture on the original component throughout a drag.
        if (radius > 0)
            for (const auto& source : juce::Desktop::getInstance().getMouseSources())
            {
                if (! source.isDragging()) continue;
                auto* target = source.getComponentUnderMouse();
                if (target == nullptr) continue;
                auto* panel = dynamic_cast<ModulePanel*> (target);
                if (panel == nullptr) panel = target->findParentComponentOfClass<ModulePanel>();
                if (panel != nullptr && (panel->isPanelChromeHidden() || panel->getModuleType() == ModuleType::virtuPet))
                {
                    radius = 0;
                    break;
                }
            }
        g.setColour (fill);
        if (radius > 0)
        {
            g.fillPath (PinkXP::ModuleGeometry::outline (box, radius));
            g.setColour (edge);
            g.strokePath (PinkXP::ModuleGeometry::outline (box, radius, thickness * 0.5f),
                          juce::PathStrokeType ((float) thickness));
            return;
        }
        g.fillRect (box);
        g.setColour (edge);
        g.drawRect (box, thickness);
    }
}

void ModuleWorkspace::paint(juce::Graphics& g)
{
    // 诊断：工作区自身被绘制的次数（≈ 组件层合成次数）
    ++diagPaintTicks;

    Y2K_PERF_FRAME_SCOPE ("workspace");

    if (chromeVisible)
    {
        const bool transparent = PinkXP::isTransparentBackdrop();

        // P7 · 画布背景（drawSunken + 网格点阵 + Grid 叠加线）使用离屏 Image 缓存。
        //   透明模式下未开启 Grid 时整块跳过，保持工作区空白处纯 alpha=0。
        //   调色工作室实时拖动预览期：跳过 2560×1440 ARGB 大图软分配与显存上传，
        //   直接用 GPU 绘制画布底框与 Grid，松手终帧提交时恢复离线缓存（含点阵）。
        if (! transparent || gridOverlayVisible)
        {
            auto canvasOuter = minimalMode_ ? getLocalBounds()
                                            : getLocalBounds().withTrimmedBottom (getToolbarHeightPx());
            if (PinkXP::isThemeLivePreviewActive() || PinkXP::isInteractiveWindowResizeActive())
            {
                if (PinkXP::isGreenScreenBackdrop())
                {
                    g.setColour (PinkXP::chromaKeyGreen());
                    g.fillRect (canvasOuter);
                }
                else if (! transparent)
                {
                    PinkXP::drawSunken (g, canvasOuter, PinkXP::content.withAlpha (0.70f));
                }
                if (gridOverlayVisible)
                {
                    const auto canvas = getCanvasArea();
                    const int major = gridSize * 8;
                    g.setColour (PinkXP::pink300.withAlpha (0.22f));
                    for (int x = canvas.getX(); x <= canvas.getRight(); x += gridSize)
                        g.fillRect (x, canvas.getY(), 1, canvas.getHeight());
                    for (int y = canvas.getY(); y <= canvas.getBottom(); y += gridSize)
                        g.fillRect (canvas.getX(), y, canvas.getWidth(), 1);
                    g.setColour (PinkXP::pink500.withAlpha (0.30f));
                    for (int x = canvas.getX(); x <= canvas.getRight(); x += major)
                        g.fillRect (x, canvas.getY(), 1, canvas.getHeight());
                    for (int y = canvas.getY(); y <= canvas.getBottom(); y += major)
                        g.fillRect (canvas.getX(), y, canvas.getWidth(), 1);
                }
            }
            else
            {
                {
                    Y2K_PERF_FRAME_SCOPE ("ws-rebuild-check");
                    rebuildCanvasBgCacheIfNeeded();
                }
                if (canvasBgCache.isValid() && g.clipRegionIntersects (canvasOuter))
                {
                    Y2K_PERF_FRAME_SCOPE ("ws-bg-blit");
                    g.drawImageAt (canvasBgCache, canvasOuter.getX(), canvasOuter.getY());
                }
            }
        }

        // 底部工具栏：正常态与 Hide 浮层态均由顶层子组件 toolbarBackdrop 绘制在所有模块之上，
        // 仅在 toolbarBackdrop 不可见的兜底场景下由 workspace 自身绘制，避免重复光栅化。
        if ((toolbarBackdrop == nullptr || ! toolbarBackdrop->isVisible())
            && (! transparent || ! PinkXP::shouldHideBottomToolbar (*this)))
        {
            Y2K_PERF_FRAME_SCOPE ("ws-toolbar");
            paintToolbarBackground (g, getToolbarArea());
        }
    }
    // else: chrome 隐藏 —— 不画任何背景/工具栏，让 Editor 的桌面底图透过来
    //   （Hide 浮层的工具栏背景由 toolbarBackdrop 子组件绘制，位于模块之上）

    // ------------------------------------------------------
    // 拼豆像素画：在工作区背景之后、子组件（模块）之前绘制。
    //   · JUCE 会在 paint() 调用结束后再绘制子组件，所以这里画的图片
    //     会被任何 ModulePanel 子组件完整覆盖（满足"在其他元素之下"）。
    //   · 仅裁剪到 canvas 区域内绘制，避免溢出到 toolbar。
    // ------------------------------------------------------
    // 引导提示：当 chrome 可见、且用户尚未拖入任何图片时，在 canvas 右下角
    // 给出 PNG/JPG/BMP/GIF 拖拽提示。一旦有图、处于键控背景（绿幕/透明）或被非不透明的
    // VirtuPet 遮挡时隐藏，避免透字叠在桌宠身上。
    if (chromeVisible && perlerImages.isEmpty() && ! PinkXP::shouldHideCanvasBackdrop())
    {
        auto canvas = getCanvasArea();
        // 右下角留 12px 边距；上下两行文案；使用 ink 色弱化透明度，不抢视觉
        const int padding = 12;
        const int lineGap = 2;
        auto fontMain = PinkXP::getFont (11.0f, juce::Font::bold);
        auto fontSub  = PinkXP::getFont (10.0f, juce::Font::plain);

        const int h1 = (int) std::ceil (fontMain.getHeight());
        const int h2 = (int) std::ceil (fontSub .getHeight());

        const juce::uint32 curFontGen = PinkXP::getFontGeneration();
        const juce::uint32 curLangGen = y2k::i18n::getGeneration();
        if (dropHintCachedW_ <= 0 || dropHintFontGen_ != curFontGen || dropHintLangGen_ != curLangGen)
        {
            const juce::String line1 = y2k::tr ("Drag an image here to pixelate it");
            const juce::String line2 = y2k::tr ("Supported: PNG / JPG / JPEG / BMP / GIF");
            dropHintCachedW_ = juce::jmax ((int) std::ceil (PinkXP::SymbolGlyphs::getTextWidth (line1, fontMain)),
                                           (int) std::ceil (PinkXP::SymbolGlyphs::getTextWidth (line2, fontSub)));
            dropHintFontGen_ = curFontGen;
            dropHintLangGen_ = curLangGen;
        }

        const int totalH = h1 + lineGap + h2;
        const int bottom = canvas.getBottom() - padding;
        const int right  = canvas.getRight()  - padding;
        const int hintW  = dropHintCachedW_;
        const juce::Rectangle<int> hintBounds (right - hintW - 8, bottom - totalH - 6,
                                               hintW + 16, totalH + 12);

        const bool underAddButton = canvasAddButton_ && canvasAddButton_->showingButton()
                                 && canvasAddButton_->getBounds().intersects (hintBounds);
        if (! underAddButton && g.clipRegionIntersects (hintBounds))
        {
            bool overlapsVirtuPet = false;
            for (auto* m : modules)
            {
                if (m != nullptr && m->isVisible() && m->getModuleType() == ModuleType::virtuPet
                    && m->getBounds().intersects (hintBounds))
                {
                    overlapsVirtuPet = true;
                    break;
                }
            }

            if (! overlapsVirtuPet)
            {
                juce::Graphics::ScopedSaveState save (g);
                g.reduceClipRegion (canvas);

                const juce::String line1 = y2k::tr ("Drag an image here to pixelate it");
                const juce::String line2 = y2k::tr ("Supported: PNG / JPG / JPEG / BMP / GIF");

                g.setColour (PinkXP::ink.withAlpha (0.55f));
                g.setFont   (fontMain);
                g.drawText  (line1,
                             juce::Rectangle<int> (right - 600, bottom - totalH, 600, h1),
                             juce::Justification::centredRight, false);

                g.setColour (PinkXP::ink.withAlpha (0.40f));
                g.setFont   (fontSub);
                g.drawText  (line2,
                             juce::Rectangle<int> (right - 600, bottom - h2, 600, h2),
                             juce::Justification::centredRight, false);
            }
        }
    }

    if (! perlerImages.isEmpty())
    {
        // 图片本体 & 聚焦装饰已迁移：
        //   · 图片本体 → 由 PerlerImageLayer 子组件在各自 paint() 中绘制，
        //                 与 ModulePanel 平级参与 z-order（模块/图片互相遮挡）。
        //   · 聚焦装饰（选中框 / 手柄 / × 删除 / cellSize 滑条 / PerlerBeads
        //                 复选框 / 缩放预览框）→ 迁移到 paintOverChildren()
        //                 （在所有子组件之上绘制，保证聚焦图片的装饰永远
        //                  可见，不被其他模块遮住）。
        //   · 仅保留"聚焦图片冒到最上层"的 z-order 语义见 mouseDown 里
        //     的 perlerLayers[idx]->toFront(true) 调用。
    }

    // Phase E —— 嵌入态拖拽吸附预览：绘制对齐指示线 + 半透明粉色覆盖（外部浮窗预览画在 paintOverChildren 顶层）
    if (hasDragPreview && ! dragPreviewExternal_)
    {
        auto canvas = getCanvasArea();
        g.setColour(PinkXP::pink400.withAlpha(0.75f));
        for (int x : dragPreviewVGuides)
        {
            const int drawX = juce::jlimit (canvas.getX(), juce::jmax (canvas.getX(), canvas.getRight() - 1), x);
            g.fillRect(drawX, canvas.getY(), 1, canvas.getHeight());
        }
        for (int y : dragPreviewHGuides)
        {
            const int drawY = juce::jlimit (canvas.getY(), juce::jmax (canvas.getY(), canvas.getBottom() - 1), y);
            g.fillRect(canvas.getX(), drawY, canvas.getWidth(), 1);
        }

        drawModuleDropPreview (g, dragPreview, PinkXP::pink300.withAlpha (0.25f),
                               PinkXP::pink500.withAlpha (0.75f), 1);
    }
}

// ----------------------------------------------------------
// paintOverChildren —— 在所有模块子组件之上再绘制一层"添加模块"的
//   hover 预览框。这样预览始终显示在最上层，不会被任何已存在的模块遮挡。
// ----------------------------------------------------------
void ModuleWorkspace::paintOverChildren (juce::Graphics& g)
{
    // ------------------------------------------------------
    // 拼豆贴画的聚焦装饰（原在 paint() 里，迁移至此）
    //   · 迁移原因：v2 把图片本体变成 PerlerImageLayer 子组件参与 z-order，
    //     `paint()` 画的东西会被子组件覆盖；聚焦装饰必须画在**所有**子组件
    //     之上才能始终可见。
    //   · 只在 focusedPerlerIdx 有效时绘制；装饰跟随图片的 topLeft 自然移动
    //     （因为 getBounds() / getHandleRect 等都是基于 workspace 坐标系）。
    // ------------------------------------------------------
    if (! PinkXP::isChromaKeySkin() && ! pureMeterMode_ && focusedPerlerIdx >= 0 && focusedPerlerIdx < perlerImages.size())
    {
        juce::Graphics::ScopedSaveState save (g);
        g.reduceClipRegion (getCanvasArea());

        auto* fimg = perlerImages.getUnchecked (focusedPerlerIdx);
        if (fimg != nullptr)
        {
            const auto fb = fimg->getBounds();
            const auto clip = g.getClipBounds();
            auto decoBounds = getDecoratedBounds (fb);
            if (resizingPerlerIdx == focusedPerlerIdx && ! resizePreviewRect.isEmpty())
                decoBounds = decoBounds.getUnion (resizePreviewRect.expanded (4, 18));

            if (clip.intersects (decoBounds))
            {
            const float dashes[] = { 4.0f, 3.0f };

            // 选中框：黑实线 + 白虚线叠加（仅当脏区触及边框 2px 环带时绘制，避免模块内部刷新触发虚线描边）
            if (clip.intersects (fb.expanded (2)) && ! fb.reduced (2).contains (clip))
            {
                juce::Path frame;
                frame.addRectangle (fb.toFloat());
                g.setColour (juce::Colours::black);
                g.strokePath (frame, juce::PathStrokeType (1.0f));
                juce::Path dashed;
                juce::PathStrokeType (1.0f).createDashedStroke (dashed, frame, dashes, 2);
                g.setColour (juce::Colours::white);
                g.strokePath (dashed, juce::PathStrokeType (1.0f));
            }

            // 8 个手柄：白底黑框小方块
            auto drawHandle = [&] (const juce::Rectangle<int>& r)
            {
                if (! clip.intersects (r))
                    return;
                g.setColour (juce::Colours::white);
                g.fillRect (r);
                g.setColour (juce::Colours::black);
                g.drawRect (r, 1);
            };
            for (auto h : { ResizeHandle::topLeft, ResizeHandle::top, ResizeHandle::topRight,
                            ResizeHandle::left,    ResizeHandle::right,
                            ResizeHandle::bottomLeft, ResizeHandle::bottom, ResizeHandle::bottomRight })
                drawHandle (getHandleRect (fb, h));

            // 右上角 × 删除按钮（Pink XP 凸起风格）
            {
                const auto xr = getDeleteBtnRect (fb);
                if (clip.intersects (xr))
                {
                    if (deleteBtnPressed)
                        PinkXP::drawPressed (g, xr, PinkXP::pink100);
                    else
                        PinkXP::drawRaised (g, xr, deleteBtnHovered ? PinkXP::pink200 : PinkXP::btnFace);

                    g.setColour (PinkXP::ink);
                    g.setFont (PinkXP::getFont (11.0f, juce::Font::bold));
                    auto xrText = xr;
                    xrText.translate (-1, -1);
                    if (deleteBtnPressed) xrText.translate (1, 1);
                    g.drawText (y2k::tr ("x"), xrText, juce::Justification::centred, false);
                }
            }

            // 左侧 cellSize 滑块
            {
                const auto slider = getCellSizeSliderBounds (fb);
                if (! slider.isEmpty() && clip.intersects (slider.expanded (42, 10)))
                {
                    PinkXP::drawSunken (g, slider, PinkXP::content);

                    const int curCS = juce::jlimit (minCellSize, maxCellSize,
                                                    (pendingCellSize > 0 && cellSizeDraggingIdx == focusedPerlerIdx)
                                                        ? pendingCellSize : fimg->cellSize);
                    const auto thumb = getCellSizeThumbBounds (fb, curCS);
                    PinkXP::drawRaised (g, thumb, (cellSizeDraggingIdx == focusedPerlerIdx)
                                                     ? PinkXP::pink300 : PinkXP::pink200);

                    // 值提示：随主题的 ink 色，浅/深色主题下都可读
                    g.setColour (PinkXP::ink);
                    g.setFont (PinkXP::getFont (10.0f, juce::Font::bold));
                    const juce::String label = juce::String (curCS) + "px";
                    const int labelW = 36;
                    const int labelX = slider.getX() - labelW - 2;
                    g.drawText (y2k::tr (label),
                                labelX, thumb.getCentreY() - 8,
                                labelW, 16,
                                juce::Justification::centredRight, false);
                }
            }

            // 右侧 opacity 滑块（样式与左侧 cellSize 滑块对称）
            //   · 上 = 不透明(1.0)，下 = 完全透明(0.0)
            //   · 数字标签在拇指右侧（0~100%）
            {
                const auto slider = getOpacitySliderBounds (fb);
                if (! slider.isEmpty() && clip.intersects (slider.expanded (42, 10)))
                {
                    PinkXP::drawSunken (g, slider, PinkXP::content);

                    const float curOp = juce::jlimit (0.0f, 1.0f, fimg->opacity);
                    const auto thumb  = getOpacityThumbBounds (fb, curOp);
                    PinkXP::drawRaised (g, thumb, (opacityDraggingIdx == focusedPerlerIdx)
                                                     ? PinkXP::pink300 : PinkXP::pink200);

                    // 百分比提示在拇指右侧
                    g.setColour (PinkXP::ink);
                    g.setFont (PinkXP::getFont (10.0f, juce::Font::bold));
                    const juce::String label = juce::String ((int) std::round (curOp * 100.0f)) + "%";
                    const int labelW = 36;
                    const int labelX = slider.getRight() + 2;
                    g.drawText (y2k::tr (label),
                                labelX, thumb.getCentreY() - 8,
                                labelW, 16,
                                juce::Justification::centredLeft, false);
                }
            }

            // 图片下方的 "PerlerBeads" 复选框（凹陷方框 + 勾号 + 右侧文字）
            {
                const auto rowRect = getPerlerBeadsCheckboxBounds (fb);
                if (clip.intersects (rowRect.expanded (2)))
                {
                    const auto boxRect = getPerlerBeadsCheckboxBoxRect (fb);

                    PinkXP::drawSunken (g, boxRect, juce::Colours::white);

                    if (fimg->perlerBeadsMode)
                    {
                        juce::Path tick;
                        const float bx = (float) boxRect.getX();
                        const float by = (float) boxRect.getY();
                        const float bw = (float) boxRect.getWidth();
                        const float bh = (float) boxRect.getHeight();
                        tick.startNewSubPath (bx + bw * 0.20f, by + bh * 0.55f);
                        tick.lineTo          (bx + bw * 0.45f, by + bh * 0.78f);
                        tick.lineTo          (bx + bw * 0.82f, by + bh * 0.25f);
                        g.setColour (PinkXP::pink500);
                        g.strokePath (tick, juce::PathStrokeType (2.0f,
                                                                  juce::PathStrokeType::curved,
                                                                  juce::PathStrokeType::rounded));
                    }

                    g.setColour (PinkXP::ink);
                    g.setFont (PinkXP::getFont (11.0f, juce::Font::bold));
                    const int textX = boxRect.getRight() + 4;
                    const int textW = rowRect.getRight() - textX;
                    g.drawText (y2k::tr ("PerlerBeads"),
                                textX, rowRect.getY(),
                                juce::jmax (0, textW), rowRect.getHeight(),
                                juce::Justification::centredLeft, false);
                }
            }

            // 缩放拖动中的预览框（粉色虚线 + 尺寸提示）
            if (resizingPerlerIdx == focusedPerlerIdx && ! resizePreviewRect.isEmpty()
                && clip.intersects (resizePreviewRect.expanded (4, 18)))
            {
                juce::Path prev;
                prev.addRectangle (resizePreviewRect.toFloat());
                juce::Path dashed;
                juce::PathStrokeType (2.0f).createDashedStroke (dashed, prev, dashes, 2);
                g.setColour (PinkXP::pink500.withAlpha (0.90f));
                g.strokePath (dashed, juce::PathStrokeType (2.0f));

                g.setColour (juce::Colours::black);
                g.setFont (PinkXP::getFont (11.0f, juce::Font::bold));
                const auto tip = juce::String (resizePreviewCellsW)
                                    + juce::String::fromUTF8 (" \xc3\x97 ") + juce::String (resizePreviewCellsH);
                g.drawText (y2k::tr (tip),
                            resizePreviewRect.getX(),
                            resizePreviewRect.getBottom() + 2,
                            200, 14,
                            juce::Justification::topLeft, false);
            }
            }
        }
    }

    // 注：gain 弹出控制条的底板已改为独立子组件 GainPopupBackdrop，
    //   层级由 z-order 保证（底板 → slider），不再在 paintOverChildren 里手绘。
    //   旧实现在这里用 chromeVisible 作为入口条件（Hide 浮层态恒为 false），
    //   导致弹窗只剩轨道与控制头、边框轮廓丢失。

    // 绿幕：底部工具栏（含其上所有子控件）未悬停 Editor chrome 时盖成纯绿。
    //   透明模式下工具栏背景已跳过且子控件 alpha=0，严禁此处刷绿！
    //   工作区自身不是绿幕区域，isChromaRevealed 会向上找到 Editor。
    if (PinkXP::isGreenScreenBackdrop() && chromeVisible && ! minimalMode_
        && PinkXP::shouldHideBottomToolbar (*this))
    {
        g.setColour (PinkXP::chromaKeyGreen());
        g.fillRect (getToolbarArea());
    }

    if (hoverPreviewActive)
    {
        const auto canvas = getCanvasArea();
        const auto box = hoverPreviewBounds_;
        const int radius = (hoverPreviewType == ModuleType::virtuPet || hoverPreviewType == ModuleType::winampPlayer)
                               ? 0 : previewRadius (box);

        // 裁剪到 canvas 区域，避免预览覆盖 toolbar
        juce::Graphics::ScopedSaveState save (g);
        g.reduceClipRegion (canvas);

        // 优先：仅读取消息线程预烘焙的纯软件空态快照，严禁在 GL 渲染线程内构造模块
        const juce::Image& snap = findCachedHoverPreviewImage (hoverPreviewType);
        if (snap.isValid())
        {
            g.setOpacity (0.55f);
            g.drawImage (snap,
                         box.toFloat(),
                         juce::RectanglePlacement::stretchToFit);
            g.setOpacity (1.0f);
        }
        else
        {
            // Fallback：factory 未绑定 / 渲染失败时，退回简易占位样式
            juce::Graphics::ScopedSaveState fallback (g);
            if (radius > 0)
            {
                g.reduceClipRegion (PinkXP::ModuleGeometry::outline (box, radius));
                g.setColour (PinkXP::content.withAlpha (0.55f));
                g.fillRect (box);
            }
            else
            {
                g.setOpacity (0.55f);
                PinkXP::drawRaised (g, box, PinkXP::content);
            }
            const auto titleBar = radius > 0 ? PinkXP::ModuleGeometry::title (box) : box.withHeight (20);
            if (PinkXP::Millennium::enabled())
                PinkXP::Millennium::drawModuleCaption (g, titleBar, getModuleDisplayName (hoverPreviewType),
                                                       11.0f, hoverPreviewType, 6);
            else PinkXP::drawPinkTitleBar (g, titleBar, getModuleDisplayName (hoverPreviewType), 11.0f);

            const auto body = radius > 0 ? PinkXP::ModuleGeometry::plot (box) : box.withTrimmedTop (20).reduced (1);
            g.setColour (PinkXP::ink.withAlpha (0.35f));
            g.setFont   (PinkXP::getFont (28.0f, juce::Font::bold));
            g.drawText  (y2k::tr ("+"), body, juce::Justification::centred, false);
            g.setOpacity (1.0f);
        }

        // 虚线外框强调（粉色，带些 alpha），让用户一眼看出这是"待放置"而非"已有模块"
        g.setColour (PinkXP::pink500.withAlpha (0.85f));
        const float dashes[] = { 5.0f, 4.0f };
        juce::Path frame;
        if (radius > 0)
            frame = PinkXP::ModuleGeometry::outline (box, radius, 0.75f);
        else
            frame.addRectangle (box.toFloat());
        juce::Path dashed;
        juce::PathStrokeType (1.5f).createDashedStroke (dashed, frame, dashes, 2);
        if (radius > 0) g.fillPath (dashed);
        else            g.strokePath (dashed, juce::PathStrokeType (1.5f));
    }

    // 外部独立浮窗在主界面内拖动时的实时吸附辅助线 & 落位预览框（画在所有嵌入模块之上，确保密排工作区依然清晰可见）
    if (hasDragPreview && dragPreviewExternal_)
    {
        const auto canvas = getCanvasArea();
        if (! canvas.isEmpty())
        {
            juce::Graphics::ScopedSaveState save (g);
            g.reduceClipRegion (canvas);

            g.setColour (PinkXP::pink500.withAlpha (0.90f));
            for (int x : dragPreviewVGuides)
            {
                const int drawX = juce::jlimit (canvas.getX(), juce::jmax (canvas.getX(), canvas.getRight() - 1), x);
                g.fillRect (drawX, canvas.getY(), 1, canvas.getHeight());
            }
            for (int y : dragPreviewHGuides)
            {
                const int drawY = juce::jlimit (canvas.getY(), juce::jmax (canvas.getY(), canvas.getBottom() - 1), y);
                g.fillRect (canvas.getX(), drawY, canvas.getWidth(), 1);
            }

            drawModuleDropPreview (g, dragPreview,
                                   PinkXP::pink300.withAlpha (dragPreviewAutoDock_ ? 0.32f : 0.16f),
                                   (dragPreviewAutoDock_ ? PinkXP::pink500 : PinkXP::pink400).withAlpha (0.95f), 2);
        }
    }

    // v3.5：撤回 / 重做顶部浮层提示（画在所有模块之上）
    drawStatusToast (g);
    // v3.7：纯仪表隐藏态鼠标悬停防迷路退出提示（入场 Toast 消失后悬停可见，静止 3 秒或离窗自动淡出）
    drawPureMeterHoverHint (g);
}

ModulePanel* ModuleWorkspace::getModuleAtScreenPoint (juce::Point<int> screenPos) const
{
    // 子组件列表末尾 = z-order 最上层：从后往前找到第一个命中即可
    for (int i = getNumChildComponents(); --i >= 0;)
    {
        auto* child = getChildComponent (i);
        auto* panel = dynamic_cast<ModulePanel*> (child);
        if (panel == nullptr || ! panel->isVisible() || ! panel->isShowing())
            continue;

        if (panel->getScreenBounds().contains (screenPos))
        {
            const auto localPt = panel->getLocalPoint (nullptr, screenPos);
            if (panel->hitTest (localPt.x, localPt.y))
                return panel;
        }
    }
    return nullptr;
}

int ModuleWorkspace::getToolbarHeightPx() const
{
    const bool shortBar = getHeight() < PinkXP::ui (260) || (stickActive && stickEdge < 2);
    return PinkXP::ui (shortBar ? compactToolbarHeight : toolbarHeight);
}

void ModuleWorkspace::setGridOverlayVisible (bool visible)
{
    if (visible == gridOverlayVisible || pureMeterMode_) return;
    gridOverlayVisible = visible;
    canvasBgCacheDirty = true;
    repaint();
    notifyLayoutChanged();
    commitUndoFromBaseline (y2k::tr ("Toggle grid"), {}, false);
}

juce::Rectangle<int> ModuleWorkspace::getShareTriggerBounds() const noexcept
{
    if (isPluginHostMode() || !isToolbarShown()) return {};
    if (shareCardBtn.isVisible()) return shareCardBtn.getBounds();
    if (toolbarOverflowBtn.isVisible()) return toolbarOverflowBtn.getBounds();
    return {};
}

juce::PopupMenu ModuleWorkspace::buildFooterMenu (bool workshop, bool share, bool pluginView) const
{
    juce::PopupMenu menu;
    menu.setLookAndFeel (&getPinkXPLookAndFeel());
    if (pluginView && isPluginHostMode())
    {
        menu.addItem (6, y2k::tr ("Visual Style"));
        menu.addItem (7, y2k::tr ("Backdrop Mode"));
        menu.addItem (8, y2k::tr ("Focus"));
        if (onSettingsRequested) menu.addItem (9, y2k::tr ("Settings"));
    }
    if (workshop && workshopUiVisible && ! isPluginHostMode())
    {
        if (onWorkshopClicked) menu.addItem (1, y2k::tr ("Download from Workshop"));
        if (onWorkshopPublishClicked) menu.addItem (2, y2k::tr ("Share to Workshop"));
    }
    if (share && ! isPluginHostMode())
    {
        if (menu.getNumItems() > 0) menu.addSeparator();
        if (onOpenShareCardClicked) menu.addItem (3, y2k::tr ("Share Card"));
        if (onCopyDeskShortCodeClicked) menu.addItem (4, y2k::tr ("Copy Desk Short Code"));
        if (onOpenExportVideoClicked) menu.addItem (5, y2k::tr ("Export Video (MP4)..."));
    }
    return menu;
}

void ModuleWorkspace::showFooterActions (juce::Component& anchor, bool workshop, bool share, bool pluginView)
{
    setGainPopupVisible (false);
    closePresetAccordionPopup();
    if (palettePanel != nullptr && palettePanel->isShowing()) palettePanel->dismiss();
    auto menu = buildFooterMenu (workshop, share, pluginView);
    if (menu.getNumItems() == 0) return;
    auto opts = PinkXP::withFullScreenMenuArea (juce::PopupMenu::Options().withTargetComponent (anchor)
        .withDeletionCheck (*this).withPreferredPopupDirection (juce::PopupMenu::Options::PopupDirection::upwards), anchor);
    juce::Component::SafePointer<ModuleWorkspace> safe (this);
    juce::Component::SafePointer<juce::Component> target (&anchor);
    menu.showMenuAsync (opts, [safe, target] (int id)
    {
        if (safe == nullptr || target == nullptr) return;
        safe->performFooterAction (id, *target);
    });
}

void ModuleWorkspace::performFooterAction (int id, juce::Component& anchor)
{
    if (isPluginHostMode() && id <= 5) return;
    switch (id)
    {
        case 1: if (onWorkshopClicked) onWorkshopClicked(); break;
        case 2: if (onWorkshopPublishClicked) onWorkshopPublishClicked(); break;
        case 3: if (onOpenShareCardClicked) onOpenShareCardClicked(); break;
        case 4: if (onCopyDeskShortCodeClicked) onCopyDeskShortCodeClicked(); break;
        case 5: if (onOpenExportVideoClicked) onOpenExportVideoClicked(); break;
        case 6: if (onStyleStripRequested) onStyleStripRequested (StyleOrigin::footer); else showStyleOptionsAt (anchor); break;
        case 7: openBackdropMenu (anchor); break;
        case 8: toggleFocusMode(); break;
        case 9: if (onSettingsRequested) onSettingsRequested (anchor); break;
        default: break;
    }
}

namespace
{
    // The preset launcher has no selected item. Draw its command name at full
    // contrast just like Workshop and Share, instead of a ComboBox placeholder.
    template <typename Control>
    void paintFooterCommand (juce::Graphics& g, Control& button,
                             const juce::String& caption, bool hover, bool down, bool preset)
    {
        const auto bounds = button.getLocalBounds();
        const auto fill = hover ? PinkXP::btnFace.interpolatedWith (PinkXP::sel, .18f) : PinkXP::btnFace;
        if (down) PinkXP::drawPressed (g, bounds, fill);
        else PinkXP::drawRaised (g, bounds, fill);
        auto ink = PinkXP::readableInkOn (fill);
        if (!button.isEnabled()) ink = ink.withAlpha (.46f);
        g.setColour (ink);
        y2k::ui::drawNavigationFocus (g, button, ink);
        auto area = bounds.reduced (juce::jmax (PinkXP::ui (5), toolbarInset (bounds.getHeight())), 2);
        const auto font = PinkXP::SymbolGlyphs::buttonFont (caption, 12.f, juce::Font::bold);
        const int textW = (int) std::ceil (PinkXP::SymbolGlyphs::getTextWidth (caption, font));
        const bool share = button.getComponentID() == "footer-share";
        const bool shop = button.getComponentID() == "footer-workshop";
        const bool style = button.getComponentID() == "footer-style";
        const bool more = button.getComponentID() == "footer-more";
        const bool view = button.getComponentID() == "footer-view";
       #if defined(Y2K_PETJAM_INTEGRATED)
        const bool pets = button.getComponentID() == "footer-pets";
       #else
        constexpr bool pets = false;
       #endif
        const bool pixel = PinkXP::usesPixelBevel (PinkXP::getCurrentSkin());
        using Icon = PinkXP::Millennium::Glyph;
        const auto detail = PinkXP::Craft::readableAccentOn (PinkXP::sel, fill, 3.8f)
                                .withMultipliedAlpha (button.isEnabled() ? 1.f : .46f);
        const int u = PinkXP::ui (2);
        const bool iconOnly = more || (view && caption == "...") || ((style || pets) && bounds.getWidth() < PinkXP::ui (64))
                           || (preset && (bounds.getWidth() < PinkXP::ui (60) || area.getWidth() < textW * 3/4 + 6*u));
        const bool arrow = (preset || share || style || pets) && !iconOnly && area.getWidth() >= PinkXP::ui (46);
        const int arrowW = arrow ? 6 * u : 0;
        const int iconW = iconOnly ? bounds.getWidth()
                          : (preset || share || shop || style || view || pets) && area.getWidth() >= arrowW + 9*u + textW * 3/4 ? 9*u : 0;
        if (iconOnly) area = bounds;
        area = area.withSizeKeepingCentre (juce::jmin (area.getWidth(), textW + iconW + arrowW + 2), area.getHeight());
        if (down) area.translate (1, 1);
        if (arrow)
        {
            const auto p = area.removeFromRight (arrowW).getCentre().translated (u, 0);
            if (! pixel)
                PinkXP::Millennium::drawGlyph (g,juce::Rectangle<int> (5*u,5*u).withCentre (p),Icon::up,ink,detail);
            else for (int i = 0; i < 3; ++i)
                g.fillRect (p.x - u*i, p.y + (i-1)*u, u*(2*i+1), u);
        }
        if (iconW && ! pets && (! pixel || more || view))
        {
            const auto command = preset ? Icon::folder : share ? Icon::share : shop ? Icon::workshop
                               : more ? Icon::more : view ? Icon::view : Icon::appearance;
            auto slot = area.removeFromLeft (iconW);
            const int side = juce::jmin (PinkXP::ui (15), slot.getHeight() - 2, slot.getWidth() - 1);
            PinkXP::Millennium::drawGlyph (g,slot.withSizeKeepingCentre (side,side),command,ink,detail);
        }
        else if (iconW)
        {
            static constexpr int folder[] = { 0, 112, 127, 65, 65, 65, 127 };
            static constexpr int market[] = { 62, 42, 85, 127, 34, 42, 42 };
            static constexpr int send[]   = { 8, 12, 126, 77, 8, 64, 126 };
            static constexpr int tiles[]  = { 119, 119, 119, 0, 119, 119, 119 };
            static constexpr int petFace[] = { 65, 127, 65, 85, 73, 34, 28 };
            const auto* glyph = preset ? folder : share ? send : style ? tiles : pets ? petFace : market;
            const auto p = area.removeFromLeft (iconW).getCentre().translated (iconOnly ? -7*u/2 : -9*u/2, -7*u/2);
            if (std::abs (PinkXP::sel.getPerceivedBrightness() - fill.getPerceivedBrightness()) > .35f)
                g.setColour (detail);
            for (int row = 0; row < 7; ++row)
                for (int col = 0; col < 7; ++col)
                    if ((glyph[row] & (64 >> col)) != 0)
                        g.fillRect (p.x + col*u, p.y + row*u, u, u);
        }
        if (iconOnly) return;
        g.setColour (ink);
        g.setFont (font);
        g.drawFittedText (caption, area, juce::Justification::centred, 1, .76f);
    }
}

void ModuleWorkspace::AccordionTriggerBox::paint (juce::Graphics& g)
{
    paintFooterCommand (g, *this, y2k::tr (getTextWhenNothingSelected()), isMouseOver (true), isMouseButtonDown(), true);
}

void ModuleWorkspace::FooterActionButton::paintButton (juce::Graphics& g, bool hover, bool down)
{
    paintFooterCommand (g, *this, y2k::tr (getButtonText()), hover, down, false);
}

void ModuleWorkspace::layoutFooter()
{
    toolbarDividerXs.clear();
    const bool plugin = isPluginHostMode();
    const bool hasShare = ! plugin && (onOpenShareCardClicked || onCopyDeskShortCodeClicked || onOpenExportVideoClicked);
    const bool hasWorkshop = ! plugin && workshopUiVisible && (onWorkshopClicked || onWorkshopPublishClicked);
    const bool hasPreset = isPresetDropdownAvailable();
    auto tb = getToolbarArea();
    const int pad = juce::jmin (PinkXP::ui (6), tb.getWidth() / 40);
    tb.reduce (pad, 0);
    const int w = tb.getWidth();
    const int h = juce::jmin (tb.getHeight(), PinkXP::ui (tb.getHeight() >= PinkXP::ui (32) ? 24 : 22));
    const int gap = juce::jmin (PinkXP::ui (5), w / 24);
    const bool zh = y2k::i18n::getCurrentLanguageCode().startsWith ("zh");
    auto& m = toolbarMetricsCache_;
    if (! m.valid || m.btnH != h || m.appearanceGen != PinkXP::getAppearanceGeneration()
        || m.fontGen != PinkXP::getFontGeneration() || m.langGen != y2k::i18n::getGeneration())
    {
        m.valid = true;
        m.btnH = h;
        m.appearanceGen = PinkXP::getAppearanceGeneration();
        m.fontGen = PinkXP::getFontGeneration();
        m.langGen = y2k::i18n::getGeneration();
        auto widthFor = [h] (const char* raw, int minimum, int extra)
        {
            const auto text = y2k::tr (raw);
            auto f = PinkXP::SymbolGlyphs::buttonFont (text, 12.f, juce::Font::bold);
            return juce::jmax (PinkXP::ui (minimum), (int) std::ceil (PinkXP::SymbolGlyphs::getTextWidth (text, f))
                               + PinkXP::ui (extra) + 2 * juce::jmax (PinkXP::ui (6), toolbarInset (h)));
        };
        m.presetW = widthFor ("preset", 78, 32);
        m.shareW = widthFor ("Share", 78, 32);
        m.shopW = widthFor ("Workshop", 94, 20);
        m.viewW = widthFor ("View", 60, 4);
        toolbarOverflowBtn.setTooltip (y2k::tr ("Workshop and share"));
        toolbarOverflowBtn.setTitle (y2k::tr ("Workshop and share"));
       #if defined(Y2K_PETJAM_INTEGRATED)
        const auto petsLabel = zh ? juce::String::fromUTF8 ("精灵仓") : juce::String ("Pets");
        petStorageBtn_.setButtonText (petsLabel);
        petStorageBtn_.setTitle (petsLabel);
        petStorageBtn_.setTooltip (petsLabel);
       #endif
    }

    const int audioW = PinkXP::ui (plugin ? 142 : (zh ? 264 : 284));
    const int extraW = (hasWorkshop ? m.shopW + gap : 0) + (hasShare ? m.shareW + gap : 0)
                     + (plugin ? m.viewW + gap : 0);
    const int themeBarH = juce::jmax (1, tb.getHeight() - PinkXP::ui (4));
    const int idealPalette = themeBar.getPreferredWidth (themeBarH);
    const int minPalette = PinkXP::ui (220);
   #if defined(Y2K_PETJAM_INTEGRATED)
    // Keep a dedicated way back even if every pet is stored or the layout is locked.
    const bool hasStorage = ! plugin && onOpenPetStorage != nullptr;
   #else
    constexpr bool hasStorage = false;
   #endif
    const int storageFull = hasStorage ? PinkXP::ui (82) + gap : 0;
    const bool full = w >= minPalette + 3 * gap + (hasPreset ? m.presetW : 0) + extraW
                         + storageFull + PinkXP::ui (plugin ? 118 : 180);
    const int storage = ! hasStorage ? 0 : full ? storageFull : juce::jmin (PinkXP::ui (30), w / 6) + gap;
    const bool overflow = ! full && (hasShare || hasWorkshop);
    const int auxiliary = (overflow || (! full && plugin)) ? juce::jmin (PinkXP::ui (30), w / 6) + gap : extraW;
    const int presetW = !hasPreset ? 0 : full ? m.presetW : juce::jmin (PinkXP::ui (w >= PinkXP::ui (320) ? 62 : 34), w / 4);
    const int avail = juce::jmax (0, w - auxiliary - storage - presetW - 2 * gap);
    const int minColour = juce::jmin (PinkXP::ui (30), avail / 3);
    const int audioSpace = full ? juce::jmin (audioW, avail - minPalette)
                                : juce::jmin (avail - minColour, PinkXP::ui (plugin ? 114 : (w >= PinkXP::ui (320) ? 174 : 105)));
    const int colorSpace = juce::jmax (0, juce::jmin (avail - audioSpace, idealPalette));
    auto place = [&tb,h] (juce::Component& c, int width)
    {
        c.setVisible (width > 0);
        if (width > 0)
        {
            auto slot = tb.removeFromLeft (width);
            c.setBounds (slot.withSizeKeepingCentre (slot.getWidth(), h));
        }
    };
    auto audio = tb.removeFromRight (audioSpace);
    gainBtn.setBounds (audio.withSizeKeepingCentre (audio.getWidth(), h));
    gainBtn.setVisible (audio.getWidth() > 0);
    const auto prevThemeBounds = themeBar.getBounds();
    const auto nextThemeBounds = tb.removeFromLeft (colorSpace).reduced (0, PinkXP::ui (2));
    themeBar.setBounds (nextThemeBounds);
    themeBar.setVisible (colorSpace > 0);
    if (colorSpace > 0 && nextThemeBounds == prevThemeBounds)
        themeBar.resized();
    if (full) toolbarDividerXs.push_back (tb.getX() + gap / 2);
    tb.removeFromLeft (gap);
    place (layoutPresetBox, presetW);
   #if defined(Y2K_PETJAM_INTEGRATED)
    if (storage > 0) tb.removeFromLeft (gap);
    place (petStorageBtn_, storage > 0 ? storage - gap : 0);
   #endif
    if (full && hasWorkshop) toolbarDividerXs.push_back (tb.getX() + gap / 2);
    tb.removeFromLeft (gap);
    place (toolbarOverflowBtn, overflow ? auxiliary - gap : 0);
    place (workshopBtn_, full && hasWorkshop ? m.shopW : 0);
    if (full && hasWorkshop) tb.removeFromLeft (gap);
    place (shareCardBtn, full && hasShare ? m.shareW : 0);
    pluginViewBtn_.setButtonText (full ? "View" : "...");
    pluginViewBtn_.setTitle (y2k::tr ("View"));
    place (pluginViewBtn_, plugin ? (full ? m.viewW : auxiliary - gap) : 0);
    if (gainPopupVisible && ! gainSliderDragging) positionAudioPanel();
}

void ModuleWorkspace::resized()
{
    if (moduleClampSuppressDepth_ == 0 && palettePanel != nullptr && palettePanel->isShowing())
        palettePanel->dismiss();

    toolbarDividerXs.clear();
    audioSourceLabel.setVisible (false);
    audioSourceBox.setVisible (false);
    fpsBtn.setVisible (false);
    fpsLabel.setVisible (false);
    langBox.setVisible (false);
    wallpaperBtn.setVisible (false);
    stickBtn.setVisible (false);
    stickExitBtn.setVisible (false);
    stickToggleBtn.setVisible (false);
    if (isToolbarShown())
    {
        hideBtn.setVisible (false);
        layoutFooter();
    }
    else
    {
        for (juce::Component* c : std::array<juce::Component*, 7> {
                 &themeBar, &layoutPresetBox, &toolbarOverflowBtn, &shareCardBtn,
                 &workshopBtn_, &pluginViewBtn_, &gainBtn })
            c->setVisible (false);
       #if defined(Y2K_PETJAM_INTEGRATED)
        petStorageBtn_.setVisible (false);
       #endif
        setGainPopupVisible (false);
        hideBtn.setVisible (pureMeterMode_ && cornerShowRevealed_);
        if (hideBtn.isVisible())
        {
            hideBtn.setBounds (getCornerShowButtonBounds());
            hideBtn.toFront (false);
        }
    }

    // 底部工具栏背景板：正常态显示在模块之上；纯仪表隐藏态始终隐藏
    if (toolbarBackdrop != nullptr)
    {
        const bool showBackdrop = isToolbarShown();
        toolbarBackdrop->setBounds (getToolbarArea());
        toolbarBackdrop->setVisible (showBackdrop);
        if (showBackdrop)
            toolbarBackdrop->repaint();
    }

    // 模块自身保留各自 bounds；但要保证不越界（窗口缩小时裁剪）
    //
    // ⚠ bug1 修复：原先无条件 jlimit 会在"加载布局时 canvas 尚未恢复到用户
    //   保存时的尺寸"场景下，把所有模块挤进左上角。现在只在"真的需要"时夹紧：
    //     · 宽/高大于 canvas 时先把尺寸缩下来（避免 jlimit 的 UB 区间）；
    //     · 只有当模块完全跑到 canvas 右/下侧之外（起点不可见）时才回拉；
    //       部分超出 canvas 的模块保持原坐标不动 —— 等窗口放大后自然可见，
    //       避免"先打开插件 → canvas 暂时小 → 模块被强夹 → 后面窗口放大也不回来"。
    //
    // ⚠ Hide/Show 切换保护（2026-05）：
    //   chromeTransitionActive 为 true 时（Editor 正在做 Hide/Show 过渡），
    //   canvas 会短暂比最终尺寸更小（Show 时 chromeVisible 先翻转让 canvas 裁
    //   出 toolbar 的 36px，但窗口高度还未被放大 62px），如果此时 clamp 会把
    //   模块高度永久夹小。切换结束后 Editor 会再触发一次 resized，clamp 会在
    //   那时以正确尺寸执行。
    //
    // ⚠ 布局锁定保护（v1.9.0）：
    //   layoutLocked 为 true 时（L 按钮按下），窗口尺寸应被 freeze，不应发生
    //   resize；但作为防御层，若因 auto-hide resizeLimits 竞态等原因意外触发
    //   resized()，跳过模块 clamp 以保护模块尺寸不被意外压缩。
    auto canvas = getCanvasArea();
    if (minimalMode_)
    {
        // 极简模式（milkdrop-only）：唯一模块始终铺满 canvas，随窗口 resize 自适应。
        for (auto* m : modules)
            if (m->getBounds() != canvas)
                m->setBounds(canvas);
    }
    else if (! chromeTransitionActive && (! isLayoutLocked() || PinkXP::isWallpaperRuntimeActive())
             && moduleClampSuppressDepth_ == 0 && ! startupRestorePending_ && ! backdropWindowTransitionPending_)
    {
        adaptModulesToCanvasResize();
    }

    // ⚠ bug1 三次修复（2026-04-23）：
    //   这里曾经对 perlerImages 做过 clamp（先无条件 jlimit，后改成"完全越界才回拉"），
    //   但两种策略都在"启动瞬间 canvas 尚未恢复到用户上次保存时的尺寸"这一过渡期
    //   会有损地改写 topLeft，导致"把图片放右下角 → 关闭 → 重开 → 图片永久缩到
    //   默认小窗口的右下（看起来是左上方向移动）"这一不可逆 bug。
    //
    //   最终结论：resized() 里**不再**改写任何 perlerImage 的坐标。
    //   其他真正需要 clamp 的路径（addPerlerImageFromFile / mouseDrag /
    //   rebuildPerlerImage* 等）都已各自做好边界保护。resized() 只是一个
    //   随窗口尺寸抖动频繁触发的钩子，它不应该永久改写用户数据——就算图片
    //   暂时完全不可见，用户把窗口放大就能重新看到。

    // 底部工具栏背景板与全部控件始终保持在所有模块与贴画之上
    layoutPresetRestoreBanner();
    if (isToolbarShown())
        raiseToolbarOverlay();
    else
    {
        if (presetRestoreBanner_ != nullptr && presetRestoreBanner_->isVisible())
            presetRestoreBanner_->toFront (false);
        if (pureMeterMode_ && cornerShowRevealed_ && hideBtn.isVisible())
            hideBtn.toFront (false);
    }

    // P7：窗口尺寸变化 → 画布背景缓存下次 paint 时重建
    canvasBgCacheDirty = true;

    // v3.0.1：最大化中的模块跟随新的 canvas（窗口/预设尺寸变化后仍铺满）
    //   启动恢复窗口期画布尚未到达最终尺寸，延后到 endStartupWindowRestore() 统一贴合。
    if (! startupRestorePending_ && ! backdropWindowTransitionPending_)
        reapplyMaximizeIfNeeded();

    // v3.5：外部模块设置面板跟随新画布重定位并保持在最前
    ModulePanel::relayoutOpenControlDrawers();

    // 工具栏局部重排期间若内嵌调色工作台仍展开，保持其位于模块与工具栏控件之上（不触碰独立悬浮窗）
    if (palettePanel != nullptr && palettePanel->isShowing() && ! palettePanel->isFloating())
        palettePanel->toFront (false);

    // 同步透明背景模式下工具栏与浮层底板的透明度（非透明模式拖拽期跳过无意义的 map 查表）
    if (! PinkXP::isInteractiveWindowResizeActive() || PinkXP::isTransparentBackdrop())
        runWorkspaceTransparentSync (this);
}

void ModuleWorkspace::relayoutToolbarOnly()
{
    const juce::ScopedValueSetter<int> guard (moduleClampSuppressDepth_,
                                              moduleClampSuppressDepth_ + 1);
    resized();
}
void ModuleWorkspace::clearPureMeterStretchBackup() noexcept
{
    pureMeterStretch_.active        = false;
    pureMeterStretch_.normalCanvasY = 0;
    pureMeterStretch_.normalCanvasH = 0;
    pureMeterStretch_.moduleBounds.clear();
    pureMeterStretch_.perlerTopLefts.clear();
}

void ModuleWorkspace::capturePureMeterStretchBackup (juce::Rectangle<int> normalCanvas)
{
    clearPureMeterStretchBackup();
    if (minimalMode_ || normalCanvas.getHeight() <= 0)
        return;

    pureMeterStretch_.active        = true;
    pureMeterStretch_.normalCanvasY = normalCanvas.getY();
    pureMeterStretch_.normalCanvasH = normalCanvas.getHeight();

    for (auto* m : modules)
    {
        if (m == nullptr || m == maximizedPanel.getComponent())
            continue;
        pureMeterStretch_.moduleBounds[m] = m->getBounds();
    }

    for (auto* pimg : perlerImages)
    {
        if (pimg == nullptr)
            continue;
        pureMeterStretch_.perlerTopLefts[pimg] = pimg->topLeft;
    }
}

void ModuleWorkspace::applyPureMeterVerticalStretch()
{
    if (! pureMeterMode_ || ! pureMeterStretch_.active || minimalMode_
        || pureMeterStretch_.normalCanvasH <= 0)
        return;

    const auto newCanvas = getCanvasArea();
    const int  oldY      = pureMeterStretch_.normalCanvasY;
    const int  oldH      = pureMeterStretch_.normalCanvasH;
    const int  newY      = newCanvas.getY();
    const int  newH      = newCanvas.getHeight();
    if (newH <= oldH)
        return;

    const double scaleY = (double) newH / (double) oldH;
    auto mapY = [oldY, newY, scaleY] (int y) -> int
    {
        return newY + (int) std::lround ((double) (y - oldY) * scaleY);
    };

    for (auto* m : modules)
    {
        if (m == nullptr || m == maximizedPanel.getComponent())
            continue;

        const auto it = pureMeterStretch_.moduleBounds.find (m);
        if (it == pureMeterStretch_.moduleBounds.end())
            continue;

        const auto orig = it->second;
        if (m->usesCustomFramelessChrome())
        {
            // 固定尺寸无框舞台（如 VirtuPet）：保持原始宽高，仅按比例映射纵向中心
            const int mappedCenterY = mapY (orig.getCentreY());
            const int maxY = juce::jmax (newCanvas.getY(), newCanvas.getBottom() - orig.getHeight());
            const int dstY = juce::jlimit (newCanvas.getY(), maxY, mappedCenterY - orig.getHeight() / 2);
            m->setBounds (orig.getX(), dstY, orig.getWidth(), orig.getHeight());
        }
        else
        {
            // 共享边单调映射：相邻模块的底边与顶边映射到完全相同的整数像素，零 1px 缝隙、零重叠
            const int y0 = mapY (orig.getY());
            const int y1 = mapY (orig.getBottom());
            const int h  = juce::jmax (orig.getHeight(), y1 - y0);
            m->setBounds (orig.getX(), y0, orig.getWidth(), h);
        }
    }

    for (int i = 0; i < perlerImages.size(); ++i)
    {
        auto* pimg = perlerImages.getUnchecked (i);
        if (pimg == nullptr)
            continue;
        const auto it = pureMeterStretch_.perlerTopLefts.find (pimg);
        if (it == pureMeterStretch_.perlerTopLefts.end())
            continue;

        const auto origTopLeft  = it->second;
        const int  imgH         = pimg->getBounds().getHeight();
        const int  mappedCenter = mapY (origTopLeft.y + imgH / 2);
        const int  maxY         = juce::jmax (newCanvas.getY(), newCanvas.getBottom() - imgH);
        pimg->topLeft.y         = juce::jlimit (newCanvas.getY(), maxY, mappedCenter - imgH / 2);
        syncPerlerLayerBounds (i);
    }
}

void ModuleWorkspace::restorePureMeterVerticalStretch (juce::Rectangle<int> previousHiddenCanvas)
{
    const auto newCanvas = getCanvasArea();
    const bool canProportionalUnstretch = (! minimalMode_
                                           && previousHiddenCanvas.getHeight() > newCanvas.getHeight()
                                           && newCanvas.getHeight() > 0);
    const int    oldY   = previousHiddenCanvas.getY();
    const int    oldH   = juce::jmax (1, previousHiddenCanvas.getHeight());
    const int    newY   = newCanvas.getY();
    const double scaleY = (double) juce::jmax (1, newCanvas.getHeight()) / (double) oldH;
    auto mapY = [oldY, newY, scaleY] (int y) -> int
    {
        return newY + (int) std::lround ((double) (y - oldY) * scaleY);
    };

    for (auto* m : modules)
    {
        if (m == nullptr || m == maximizedPanel.getComponent())
            continue;

        if (pureMeterStretch_.active)
        {
            const auto it = pureMeterStretch_.moduleBounds.find (m);
            if (it != pureMeterStretch_.moduleBounds.end())
            {
                m->setBounds (it->second);
                continue;
            }
        }

        // 兜底：若布局是在隐藏态下新建/加载的（例如隐藏态切换预设或套用创意工坊方案），
        // 退出隐藏时按画布高度比例平滑缩回常规画布，避免底排被底部工具栏遮挡。
        if (canProportionalUnstretch)
        {
            const auto cur = m->getBounds();
            if (m->usesCustomFramelessChrome())
            {
                const int mappedCenterY = mapY (cur.getCentreY());
                const int maxY = juce::jmax (newCanvas.getY(), newCanvas.getBottom() - cur.getHeight());
                const int dstY = juce::jlimit (newCanvas.getY(), maxY, mappedCenterY - cur.getHeight() / 2);
                m->setBounds (cur.getX(), dstY, cur.getWidth(), cur.getHeight());
            }
            else
            {
                int y0 = mapY (cur.getY());
                int y1 = mapY (cur.getBottom());
                const int minH = juce::jmin (newCanvas.getHeight(), m->getMinHeight());
                int h = juce::jlimit (minH, newCanvas.getHeight(), juce::jmax (minH, y1 - y0));
                const int maxY = juce::jmax (newCanvas.getY(), newCanvas.getBottom() - h);
                y0 = juce::jlimit (newCanvas.getY(), maxY, y0);
                m->setBounds (cur.getX(), y0, cur.getWidth(), h);
            }
        }
    }

    for (int i = 0; i < perlerImages.size(); ++i)
    {
        auto* pimg = perlerImages.getUnchecked (i);
        if (pimg == nullptr)
            continue;

        if (pureMeterStretch_.active)
        {
            const auto it = pureMeterStretch_.perlerTopLefts.find (pimg);
            if (it != pureMeterStretch_.perlerTopLefts.end())
            {
                pimg->topLeft = it->second;
                syncPerlerLayerBounds (i);
                continue;
            }
        }

        if (canProportionalUnstretch)
        {
            const int imgH         = pimg->getBounds().getHeight();
            const int mappedCenter = mapY (pimg->topLeft.y + imgH / 2);
            const int maxY         = juce::jmax (newCanvas.getY(), newCanvas.getBottom() - imgH);
            pimg->topLeft.y        = juce::jlimit (newCanvas.getY(), maxY, mappedCenter - imgH / 2);
            syncPerlerLayerBounds (i);
        }
    }

    clearPureMeterStretchBackup();
    captureResizeReference();
}

void ModuleWorkspace::setChromeVisible (bool shouldBeVisible, bool syncPureMeterMode)
{
    const bool targetPureMeter = (! shouldBeVisible) && syncPureMeterMode;
    if (chromeVisible == shouldBeVisible && pureMeterMode_ == targetPureMeter)
        return;

    const bool enteringPureMeter = (! shouldBeVisible && targetPureMeter && ! pureMeterMode_);
    const bool exitingPureMeter  = (shouldBeVisible && pureMeterMode_);
    const auto preCanvas         = getCanvasArea();

    if (enteringPureMeter)
        capturePureMeterStretchBackup (preCanvas);

    // 开启 Hide/Show 过渡保护：期间 resized() 末尾的模块 clamp 被跳过，
    //   避免中间态 canvas 暂时与最终尺寸不一致导致模块高度被永久夹紧。
    chromeTransitionActive = true;

    chromeVisible  = shouldBeVisible;
    pureMeterMode_ = targetPureMeter;

    // 无论进入还是退出纯仪表隐藏态，先清零旧浮层、悬停防迷路提示与右上角单颗唤醒按钮，保证进入瞬间 0 非仪表像素
    toolbarOverlayRevealed = false;
    cornerShowRevealed_    = false;
    setPureMeterHoverHintAlpha (0.0f);
    if (chromeVisible)
        clearStatusToast();

    if (! chromeVisible && pureMeterMode_)
    {
        // 进入纯仪表隐藏态：关闭全部悬浮面板 / 模块控制抽屉 / 拼豆聚焦装饰，确保界面只剩仪表
        dismissTransientOverlays();
        const int oldFocus  = focusedPerlerIdx;
        focusedPerlerIdx    = -1;
        deleteBtnHovered    = false;
        deleteBtnPressed    = false;
        draggingPerlerIdx   = -1;
        resizingPerlerIdx   = -1;
        cellSizeDraggingIdx = -1;
        pendingCellSize     = -1;
        opacityDraggingIdx  = -1;
        if (oldFocus >= 0)
            syncPerlerLayerBounds (oldFocus);
        clearDragPreview();
    }

    // 按钮文案与高亮：纯仪表隐藏态下（浮层工具栏）高亮显示 "Show"，并禁用会改写模块布局/大小的编辑控件
    hideBtn.setButtonText (chromeVisible ? "Focus" : "Show");
    hideBtn.setDimWhenIdle (false);
    hideBtn.setPureMeterActive (! chromeVisible);
    layoutPresetBox.setEnabled (! pureMeterMode_);

    // 同步全部嵌入模块的纯仪表隐藏态：
    //   · 开启时隐藏模块外框、标题栏、按钮及内部非仪表控件，仪表内容放大铺满整块模块（覆盖原标题栏）
    //   · 关闭时恢复模块外框与标题栏，并解锁模块尺寸调整
    for (auto* m : modules)
    {
        if (m != nullptr && ! m->usesCustomFramelessChrome())
            m->setMeterOnlyMode (pureMeterMode_);
    }

    resized();

    // 通知外部（Editor 会据此隐藏/显示顶部 TitleBar（保持整窗尺寸不变）、
    //   同步锁定浮动窗口与主窗缩放边框，并重新定位 workspace 铺满或让出顶部标题栏）。
    //   Editor 的回调内部会再触发若干 resized()，期间 chromeTransitionActive 仍为 true，模块 bounds 不会被误 clamp。
    if (onChromeVisibleChanged)
        onChromeVisibleChanged (chromeVisible);

    // 保持窗口尺寸不变：workspace 已到达最终高度，按常规画布 ↔ 隐藏画布等比纵向拉伸/无损还原所有模块。
    if (enteringPureMeter)
        applyPureMeterVerticalStretch();
    else if (exitingPureMeter)
        restorePureMeterVerticalStretch (preCanvas);

    // 过渡结束：关闭保护开关，再跑一次 resized() 让最终态的 clamp（如需要）与最大化模块贴合正常执行。
    chromeTransitionActive = false;
    resized();

    // repaint 必须在回调与纵向拉伸之后执行，此时 workspace 与模块均已处于最终几何。
    repaint();
}

// ----------------------------------------------------------
// Hit-test 挖洞：让 Editor 的顶部浮动按钮/标题文字事件能冒泡到父组件
// ----------------------------------------------------------
void ModuleWorkspace::setHitTestHoles (const juce::Array<juce::Rectangle<int>>& holes)
{
    hitTestHoles = holes;
}

bool ModuleWorkspace::hitTest (int x, int y)
{
    // 关键：JUCE 的 getComponentAt 会先对当前组件做 hitTest，
    //   若返回 false 则直接返回 nullptr，根本不会继续下钻子组件！
    //   因此这里必须在返回 false 之前，先确认该坐标点上没有任何可见的模块子组件覆盖
    //   —— 如果有模块覆盖，则返回 true，JUCE 会继续向下分发事件给模块，
    //       从而满足"模块遮挡浮层时独占鼠标"的需求；
    //   —— 如果确实是空白区且落在挖洞矩形内，再返回 false 让事件冒泡给父组件（Editor）。
    const juce::Point<int> p { x, y };

    // Hide 浮层标题栏区域：无论是否有模块覆盖，一律交给 Editor（浮层在模块之上）
    if (overlayPassThroughRect.contains (p))
        return false;

    bool insideHole = false;
    for (const auto& h : hitTestHoles)
    {
        if (h.contains (p))
        {
            insideHole = true;
            break;
        }
    }

    if (! insideHole)
        return true;

    // 在挖洞区域内：检查是否有任何可见 ModulePanel 覆盖该点。
    //   倒序遍历（与 getComponentAt 的 z-order 顺序一致：数组尾部为最前 child）。
    for (int i = modules.size(); --i >= 0;)
    {
        if (auto* m = modules.getUnchecked (i))
        {
            if (m->isVisible() && m->getBounds().contains (p)
                && m->hitTest (p.x - m->getX(), p.y - m->getY()))
                return true; // 有模块覆盖 → 让 JUCE 继续下钻，事件会被模块独占
        }
    }

    // 挖洞区且无模块覆盖 → 事件冒泡给 Editor
    return false;
}

// ==========================================================
// 音频信号来源下拉框 —— 外部填充 / 查询接口
// ==========================================================
namespace
{
    // 把 items[i...] 里 submenuPath 以 prefix 开头的**连续**条目加进 menu：
    //   路径正好等于 prefix → 普通条目；路径更深 → 递归成子菜单（支持任意层）。
    //   条目 ID 一律 = 下标 + 1（各层共用同一套 ID，ComboBox 会递归查找）。
    // 返回这一层（含子层）是否包含当前选中项：包含时给子菜单标题也打勾，
    //   这样不展开子菜单也能看出"现在选的是它里面的某一项"。
    bool addAudioSourceMenuItems (juce::PopupMenu& menu,
                                  const juce::Array<ModuleWorkspace::AudioSourceItem>& items,
                                  int& i,
                                  const juce::StringArray& prefix,
                                  int selectIdx)
    {
        bool holdsSelection = false;

        while (i < items.size())
        {
            const auto& it   = items.getReference (i);
            const auto& path = it.submenuPath;

            bool underPrefix = path.size() >= prefix.size();
            for (int k = 0; underPrefix && k < prefix.size(); ++k)
                underPrefix = (path[k] == prefix[k]);
            if (! underPrefix)
                break;   // 这一项属于上层（或别的分支），交还给调用方

            if (path.size() == prefix.size())
            {
                if (it.separatorBefore && menu.getNumItems() > 0)
                    menu.addSeparator();
                // sourceId 为空 = 提示行：灰显、不可选
                menu.addItem (i + 1, it.displayName, it.sourceId.isNotEmpty(), i == selectIdx);
                holdsSelection = holdsSelection || (i == selectIdx);
                ++i;
                continue;
            }

            const bool sepBeforeSub = it.separatorBefore;
            juce::StringArray childPrefix (prefix);
            childPrefix.add (path[prefix.size()]);

            juce::PopupMenu sub;
            const bool childHolds = addAudioSourceMenuItems (sub, items, i, childPrefix, selectIdx);
            if (sepBeforeSub && menu.getNumItems() > 0)
                menu.addSeparator();
            menu.addSubMenu (path[prefix.size()], sub, true,
                             std::unique_ptr<juce::Drawable>(), childHolds);
            holdsSelection = holdsSelection || childHolds;
        }

        return holdsSelection;
    }
}

int ModuleWorkspace::firstSourceInMenu (const juce::String& menuName) const
{
    for (int i = 0; i < audioSourceItems.size(); ++i)
        if (audioSourceItems.getReference (i).submenuPath[0] == menuName)   // 越界返回空串
            return i;
    return -1;
}

void ModuleWorkspace::showSourceMenu (juce::Component& anchor, const juce::String& menuName)
{
    if (onAudioSourceListRequested) onAudioSourceListRequested (menuName);
    juce::PopupMenu menu;
    menu.setLookAndFeel (&getPinkXPLookAndFeel());
    juce::StringArray ids;
    for (const auto& it : audioSourceItems) ids.add (it.sourceId);
    int first = firstSourceInMenu (menuName);
    if (first < 0) return;
    addAudioSourceMenuItems (menu, audioSourceItems, first, { menuName }, audioSourceBox.getSelectedId() - 1);
    auto opts = PinkXP::withFullScreenMenuArea (juce::PopupMenu::Options().withTargetComponent (anchor)
                                             .withDeletionCheck (*this), anchor);
    juce::Component::SafePointer<ModuleWorkspace> safe (this);
    menu.showMenuAsync (opts, [safe, ids] (int result)
    {
        if (safe != nullptr && safe->gainPopupVisible && result > 0 && result <= ids.size())
            safe->requestAudioSource (ids[result - 1]);
    });
}

void ModuleWorkspace::setAudioSourceItems (const juce::Array<AudioSourceItem>& items,
                                           const juce::String& selectedSourceId)
{
    audioSourceItems = items;
    audioSourceBox.clear (juce::dontSendNotification);

    int selectIdx = -1;
    for (int i = 0; i < audioSourceItems.size(); ++i)
        if (selectedSourceId.isNotEmpty()   // 空 sourceId 是提示行，不能被"选中"
            && audioSourceItems.getReference (i).sourceId == selectedSourceId)
            selectIdx = i;

    // 若外部指定了 selectedSourceId 则按它选；否则默认选第 0 项（不触发回调，避免启动抖动）
    if (selectIdx < 0 && ! audioSourceItems.isEmpty())
        selectIdx = 0;

    // 顶层条目 + 按 submenuPath 逐级展开的子菜单（见 addAudioSourceMenuItems）
    int next = 0;
    addAudioSourceMenuItems (*audioSourceBox.getRootMenu(), audioSourceItems, next, {}, selectIdx);

    if (selectIdx >= 0)
        audioSourceBox.setSelectedId (selectIdx + 1, juce::dontSendNotification);
    refreshAudioReadout();
    if (gainPopupVisible && gainPopupBackdrop != nullptr)
    {
        gainPopupBackdrop->sync();
        positionAudioPanel();
    }
}

juce::String ModuleWorkspace::getSelectedAudioSourceId() const
{
    const int idx = audioSourceBox.getSelectedId() - 1;   // ID = 下标 + 1
    if (idx < 0 || idx >= audioSourceItems.size()) return {};
    return audioSourceItems.getReference (idx).sourceId;
}

void ModuleWorkspace::setAudioSourceUiVisible (bool shouldBeVisible)
{
    if (audioSourceUiVisible == shouldBeVisible) return;
    audioSourceUiVisible = shouldBeVisible;
    refreshAudioReadout();
    if (gainPopupBackdrop != nullptr) gainPopupBackdrop->sync();

    // 立刻同步控件可见性（resized 里还会再做一次，这里是"显式显隐"的即时反馈）
    if (! shouldBeVisible)
    {
        audioSourceBox.setVisible (false);
        audioSourceLabel.setVisible (false);
    }

    // 触发 toolbar 重新分配剩余空间（剩下的给 themeBar）；仅重排工具栏不夹紧模块
    relayoutToolbarOnly();
    repaint();
}

void ModuleWorkspace::setLayoutPresetUiVisible (bool shouldBeVisible)
{
    if (layoutPresetUiVisible == shouldBeVisible) return;
    layoutPresetUiVisible = shouldBeVisible;

    rebuildLayoutPresetItems();
    if (! isPresetDropdownAvailable())
        layoutPresetBox.setVisible (false);

    relayoutToolbarOnly();
    repaint();
}

void ModuleWorkspace::openPaletteForOnboarding()
{
    ensurePalettePanel();
    if (palettePanel == nullptr)
        return;
    palettePanel->useAppearanceHistory (appearancePreview_ != nullptr);
    palettePanel->show();
    updatePalettePanelPlacement();
}

void ModuleWorkspace::closePaletteForOnboarding()
{
    if (palettePanel != nullptr && palettePanel->isShowing())
        palettePanel->dismiss();
}

juce::Rectangle<int> ModuleWorkspace::getOpenPaletteBounds() const
{
    if (palettePanel != nullptr && palettePanel->isShowing() && ! palettePanel->isFloating())
        return palettePanel->getBounds();
    return {};
}

juce::Rectangle<int> ModuleWorkspace::getOnboardingSpotlightBounds (OnboardingSpotlightTarget target) const
{
    const auto canvas  = getCanvasArea();
    const auto toolbar = getToolbarArea();

    auto expandSafely = [this] (juce::Rectangle<int> r) -> juce::Rectangle<int>
    {
        if (r.isEmpty())
            return {};
        return r.expanded (4, 3).getIntersection (getLocalBounds());
    };

    switch (target)
    {
        case OnboardingSpotlightTarget::themeAndSkin:
            if (themeBar.isVisible() && ! themeBar.getBounds().isEmpty())
                return expandSafely (themeBar.getBounds());
            return ! toolbar.isEmpty() ? toolbar : canvas;

        case OnboardingSpotlightTarget::audioSource:
            if (gainBtn.isVisible()) return expandSafely (gainBtn.getBounds());
            return ! toolbar.isEmpty() ? toolbar : canvas;

        case OnboardingSpotlightTarget::presetsAndStick:
        {
            juce::Rectangle<int> r;
            if (layoutPresetBox.isVisible() && ! layoutPresetBox.getBounds().isEmpty())
                r = layoutPresetBox.getBounds();
            if (wallpaperBtn.isVisible() && ! wallpaperBtn.getBounds().isEmpty())
                r = r.isEmpty() ? wallpaperBtn.getBounds() : r.getUnion (wallpaperBtn.getBounds());
            if (stickBtn.isVisible() && ! stickBtn.getBounds().isEmpty())
                r = r.isEmpty() ? stickBtn.getBounds() : r.getUnion (stickBtn.getBounds());
            if (stickToggleBtn.isVisible() && ! stickToggleBtn.getBounds().isEmpty())
                r = r.isEmpty() ? stickToggleBtn.getBounds() : r.getUnion (stickToggleBtn.getBounds());
            if (! r.isEmpty())
                return expandSafely (r);
            return ! toolbar.isEmpty() ? toolbar : canvas;
        }

        case OnboardingSpotlightTarget::stickControl:
        {
            juce::Rectangle<int> r;
           #if JUCE_WINDOWS
            if (stickBtn.isVisible() && ! stickBtn.getBounds().isEmpty())
                r = stickBtn.getBounds();
            if (stickExitBtn.isVisible() && ! stickExitBtn.getBounds().isEmpty())
                r = r.isEmpty() ? stickExitBtn.getBounds() : r.getUnion (stickExitBtn.getBounds());
            if (stickToggleBtn.isVisible() && ! stickToggleBtn.getBounds().isEmpty())
                r = r.isEmpty() ? stickToggleBtn.getBounds() : r.getUnion (stickToggleBtn.getBounds());
           #endif
            if (! r.isEmpty())
                return expandSafely (r);
            return ! toolbar.isEmpty() ? toolbar : canvas;
        }

        case OnboardingSpotlightTarget::hideChrome:
            if (hideBtn.isVisible() && ! hideBtn.getBounds().isEmpty())
                return expandSafely (hideBtn.getBounds());
            return ! toolbar.isEmpty() ? toolbar : canvas;

        case OnboardingSpotlightTarget::exportVideo:
            if (shareCardBtn.isVisible()) return expandSafely (shareCardBtn.getBounds());
            if (toolbarOverflowBtn.isVisible() && ! toolbarOverflowBtn.getBounds().isEmpty())
                return expandSafely (toolbarOverflowBtn.getBounds());
            return ! toolbar.isEmpty() ? toolbar : canvas;

        case OnboardingSpotlightTarget::canvas:
        default:
            return canvas;
    }
}

void ModuleWorkspace::setStickActive (bool active, int edge)
{
    const int clampedEdge = active ? juce::jlimit (0, 3, edge) : 0;
    const bool edgeChanged = active && (stickEdge != clampedEdge);

    if (stickActive == active && ! edgeChanged) return;

    stickActive = active;
    stickEdge   = clampedEdge;

    // 同步给 LookAndFeel：驻留态的 ComboBox / PopupMenu 放宽允许区域到整块显示器
    PinkXP::setStickDockState (stickActive, stickEdge == 1);

    if (active)
        stickToggleBtn.setSelectedId (stickEdge + 1, juce::dontSendNotification);

    // 未激活显示 STICK，激活显示 X + 当前边选择按钮（STICK 隐藏）
    stickBtn.setVisible       (stickUiVisible && ! active);
    stickExitBtn.setVisible   (stickUiVisible && active);
    stickToggleBtn.setVisible (stickUiVisible && active);

    // stick 态的预设下拉按当前方向切换为横向条或竖向侧栏预设；退出后恢复完整列表
    rebuildLayoutPresetItems();

    relayoutToolbarOnly();
    repaint();
}

void ModuleWorkspace::updatePresetBoxTooltip()
{
    if (saveLoadUiVisible && layoutPresetUiVisible)
    {
        layoutPresetBox.setTooltip (y2k::help::make ("Presets",
            "Save or load local .settings presets, or rearrange the workspace with built-in "
            "one-click layouts."));
    }
    else if (saveLoadUiVisible)
    {
        layoutPresetBox.setTooltip (y2k::help::make ("Presets",
            "Save your current module layout to a .settings file or load a saved local preset."));
    }
    else
    {
        layoutPresetBox.setTooltip (y2k::help::make ("Layout presets",
            "Rearrange the workspace in one click for everyday desktop, mixing, mastering, "
            "vocal/podcast, DJ, streaming overlays, MV and full-screen command centers. "
            "Replaces the current module layout."));
    }
}

void ModuleWorkspace::launchSavePresetChooser()
{
    const auto defaultFile = getDefaultSettingsFile();
    const auto fallbackDir = lastPresetDirectory_.isDirectory()
                                 ? lastPresetDirectory_
                                 : defaultFile.getParentDirectory();
    const auto startDir = PinkXP::RememberedFolder::get ("preset", fallbackDir);
    const auto startTarget = startDir.isDirectory()
                                 ? startDir.getChildFile (defaultFile.getFileName())
                                 : defaultFile;
    activeFileChooser_ = std::make_unique<juce::FileChooser> (
        y2k::tr ("Save current settings as preset"),
        startTarget,
        "*.settings");

    const auto flags = juce::FileBrowserComponent::saveMode
                     | juce::FileBrowserComponent::canSelectFiles
                     | juce::FileBrowserComponent::warnAboutOverwriting;

    juce::Component::SafePointer<ModuleWorkspace> safe (this);
    activeFileChooser_->launchAsync (flags, [safe](const juce::FileChooser& fc)
    {
        if (safe == nullptr) return;
        auto result = fc.getResult();
        safe->activeFileChooser_.reset();
        if (result == juce::File{}) return;                 // 用户取消
        if (result.getFileExtension().isEmpty())
            result = result.withFileExtension ("settings");  // 补全后缀
        safe->lastPresetDirectory_ = result.getParentDirectory();
        PinkXP::RememberedFolder::set ("preset", result);
        if (safe->onSavePresetRequested)
            safe->onSavePresetRequested (result);
    });
}

void ModuleWorkspace::launchLoadPresetChooser()
{
    const auto fallbackDir = lastPresetDirectory_.isDirectory()
                                 ? lastPresetDirectory_
                                 : getDefaultSettingsFile().getParentDirectory();
    const auto startDir = PinkXP::RememberedFolder::get ("preset", fallbackDir);
    activeFileChooser_ = std::make_unique<juce::FileChooser> (
        y2k::tr ("Load preset"),
        startDir,
        "*.settings;*.y2kpalette;manifest.json;payload.xml");

    const auto flags = juce::FileBrowserComponent::openMode
                     | juce::FileBrowserComponent::canSelectFiles;

    juce::Component::SafePointer<ModuleWorkspace> safe (this);
    activeFileChooser_->launchAsync (flags, [safe](const juce::FileChooser& fc)
    {
        if (safe == nullptr) return;
        const auto result = fc.getResult();
        safe->activeFileChooser_.reset();
        if (result == juce::File{} || ! result.existsAsFile()) return;   // 用户取消/无效
        safe->lastPresetDirectory_ = result.getParentDirectory();
        PinkXP::RememberedFolder::set ("preset", result);
        if (safe->onLoadPresetRequested)
            safe->onLoadPresetRequested (result);
    });
}

bool ModuleWorkspace::canUndoCanvasCommand() const
{
    return ! undoStack_.empty() && undoStack_.back().canvasCommand && ! wheelResizeUndoPending_
        && ! isLayoutLocked() && ! minimalMode_ && ! appearancePreview_
        && (! canReplaceCanvas || canReplaceCanvas());
}

bool ModuleWorkspace::replaceCanvasModules (bool randomFill, juce::Random& rng)
{
    using T = ModuleType;
    if (isLayoutLocked() || minimalMode_ || availableTypes.size() <= 1 || appearancePreview_
        || (canReplaceCanvas && ! canReplaceCanvas()))
        return false;

    // Stage the entire new layout before touching the current one. This keeps
    // a failed factory or an unusually narrow host from leaving a partial desk.
    std::vector<std::unique_ptr<ModulePanel>> next;
    if (randomFill)
    {
        const auto cells = y2k::canvas::fillPlan (getCanvasArea(), rng);
        if (! factory || cells.empty()) return false;
        const y2k::ui::ModuleStickyBackup::ScopedWriteSuppress stickyGuard;
        // No automatic players, recorder, single-instance GL engine, or
        // user-authored text. Put a visual in the large cell and alternate
        // precise readouts with histories and spatial displays elsewhere.
        enum Role { lead, reading, history, spatial };
        struct Instrument { T type; Role role; float aspect; };
        constexpr Instrument pool[] {
            { T::liquidChrome, lead, 1.55f }, { T::stereoSpeakers, lead, 1.75f },
            { T::visualStage, lead, 1.15f }, { T::spectrogram3d, lead, 1.6f },
            { T::spectrogram, history, 2.15f }, { T::waveform, history, 2.9f },
            { T::wovenScope, history, 2.5f }, { T::spectrum, history, 1.8f },
            { T::oscilloscope, history, 2.f }, { T::stereoMap, spatial, 1.7f },
            { T::phase, spatial, 1.f }, { T::stereoField, spatial, 1.5f },
            { T::harmonicRoll, spatial, 1.65f }, { T::vuMeter, reading, 1.55f },
            { T::tempoKey, reading, 1.5f }, { T::dynamics, reading, 1.25f },
            { T::loudness, reading, 1.f }, { T::systemMonitor, reading, 1.5f },
            { T::utility, reading, 1.7f }
        };
        std::vector<T> used;
        const auto start = rng.nextInt (3);
        for (const auto& cell : cells)
        {
            const int i = (int) next.size();
            const Role desired = i == 0 ? lead : i == 1 ? reading
                                 : static_cast<Role> (1 + (start + i) % 3);
            const float aspect = (float) cell.getWidth() / (float) cell.getHeight();
            std::vector<std::pair<float, T>> candidates;
            for (const auto& item : pool)
            {
                if (! canAddType (item.type) || std::find (used.begin(), used.end(), item.type) != used.end())
                    continue;
                const bool compact = cell.getWidth() < 172 || cell.getHeight() < 115;
                const float penalty = compact && (item.role == lead || item.type == T::systemMonitor
                    || item.type == T::harmonicRoll || item.type == T::tempoKey) ? 2.5f : 0.f;
                const float score = rng.nextFloat() + (item.role == desired ? .93f : 0.f)
                                  - std::abs (std::log (aspect / item.aspect)) * .85f - penalty;
                candidates.emplace_back (score, item.type);
            }
            std::sort (candidates.rbegin(), candidates.rend());
            for (const auto& entry : candidates)
            {
                auto panel = factory (entry.second);
                if (! panel || panel->getMinWidth() > cell.getWidth() || panel->getMinHeight() > cell.getHeight())
                    continue;
                panel->captureFactoryParamDefaultsIfNeeded();
                if (entry.second == T::utility) panel->setParamValue ("tool", 5); // clock
                // Theme exclusive is an opt-in Easter egg; Random Fill stays on standard module styles.
                panel->randomiseBaseStyle (rng, false);
                panel->setBounds (cell);
                next.push_back (std::move (panel));
                used.push_back (entry.second);
                break;
            }
            if (next.size() == (size_t) i) return false;
        }
    }
    else if (std::none_of (modules.begin(), modules.end(), [] (const ModulePanel* m)
             { return m->getModuleType() != T::virtuPet; }))
        return false;

    const auto title = y2k::tr (randomFill ? "Random Fill" : "Clear All Modules");
    clearStatusToast();
    discardStyleVisit();
    {
        ScopedUndoTransaction transaction (*this, title);
        const juce::ScopedValueSetter<bool> mute (suspendNotifications, true);
        pendingPreChangeTree_ = juce::ValueTree();
        clearPureMeterStretchBackup();
        invalidateResizeReference();
        maximizedPanel = nullptr;
        maximizedRestoreBounds = {};
        maximizedAppliedSize = {};
        maximizedCanvasSize = {};
        for (int i = modules.size(); --i >= 0;)
        {
            auto* panel = modules.getUnchecked (i);
            if (panel->getModuleType() == T::virtuPet) continue;
            panel->setControlPanelOpen (false);
            modules.remove (i);
        }
        for (auto& panel : next)
            addModule (std::move (panel), false);
        captureResizeReference();
        setActiveLayoutPresetId (-1);
    }
    if (onCanvasReplaced) onCanvasReplaced();
    notifyLayoutChanged();
    flushPendingLayoutChange();
    if (! undoStack_.empty() && undoStack_.back().description == title)
    {
        undoStack_.back().canvasCommand = true;
        ensureRestoreBanner().setContent (PresetRestoreBanner::Mode::undoCanvas, title, {});
        presentRestoreBanner (8500);
    }
    repaint();
    return true;
}

void ModuleWorkspace::handlePresetAccordionAction (int id)
{
    if (id <= 0)
        return;

    if (id >= kPresetActionBase)
    {
        // The backdrop menu below has an owner peer. Save the cursor in that
        // peer's coordinates even if the accordion was on a second display.
        const auto clickScreenPt = localPointToGlobal (getMouseXYRelative());
        juce::Component::SafePointer<ModuleWorkspace> safe (this);
        juce::MessageManager::callAsync ([safe, id, clickScreenPt]()
        {
            if (safe == nullptr) return;
            safe->layoutPresetBox.setSelectedId (0, juce::dontSendNotification);

            switch (id)
            {
                case kPresetActionFillCanvas:
                    if (safe->replaceCanvasModules (true, juce::Random::getSystemRandom())
                        && safe != nullptr && safe->presetAccordionPopup_ != nullptr
                        && ! safe->presetAccordionPopup_->isDismissed())
                        safe->presetAccordionPopup_->reflectRandomFill (kPresetActionUndoCanvas,
                            y2k::tr ("Undo") + "  " + y2k::tr ("Random Fill"));
                    break;
                case kPresetActionClearCanvas:
                    safe->replaceCanvasModules (false, juce::Random::getSystemRandom());
                    break;
                case kPresetActionUndoCanvas:
                    if (safe->canUndoCanvasCommand()) safe->undo();
                    break;
                case kPresetActionAddModule:
                    if (! safe->isLayoutLocked() && ! safe->minimalMode_)
                        safe->showAddMenu (safe->layoutPresetBox.getScreenBounds().getCentre());
                    break;
                case kPresetActionTitleBackdrop:
                    if (safe->onTitleBackdropRequested) safe->onTitleBackdropRequested();
                    break;
                case kPresetActionSaveLocal:
                    safe->launchSavePresetChooser();
                    break;
                case kPresetActionLoadLocal:
                    safe->launchLoadPresetChooser();
                    break;
                case kPresetActionWorkshopPublish:
                    if (safe->onWorkshopPublishClicked)
                        safe->onWorkshopPublishClicked();
                    break;
                case kPresetActionWorkshopDownload:
                    if (safe->onWorkshopClicked)
                        safe->onWorkshopClicked();
                    break;
                case kPresetActionOnboardingWizard:
                    if (safe->onOnboardingWizardClicked)
                        safe->onOnboardingWizardClicked();
                    break;
                case kPresetActionObsGuide:
                    if (safe->onOpenObsGuideClicked)
                        safe->onOpenObsGuideClicked();
                    break;
                case kPresetActionShareCard:
                    if (safe->onOpenShareCardClicked)
                        safe->onOpenShareCardClicked();
                    break;
                case kPresetActionExportVideo:
                    if (safe->onOpenExportVideoClicked)
                        safe->onOpenExportVideoClicked();
                    break;
                case kPresetActionRestorePrePreset:
                    if (safe->onRestorePrePresetLayoutClicked)
                        safe->onRestorePrePresetLayoutClicked();
                    break;
                case kPresetActionCopyShortCode:
                    if (safe->onCopyDeskShortCodeClicked)
                        safe->onCopyDeskShortCodeClicked();
                    break;
                case kPresetActionPasteShortCode:
                    if (safe->onPasteDeskShortCodeClicked)
                        safe->onPasteDeskShortCodeClicked();
                    break;
                case kPresetActionBackdropNormal:
                case kPresetActionBackdropGreenScreen:
                case kPresetActionBackdropTransparent:
                case kPresetActionBackdropClickThrough:
                {
                    const auto mode = (id == kPresetActionBackdropGreenScreen)  ? PinkXP::BackdropMode::greenScreen
                                    : (id == kPresetActionBackdropTransparent)  ? PinkXP::BackdropMode::transparent
                                    : (id == kPresetActionBackdropClickThrough) ? PinkXP::BackdropMode::transparentClickThrough
                                                                                : PinkXP::BackdropMode::normal;
                    if (safe->onBackdropModeSelectedFromUi)
                        safe->onBackdropModeSelectedFromUi (mode);
                    else
                        PinkXP::applyBackdropMode (mode);
                    if (auto* top = safe->getTopLevelComponent()) top->repaint();
                    else                                          safe->repaint();
                    break;
                }
                case kPresetActionBackdropOptions:
                {
                    juce::PopupMenu bdOptsMenu;
                    y2k::ui::populateBackdropVisibilityMenu (bdOptsMenu, 200);
                    const juce::Rectangle<int> anchor = (! clickScreenPt.isOrigin())
                                                            ? juce::Rectangle<int> (clickScreenPt.x, clickScreenPt.y, 1, 1)
                                                            : safe->layoutPresetBox.getScreenBounds();
                    auto opts = PinkXP::withFullScreenMenuArea (
                        juce::PopupMenu::Options()
                            .withTargetComponent (&safe->layoutPresetBox)
                            .withTargetScreenArea (anchor),
                        *safe);
                    bdOptsMenu.showMenuAsync (opts);
                    break;
                }
                default:
                    break;
            }
        });
        return;
    }

    const auto preset = (LayoutPreset) id;
    juce::Component::SafePointer<ModuleWorkspace> safe (this);
    juce::MessageManager::callAsync ([safe, preset]()
    {
        if (safe == nullptr) return;
        if (safe->onLayoutPresetChanged)
            safe->onLayoutPresetChanged (preset);
        if (safe == nullptr) return;
        safe->layoutPresetBox.setSelectedId (0, juce::dontSendNotification);
    });
}

void ModuleWorkspace::stepLayoutPreset (int delta)
{
    if (delta == 0 || presetRestoreBanner_ == nullptr || ! isPresetRestoreBannerVisible()
        || ! presetRestoreBanner_->canStepLayout() || ! presetRestoreBanner_->shouldDraw())
        return;

    // Only browse enabled built-ins in the current menu order. In Stick mode
    // the menu already contains just the compatible horizontal or side layouts.
    const auto state = buildPresetAccordionState();
    std::vector<int> ids;
    int current = -1;
    for (const auto& group : state.groups)
        for (const auto& item : group.items)
            if (item.enabled)
            {
                if (item.id == activeLayoutPresetId_)
                    current = (int) ids.size();
                ids.push_back (item.id);
            }

    const int count = (int) ids.size();
    if (current < 0 || count < 2) return;
    handlePresetAccordionAction (ids[(size_t) ((current + count + (delta < 0 ? -1 : 1)) % count)]);
}

y2k::ui::PresetAccordionState ModuleWorkspace::buildPresetAccordionState() const
{
    y2k::ui::PresetAccordionState st;
    st.expandedGroupIndex = -1; // ALL groups collapsed (▸) by default

    const bool hasLocal    = saveLoadUiVisible;
    const bool standaloneHeader = ! isPluginHostMode() && (bool) onTitleBackdropRequested;
    const bool hasWorkshop = workshopUiVisible && ! standaloneHeader;
    const bool hasWizard   = layoutPresetUiVisible && ! standaloneHeader;

    using Icon = y2k::ui::PresetAccordionIcon;

    st.utilityItems.push_back ({ kPresetActionAddModule, y2k::tr ("Add Module"), false,
        ! isLayoutLocked() && ! minimalMode_, Icon::addModule });
    if (availableTypes.size() > 1)
    {
        const bool editable = ! isLayoutLocked() && ! minimalMode_ && ! appearancePreview_
                           && (! canReplaceCanvas || canReplaceCanvas());
        const auto canvas = getCanvasArea();
        const bool nonEmpty = std::any_of (modules.begin(), modules.end(), [] (const ModulePanel* m)
        {
            return m->getModuleType() != ModuleType::virtuPet;
        });
        st.repeatActionId = kPresetActionFillCanvas;
        st.utilityItems.push_back ({ kPresetActionFillCanvas, y2k::tr ("Random Fill"), false,
                                     editable && factory != nullptr && canvas.getWidth() >= 64 && canvas.getHeight() >= 64,
                                     Icon::fillCanvas, "shuffle random" });
        st.utilityItems.push_back ({ kPresetActionClearCanvas, y2k::tr ("Clear All Modules"), false,
                                     editable && nonEmpty, Icon::clearCanvas, "clear empty" });
        if (canUndoCanvasCommand())
            st.utilityItems.push_back ({ kPresetActionUndoCanvas, y2k::tr ("Undo") + "  " + undoStack_.back().description,
                                         false, true, Icon::restorePrevious });
    }
    if (onCanRestorePrePresetLayout && onCanRestorePrePresetLayout() && onRestorePrePresetLayoutClicked)
    {
        st.utilityItems.push_back ({ kPresetActionRestorePrePreset, y2k::tr ("Restore Pre-Preset Layout"), false, true, Icon::restorePrevious });
    }
    if (! standaloneHeader && onOpenShareCardClicked)
    {
       #if JUCE_MAC
        st.utilityItems.push_back ({ kPresetActionShareCard, y2k::tr ("Desk Share Card (Cmd+Shift+S)"), false, true, Icon::shareCard });
       #else
        st.utilityItems.push_back ({ kPresetActionShareCard, y2k::tr ("Desk Share Card (Ctrl+Shift+S)"), false, true, Icon::shareCard });
       #endif
    }
    if (! standaloneHeader && onOpenExportVideoClicked)
    {
        st.utilityItems.push_back ({ kPresetActionExportVideo, y2k::tr ("Export Video (MP4)..."), false, true, Icon::exportVideo });
    }
    if (hasWizard)
    {
        if (onOnboardingWizardClicked)
            st.utilityItems.push_back ({ kPresetActionOnboardingWizard, y2k::tr ("Quick Setup Wizard..."), false, true, Icon::quickWizard });
        if (onOpenObsGuideClicked)
            st.utilityItems.push_back ({ kPresetActionObsGuide,         y2k::tr ("OBS Capture Help..."),   false, true, Icon::obsGuide });
    }
    if (hasLocal)
    {
        st.utilityItems.push_back ({ kPresetActionSaveLocal, y2k::tr ("Save Preset Locally"), false, true, Icon::saveLocal });
        st.utilityItems.push_back ({ kPresetActionLoadLocal, y2k::tr ("Load Local Preset"),   false, true, Icon::loadLocal });
    }
    if (! standaloneHeader && onCopyDeskShortCodeClicked)
        st.utilityItems.push_back ({ kPresetActionCopyShortCode,  y2k::tr ("Copy Desk Short Code"),       false, true, Icon::copyCode });
    if (onPasteDeskShortCodeClicked)
        st.utilityItems.push_back ({ kPresetActionPasteShortCode, y2k::tr ("Import Desk Short Code..."),  false, true, Icon::pasteCode });
    if (hasWorkshop)
    {
        st.utilityItems.push_back ({ kPresetActionWorkshopPublish,  y2k::tr ("Share to Workshop"),      false, true, Icon::workshopShare });
        st.utilityItems.push_back ({ kPresetActionWorkshopDownload, y2k::tr ("Download from Workshop"), false, true, Icon::workshopDownload });
    }

    if (standaloneHeader)
    {
        const auto terms = y2k::tr ("Backdrop Mode") + " " + y2k::tr ("Green Screen") + " " + y2k::tr ("Transparent Overlay") + " "
            + y2k::tr ("Transparent Click-Through") + " " + y2k::tr ("Transparent / Green Screen Options");
        st.backdropSearchLink = { kPresetActionTitleBackdrop, y2k::tr ("Background"), false, true,
            Icon::backdropMode, terms + " backdrop normal transparent alpha overlay click through green screen chroma obs" };
    }
    else
    {
        const bool isHost        = isPluginHostMode();
        const bool standaloneApp = ! isHost && (juce::JUCEApplicationBase::isStandaloneApp() || popOutEnabled_);
        const auto curBackdrop   = PinkXP::getBackdropMode();

        st.backdropGroupTitle = y2k::tr ("Backdrop Mode");
        st.backdropItems.push_back ({ kPresetActionBackdropNormal, y2k::tr ("Normal (Opaque)"),
                                      curBackdrop == PinkXP::BackdropMode::normal,
                                      true, Icon::backdropNormal, "normal opaque" });
        st.backdropItems.push_back ({ kPresetActionBackdropGreenScreen, y2k::tr ("Green Screen"),
                                      curBackdrop == PinkXP::BackdropMode::greenScreen,
                                      true, Icon::backdropGreen, "green screen chroma obs" });
        if (! isHost)
        {
            st.backdropItems.push_back ({ kPresetActionBackdropTransparent, y2k::tr ("Transparent Overlay"),
                                          curBackdrop == PinkXP::BackdropMode::transparent,
                                          true, Icon::backdropTransparent, "transparent alpha overlay" });
            if (standaloneApp)
            {
                st.backdropItems.push_back ({ kPresetActionBackdropClickThrough, y2k::tr ("Transparent Click-Through"),
                                              curBackdrop == PinkXP::BackdropMode::transparentClickThrough,
                                              true, Icon::backdropClickThrough, "transparent click through" });
            }

            y2k::ui::PresetAccordionItem bdOptsItem;
            bdOptsItem.id             = kPresetActionBackdropOptions;
            bdOptsItem.label          = y2k::tr ("Transparent / Green Screen Options");
            bdOptsItem.active         = false;
            bdOptsItem.enabled        = true;
            bdOptsItem.icon           = Icon::backdropOptions;
            bdOptsItem.searchKeywords = "transparent green screen options opacity elements chrome";
            bdOptsItem.formFactorTag  = ">";
            st.backdropItems.push_back (std::move (bdOptsItem));
        }
    }

    if (! layoutPresetUiVisible)
        return st;

    if (stickActive)
    {
        st.expandedGroupIndex = 0; // Auto-expand Stick layout choices immediately in Stick Mode
        y2k::ui::PresetAccordionGroup stickGrp;
        stickGrp.title = y2k::tr ("Stick Layouts");
        stickGrp.icon  = Icon::grpStick;
        if (stickEdge == 2 || stickEdge == 3)
        {
            const int classicId = (stickEdge == 3) ? (int) LayoutPreset::verticalRight
                                                   : (int) LayoutPreset::verticalLeft;
            stickGrp.items.push_back ({ classicId,                              y2k::tr ("Side: Classic"),        false, true });
            stickGrp.items.push_back ({ (int) LayoutPreset::stickSideTranscriber,        y2k::tr ("Side: Transcriber"),         false, true });
            stickGrp.items.push_back ({ (int) LayoutPreset::stickSideFocusedTranscriber, y2k::tr ("Side: Focused Transcriber"), false, true });
            stickGrp.items.push_back ({ (int) LayoutPreset::stickSidePolar,              y2k::tr ("Side: Polar Stage"),         false, true });
            stickGrp.items.push_back ({ (int) LayoutPreset::stickSideMixing,      y2k::tr ("Side: Mixing"),         false, true });
            stickGrp.items.push_back ({ (int) LayoutPreset::stickSideDesk,        y2k::tr ("Side: Desk Companion"), false, true });
            stickGrp.items.push_back ({ (int) LayoutPreset::stickSideBeatmaker,   y2k::tr ("Side: Beatmaker"),      false, true });
            stickGrp.items.push_back ({ (int) LayoutPreset::stickSideMastering,   y2k::tr ("Side: Mastering"),      false, true });
            stickGrp.items.push_back ({ (int) LayoutPreset::stickSideVisuals,     y2k::tr ("Side: Visuals"),        false, true });
        }
        else
        {
            const int classicId = (stickEdge == 1) ? (int) LayoutPreset::horizontalBottom
                                                   : (int) LayoutPreset::horizontalFull;
            stickGrp.items.push_back ({ classicId,                             y2k::tr ("Bar: Classic"),        false, true });
            stickGrp.items.push_back ({ (int) LayoutPreset::stickBarTranscriber, y2k::tr ("Bar: Transcriber"),    false, true });
            stickGrp.items.push_back ({ (int) LayoutPreset::stickBarPolar,       y2k::tr ("Bar: Polar Stage"),    false, true });
            stickGrp.items.push_back ({ (int) LayoutPreset::stickBarMixing,      y2k::tr ("Bar: Mixing"),         false, true });
            stickGrp.items.push_back ({ (int) LayoutPreset::stickBarVisuals,     y2k::tr ("Bar: Visuals"),        false, true });
            stickGrp.items.push_back ({ (int) LayoutPreset::stickBarDesk,        y2k::tr ("Bar: Desk Companion"), false, true });
            stickGrp.items.push_back ({ (int) LayoutPreset::stickBarBeatmaker,   y2k::tr ("Bar: Beatmaker"),      false, true });
            stickGrp.items.push_back ({ (int) LayoutPreset::stickBarMastering,   y2k::tr ("Bar: Mastering"),      false, true });
            stickGrp.items.push_back ({ (int) LayoutPreset::stickBarRadio,       y2k::tr ("Bar: Lo-Fi Radio"),    false, true });
        }
        st.groups.push_back (std::move (stickGrp));
        for (auto& g : st.groups)
        {
            for (auto& it : g.items)
            {
                it.active = (it.id == activeLayoutPresetId_);
                y2k::ui::populateBuiltInPresetAccordionMetadata (it.id, it);
            }
        }
        return st;
    }

    {
        y2k::ui::PresetAccordionGroup grp;
        grp.title = y2k::tr ("Everyday & Desktop");
        grp.icon  = Icon::grpEveryday;
        grp.items = {
            { (int) LayoutPreset::defaultGrid,       y2k::tr ("Default Workspace"),  false, true },
            { (int) LayoutPreset::organicMusicDesk,  y2k::tr ("Organic Music Desk"), false, true },
            { (int) LayoutPreset::cyberRadioCockpit, y2k::tr ("Cyber Radio Cockpit"),false, true },
            { (int) LayoutPreset::winampRetroDeck,   y2k::tr ("Winamp Retro Deck"),  false, true },
            { (int) LayoutPreset::compactMiniBar,    y2k::tr ("Compact Mini Bar"),   false, true },
            { (int) LayoutPreset::desktopCompanion,  y2k::tr ("Desktop Companion"),  false, true },
            { (int) LayoutPreset::horizontalFull,      y2k::tr ("Top Dock Bar"),          false, true },
            { (int) LayoutPreset::horizontalBottom,    y2k::tr ("Bottom Dock Bar"),       false, true },
            { (int) LayoutPreset::verticalLeft,        y2k::tr ("Left Dock Sidebar"),     false, true },
            { (int) LayoutPreset::verticalRight,       y2k::tr ("Right Dock Sidebar"),    false, true },
            { (int) LayoutPreset::lofiStudyDesk,       y2k::tr ("Lo-Fi Study Desk"),      false, true },
            { (int) LayoutPreset::minimalAnalogClock,  y2k::tr ("Minimal Analog Clock"),  false, true },
            { (int) LayoutPreset::hiFiRackStack,       y2k::tr ("Hi-Fi Stereo Rack"),     false, true },
            { (int) LayoutPreset::coffeeShopRadio,     y2k::tr ("Coffee Shop Radio"),     false, true },
            { (int) LayoutPreset::midnightCoderDesk,   y2k::tr ("Midnight Coder Desk"),   false, true },
            { (int) LayoutPreset::dualVuShowcase,      y2k::tr ("Dual Analog VU Showcase"), false, true },
            { (int) LayoutPreset::cassetteTapePlayer,  y2k::tr ("Cassette Tape Deck"),    false, true },
            { (int) LayoutPreset::ultraSlimMiniMeter,  y2k::tr ("Ultra-Slim Mini Meter"), false, true },
            { (int) LayoutPreset::systemTelemetryHud,  y2k::tr ("System Telemetry HUD"),  false, true },
            { (int) LayoutPreset::squareDesktopWidget, y2k::tr ("Square Desktop Widget"), false, true }
        };
        st.groups.push_back (std::move (grp));
    }
    {
        y2k::ui::PresetAccordionGroup grp;
        grp.title = y2k::tr ("Mixing & Audio Analysis");
        grp.icon  = Icon::grpMixing;
        grp.items = {
            { (int) LayoutPreset::mixingConsole,         y2k::tr ("Mixing Console"),             false, true },
            { (int) LayoutPreset::dawAbletonClassic,     y2k::tr ("DAW: Ableton Classic"),       false, true },
            { (int) LayoutPreset::dawFlStudioStrip,      y2k::tr ("DAW: FL Studio Strip"),       false, true },
            { (int) LayoutPreset::dawLogicProStrip,      y2k::tr ("DAW: Logic Pro Bridge"),      false, true },
            { (int) LayoutPreset::liquidChromeMastering, y2k::tr ("Liquid Chrome Mastering"),    false, true },
            { (int) LayoutPreset::masteringBroadcast,    y2k::tr ("Mastering & Broadcast"),      false, true },
            { (int) LayoutPreset::vocalPodcast,          y2k::tr ("Vocal & Podcast"),            false, true },
            { (int) LayoutPreset::podcastVoiceChain,     y2k::tr ("Podcast & Voice Chain"),      false, true },
            { (int) LayoutPreset::djBeatLive,            y2k::tr ("DJ & Beat Analysis"),         false, true },
            { (int) LayoutPreset::transcriberStudio,     y2k::tr ("Transcriber Studio"),         false, true },
            { (int) LayoutPreset::beatPitchLab,          y2k::tr ("Beat & Pitch Lab"),           false, true },
            { (int) LayoutPreset::subBassInspector,      y2k::tr ("Sub-Bass & Low-End Lab"),     false, true },
            { (int) LayoutPreset::stereoWidthClinic,     y2k::tr ("Stereo Width & Phase Clinic"), false, true },
            { (int) LayoutPreset::transientPunchLab,     y2k::tr ("Transient & Punch Lab"),      false, true },
            { (int) LayoutPreset::edmClubMaster,         y2k::tr ("EDM & Club Mastering"),       false, true },
            { (int) LayoutPreset::acousticJazzSuite,     y2k::tr ("Acoustic & Jazz Suite"),      false, true },
            { (int) LayoutPreset::filmScoringConsole,    y2k::tr ("Film Scoring Console"),       false, true },
            { (int) LayoutPreset::guitarBassTunerRig,    y2k::tr ("Guitar & Bass Tuner Rig"),    false, true },
            { (int) LayoutPreset::synthSoundDesign,      y2k::tr ("Synth Sound Design Lab"),     false, true }
        };
        st.groups.push_back (std::move (grp));
    }
    {
        y2k::ui::PresetAccordionGroup grp;
        grp.title = y2k::tr ("9:16 Vertical Recording");
        grp.icon  = Icon::grpVertical;
        grp.items = {
            { (int) LayoutPreset::verticalCyberBeat,         y2k::tr ("9:16 Cyber Beat Vertical Frame"),      false, true },
            { (int) LayoutPreset::verticalCrtUnderground,    y2k::tr ("9:16 CRT Underground Vertical Frame"), false, true },
            { (int) LayoutPreset::verticalMinimalVocal,      y2k::tr ("9:16 Minimal Vocal Mix Vertical Frame"), false, true },
            { (int) LayoutPreset::verticalFullBleedBeatMv,   y2k::tr ("9:16 Full-Bleed Beat MV"),             false, true },
            { (int) LayoutPreset::verticalMilkdropShorts,    y2k::tr ("9:16 MilkDrop Shorts Stage"),          false, true },
            { (int) LayoutPreset::verticalLofiVinyl,         y2k::tr ("9:16 Lo-Fi Vinyl Frame"),              false, true },
            { (int) LayoutPreset::verticalDjBooth,           y2k::tr ("9:16 DJ Booth Frame"),                 false, true },
            { (int) LayoutPreset::verticalProducerBreakdown, y2k::tr ("9:16 Producer Breakdown"),             false, true },
            { (int) LayoutPreset::verticalPolarKaleidoscope, y2k::tr ("9:16 Polar Kaleidoscope MV"),          false, true },
            { (int) LayoutPreset::verticalWovenSynthMv,      y2k::tr ("9:16 Woven Synth MV"),                 false, true },
            { (int) LayoutPreset::verticalWinampShorts,      y2k::tr ("9:16 Winamp Retro Shorts"),            false, true }
        };
        st.groups.push_back (std::move (grp));
    }
    {
        y2k::ui::PresetAccordionGroup grp;
        grp.title = y2k::tr ("Visuals & Streaming");
        grp.icon  = Icon::grpVisuals;
        grp.items = {
            { (int) LayoutPreset::cybergothVisualWall,   y2k::tr ("Cybergoth Visual Wall"),      false, true },
            { (int) LayoutPreset::crtPhosphorTerminal,   y2k::tr ("CRT Phosphor Terminal"),      false, true },
            { (int) LayoutPreset::dawScreenRecStudio,    y2k::tr ("DAW Screen-Rec Studio"),      false, true },
            { (int) LayoutPreset::streamOverlay,         y2k::tr ("Stream / OBS Overlay"),       false, true },
            { (int) LayoutPreset::streamPolarPitch,      y2k::tr ("Stream: Polar & Pitch"),      false, true },
            { (int) LayoutPreset::musicVisualizerMv,     y2k::tr ("Music Visualizer (MV)"),      false, true },
            { (int) LayoutPreset::labShowcase,           y2k::tr ("Polar Stage & Transcriber"),  false, true },
            { (int) LayoutPreset::polarRadarStage,       y2k::tr ("Polar Radar Stage"),          false, true },
            { (int) LayoutPreset::onlyMilkdrop,          y2k::tr ("Pure MilkDrop"),              false, true },
            { (int) LayoutPreset::youtubeTypeBeatMv,     y2k::tr ("YouTube 16:9 Type Beat MV"),  false, true },
            { (int) LayoutPreset::soundcloudBannerStage, y2k::tr ("SoundCloud Banner Stage"),    false, true },
            { (int) LayoutPreset::squareAlbumCoverMv,    y2k::tr ("1:1 Square Album Cover MV"),  false, true },
            { (int) LayoutPreset::vtuberCornerHud,       y2k::tr ("VTuber Corner HUD"),          false, true },
            { (int) LayoutPreset::twitchBottomRibbon,    y2k::tr ("Twitch Bottom Ribbon"),       false, true },
            { (int) LayoutPreset::milkdropDualDeck,      y2k::tr ("MilkDrop & Winamp Theater"),  false, true },
            { (int) LayoutPreset::spectral3dGallery,     y2k::tr ("3D Spectral Art Gallery"),    false, true },
            { (int) LayoutPreset::wovenNeonStage,        y2k::tr ("Woven Oscilloscope Stage"),   false, true },
            { (int) LayoutPreset::beatmakerLiveStream,   y2k::tr ("Beatmaker Live Stream"),      false, true },
            { (int) LayoutPreset::minimalMilkdropBar,    y2k::tr ("MilkDrop + Track Card"),      false, true }
        };
        st.groups.push_back (std::move (grp));
    }
    {
        y2k::ui::PresetAccordionGroup grp;
        grp.title = y2k::tr ("Full Screen");
        grp.icon  = Icon::grpFullscreen;
        grp.items = {
            { (int) LayoutPreset::fullRetroOsCommandDeck, y2k::tr ("Full: Retro OS Command Deck"),  false, true },
            { (int) LayoutPreset::fullDeepAnalysis,       y2k::tr ("Full: Deep Analysis"),          false, true },
            { (int) LayoutPreset::fullAllInOne,           y2k::tr ("Full: All-in-One"),             false, true },
            { (int) LayoutPreset::fullTranscriberPolar,   y2k::tr ("Full: Transcriber & Polar"),    false, true },
            { (int) LayoutPreset::fullCenterStage,        y2k::tr ("Full: Center Stage"),           false, true },
            { (int) LayoutPreset::fullStudioMasterWall,   y2k::tr ("Full: Studio Master Wall"),     false, true },
            { (int) LayoutPreset::fullCyberCockpit,       y2k::tr ("Full: Cyber Cockpit"),          false, true },
            { (int) LayoutPreset::fullProducerDeskWall,   y2k::tr ("Full: Producer Desk Wall"),     false, true },
            { (int) LayoutPreset::fullMilkdropCinema,     y2k::tr ("Full: MilkDrop Cinema"),        false, true },
            { (int) LayoutPreset::fullMasteringLab,       y2k::tr ("Full: Mastering Reference Lab"), false, true },
            { (int) LayoutPreset::fullBeatmakerWall,      y2k::tr ("Full: Beatmaker Command Wall"), false, true },
            { (int) LayoutPreset::fullDualVisualStage,    y2k::tr ("Full: Dual Visual Stage"),      false, true },
            { (int) LayoutPreset::fullBroadcastControl,   y2k::tr ("Full: Broadcast Control Room"), false, true },
            { (int) LayoutPreset::fullSoundDesignerWall,  y2k::tr ("Full: Sound Designer Wall"),    false, true },
            { (int) LayoutPreset::fullLofiRadioLounge,    y2k::tr ("Full: Lo-Fi Radio Lounge"),     false, true },
            { (int) LayoutPreset::fullModuleTestBench,    y2k::tr ("Full: Module Test Bench"),        false, true }
        };
        st.groups.push_back (std::move (grp));
    }

    for (auto& g : st.groups)
    {
        for (auto& it : g.items)
        {
            it.active = (it.id == activeLayoutPresetId_);
            y2k::ui::populateBuiltInPresetAccordionMetadata (it.id, it);
        }
    }

    return st;
}

void ModuleWorkspace::openPresetAccordionPopup()
{
    if (presetAccordionPopup_ != nullptr)
    {
        closePresetAccordionPopup();
        return;
    }

    // Toggle debounce: the same click on the preset trigger may first dismiss the popup
    // (focus loss / outside click) and then land on the trigger -> do not instantly reopen.
    const auto nowMs = juce::Time::getMillisecondCounter();
    if (lastPresetPopupDismissMs_ != 0 && (nowMs - lastPresetPopupDismissMs_) < kPresetPopupReopenDebounceMs)
        return;

    auto state = buildPresetAccordionState();
    juce::Component::SafePointer<ModuleWorkspace> safe (this);
    presetAccordionPopup_ = std::make_unique<y2k::ui::PresetAccordionPopup> (
        std::move (state),
        [safe] (int actionId)
        {
            if (auto* self = safe.getComponent())
                self->handlePresetAccordionAction (actionId);
        },
        [safe]
        {
            if (auto* self = safe.getComponent())
                self->lastPresetPopupDismissMs_ = juce::jmax<juce::uint32> (1u, juce::Time::getMillisecondCounter());
            juce::MessageManager::callAsync ([safe]
            {
                if (auto* self = safe.getComponent())
                    if (self->presetAccordionPopup_ != nullptr && self->presetAccordionPopup_->isDismissed())
                        self->presetAccordionPopup_.reset();
            });
        });

    presetAccordionPopup_->showAtScreenAnchor (layoutPresetBox.getScreenBounds(), this);
}

void ModuleWorkspace::closePresetAccordionPopup()
{
    if (presetAccordionPopup_ != nullptr)
    {
        auto p = std::move (presetAccordionPopup_);
        p->dismiss();
    }
}

void ModuleWorkspace::rebuildLayoutPresetItems()
{
    layoutPresetBox.clear (juce::dontSendNotification);

    // Keep ComboBox trigger text & tooltip synchronized; actual dropdown uses PresetAccordionPopup
    if (layoutPresetUiVisible && stickActive)
        layoutPresetBox.setTextWhenNothingSelected (stickPresetLabel);
    else
        layoutPresetBox.setTextWhenNothingSelected ("preset");

    layoutPresetBox.setSelectedId (0, juce::dontSendNotification);
    layoutPresetBox.setTitle (y2k::tr (layoutPresetBox.getTextWhenNothingSelected()));
    updatePresetBoxTooltip();
}

void ModuleWorkspace::setStickPresetLabel (const juce::String& label)
{
    // 非驻留态不显示该 placeholder（下拉里是完整预设列表），无需重建
    if (! stickActive || stickPresetLabel == label)
        return;

    stickPresetLabel = label;
    rebuildLayoutPresetItems();
}

void ModuleWorkspace::setStickUiVisible (bool shouldBeVisible)
{
    if (stickUiVisible == shouldBeVisible) return;
    stickUiVisible = shouldBeVisible;

    if (! shouldBeVisible)
    {
        wallpaperBtn.setVisible   (false);
        stickBtn.setVisible       (false);
        stickExitBtn.setVisible   (false);
        stickToggleBtn.setVisible (false);
    }

    relayoutToolbarOnly();
    repaint();
}

void ModuleWorkspace::setSaveLoadUiVisible (bool shouldBeVisible)
{
    if (saveLoadUiVisible == shouldBeVisible) return;
    saveLoadUiVisible = shouldBeVisible;

    rebuildLayoutPresetItems();
    if (! isPresetDropdownAvailable())
        layoutPresetBox.setVisible (false);

    relayoutToolbarOnly();
    repaint();
}

void ModuleWorkspace::setWorkshopUiVisible (bool shouldBeVisible)
{
    if (workshopUiVisible == shouldBeVisible) return;
    workshopUiVisible = shouldBeVisible;

    rebuildLayoutPresetItems();
    if (! isPresetDropdownAvailable())
        layoutPresetBox.setVisible (false);

    if (palettePanel != nullptr)
    {
        if (shouldBeVisible && onPaletteWorkshopClicked)
        {
            palettePanel->onOpenWorkshopPalette = [this]()
            {
                if (onPaletteWorkshopClicked)
                    onPaletteWorkshopClicked();
            };
        }
        else
        {
            palettePanel->onOpenWorkshopPalette = nullptr;
        }
        palettePanel->resized();
    }

    relayoutToolbarOnly();
    repaint();
}

// ==========================================================
// FPS 限制按钮 / 实时 FPS 标签 —— 对外 API
// ==========================================================
void ModuleWorkspace::setFpsLimit (int hz)
{
    // 仅允许 30 / 60 / 120 / 0 四档（0 = 无上限）
    int clamped;
    if      (hz <= 0)   clamped = 0;
    else if (hz <= 45)  clamped = 30;
    else if (hz <= 90)  clamped = 60;
    else                clamped = 120;
    if (fpsLimit == clamped) return;
    fpsLimit = clamped;
    if (clamped == 0)
        // 无上限档显示文字（不译时是英文源文案），译文由 zh-CN.lang 的
        //   "no limit" 条目提供；绘制层（FpsMiniLookAndFeel）做延迟翻译。
        fpsBtn.setButtonText ("no limit");
    else
        fpsBtn.setButtonText (juce::String (fpsLimit) + "FPS");
}

// ==========================================================
// 界面语言切换按钮
// ==========================================================
void ModuleWorkspace::refreshLanguageUi()
{
    langBox.syncFromCurrentLanguage();
    themeBar.refreshLabels();
    layoutPresetBox.setTitle (y2k::tr (layoutPresetBox.getTextWhenNothingSelected()));
    refreshAudioReadout();
    if (gainPopupBackdrop != nullptr) gainPopupBackdrop->sync();
    relayoutToolbarOnly();
    repaint();
}

// ==========================================================
// 旧存档全局 FFT 尺寸兼容（底部全局按钮已移除，各模块现独立配置专属 FFT 规则）
// ==========================================================
void ModuleWorkspace::setFftSize (int size)
{
    static constexpr int kSizes[] = { 512, 1024, 2048, 4096, 8192, 16384 };
    int clamped = 2048;
    for (int s : kSizes)
    {
        if (s == size) { clamped = size; break; }
    }
    fftSize = clamped;
}

void ModuleWorkspace::setPowerStatusOverride (const juce::String& statusText)
{
    if (powerStatusOverride_ == statusText)
        return;
    powerStatusOverride_ = statusText;
    if (powerStatusOverride_.isNotEmpty())
        fpsLabel.setText (powerStatusOverride_, juce::dontSendNotification);
    else
        fpsLabel.setText ("-- fps", juce::dontSendNotification);
}

void ModuleWorkspace::setMeasuredFps (float fps)
{
    if (powerStatusOverride_.isNotEmpty())
    {
        if (fpsLabel.getText() != powerStatusOverride_)
            fpsLabel.setText (powerStatusOverride_, juce::dontSendNotification);
        return;
    }

    // 显示保留 1 位小数，如 "29.8 fps"；未启动时 fps<=0 显示占位 "-- fps"
    //
    // 性能优化（阶段1）：
    //   Editor 每秒都会调用 setMeasuredFps；即便 fps 数值没有显著变化，
    //   JUCE Label::setText 仍会触发 Label 整体重绘，进而把 toolbar 一小块
    //   区域推进父窗口的 dirty region，累计起来就是每秒稳定的"小刷新成本"。
    //   这里对生成后的文本做一次对比，只有真的变化才写回，避免无意义的重绘。
    juce::String next;
    if (fps <= 0.0f)
        next = "-- fps";
    else
        next = juce::String (fps, 1) + " fps";

    if (fpsLabel.getText() == next)
        return;

    fpsLabel.setText (next, juce::dontSendNotification);
}

void ModuleWorkspace::setInputGainDb (float db)
{
    const float clamped = juce::jlimit (-4.0f, 18.0f, db);
    if (std::abs (clamped - inputGainDb) < 0.0001f)
        return;

    inputGainDb = clamped;
    gainSlider.setValue ((double) inputGainDb, juce::dontSendNotification);
    refreshAudioReadout();
    if (onInputGainChanged)
        onInputGainChanged (inputGainDb);
    notifyLayoutChanged();
    repaint();
}

// ==========================================================
// Phase E —— 吸附预览
// ==========================================================
void ModuleWorkspace::repaintDragPreviewPieces(juce::Rectangle<int> preview,
                                               const juce::Array<int>& vGuides,
                                               const juce::Array<int>& hGuides)
{
    const auto canvas = getCanvasArea();

    for (int x : vGuides)
    {
        const int drawX = juce::jlimit (canvas.getX(), juce::jmax (canvas.getX(), canvas.getRight() - 1), x);
        repaint (juce::Rectangle<int> (drawX - 1, canvas.getY(), 3, canvas.getHeight()));
    }

    for (int y : hGuides)
    {
        const int drawY = juce::jlimit (canvas.getY(), juce::jmax (canvas.getY(), canvas.getBottom() - 1), y);
        repaint (juce::Rectangle<int> (canvas.getX(), drawY - 1, canvas.getWidth(), 3));
    }

    if (! preview.isEmpty())
        repaint(preview.expanded(3));
}

juce::Rectangle<int> ModuleWorkspace::computeSnappedExternalRect (
    juce::Rectangle<int> localRect,
    bool preserveExactSize,
    bool clampToCanvas,
    const std::vector<juce::Rectangle<int>>& extraNeighbours,
    juce::Array<int>& outVGuides,
    juce::Array<int>& outHGuides) const
{
    auto snapGrid = [] (int v) noexcept -> int
    {
        return (int) std::lround ((double) v / (double) gridSize) * gridSize;
    };

    const int sx = snapGrid (localRect.getX());
    const int sy = snapGrid (localRect.getY());
    int sw = preserveExactSize ? juce::jmax (1, localRect.getWidth())
                               : juce::jmax (gridSize, snapGrid (localRect.getWidth()));
    int sh = preserveExactSize ? juce::jmax (1, localRect.getHeight())
                               : juce::jmax (gridSize, snapGrid (localRect.getHeight()));

    const auto canvas = getCanvasArea();
    if (clampToCanvas && ! preserveExactSize && ! canvas.isEmpty())
    {
        sw = juce::jmin (sw, juce::jmax (1, canvas.getWidth()));
        sh = juce::jmin (sh, juce::jmax (1, canvas.getHeight()));
    }

    juce::Rectangle<int> r (sx, sy, sw, sh);

    outVGuides.clearQuick();
    outHGuides.clearQuick();
    r = snapToNeighbours (r, nullptr, outVGuides, outHGuides, extraNeighbours);

    if (clampToCanvas && ! canvas.isEmpty())
    {
        r.setX (juce::jlimit (canvas.getX(), juce::jmax (canvas.getX(), canvas.getRight()  - r.getWidth()),  r.getX()));
        r.setY (juce::jlimit (canvas.getY(), juce::jmax (canvas.getY(), canvas.getBottom() - r.getHeight()), r.getY()));
    }

    return r;
}

juce::Rectangle<int> ModuleWorkspace::updateExternalDragPreview (
    juce::Rectangle<int> localRect,
    bool preserveExactSize,
    bool clampToCanvas,
    bool autoDockHighlight,
    const std::vector<juce::Rectangle<int>>& extraNeighbours)
{
    const auto oldPreview = dragPreview;
    juce::Array<int> oldVGuides (dragPreviewVGuides);
    juce::Array<int> oldHGuides (dragPreviewHGuides);
    const bool hadOldPreview = hasDragPreview;

    juce::Array<int> newVGuides;
    juce::Array<int> newHGuides;
    const auto snapped = computeSnappedExternalRect (localRect, preserveExactSize, clampToCanvas,
                                                     extraNeighbours, newVGuides, newHGuides);

    dragPreview          = snapped;
    dragPreviewVGuides   = std::move (newVGuides);
    dragPreviewHGuides   = std::move (newHGuides);
    dragPreviewAutoDock_ = autoDockHighlight;
    dragPreviewExternal_ = true;
    hasDragPreview       = true;

    if (hadOldPreview)
        repaintDragPreviewPieces (oldPreview, oldVGuides, oldHGuides);

    repaintDragPreviewPieces (dragPreview, dragPreviewVGuides, dragPreviewHGuides);
    return snapped;
}

void ModuleWorkspace::updateDragPreview(ModulePanel& movingPanel)
{
    const auto oldPreview = dragPreview;
    juce::Array<int> oldVGuides(dragPreviewVGuides);
    juce::Array<int> oldHGuides(dragPreviewHGuides);
    const bool hadOldPreview = hasDragPreview;

    juce::Rectangle<int> r;
    if (movingPanel.usesCustomFramelessChrome())
    {
        auto b = movingPanel.getBounds();
        const int sx = juce::roundToInt ((double) b.getX() / (double) gridSize) * gridSize;
        const int sy = juce::roundToInt ((double) b.getY() / (double) gridSize) * gridSize;
        r = b.withPosition (sx, sy);
    }
    else
    {
        r = snapRect(movingPanel.getBounds());
    }

    dragPreviewVGuides.clearQuick();
    dragPreviewHGuides.clearQuick();
    r = snapToNeighbours(r, &movingPanel, dragPreviewVGuides, dragPreviewHGuides);

    // 裁剪到工作区
    auto canvas = getCanvasArea();
    r.setX(juce::jlimit(canvas.getX(), juce::jmax(canvas.getX(),
            canvas.getRight()  - r.getWidth()),  r.getX()));
    r.setY(juce::jlimit(canvas.getY(), juce::jmax(canvas.getY(),
            canvas.getBottom() - r.getHeight()), r.getY()));

    dragPreview          = r;
    dragPreviewAutoDock_ = false;
    dragPreviewExternal_ = false;
    hasDragPreview       = true;

    if (hadOldPreview)
        repaintDragPreviewPieces(oldPreview, oldVGuides, oldHGuides);

    repaintDragPreviewPieces(dragPreview, dragPreviewVGuides, dragPreviewHGuides);
}

void ModuleWorkspace::clearDragPreview()
{
    if (! hasDragPreview) return;

    const auto oldPreview = dragPreview;
    juce::Array<int> oldVGuides(dragPreviewVGuides);
    juce::Array<int> oldHGuides(dragPreviewHGuides);

    hasDragPreview       = false;
    dragPreviewAutoDock_ = false;
    dragPreviewExternal_ = false;
    dragPreview = {};
    dragPreviewVGuides.clearQuick();
    dragPreviewHGuides.clearQuick();

    repaintDragPreviewPieces(oldPreview, oldVGuides, oldHGuides);
}

void ModuleWorkspace::notifyLayoutChanged()
{
    // 批量恢复期间静默，避免反复回写 Processor 中间态
    if (suspendNotifications || appearancePreview_ != nullptr) return;

    // P4：短时间内多次 notify 仅保留 1 次真正派发。
    //   · 首次调用立即 startTimer(16)；后续调用会 restart 同一个计时器
    //     （JUCE Timer::startTimer 在 timer 已 running 时相当于重置倒计时）。
    //   · 这样拖动过程中连续调的 notify 会被压成"最后一次 +16ms"派发一次，
    //     避免在 10+ 模块场景下每次 saveLayoutAsXml 的毫秒级开销堆积。
    layoutChangePending = true;
    layoutChangeCoalescer.startTimer (200);
}

void ModuleWorkspace::dispatchLayoutChangeNow()
{
    if (! layoutChangePending) return;
    layoutChangePending = false;
    if (suspendNotifications) return;          // 安全兜底
    if (onLayoutChanged) onLayoutChanged();
}

void ModuleWorkspace::flushPendingLayoutChange()
{
    if (! layoutChangePending) return;
    layoutChangeCoalescer.stopTimer();
    dispatchLayoutChangeNow();
}

// ==========================================================
// Phase E —— 布局持久化（ValueTree）
//
// <PBEQ_Layout>
//   <Module type="spectrum"   id="1" x="0" y="0" w="320" h="220" />
//   <Module type="loudness"   id="2" x="..." .../>
//   ...
// </PBEQ_Layout>
// ==========================================================
static const juce::Identifier kLayoutRoot  ("PBEQ_Layout");
static const juce::Identifier kLayoutModule ("Module");
static const juce::Identifier kLayoutPerler ("Perler");
static const juce::Identifier kPropType ("type");
static const juce::Identifier kPropId   ("id");
static const juce::Identifier kPropX    ("x");
static const juce::Identifier kPropY    ("y");
static const juce::Identifier kPropW    ("w");
static const juce::Identifier kPropH    ("h");
static const juce::Identifier kPropPath     ("path");
static const juce::Identifier kPropCellsW   ("cellsW");
static const juce::Identifier kPropCellsH   ("cellsH");
static const juce::Identifier kPropCellSize ("cellSize");
static const juce::Identifier kPropPerlerBeads ("perlerBeads");
static const juce::Identifier kPropOpacity  ("perlerOpacity");
static const juce::Identifier kPropVirtuPetRoleName ("virtuPetRoleName");
static const juce::Identifier kPropVirtuPetHunger   ("virtuPetHunger");
static const juce::Identifier kPropVirtuPetHealth   ("virtuPetHealth");
static const juce::Identifier kPropFloating     ("floating");  // 脱离态标记（旧存档兼容）
static const juce::Identifier kPropManualDetach ("manualDetach"); // 1=主动按钮脱离；0=拖出画布自动脱离
static const juce::Identifier kPropAlwaysOnTop  ("alwaysOnTop");  // 脱离模块独立置顶状态（缺省 true=自动置顶）
// v3.0.6：抬头双击"最大化"态
//   · maximized="1" 标记该模块当前处于最大化；x/y/w/h 仍是**最大化后的实际
//     几何**（存档里"看到什么就存什么"），双击还原用的原始 bounds 另存
//     rx/ry/rw/rh 四个属性（缺省时用默认尺寸兜底）。
static const juce::Identifier kPropMaximized ("maximized");
static const juce::Identifier kPropRestoreX ("rx");
static const juce::Identifier kPropRestoreY ("ry");
static const juce::Identifier kPropRestoreW ("rw");
static const juce::Identifier kPropRestoreH ("rh");
static const juce::Identifier kPropScreenX  ("sx");  // 浮动窗口屏幕 X 坐标（独立存档用）
static const juce::Identifier kPropScreenY  ("sy");  // 浮动窗口屏幕 Y 坐标（独立存档用）
static const juce::Identifier kPropScreenW  ("sw");  // 浮动窗口屏幕宽度（独立存档用）
static const juce::Identifier kPropScreenH  ("sh");  // 浮动窗口屏幕高度（独立存档用）
static const juce::Identifier kFloatingRoot ("PBEQ_FloatingModules");

juce::ValueTree ModuleWorkspace::saveLayoutTree (bool preferNormalUnstretchedBounds) const
{
    juce::ValueTree tree(kLayoutRoot);
    // 全局开关：网格叠加层可见性（toolbar 上 Grid 按钮）
    tree.setProperty ("gridVisible", gridOverlayVisible, nullptr);
    // 全局分析输入增益（dB）
    tree.setProperty ("inputGainDb", (double) inputGainDb, nullptr);

    // ==============================================================
    // 按 JUCE 真实 z-order 混合写入（模块 + 拼豆贴画）
    //   · getChildren() 返回顺序：index 0 = 最底层，index N-1 = 最顶层。
    //     ModulePanel::mouseDown 会 toFront(true) 把自己移到 child 列表末尾；
    //     PerlerImageLayer 被点击聚焦时也会 toFront(true)。因此 getChildren()
    //     的顺序就是当前屏幕上真实可见的叠放顺序。
    //   · 遍历时同时识别 ModulePanel 和 PerlerImageLayer，把对应的 <Module>
    //     / <Perler> 节点按 z-order 追加 —— 加载时按此顺序重建，依次
    //     addAndMakeVisible（每次新加入的组件自然在最前），于是恢复出的
    //     child 序列和保存时完全一致，层级关系（某张图片压在某模块下）得以保留。
    //   · 其他 chrome 子组件（hideBtn / layoutPresetBox / themeBar / fpsBtn 等）
    //     在此跳过，因为它们不参与持久化。
    // ==============================================================
    for (auto* child : getChildren())
    {
        if (child == nullptr) continue;

        // 模块节点
        if (auto* m = dynamic_cast<ModulePanel*> (child))
        {
            juce::ValueTree node(kLayoutModule);
            node.setProperty(kPropType, moduleTypeToString(m->getModuleType()), nullptr);
            node.setProperty(kPropId,   m->getModuleId(),                       nullptr);
            // v3.0.6：最大化态按"看到的几何"存（x/y/w/h = 最大化后的 bounds），
            //   另存 maximized 标记 + 双击还原用的原始 bounds。
            //   旧实现只存还原 bounds，导致"最大化后退出 → 重开就变小"。
            const bool isMaximized = (maximizedPanel.getComponent() == m);
            auto b = m->getBounds();
            if (preferNormalUnstretchedBounds && pureMeterStretch_.active && ! isMaximized)
            {
                const auto it = pureMeterStretch_.moduleBounds.find (m);
                if (it != pureMeterStretch_.moduleBounds.end())
                    b = it->second;
            }
            node.setProperty(kPropX, b.getX(),      nullptr);
            node.setProperty(kPropY, b.getY(),      nullptr);
            node.setProperty(kPropW, b.getWidth(),  nullptr);
            node.setProperty(kPropH, b.getHeight(), nullptr);

            if (isMaximized)
            {
                const auto rb = maximizedRestoreBounds;
                if (! rb.isEmpty())
                {
                    node.setProperty (kPropMaximized, true, nullptr);
                    node.setProperty (kPropRestoreX, rb.getX(),      nullptr);
                    node.setProperty (kPropRestoreY, rb.getY(),      nullptr);
                    node.setProperty (kPropRestoreW, rb.getWidth(),  nullptr);
                    node.setProperty (kPropRestoreH, rb.getHeight(), nullptr);
                }
            }

            if (m->getModuleType() == ModuleType::winampPlayer)
                node.setProperty ("dockedInLayout", true, nullptr);

            if (m->getModuleType() == ModuleType::virtuPet)
            {
                if (auto* virtuPet = dynamic_cast<VirtuPetModule*> (m))
                {
                    node.setProperty (kPropVirtuPetRoleName, virtuPet->getRoleName(), nullptr);
                    node.setProperty (kPropVirtuPetHunger, (double) virtuPet->getHunger(), nullptr);
                    node.setProperty (kPropVirtuPetHealth, (double) virtuPet->getHealth(), nullptr);
                }
            }

            // v1.8.4：保存模块特定状态（displayMode / channelMode / peakHold + 通用互动开关）
            auto specificState = m->savePersistentState();
            if (specificState.isValid())
                node.appendChild(specificState, nullptr);

            tree.appendChild(node, nullptr);
            continue;

        }

        // 拼豆贴画节点：通过 layer 反查 perlerImages 索引
        if (auto* layer = dynamic_cast<PerlerImageLayer*> (child))
        {
            const int idx = perlerLayers.indexOf (layer);
            if (idx < 0) continue;
            auto* pimg = perlerImages.getUnchecked (idx);
            if (pimg == nullptr || pimg->sourcePath.isEmpty()) continue;

            auto tl = pimg->topLeft;
            if (preferNormalUnstretchedBounds && pureMeterStretch_.active)
            {
                const auto it = pureMeterStretch_.perlerTopLefts.find (pimg);
                if (it != pureMeterStretch_.perlerTopLefts.end())
                    tl = it->second;
            }

            juce::ValueTree node (kLayoutPerler);
            node.setProperty (kPropPath,     pimg->sourcePath,   nullptr);
            node.setProperty (kPropX,        tl.x,               nullptr);
            node.setProperty (kPropY,        tl.y,               nullptr);
            node.setProperty (kPropCellsW,   pimg->cellsW,       nullptr);
            node.setProperty (kPropCellsH,   pimg->cellsH,       nullptr);
            node.setProperty (kPropCellSize, pimg->cellSize,     nullptr);
            if (pimg->perlerBeadsMode)
                node.setProperty (kPropPerlerBeads, true, nullptr);
            if (std::abs (pimg->opacity - 1.0f) > 1.0e-4f)
                node.setProperty (kPropOpacity, (double) pimg->opacity, nullptr);
            tree.appendChild (node, nullptr);
            continue;

        }
        // 其他 chrome 子组件（按钮 / 下拉 / themeBar / 浮层等）不持久化
    }

    // 脱离态（floating）模块不写入布局槽：
    //   布局槽只描述 canvas 内模块，切换 stick T/B 时不应该重建 / 丢失浮动模块。
    //   浮动模块由 saveFloatingModulesTree() 单独存档（独立于所有槽）。

    return tree;
}

bool ModuleWorkspace::loadLayoutFromTree(const juce::ValueTree& tree,
                                         bool importLegacyFloating,
                                         bool preserveVirtuPet)
{
    if (! tree.hasType(kLayoutRoot))
        return false;
    if (factory == nullptr)
    {
        jassertfalse;
        return false;
    }

    discardStyleVisit();
    // 批量操作期间静默 onLayoutChanged，避免反复回写 Processor
    const juce::ScopedValueSetter<bool> guard(suspendNotifications, true);

    // 恢复全局：网格叠加层可见性（若属性不存在则保持默认 false）
    if (tree.hasProperty ("gridVisible"))
    {
        gridOverlayVisible = (bool) tree.getProperty ("gridVisible");
        canvasBgCacheDirty = true;  // P7：从布局恢复后确保缓存含正确的 grid 叠加状态
    }

    // 恢复全局：分析输入增益（dB）
    if (tree.hasProperty ("inputGainDb"))
        setInputGainDb ((float) (double) tree.getProperty ("inputGainDb", 0.0));

    pendingPreChangeTree_  = juce::ValueTree();
    gainDragPreChangeTree_ = juce::ValueTree();
    gainDragDirty_         = false;
    clearPureMeterStretchBackup();
    invalidateResizeReference();

    // 清空现有 canvas 模块 + 拼豆贴画。
    //   注意：不动 floatingModuleStates_ —— 布局槽只负责 canvas 内模块，
    //   脱离态模块由独立的浮动记录（loadFloatingModulesFromTree）维护；
    //   当 preserveVirtuPet == true 时同样原地保留已有的嵌入态 VirtuPet。
    int maxId = 0;
    {
        const juce::ScopedValueSetter<bool> suspendUndo (undoSuspended_, true);
        for (int i = modules.size(); --i >= 0;)
        {
            auto* m = modules.getUnchecked (i);
            if (preserveVirtuPet && m != nullptr && m->getModuleType() == ModuleType::virtuPet)
            {
                maxId = juce::jmax (maxId, m->getModuleId().getIntValue());
                continue;
            }
            if (m != nullptr)
                m->setControlPanelOpen (false);
            modules.remove(i);
        }
    }
    // 最大化态属于"上一个布局"，重建前先复位（SafePointer 会因模块析构置空，
    //   但还原 bounds / 画布尺寸快照是普通成员，必须显式清掉）。
    maximizedPanel = nullptr;
    maximizedRestoreBounds = {};
    maximizedAppliedSize   = {};
    maximizedCanvasSize    = {};
    // 同步清理拼豆贴画：先清 layer（子 Component）再清数据结构
    perlerLayers.clear();
    perlerImages.clear();
    focusedPerlerIdx   = -1;
    draggingPerlerIdx  = -1;
    resizingPerlerIdx  = -1;
    activeResizeHandle = ResizeHandle::none;
    repaint();

    for (int i = 0; i < tree.getNumChildren(); ++i)
    {
        const auto node = tree.getChild(i);

        // 拼豆贴画节点：路径仍在则重建
        if (node.hasType (kLayoutPerler))
        {
            const auto path = node.getProperty (kPropPath).toString();
            if (path.isEmpty()) continue;
            const juce::File f (path);
            if (! f.existsAsFile())
                continue; // 源文件已删除/搜移——静默跳过

            const int  cw  = (int) node.getProperty (kPropCellsW,   0);
            const int  ch  = (int) node.getProperty (kPropCellsH,   0);
            // cellSize：旧版存档可能为 0 或 10；为 0 时走默认（4）
            const int  cs  = (int) node.getProperty (kPropCellSize, 0);
            const int  px  = (int) node.getProperty (kPropX,        0);
            const int  py  = (int) node.getProperty (kPropY,        0);
            const bool beads = (bool) node.getProperty (kPropPerlerBeads, false);
            // opacity：旧存档无此属性时默认 1.0 = 完全不透明
            const float op   = (float) (double) node.getProperty (kPropOpacity, 1.0);
            const juce::Point<int> tl { px, py };
            if (addPerlerImageFromFile (f, { 0, 0 }, cw, ch, &tl, cs) && perlerImages.size() > 0)
            {
                auto* last = perlerImages.getLast();
                if (beads) last->perlerBeadsMode = true;
                last->opacity = juce::jlimit (0.0f, 1.0f, op);
            }
            continue;

        }

        if (! node.hasType(kLayoutModule)) continue;

        // 兼容辅助：v3.4–v3.6 老存档把宠物角色/饥饿/血量写在 <Module> 顶层属性（而非 <state> 子节点）里，
        // 迁移进 floatingModuleStates_ 时必须完整合并进 moduleState，绝不能把老玩家的养成宠洗白成新蛋！
        auto hydrateLegacyVirtuPetState = [] (const juce::ValueTree& modNode, juce::ValueTree& stateTree)
        {
            if (! stateTree.isValid())
                stateTree = juce::ValueTree ("state");
            if (! stateTree.hasProperty ("roleName") && modNode.hasProperty (kPropVirtuPetRoleName))
            {
                const auto legacyRole = modNode.getProperty (kPropVirtuPetRoleName).toString();
                if (legacyRole.isNotEmpty())
                    stateTree.setProperty ("roleName", legacyRole, nullptr);
            }
            if (! stateTree.hasProperty ("hunger") && modNode.hasProperty (kPropVirtuPetHunger))
                stateTree.setProperty ("hunger", (double) modNode.getProperty (kPropVirtuPetHunger, 75.0), nullptr);
            if (! stateTree.hasProperty ("health") && modNode.hasProperty (kPropVirtuPetHealth))
                stateTree.setProperty ("health", (double) modNode.getProperty (kPropVirtuPetHealth, 75.0), nullptr);
        };

        // 脱离态（floating）节点：不属于布局槽。
        //   只在导入旧版"裸布局文件"时迁移进独立记录；槽位加载一律忽略 ——
        //   否则切换 stick 时会按槽里的旧记录重建已删除的浮动模块。
        if ((bool) node.getProperty(kPropFloating, false))
        {
            if (importLegacyFloating)
            {
                const auto idStr = node.getProperty (kPropId).toString();
                if (idStr.isNotEmpty())
                {
                    bool typeOk = false;
                    const auto type = stringToModuleType (node.getProperty (kPropType).toString(), &typeOk);
                    if (typeOk && (! preserveVirtuPet || type != ModuleType::virtuPet))
                    {
                        FloatingState legacy;
                        legacy.type   = type;
                        legacy.bounds = { (int) node.getProperty (kPropX, 0),
                                          (int) node.getProperty (kPropY, 0),
                                          (int) node.getProperty (kPropW, 320),
                                          (int) node.getProperty (kPropH, 220) };
                        if (node.hasProperty (kPropScreenX) && node.hasProperty (kPropScreenY))
                        {
                            legacy.screenBounds = { (int) node.getProperty (kPropScreenX, legacy.bounds.getX()),
                                                    (int) node.getProperty (kPropScreenY, legacy.bounds.getY()),
                                                    (int) node.getProperty (kPropScreenW, legacy.bounds.getWidth()),
                                                    (int) node.getProperty (kPropScreenH, legacy.bounds.getHeight()) };
                        }
                        auto stateChild = node.getChildWithName ("state");
                        if (stateChild.isValid())
                            legacy.moduleState = stateChild.createCopy();
                        if (type == ModuleType::virtuPet)
                            hydrateLegacyVirtuPetState (node, legacy.moduleState);

                        juce::String targetId = idStr;
                        if (preserveVirtuPet)
                        {
                            auto it = floatingModuleStates_.find (targetId);
                            if (it != floatingModuleStates_.end() && it->second.type == ModuleType::virtuPet)
                                targetId = juce::String (juce::jmax (nextIdCounter, maxId + 1));
                        }
                        floatingModuleStates_[targetId] = legacy;
                        maxId = juce::jmax (maxId, targetId.getIntValue());
                    }
                }
            }
            continue;
        }

        bool ok = false;
        const auto typeStr = node.getProperty(kPropType).toString();
        const auto type    = stringToModuleType(typeStr, &ok);
        if (! ok) continue;
        if (preserveVirtuPet && type == ModuleType::virtuPet)
            continue;
        const bool allowStandaloneOnlyModules = ! pluginHostMode_
                                                && (juce::JUCEApplicationBase::isStandaloneApp()
                                                    || (onModulePopOutRequested != nullptr && popOutEnabled_));
        if (! allowStandaloneOnlyModules && type == ModuleType::winampPlayer)
            continue;

        // 永久脱离态模块（Winamp / 独立版 VirtuPet）：
        //   · 独立版下，旧布局文件若仍以嵌入节点保存 <Module type="virtuPet">，自动无损迁移为独立置顶浮窗记录
        //     （保留原角色、饥饿、血量与好感度等级），绝不再以嵌入态加载进主工作区 canvas；
        //   · 3.7 内置 Winamp 布局预设显式标记 dockedInLayout="1"，重启/Stick 切回后保留在画布磁贴中；
        //   · DAW 插件版（VST3/AU）不具备浮窗脱离通道，保留旧工程里嵌入画布的 VirtuPet 避免老工程丢失。
        const bool keepDockedWinamp = (type == ModuleType::winampPlayer)
                                      && (bool) node.getProperty ("dockedInLayout", false);
        const bool shouldMigrateAlwaysFloating = ((type == ModuleType::winampPlayer) && ! keepDockedWinamp)
                                                 || (type == ModuleType::virtuPet && allowStandaloneOnlyModules);
        if (shouldMigrateAlwaysFloating)
        {
            bool alreadyFloating = false;
            for (const auto& [fid, fstate] : floatingModuleStates_)
                if (fstate.type == type) { alreadyFloating = true; break; }

            if (! alreadyFloating)
            {
                juce::String idStr = node.getProperty (kPropId).toString();
                if (idStr.isEmpty())
                    idStr = juce::String (juce::jmax (nextIdCounter, maxId + 1));

                FloatingState migrated;
                migrated.type = type;
                auto stateChild = node.getChildWithName ("state");
                if (stateChild.isValid())
                    migrated.moduleState = stateChild.createCopy();

                if (type == ModuleType::virtuPet)
                {
                    hydrateLegacyVirtuPetState (node, migrated.moduleState);
                    const int savedScale = juce::jlimit (1, 4, (int) migrated.moduleState.getProperty ("desktopScale", 1));
                    const auto stageSz   = VirtuPetModule::computeStageSizeForScale (savedScale);
                    migrated.bounds = { 0, 0, stageSz.x, stageSz.y };
                    // 从旧嵌入态迁移时刻意留空 screenBounds，交由 onModulePopOutRequested 自动稳妥落位任务栏上沿
                }
                else
                {
                    migrated.bounds = { (int) node.getProperty (kPropX, 0),
                                        (int) node.getProperty (kPropY, 0),
                                        (int) node.getProperty (kPropW, 344),
                                        (int) node.getProperty (kPropH, 435) };
                    if (node.hasProperty (kPropScreenX) && node.hasProperty (kPropScreenY))
                    {
                        migrated.screenBounds = { (int) node.getProperty (kPropScreenX, migrated.bounds.getX()),
                                                  (int) node.getProperty (kPropScreenY, migrated.bounds.getY()),
                                                  (int) node.getProperty (kPropScreenW, migrated.bounds.getWidth()),
                                                  (int) node.getProperty (kPropScreenH, migrated.bounds.getHeight()) };
                    }
                }

                floatingModuleStates_[idStr] = migrated;
                maxId = juce::jmax (maxId, idStr.getIntValue());
            }
            continue;
        }

        std::unique_ptr<ModulePanel> panel;
        if (type == ModuleType::virtuPet)
        {
            // 紧随其后的 restorePersistentState() 会按存档角色加载一次，避免构造期多解码 ~134 张随机 PNG
            const VirtuPetModule::ScopedDeferInitialRoleLoad deferPetLoad;
            panel = factory (type);
        }
        else
        {
            panel = factory (type);
            if (keepDockedWinamp && panel != nullptr)
                panel->setDockedInLayout (true);
        }
        if (panel == nullptr) continue;

        const auto idStr = node.getProperty(kPropId).toString();
        if (idStr.isNotEmpty())
        {
            panel->setModuleId(idStr);
            maxId = juce::jmax(maxId, idStr.getIntValue());
        }

        const int x = (int) node.getProperty(kPropX, 0);
        const int y = (int) node.getProperty(kPropY, 0);
    const int w = juce::jmax(panel->getMinWidth(),  (int) node.getProperty(kPropW, panel->getDefaultWidth()));
        const int h = juce::jmax(panel->getMinHeight(), (int) node.getProperty(kPropH, panel->getDefaultHeight()));

        auto* raw = panel.get();
        addAndMakeVisible(*raw);
        hookPanel(*raw);
        raw->setBounds({ x, y, w, h });

        if (type == ModuleType::virtuPet)
        {
            if (auto* virtuPet = dynamic_cast<VirtuPetModule*> (raw))
            {
                const auto savedRole = node.getProperty (kPropVirtuPetRoleName).toString();
                const float savedHunger = (float) (double) node.getProperty (kPropVirtuPetHunger, 75.0);
                const float savedHealth = (float) (double) node.getProperty (kPropVirtuPetHealth, 75.0);
                virtuPet->restorePersistentState (savedRole, savedHunger, savedHealth);

            }
        }

        // v1.8.4：恢复模块特定状态（displayMode / channelMode / peakHold + 通用互动开关）
        auto stateChild = node.getChildWithName("state");
        if (stateChild.isValid())
            raw->restorePersistentState(stateChild);

        // v3.0.6：恢复"抬头双击最大化"态
        //   · bounds 已经是存档里的最大化几何（上面 setBounds 用过）；
        //   · 这里把 maximizedPanel / maximizedRestoreBounds 一起还原，让
        //     重启后再双击同一个抬头能回到最大化之前的尺寸；
        //   · maximizedCanvasSize 记当前 canvas 尺寸 —— 后续 resized() 若画布
        //     真的变了（插件首次恢复时 canvas 还很小），reapplyMaximizeIfNeeded()
        //     会把它重新贴合到新的画布。
        if ((bool) node.getProperty (kPropMaximized, false))
        {
            maximizedPanel = raw;
            maximizedRestoreBounds = { (int) node.getProperty (kPropRestoreX, x),
                                       (int) node.getProperty (kPropRestoreY, y),
                                       juce::jmax (raw->getMinWidth(),  (int) node.getProperty (kPropRestoreW, raw->getDefaultWidth())),
                                       juce::jmax (raw->getMinHeight(), (int) node.getProperty (kPropRestoreH, raw->getDefaultHeight())) };
            maximizedAppliedSize = { raw->getWidth(), raw->getHeight() };
            const auto canvasNow = getCanvasArea();
            maximizedCanvasSize = { canvasNow.getWidth(), canvasNow.getHeight() };
        }

        modules.add(panel.release());

    }

    nextIdCounter = juce::jmax(nextIdCounter, maxId + 1);

    // ⚠ bug1 修复：这里原本调用 resized() 做一次"整体夹紧"。但在插件首次恢复
    //   布局时，顶层窗口还没被 restoreMainWindowBounds() 放大到用户保存的尺寸，
    //   canvas 只是 Editor 构造阶段的默认 960×640。这会把所有在大 canvas 里
    //   摆放的模块强制 jlimit 进左上很小的区域，而且坐标一旦被改就回不去。
    //
    //   修复：加载完成后只做 repaint；夹紧留给后续真正的 resized() 回调
    //   （此时模块自己的 bounds 已是原始保存值，canvas 也已经是最终尺寸）。
    //   并且新版 resized() 的夹紧已改为"仅越界时回拉"，不会再误伤用户布局。
    //
    // v3.0.2：存档里的 z 序可能把图片恢复到了模块下面。模块是"不透明洞"，
    //   下层兄弟会被 JUCE 的遮挡裁剪吞掉（图片完全不可见，且点击也被模块接走），
    //   因此恢复后统一把图片层抬到模块之上。
    raisePerlerLayersAboveModules();

    // The plug-in editor has already restored its saved size. Waiting for the
    // first host resize would pair the saved bounds with the NEW canvas.
    if (pluginHostMode_ && ! startupRestorePending_)
        captureResizeReference();

    if (! undoSuspended_)
        syncUndoBaseline();

    repaint();
    return true;
}

juce::String ModuleWorkspace::saveLayoutAsXml (bool preferNormalUnstretchedBounds) const
{
    const auto tree = saveLayoutTree (preferNormalUnstretchedBounds);
    if (auto xml = tree.createXml())
        return xml->toString(juce::XmlElement::TextFormat{}.singleLine());
    return {};
}

// ----------------------------------------------------------
// 脱离态模块独立存档（与 normal / stick T / stick B 槽解耦）
// ----------------------------------------------------------
juce::ValueTree ModuleWorkspace::saveFloatingModulesTree (bool includeVirtuPet) const
{
    juce::ValueTree tree (kFloatingRoot);

    for (const auto& [id, state] : floatingModuleStates_)
    {
        if (! includeVirtuPet && state.type == ModuleType::virtuPet)
            continue;

        juce::ValueTree node (kLayoutModule);
        node.setProperty (kPropFloating, true, nullptr);
        node.setProperty (kPropManualDetach, state.manuallyDetached, nullptr);
        node.setProperty (kPropAlwaysOnTop, state.alwaysOnTop, nullptr);
        node.setProperty (kPropType, moduleTypeToString (state.type), nullptr);
        node.setProperty (kPropId,   id, nullptr);
        // dock 回位用的 workspace 内坐标
        node.setProperty (kPropX, state.bounds.getX(),      nullptr);
        node.setProperty (kPropY, state.bounds.getY(),      nullptr);
        node.setProperty (kPropW, state.bounds.getWidth(),  nullptr);
        node.setProperty (kPropH, state.bounds.getHeight(), nullptr);
        // 浮动窗口实际屏幕坐标
        if (! state.screenBounds.isEmpty())
        {
            node.setProperty (kPropScreenX, state.screenBounds.getX(),      nullptr);
            node.setProperty (kPropScreenY, state.screenBounds.getY(),      nullptr);
            node.setProperty (kPropScreenW, state.screenBounds.getWidth(),  nullptr);
            node.setProperty (kPropScreenH, state.screenBounds.getHeight(), nullptr);
        }
        if (state.moduleState.isValid())
            node.appendChild (state.moduleState.createCopy(), nullptr);

        tree.appendChild (node, nullptr);
    }

    return tree;
}

juce::String ModuleWorkspace::saveFloatingModulesAsXml() const
{
    const auto tree = saveFloatingModulesTree();
    if (auto xml = tree.createXml())
        return xml->toString (juce::XmlElement::TextFormat{}.singleLine());
    return {};
}

void ModuleWorkspace::loadFloatingModulesFromTree (const juce::ValueTree& tree,
                                                   bool preserveVirtuPet)
{
    int maxId = 0;
    if (preserveVirtuPet)
    {
        for (auto it = floatingModuleStates_.begin(); it != floatingModuleStates_.end();)
        {
            if (it->second.type == ModuleType::virtuPet)
            {
                maxId = juce::jmax (maxId, it->first.getIntValue());
                ++it;
            }
            else
            {
                it = floatingModuleStates_.erase (it);
            }
        }
    }
    else
    {
        floatingModuleStates_.clear();
    }

    if (! tree.isValid())
    {
        if (maxId > 0)
            nextIdCounter = juce::jmax (nextIdCounter, maxId + 1);
        return;
    }

    for (int i = 0; i < tree.getNumChildren(); ++i)
    {
        const auto node = tree.getChild (i);
        if (! node.hasType (kLayoutModule))
            continue;

        juce::String idStr = node.getProperty (kPropId).toString();
        if (idStr.isEmpty())
            continue;

        bool typeOk = false;
        const auto type = stringToModuleType (node.getProperty (kPropType).toString(), &typeOk);
        if (! typeOk)
            continue;
        if (preserveVirtuPet && type == ModuleType::virtuPet)
            continue;
        const bool allowStandaloneOnlyModules = ! pluginHostMode_
                                                && (juce::JUCEApplicationBase::isStandaloneApp()
                                                    || popOutEnabled_);
        if (! allowStandaloneOnlyModules && (type == ModuleType::winampPlayer || type == ModuleType::virtuPet))
            continue;

        FloatingState state;
        state.type = type;
        state.manuallyDetached = moduleTypeRequiresAlwaysFloating (type)
                                     ? true
                                     : (bool) node.getProperty (kPropManualDetach, true);
        state.alwaysOnTop = moduleTypeRequiresAlwaysFloating (type)
                                ? true
                                : (bool) node.getProperty (kPropAlwaysOnTop, true);
        state.bounds = { (int) node.getProperty (kPropX, 0),
                         (int) node.getProperty (kPropY, 0),
                         (int) node.getProperty (kPropW, 320),
                         (int) node.getProperty (kPropH, 220) };

        if (node.hasProperty (kPropScreenX) && node.hasProperty (kPropScreenY))
        {
            state.screenBounds = { (int) node.getProperty (kPropScreenX, state.bounds.getX()),
                                   (int) node.getProperty (kPropScreenY, state.bounds.getY()),
                                   (int) node.getProperty (kPropScreenW, state.bounds.getWidth()),
                                   (int) node.getProperty (kPropScreenH, state.bounds.getHeight()) };
        }

        auto stateChild = node.getChildWithName ("state");
        if (stateChild.isValid())
            state.moduleState = stateChild.createCopy();

        // 兼容老版 PBEQ_FloatingModules 若将宠物角色/饥饿/血量写在 <Module> 顶层属性上的情况
        if (type == ModuleType::virtuPet)
        {
            if (! state.moduleState.isValid())
                state.moduleState = juce::ValueTree ("state");
            if (! state.moduleState.hasProperty ("roleName") && node.hasProperty (kPropVirtuPetRoleName))
            {
                const auto legacyRole = node.getProperty (kPropVirtuPetRoleName).toString();
                if (legacyRole.isNotEmpty())
                    state.moduleState.setProperty ("roleName", legacyRole, nullptr);
            }
            if (! state.moduleState.hasProperty ("hunger") && node.hasProperty (kPropVirtuPetHunger))
                state.moduleState.setProperty ("hunger", (double) node.getProperty (kPropVirtuPetHunger, 75.0), nullptr);
            if (! state.moduleState.hasProperty ("health") && node.hasProperty (kPropVirtuPetHealth))
                state.moduleState.setProperty ("health", (double) node.getProperty (kPropVirtuPetHealth, 75.0), nullptr);
        }

        if (preserveVirtuPet)
        {
            auto it = floatingModuleStates_.find (idStr);
            if (it != floatingModuleStates_.end() && it->second.type == ModuleType::virtuPet)
                idStr = juce::String (juce::jmax (nextIdCounter, maxId + 1));
        }

        floatingModuleStates_[idStr] = state;
        maxId = juce::jmax (maxId, idStr.getIntValue());
    }

    if (maxId > 0)
        nextIdCounter = juce::jmax (nextIdCounter, maxId + 1);
}

void ModuleWorkspace::loadFloatingModulesFromXml (const juce::String& xmlString,
                                                  bool preserveVirtuPet)
{
    if (xmlString.isEmpty())
    {
        loadFloatingModulesFromTree ({}, preserveVirtuPet);
        return;
    }

    if (auto xml = juce::parseXML (xmlString))
        loadFloatingModulesFromTree (juce::ValueTree::fromXml (*xml), preserveVirtuPet);
    else
        loadFloatingModulesFromTree ({}, preserveVirtuPet);
}

bool ModuleWorkspace::loadLayoutFromXml(const juce::String& xmlString,
                                        bool importLegacyFloating,
                                        bool preserveVirtuPet)
{
    if (xmlString.isEmpty()) return false;
    if (auto xml = juce::parseXML(xmlString))
    {
        const auto tree = juce::ValueTree::fromXml(*xml);
        return loadLayoutFromTree(tree, importLegacyFloating, preserveVirtuPet);
    }
    return false;
}

// ==========================================================
// The same colour selector opens the advanced editor from the current chip,
// the label and the palette name. Only the individual swatches apply directly.
namespace
{
    using y2k::ui::skinMenu::activePaletteLabel;
    juce::Colour quickSwatchForSpec (const y2kpal::ThemeSpec& s)
    {
        const auto c = y2kpal::computeSwatchRgb (s);
        return juce::Colour (c.r, c.g, c.b);
    }
}

ThemeSwatchBar::ThemeSwatchBar()
{
    setInterceptsMouseClicks (true, true);
    setWantsKeyboardFocus (true);
    setComponentID ("footer-palette");
    setMouseCursor (juce::MouseCursor::PointingHandCursor);
    style_.setComponentID ("footer-style");
    style_.setWantsKeyboardFocus (true);
    style_.setMouseCursor (juce::MouseCursor::PointingHandCursor);
    style_.onClick = [this]
    {
        if (auto* ws = findParentComponentOfClass<ModuleWorkspace>(); ws != nullptr && ws->onStyleStripRequested)
        {
            const auto open = ws->onStyleStripRequested;
            open (ModuleWorkspace::StyleOrigin::footer);
        }
        else showStyleOptions (&style_, true);
    };
    addChildComponent (style_);
    libToken_ = PinkXP::ThemeLibrary::instance().subscribe ([this]
    {
        const int nextW = getPreferredWidth (getHeight() > 0 ? getHeight() : PinkXP::ui (30));
        const bool widthChanged = (nextW != lastPreferredW_);
        lastPreferredW_ = nextW;
        if (widthChanged && onPreferredWidthChanged)
            onPreferredWidthChanged();
        resized();
        repaint();
    });
    refreshLabels();
    y2k::ui::setGlSafeImageCache (*this, true);
}

ThemeSwatchBar::~ThemeSwatchBar()
{
    if (libToken_ >= 0)
        PinkXP::ThemeLibrary::instance().unsubscribe (libToken_);
}

int ThemeSwatchBar::getPreferredWidth (int barHeight) const
{
    const bool shortBar = barHeight < PinkXP::ui (27);
    const bool dual = ! shortBar;
    const int side = PinkXP::ui (shortBar ? 22 : 24);
    const int dx = PinkXP::ui (dual ? 16 : 13);
    const int rows = dual ? 2 : 1;
    const int builtinCols = dual ? 6 : 8;
    const int gap = PinkXP::ui (8);
    const bool zh = y2k::i18n::getCurrentLanguageCode().startsWith ("zh");
    const int styleW = PinkXP::ui (zh ? 136 : 158);

    const auto caption = activePaletteLabel();
    const auto captionFont = PinkXP::SymbolGlyphs::buttonFont (caption, 11.5f, juce::Font::plain);
    const int nameW = juce::jlimit (PinkXP::ui (48), PinkXP::ui (zh ? 108 : 136),
                                    (int) std::ceil (PinkXP::SymbolGlyphs::getTextWidth (caption, captionFont))
                                        + PinkXP::ui (6));

    const int ellipsisW = juce::jmax (PinkXP::ui (18), PinkXP::ui (3) + PinkXP::ui (14));
    const bool hiddenBuiltins = (builtinCols * rows) < (int) PinkXP::getAllThemes().size();
    const int userCount = PinkXP::ThemeLibrary::instance().size();
    int userW = 0;
    if (userCount > 0)
    {
        const int shownUsers = juce::jmin (userCount, kMaxVisibleUserSwatches);
        const int userCols = (shownUsers + rows - 1) / rows;
        const bool needEllipsis = (userCount > kMaxVisibleUserSwatches) || hiddenBuiltins;
        userW = PinkXP::ui (5) + userCols * dx + (needEllipsis ? ellipsisW : 0);
    }
    else if (hiddenBuiltins)
    {
        userW = ellipsisW;
    }

    return side + PinkXP::ui (4) + nameW + PinkXP::ui (4)
         + builtinCols * dx + userW + gap + styleW;
}

void ThemeSwatchBar::refreshLabels()
{
    setTitle (activePaletteLabel());
    const auto name = y2k::ui::skinMenu::currentName();
    style_.setButtonText (name);
    style_.setTitle (y2k::trf ("Style: {0}", name));
    style_.setTooltip (style_.getTitle());
    if (hoverHit_ == -1) setTooltip (y2k::help::make ("Palette Studio", getTitle()));
    const int nextW = getPreferredWidth (getHeight() > 0 ? getHeight() : PinkXP::ui (30));
    if (nextW != lastPreferredW_)
    {
        lastPreferredW_ = nextW;
        if (onPreferredWidthChanged)
            onPreferredWidthChanged();
    }
    if (! getLocalBounds().isEmpty())
        resized();
    repaint();
}

void ThemeSwatchBar::StyleButton::mouseDown (const juce::MouseEvent& e)
{
    clearNavigationFocus();
    if (e.mods.isPopupMenu())
    {
        if (auto* bar = findParentComponentOfClass<ThemeSwatchBar>())
            bar->showStyleOptions (this, true);
        return;
    }
    juce::TextButton::mouseDown (e);
}

void ThemeSwatchBar::StyleButton::paintButton (juce::Graphics& g, bool hover, bool down)
{
    const auto title = getTitle();
    const auto font = PinkXP::SymbolGlyphs::buttonFont (title, 12.f, juce::Font::bold);
    const bool showType = PinkXP::SymbolGlyphs::getTextWidth (title, font) * .88f <= (float) (getWidth() - PinkXP::ui (43));
    paintFooterCommand (g, *this, showType ? title : getButtonText(), hover, down, false);
}

void ThemeSwatchBar::resized()
{
    hoverHit_ = -2;
    chip_ = {};
    name_ = {};
    userDivider_ = {};
    overflowRect_ = {};
    swatchCount_ = 0;
    userSwatchCount_ = 0;
    totalUserThemes_ = PinkXP::ThemeLibrary::instance().size();

    auto rc = getLocalBounds();
    if (rc.isEmpty())
    {
        style_.setVisible (false);
        style_.setBounds ({});
        return;
    }

    const bool wide = getWidth() >= PinkXP::ui (210);
    const bool shortBar = getHeight() < PinkXP::ui (27);
    const int side = juce::jmin (PinkXP::ui (shortBar ? 22 : 24), rc.getHeight(), rc.getWidth());
    chip_ = rc.removeFromLeft (side).withSizeKeepingCentre (side, side);
    const int chipGap = juce::jmin (PinkXP::ui (4), rc.getWidth());
    rc.removeFromLeft (chipGap);

    const bool dual = wide && ! shortBar;
    const int dx = juce::jmax (1, PinkXP::ui (wide ? (dual ? 16 : 13) : 14));
    const int dy = juce::jmax (1, juce::jmin (PinkXP::ui (dual ? 14 : 17), dual ? getHeight() / 2 : getHeight()));
    const int rows = dual ? 2 : 1;
    const int maxCols = dual ? 6 : (wide ? 8 : 4);
    const int gap = PinkXP::ui (wide ? 8 : 4);

    const int dividerW = PinkXP::ui (5);
    const int padEllUser = PinkXP::ui (2);
    const int padEllNoUser = PinkXP::ui (3);
    const int minEllW = PinkXP::ui (14);
    const int ellipsisW = juce::jmax (PinkXP::ui (18), padEllNoUser + minEllW);

    const int afterBand = rc.getWidth() - maxCols * dx - gap;
    const bool zh = y2k::i18n::getCurrentLanguageCode().startsWith ("zh");
    const int maxStyleW = PinkXP::ui (zh ? 136 : 158);
    int styleWidth = 0;
    if (wide)
    {
        if (totalUserThemes_ > 0)
        {
            if (afterBand >= maxStyleW + ellipsisW)
                styleWidth = maxStyleW;
            else if (afterBand >= PinkXP::ui (68) + ellipsisW)
                styleWidth = afterBand - ellipsisW;
            else
                styleWidth = juce::jmin (maxStyleW, afterBand);
        }
        else
        {
            styleWidth = juce::jmin (maxStyleW, afterBand);
            if (afterBand - styleWidth < PinkXP::ui (44))
                styleWidth = afterBand;
        }
    }
    else if (afterBand >= PinkXP::ui (24))
    {
        if (totalUserThemes_ > 0 && afterBand >= PinkXP::ui (68) + ellipsisW)
            styleWidth = juce::jmin (maxStyleW, afterBand - ellipsisW);
        else
            styleWidth = afterBand >= PinkXP::ui (78) ? juce::jmin (maxStyleW, afterBand) : PinkXP::ui (26);
    }

    // Reserve style_ and compute the strict right-edge ceiling BEFORE placing any swatches or "...".
    styleWidth = juce::jlimit (0, juce::jmax (0, rc.getWidth() - gap), styleWidth);
    if (styleWidth < PinkXP::ui (22))
        styleWidth = 0;

    style_.setVisible (styleWidth > 0);
    if (styleWidth <= 0)
        style_.setBounds ({});

    const int maxContentRight = styleWidth > 0 ? (getWidth() - styleWidth - gap) : getWidth();
    const int availMid = juce::jmax (0, maxContentRight - rc.getX());

    const auto& themes = PinkXP::getAllThemes();
    const int totalBuiltinThemes = (int) themes.size();
    const int availableCols = juce::jmin (maxCols, availMid / dx);
    int cols = availableCols < 2 ? 0 : availableCols;

    const int wantUsers = juce::jmin (totalUserThemes_, kMaxVisibleUserSwatches);
    const int wantUserCols = wantUsers > 0 ? (wantUsers + rows - 1) / rows : 0;
    const bool alwaysOverflowUsers = totalUserThemes_ > kMaxVisibleUserSwatches;

    int nameW = 0;
    int nameGap = 0;
    int userCols = 0;
    bool showEllipsis = false;

    const auto caption = activePaletteLabel();
    const auto captionFont = PinkXP::SymbolGlyphs::buttonFont (caption, 11.5f, juce::Font::plain);
    const int idealNameW = juce::jlimit (PinkXP::ui (48), PinkXP::ui (zh ? 108 : 136),
                                         (int) std::ceil (PinkXP::SymbolGlyphs::getTextWidth (caption, captionFont))
                                             + PinkXP::ui (6));
    const int minNameW = PinkXP::ui (44);

    if (totalUserThemes_ > 0)
    {
        const int builtinW0 = cols * dx;
        const int extra = juce::jmax (0, availMid - builtinW0);
        const bool needEllWhenFull = alwaysOverflowUsers
                                  || (juce::jmin (rows * cols, totalBuiltinThemes) < totalBuiltinThemes);
        const int fullUserW = dividerW + wantUserCols * dx + (needEllWhenFull ? ellipsisW : 0);

        if (cols > 0 && wide && extra >= fullUserW + minNameW + PinkXP::ui (4))
        {
            nameGap = PinkXP::ui (4);
            nameW = juce::jmin (idealNameW, extra - fullUserW - nameGap);
            userCols = wantUserCols;
            showEllipsis = needEllWhenFull;
        }
        else if (cols > 0 && extra >= fullUserW)
        {
            userCols = wantUserCols;
            showEllipsis = needEllWhenFull;
        }
        else if (cols > 0)
        {
            int rem = extra;
            if (wide && rem >= minNameW + PinkXP::ui (4) + dividerW + dx + ellipsisW)
            {
                nameGap = PinkXP::ui (4);
                nameW = juce::jmin (idealNameW, rem - nameGap - dividerW - dx - ellipsisW);
                rem -= (nameW + nameGap);
            }
            if (rem >= dividerW + dx + ellipsisW)
            {
                userCols = juce::jmin (wantUserCols, (rem - dividerW - ellipsisW) / dx);
                showEllipsis = true;
            }
            else if (rem >= ellipsisW)
            {
                userCols = 0;
                showEllipsis = true;
            }
            else if (availMid >= ellipsisW)
            {
                // Trade built-in swatch columns so "..." remains cleanly visible & clickable
                // strictly to the left of style_ without ever overlapping it.
                const int fitCols = juce::jmin (maxCols, (availMid - ellipsisW) / dx);
                cols = fitCols < 2 ? 0 : fitCols;
                userCols = 0;
                showEllipsis = true;
            }
            else
            {
                cols = 0;
                userCols = 0;
                showEllipsis = false;
            }
        }
        else if (availMid >= ellipsisW)
        {
            userCols = 0;
            showEllipsis = true;
        }
    }
    else
    {
        const int builtinW0 = cols * dx;
        const int extra = juce::jmax (0, availMid - builtinW0);
        const bool hiddenBuiltins = juce::jmin (rows * cols, totalBuiltinThemes) < totalBuiltinThemes;
        if (wide && extra >= minNameW + PinkXP::ui (4))
        {
            nameGap = PinkXP::ui (4);
            if (hiddenBuiltins && extra >= minNameW + nameGap + ellipsisW)
            {
                nameW = juce::jmin (idealNameW, extra - nameGap - ellipsisW);
                showEllipsis = true;
            }
            else
            {
                nameW = juce::jmin (idealNameW, extra - nameGap);
                if (hiddenBuiltins && (extra - nameW - nameGap) >= ellipsisW)
                    showEllipsis = true;
            }
        }
        else if (cols > 0 && hiddenBuiltins && extra >= ellipsisW)
        {
            showEllipsis = true;
        }
    }

    swatchCount_ = juce::jmin (rows * cols, totalBuiltinThemes);
    userSwatchCount_ = juce::jmin (wantUsers, userCols * rows);

    int curX = rc.getX();
    if (nameW > 0)
    {
        const int clampedNameW = juce::jmin (nameW, juce::jmax (0, maxContentRight - curX - nameGap));
        if (clampedNameW > 0)
        {
            name_ = { curX, rc.getY(), clampedNameW, rc.getHeight() };
            curX = name_.getRight() + nameGap;
        }
    }

    const int startY = juce::jmax (0, (getHeight() - rows * dy) / 2);
    for (int i = 0; i < swatchCount_; ++i)
        swatches_[(size_t) i] = { curX + (i % cols) * dx, startY + (i / cols) * dy, dx, dy };
    curX += cols * dx;

    if (userSwatchCount_ > 0)
    {
        const int divPad = PinkXP::ui (2);
        const int divH = juce::jlimit (1, juce::jmax (1, rows * dy),
                                       juce::jmax (4, rows * dy - 2 * divPad));
        const int divY = juce::jlimit (0, juce::jmax (0, getHeight() - divH),
                                       startY + (rows * dy - divH) / 2);
        userDivider_ = { curX + PinkXP::ui (2), divY, 1, divH };
        curX += dividerW;
        for (int i = 0; i < userSwatchCount_; ++i)
        {
            const int col = i / rows;
            const int row = i % rows;
            userSwatches_[(size_t) i] = { curX + col * dx, startY + row * dy, dx, dy };
        }
        curX += userCols * dx;
    }

    if (showEllipsis)
    {
        const int padEll = userSwatchCount_ > 0 ? padEllUser : padEllNoUser;
        const int availForEll = maxContentRight - (curX + padEll);
        const int ellW = juce::jmin (availForEll, juce::jmax (minEllW, ellipsisW - padEll));
        if (ellW >= PinkXP::ui (10))
        {
            const int ellH = juce::jlimit (1, juce::jmax (1, getHeight()),
                                           juce::jmax (PinkXP::ui (10), rows * dy - 2));
            const int ellY = juce::jlimit (0, juce::jmax (0, getHeight() - ellH),
                                           (getHeight() - ellH) / 2);
            overflowRect_ = { curX + padEll, ellY, ellW, ellH };
            curX = overflowRect_.getRight();
        }
    }

    if (styleWidth > 0)
    {
        const int styleX = juce::jmin (getWidth() - styleWidth, curX + gap);
        const int styleH = juce::jmin (side, getHeight());
        style_.setBounds (juce::Rectangle<int> (styleX, 0, styleWidth, getHeight())
                              .withSizeKeepingCentre (styleWidth, styleH));
    }
}

int ThemeSwatchBar::hitAt (juce::Point<int> p) const
{
    for (int i = 0; i < swatchCount_; ++i)
        if (swatches_[(size_t) i].contains (p)) return i;
    for (int i = 0; i < userSwatchCount_; ++i)
        if (userSwatches_[(size_t) i].contains (p)) return kHitUserBase + i;
    if (! overflowRect_.isEmpty() && overflowRect_.contains (p))
        return kHitOverflow;
    return -1;
}

void ThemeSwatchBar::paint (juce::Graphics& g)
{
    if (chip_.isEmpty()) return;
    const auto ink = PinkXP::readableInkOn (PinkXP::btnFace);
    if (y2k::ui::skinMenu::themePaletteSelected())
        y2k::ui::paletteSelection::themeChip (g, chip_, true, hoverHit_ == -1 || showingNavigationFocus());
    else if (PinkXP::Millennium::enabled())
    {
        using namespace PinkXP::Millennium;
        const bool hot = hoverHit_ == -1 || showingNavigationFocus();
        const auto base = hot ? PinkXP::sel : PinkXP::content;
        const auto fg = PinkXP::readableInkOn (base);
        drawKey (g,chip_,base,hot ? Relief::pressed : Relief::raised);
        drawGlyph (g,chip_.reduced (4),Glyph::palette,fg,PinkXP::Craft::readableAccentOn (PinkXP::chartAnchor,base,4.f));
    }
    else
    {
        PinkXP::drawSunken (g, chip_, PinkXP::content);
        auto inner = chip_.reduced (2);
        g.setColour (PinkXP::content);
        g.fillRect (inner);
        juce::Path triangle;
        triangle.addTriangle ((float) inner.getX(), (float) inner.getBottom(),
                              (float) inner.getRight(), (float) inner.getY(),
                              (float) inner.getRight(), (float) inner.getBottom());
        g.setColour (PinkXP::sel);
        g.fillPath (triangle);
        if (inner.getWidth() >= PinkXP::ui (20))
        {
            const int n = juce::jmin (PinkXP::ui (12), inner.getWidth(), inner.getHeight());
            const auto box = inner.withSize (n, n);
            g.setColour (PinkXP::chartAnchor);
            g.fillEllipse (box.toFloat());
            y2k::ui::paletteSelection::mark (g, box, PinkXP::chartAnchor);
        }
        if (hoverHit_ == -1 || showingNavigationFocus())
        {
            g.setColour (ink);
            g.drawRect (chip_, 2);
        }
    }
    if (!name_.isEmpty())
    {
        const auto caption = activePaletteLabel();
        g.setColour (ink);
        g.setFont (PinkXP::SymbolGlyphs::buttonFont (caption, 11.5f, juce::Font::plain));
        g.drawFittedText (caption, name_.withTrimmedRight (PinkXP::ui (2)), juce::Justification::centredLeft, 1, .78f);
    }

    auto drawOneSwatch = [&] (juce::Rectangle<int> box, juce::Colour sw, bool active, bool hover)
    {
        if (PinkXP::Millennium::enabled())
        {
            PinkXP::Millennium::drawSwatch (g, box, sw, active, hover);
            return;
        }
        if (PinkXP::Metal::enabled()) PinkXP::Metal::drawSwatch (g, box, sw, active, hover, false);
        else if (PinkXP::Paper::enabled()) PinkXP::Paper::drawSwatch (g, box, sw, false, hover, false);
        else if (PinkXP::Liquid::enabled())
        {
            // Solid pigment under a glass lip. Keep the centre true to the sample.
            const auto bead = box.toFloat().reduced (.55f);
            g.setColour (sw);
            g.fillRoundedRectangle (bead, 3.f);
            g.setColour (ink.withAlpha (hover ? 1.f : .6f));
            g.drawRoundedRectangle (bead, 3.f, hover ? 1.8f : 1.f);
            g.setColour (juce::Colours::white.withAlpha (.62f));
            g.fillRect (box.getX() + 3, box.getY() + 1, juce::jmax (1, box.getWidth() / 3), 1);
        }
        else
        {
            g.setColour (sw);
            g.fillRect (box);
            g.setColour (juce::Colours::black.withAlpha (.55f));
            g.drawRect (box);
            g.setColour (juce::Colours::white.withAlpha (.35f));
            g.fillRect (box.getX(), box.getBottom() - 1, box.getWidth(), 1);
        }
        if (active)
            y2k::ui::paletteSelection::mark (g, box.reduced (1), sw);
        if (hover && ! PinkXP::Metal::enabled() && ! PinkXP::Liquid::enabled() && ! PinkXP::Paper::enabled())
        {
            g.setColour (ink);
            g.drawRect (box.expanded (1));
        }
    };

    const auto& themes = PinkXP::getAllThemes();
    for (int i = 0; i < swatchCount_ && i < (int) themes.size(); ++i)
    {
        const auto& th = themes[(size_t) i];
        drawOneSwatch (swatches_[(size_t) i].reduced (1), th.swatch,
                       y2k::ui::skinMenu::fixedPaletteSelected (th.id),
                       hoverHit_ == i);
    }

    if (! userDivider_.isEmpty())
    {
        g.setColour (ink.withAlpha (0.28f));
        g.fillRect (userDivider_);
    }

    const auto& lib = PinkXP::ThemeLibrary::instance();
    const bool isCustom = PinkXP::isCustomThemeActive() && ! y2k::ui::skinMenu::themePaletteSelected();
    const juce::String curCustomName = isCustom ? PinkXP::getCustomThemeName().trim() : juce::String();
    for (int i = 0; i < userSwatchCount_ && i < lib.size(); ++i)
    {
        const auto& ut = lib.themes()[(size_t) i];
        const auto sw = quickSwatchForSpec (ut.spec);
        const bool active = isCustom && curCustomName == ut.name.trim();
        drawOneSwatch (userSwatches_[(size_t) i].reduced (1), sw, active, hoverHit_ == kHitUserBase + i);
    }

    if (! overflowRect_.isEmpty())
    {
        const bool hot = hoverHit_ == kHitOverflow;
        if (PinkXP::Millennium::enabled())
        {
            using namespace PinkXP::Millennium;
            const auto base = hot ? PinkXP::sel : PinkXP::btnFace;
            drawKey (g, overflowRect_, base, hot ? Relief::pressed : Relief::raised);
        }
        else if (PinkXP::Metal::enabled())
        {
            PinkXP::Metal::drawControl (g, overflowRect_, PinkXP::btnFace, false, hot, false);
        }
        else if (PinkXP::Paper::enabled())
        {
            PinkXP::Paper::drawControl (g, overflowRect_, PinkXP::Paper::paper(), false, hot, false);
        }
        else if (PinkXP::Liquid::enabled())
        {
            PinkXP::Liquid::drawSurface (g, overflowRect_.toFloat(), PinkXP::Liquid::Surface::key,
                                         hot ? PinkXP::sel : PinkXP::btnFace, PinkXP::chartAnchor, 3.f);
        }
        else
        {
            PinkXP::drawRaised (g, overflowRect_, hot ? PinkXP::sel : PinkXP::btnFace);
        }
        const auto dotCol = hot ? PinkXP::readableInkOn (PinkXP::sel) : ink;
        g.setColour (dotCol);
        const int dotSz = juce::jmax (2, PinkXP::ui (2));
        const int maxStep = juce::jmax (dotSz + 1, (overflowRect_.getWidth() - dotSz - 4) / 2);
        const int step = juce::jmin (juce::jmax (4, dotSz + 2), maxStep);
        const int cy = overflowRect_.getCentreY() - dotSz / 2;
        const int cx = overflowRect_.getCentreX() - dotSz / 2;
        g.fillRect (cx - step, cy, dotSz, dotSz);
        g.fillRect (cx,        cy, dotSz, dotSz);
        g.fillRect (cx + step, cy, dotSz, dotSz);
    }
}

void ThemeSwatchBar::mouseMove (const juce::MouseEvent& e)
{
    const auto n = hitAt (e.getPosition());
    if (n == hoverHit_) return;
    hoverHit_ = n;
    if (n < 0)
    {
        setTooltip (y2k::help::make ("Palette Studio", activePaletteLabel() + "\nOpen the theme designer: hue wheel, mood, harmony, readability guard, My Colors, share codes and desktop textures."));
    }
    else if (n == kHitOverflow)
    {
        setTooltip (y2k::help::make ("More Colors", "Show all built-in presets, My Colors and Undo Palette."));
    }
    else if (n >= kHitUserBase)
    {
        const int uIdx = n - kHitUserBase;
        const auto& lib = PinkXP::ThemeLibrary::instance();
        if (uIdx >= 0 && uIdx < lib.size())
        {
            const auto& ut = lib.themes()[(size_t) uIdx];
            setTooltip (y2k::help::make (ut.name, "One of My Colors - click to apply. Rename, reorder or share it in Palette Studio."));
        }
    }
    else
    {
        const auto& t = PinkXP::getAllThemes()[(size_t) n];
        setTooltip (y2k::help::make (t.displayName, t.keywordHint + "\nClick to apply this preset theme."));
    }
    repaint();
}

void ThemeSwatchBar::mouseExit (const juce::MouseEvent&)
{
    hoverHit_ = -2;
    repaint();
}

void ThemeSwatchBar::mouseDown (const juce::MouseEvent& e)
{
    clearNavigationFocus();
    if (e.mods.isPopupMenu())
    {
        showPresetOverflowMenu();
        return;
    }
    if (!e.mods.isLeftButtonDown()) return;
    const int n = hitAt (e.getPosition());
    if (n < 0)
    {
        if (onPreviewClicked) onPreviewClicked();
        return;
    }
    if (n == kHitOverflow)
    {
        showPresetOverflowMenu (overflowRect_);
        return;
    }
    if (n >= kHitUserBase)
    {
        const int uIdx = n - kHitUserBase;
        auto& lib = PinkXP::ThemeLibrary::instance();
        if (uIdx >= 0 && uIdx < lib.size())
        {
            PalettePanel::capturePreviousPaletteSnapshot();
            y2k::ui::skinMenu::setMatchColours (false);
            lib.applyThemeAt (uIdx);
            if (auto* top = getTopLevelComponent()) top->repaint();
            else repaint();
        }
        return;
    }
    const auto id = PinkXP::getAllThemes()[(size_t) n].id;
    if (! y2k::ui::skinMenu::matchColours() && PinkXP::getCurrentThemeId() == id) return;
    PalettePanel::capturePreviousPaletteSnapshot();
    y2k::ui::skinMenu::setMatchColours (false);
    PinkXP::applyTheme (id);
    if (auto* top = getTopLevelComponent()) top->repaint();
    else repaint();
}

bool ThemeSwatchBar::keyPressed (const juce::KeyPress& key)
{
    if (key != juce::KeyPress::returnKey && key != juce::KeyPress::spaceKey) return false;
    if (onPreviewClicked) onPreviewClicked();
    return true;
}

void ThemeSwatchBar::showStyleOptions (juce::Component* previewButton, bool styleOnly)
{
    const bool preview = previewButton != nullptr && !styleOnly;
    // Windows and Chrome have two selectable finishes each. Backdrop remains independent.
    juce::PopupMenu m;
    m.setLookAndFeel (&getPinkXPLookAndFeel());
    const auto currentBackdrop = PinkXP::getBackdropMode();
    auto* ws = findParentComponentOfClass<ModuleWorkspace>();
    // The strip already displays the choices. Its Backdrop button leads directly to the modes.
    juce::PopupMenu backdrop;
    auto& sub = preview ? m : backdrop;
    const bool isHost        = (ws != nullptr && ws->isPluginHostMode());
    const bool standaloneApp = ! isHost && juce::JUCEApplicationBase::isStandaloneApp();

    sub.addItem (100, y2k::tr ("Normal (Opaque)"),           true, currentBackdrop == PinkXP::BackdropMode::normal);
    sub.addItem (101, y2k::tr ("Green Screen"),              true, currentBackdrop == PinkXP::BackdropMode::greenScreen);
    if (! isHost)
    {
        sub.addItem (102, y2k::tr ("Transparent Overlay"),       true, currentBackdrop == PinkXP::BackdropMode::transparent);
        if (standaloneApp)
            sub.addItem (103, y2k::tr ("Transparent Click-Through") + "    " + y2k::tr ("Exit Click-Through (Ctrl+P)"), true,
                         currentBackdrop == PinkXP::BackdropMode::transparentClickThrough);
        sub.addSeparator();
        y2k::ui::addBackdropVisibilitySubMenu (sub, 200);
    }
    if (! preview)
    {
        y2k::ui::skinMenu::addChoices (m, ws != nullptr && ws->canRestoreVisualStyle());
    }

    // The preview strip is a separate peer. Its button supplies both the
    // screen rectangle and the HWND used to resolve the target display.
    auto& anchor = previewButton != nullptr ? *previewButton : static_cast<juce::Component&> (*this);
    const auto area = anchor.getScreenBounds();

    // bug2：macOS 原生全屏下 display->userArea 仍扣除了菜单栏/Dock，而底部工具栏
    //   正好落在这段被扣除的区域内 —— JUCE 会把菜单 clamp 到 userArea，表现为
    //   "菜单跑到按钮上方很远"。与右侧布局预设 / 音频源下拉同一套修正。
    auto options = PinkXP::withFullScreenMenuArea (
        juce::PopupMenu::Options().withTargetComponent (anchor)
                                  .withStandardItemHeight (y2k::ui::skinMenu::rowHeight())
                                  .withDeletionCheck (*this)
                                  .withTargetScreenArea (area),
        anchor);

    juce::Component::SafePointer<ThemeSwatchBar>  safe (this);
    juce::Component::SafePointer<ModuleWorkspace> safeWs (ws);
    m.showMenuAsync (options,
                     [safe, safeWs, preview] (int result)
                     {
                         if (result <= 0 || safe == nullptr)
                             return;
                         if (result >= 100 && result <= 103)
                         {
                             const auto mode = (result == 101) ? PinkXP::BackdropMode::greenScreen
                                             : (result == 102) ? PinkXP::BackdropMode::transparent
                                             : (result == 103) ? PinkXP::BackdropMode::transparentClickThrough
                                                               : PinkXP::BackdropMode::normal;
                             if (auto* w = safeWs.getComponent(); w != nullptr && (bool) w->onBackdropModeSelectedFromUi)
                             {
                                 juce::MessageManager::callAsync ([safeWs, mode]()
                                 {
                                     if (safeWs != nullptr)
                                         if (auto fn = safeWs->onBackdropModeSelectedFromUi) fn (mode);
                                 });
                                 return;
                             }
                             PinkXP::applyBackdropMode (mode);
                         }
                         else if (safeWs != nullptr)
                         {
                             if (! (preview ? safeWs->previewVisualStyle (result)
                                            : safeWs->selectVisualStyle (result))) return;
                         }
                         else if (! y2k::ui::skinMenu::applyChoice (result))
                             return;
                         if (safe == nullptr)
                             return;
                         if (auto* top = safe->getTopLevelComponent()) top->repaint();
                         else                                          safe->repaint();
                     });
}

// bug3：宽度装不下的官方预设与用户颜色收进"…"菜单 —— 任何窗口宽度下都能选到全部配色与一键撤回。
void ThemeSwatchBar::showPresetOverflowMenu (juce::Rectangle<int> anchorLocal)
{
    juce::PopupMenu m;
    m.setLookAndFeel (&getPinkXPLookAndFeel());
    y2k::ui::skinMenu::addThemePalette (m);
    m.addSeparator();

    const auto& themes = PinkXP::getAllThemes();
    const bool isCustom = PinkXP::isCustomThemeActive() && ! y2k::ui::skinMenu::themePaletteSelected();

    for (int i = 0; i < (int) themes.size(); ++i)
    {
        const auto& th = themes[(size_t) i];
        // 用色票颜色作文字色：一眼能看出是哪种配色
        m.addColouredItem (i + 1, y2k::tr (th.displayName), th.swatch, true, y2k::ui::skinMenu::fixedPaletteSelected (th.id));
    }

    const auto& lib = PinkXP::ThemeLibrary::instance();
    if (lib.size() > 0)
    {
        m.addSeparator();
        const juce::String curCustomName = PinkXP::getCustomThemeName().trim();
        for (int i = 0; i < lib.size(); ++i)
        {
            const auto& ut = lib.themes()[(size_t) i];
            const bool ticked = isCustom && curCustomName == ut.name.trim();
            m.addColouredItem (1000 + i, ut.name, quickSwatchForSpec (ut.spec), true, ticked);
        }
    }

    m.addSeparator();
    m.addItem (2000, y2k::tr ("Undo Palette"), PalettePanel::canUndoPreviousPalette());

    const auto area = localAreaToGlobal (anchorLocal.isEmpty() ? chip_ : anchorLocal);
    auto options = PinkXP::withFullScreenMenuArea (
        juce::PopupMenu::Options().withTargetComponent (this)
                                  .withTargetScreenArea (area),
        *this);

    juce::Component::SafePointer<ThemeSwatchBar> safe (this);
    m.showMenuAsync (options, [safe] (int result)
    {
        if (result <= 0 || safe == nullptr)
            return;

        if (result == y2k::ui::skinMenu::matchColoursItem)
        {
            y2k::ui::skinMenu::applyChoice (result);
        }
        else if (result == 2000)
        {
            PalettePanel::undoPreviousPalette();
        }
        else if (result >= 1000)
        {
            const int uIdx = result - 1000;
            if (uIdx >= 0 && uIdx < PinkXP::ThemeLibrary::instance().size())
            {
                PalettePanel::capturePreviousPaletteSnapshot();
                y2k::ui::skinMenu::setMatchColours (false);
                PinkXP::ThemeLibrary::instance().applyThemeAt (uIdx);
            }
        }
        else
        {
            const auto& list = PinkXP::getAllThemes();
            const int index = result - 1;
            if (index < 0 || index >= (int) list.size())
                return;

            const auto id = list[(size_t) index].id;
            if (! y2k::ui::skinMenu::matchColours() && id == PinkXP::getCurrentThemeId()) return;
            PalettePanel::capturePreviousPaletteSnapshot();
            y2k::ui::skinMenu::setMatchColours (false);
            PinkXP::applyTheme (id);
        }

        if (safe == nullptr)
            return;
        if (auto* top = safe->getTopLevelComponent()) top->repaint();
        else                                          safe->repaint();
    });
}



// ==========================================================
// HideChromeButton —— 右上角的隐藏/显示按钮
// ==========================================================
namespace
{
    constexpr float kHideBtnDimAlpha    = 0.35f;  // 隐藏态空闲透明度
    constexpr float kHideBtnActiveAlpha = 1.0f;   // 悬停/显示态透明度
}

HideChromeButton::HideChromeButton()
    : juce::Button("HideChromeButton")
{
    setMouseCursor(juce::MouseCursor::PointingHandCursor);
    setWantsKeyboardFocus(false);
    // 初始：不 dim（显示态）
    setAlpha(kHideBtnActiveAlpha);
}

void HideChromeButton::setDimWhenIdle(bool shouldDim)
{
    dimWhenIdle = shouldDim;
    updateAlpha();
    repaint();
}

void HideChromeButton::mouseEnter(const juce::MouseEvent& e)
{
    juce::Button::mouseEnter(e);
    updateAlpha();
    repaint();
}

void HideChromeButton::mouseExit(const juce::MouseEvent& e)
{
    juce::Button::mouseExit(e);
    updateAlpha();
    repaint();
}

void HideChromeButton::updateAlpha()
{
    if (pureMeterActive_ && isVisible())
    {
        setAlpha (1.0f);
        return;
    }

    if (PinkXP::isTransparentBackdrop())
    {
        if (auto* parent = getParentComponent(); parent != nullptr && PinkXP::shouldHideBottomToolbar (*parent))
        {
            setAlpha (0.0f);
            return;
        }
    }

    // dimWhenIdle=false：始终不透明
    // dimWhenIdle=true ：鼠标悬停/按下时不透明；否则半透明
    if (! dimWhenIdle)
    {
        setAlpha(kHideBtnActiveAlpha);
        return;
    }

    const bool active = isMouseOver(true) || isDown();
    setAlpha(active ? kHideBtnActiveAlpha : kHideBtnDimAlpha);
}

void HideChromeButton::paintButton(juce::Graphics& g, bool isMouseOver, bool isButtonDown)
{
    auto r = getLocalBounds();
    const auto& tokens = PinkXP::getSkinTokens();
    const bool smoothBtn = (! tokens.pixelSnapped && tokens.controlRadius > 0.5f);
    const bool keepCraftHover = (tokens.frameStyle == PinkXP::FrameStyle::machinedChrome
                                 || tokens.frameStyle == PinkXP::FrameStyle::frostedGlass
                                 || tokens.frameStyle == PinkXP::FrameStyle::neonTube
                                 || tokens.frameStyle == PinkXP::FrameStyle::crtPhosphor);
    const auto fill = pureMeterActive_
                        ? (isButtonDown ? PinkXP::pink100
                                        : (isMouseOver ? PinkXP::sel.brighter (0.12f) : PinkXP::sel))
                    : (tokens.frameStyle == PinkXP::FrameStyle::pixelBevel)
                        ? (isButtonDown ? PinkXP::btnFace : (isMouseOver ? PinkXP::pink100 : PinkXP::btnFace))
                    : (tokens.frameStyle == PinkXP::FrameStyle::crtPhosphor && (isButtonDown || isMouseOver))
                        ? PinkXP::sel
                    : ((tokens.frameStyle == PinkXP::FrameStyle::frostedGlass
                        || tokens.frameStyle == PinkXP::FrameStyle::neonTube) && isButtonDown)
                        ? PinkXP::sel
                        : (isButtonDown ? PinkXP::pink100
                                        : ((isMouseOver && ! smoothBtn && ! keepCraftHover) ? PinkXP::pink100 : PinkXP::btnFace));

    if (! PinkXP::Millennium::enabled() && tokens.frameStyle == PinkXP::FrameStyle::pixelBevel)
    {
        // Pixel XP：保留经典 Win95 硬斜角按钮质感；纯仪表激活态用高亮强调色突出 Show 退出入口
        if (isButtonDown)
            PinkXP::drawPressed (g, r, pureMeterActive_ ? PinkXP::pink100 : PinkXP::btnFace);
        else
            PinkXP::drawRaised (g, r, fill);
    }
    else
    {
        const auto state = ! isEnabled()     ? PinkXP::ControlState::disabled
                         : isButtonDown      ? PinkXP::ControlState::pressed
                         : pureMeterActive_  ? PinkXP::ControlState::active
                         : isMouseOver       ? PinkXP::ControlState::hover
                                             : PinkXP::ControlState::normal;
        PinkXP::Craft::drawControlChrome (g, r, fill, state);
    }

    // 与 PinkXPLookAndFeel::drawButtonText 同一套口径：字号上限 + 光学居中
    const auto label = y2k::tr (getButtonText());
    const auto btnFont = PinkXP::fitFontToHeight (
        PinkXP::controlLabelFont (label, PinkXP::getFont (12.0f, juce::Font::bold)), (float) r.getHeight());
    g.setFont (btnFont);
    g.setColour (PinkXP::readableInkOn (fill));
    // Fit localized labels even in the narrow vertical Stick toolbar.
    auto textArea = r.reduced (juce::jmax (1, toolbarInset (r.getHeight())), 2);
    if (isButtonDown) textArea.translate (1, 1);
    if (PinkXP::Millennium::enabled()
        && textArea.getWidth() >= juce::GlyphArrangement::getStringWidthInt (btnFont, label) + PinkXP::ui (17))
    {
        using namespace PinkXP::Millennium;
        const int side = juce::jmin (PinkXP::ui (12), textArea.getHeight());
        const auto mark = textArea.removeFromLeft (PinkXP::ui (15)).withSizeKeepingCentre (side,side);
        const auto ink = PinkXP::readableInkOn (fill);
        drawGlyph (g, mark, pureMeterActive_ ? Glyph::view : Glyph::focus, ink, ink);
        g.setColour (ink);
    }
    g.drawFittedText (label,
                      textArea.translated (0, juce::roundToInt (PinkXP::opticalNudge (btnFont))),
                      juce::Justification::centred, 1, 0.65f);
}

// ==========================================================
// 拼豆像素画（PerlerImage）—— 拖入图片 / 像素化 / 颜色量化 / 拖动
// ==========================================================

// ----------------------------------------------------------
// 把原图降采样到 (cellsW × cellsH) 格，每格取平均色并量化到 144 色调色板。
//   · maxCellsOnLongSide：限制长边最多多少个 cell，避免一张大图生成
//     几百万像素的贴画（例如 1080 / 10 = 108 格；这里给默认 80 就够用）。
//   · cellSize：最终每个格子在屏幕上占多少像素（默认 10）。
// ----------------------------------------------------------
juce::Image ModuleWorkspace::buildPerlerImage (const juce::Image& source,
                                               int cellSize,
                                               int maxCellsOnLongSide,
                                               int& outCellsW,
                                               int& outCellsH)
{
    outCellsW = outCellsH = 0;
    if (source.isNull() || cellSize <= 0) return {};

    const int srcW = source.getWidth();
    const int srcH = source.getHeight();
    if (srcW <= 0 || srcH <= 0) return {};

    // 决定网格尺寸：长边 cell 数 = min(maxCellsOnLongSide, 原图长边 / cellSize)
    //   短边按比例缩放（保持原图宽高比）
    const int srcLong = juce::jmax (srcW, srcH);
    int longCells = juce::jmin (maxCellsOnLongSide, juce::jmax (1, srcLong / cellSize));
    longCells = juce::jmax (1, longCells);

    int cellsW, cellsH;
    if (srcW >= srcH)
    {
        cellsW = longCells;
        cellsH = juce::jmax (1, (int) std::round ((double) longCells * srcH / srcW));
    }
    else
    {
        cellsH = longCells;
        cellsW = juce::jmax (1, (int) std::round ((double) longCells * srcW / srcH));
    }

    // 预计算每个 cell 在原图中对应的像素矩形
    //   · 使用 double 精度步长，避免长宽偏差累积
    const double stepX = (double) srcW / (double) cellsW;
    const double stepY = (double) srcH / (double) cellsH;

    // 目标图初始化：必须清成"透明"（clearImage=true）且固定用 SoftwareImageType，
    //   避免 Windows Direct2D/WIC 离屏回读开销，并用 BitmapData 直接写入像素块。
    juce::Image outImage (juce::Image::ARGB, cellsW * cellSize, cellsH * cellSize,
                          true, juce::SoftwareImageType());

    juce::Image::BitmapData srcBits (source,   juce::Image::BitmapData::readOnly);
    juce::Image::BitmapData dstBits (outImage, juce::Image::BitmapData::writeOnly);

    for (int cy = 0; cy < cellsH; ++cy)
    {
        const int y0 = (int) std::floor (cy       * stepY);
        const int y1 = juce::jmin (srcH, (int) std::floor ((cy + 1) * stepY));
        const int yh = juce::jmax (1, y1 - y0);

        for (int cx = 0; cx < cellsW; ++cx)
        {
            const int x0 = (int) std::floor (cx       * stepX);
            const int x1 = juce::jmin (srcW, (int) std::floor ((cx + 1) * stepX));
            const int xw = juce::jmax (1, x1 - x0);

            // --- 平均颜色（按像素数加权；忽略透明度 < 16/255 的像素作为背景）---
            juce::uint64 sumR = 0, sumG = 0, sumB = 0;
            int count = 0;
            for (int yy = y0; yy < y0 + yh; ++yy)
            {
                for (int xx = x0; xx < x0 + xw; ++xx)
                {
                    const auto px = srcBits.getPixelColour (xx, yy);
                    if (px.getAlpha() < 16) continue;
                    sumR += px.getRed();
                    sumG += px.getGreen();
                    sumB += px.getBlue();
                    ++count;
                }
            }

            if (count <= 0) continue; // 完全透明格：不绘制

            const auto packed = y2k::perler::packPremulARGB (
                (std::uint8_t) (sumR / (juce::uint64) count),
                (std::uint8_t) (sumG / (juce::uint64) count),
                (std::uint8_t) (sumB / (juce::uint64) count),
                255u);

            const int dstX0 = cx * cellSize;
            const int dstY0 = cy * cellSize;
            for (int dy = 0; dy < cellSize; ++dy)
            {
                auto* row = reinterpret_cast<std::uint32_t*> (dstBits.getLinePointer (dstY0 + dy)) + dstX0;
                for (int dx = 0; dx < cellSize; ++dx)
                    row[dx] = packed;
            }
        }
    }

    outCellsW = cellsW;
    outCellsH = cellsH;
    return outImage;
}



// ----------------------------------------------------------
// 从文件加载图片并加入 perlerImages（失败返回 false）
// ----------------------------------------------------------
bool ModuleWorkspace::addPerlerImageFromFile (const juce::File& file,

                                              juce::Point<int> dropCanvasPos,
                                              int fixedCellsW,
                                              int fixedCellsH,
                                              const juce::Point<int>* topLeftOverride,
                                              int forcedCellSize)
{
    if (! file.existsAsFile()) return false;

    auto src = y2k::winwic::decodeFileSafe (file, 8192);
    if (src.isNull()) return false;

    // 默认像素块大小：4×4（聚焦图片后可经左侧滑块在 [1..15] 切换）
    //   · 恢复布局时（forcedCellSize>0）使用存档里的 cellSize，避免"大小跳变"
    const int cellSize = (forcedCellSize > 0)
                             ? juce::jlimit (minCellSize, maxCellSize, forcedCellSize)
                             : defaultCellSize;

    // 功能3：根据当前 canvas 大小动态推导"最大 cell 数"——
    //   让生成的贴画占 canvas 长边不超过 ~70%，短边不超过 ~70%，避免大图撑爆界面。
    //   对于新拖入（未指定 fixedCells）的图片生效；从持久化恢复时走 fixedCellsW/H 分支。
    const auto canvas = getCanvasArea();
    const int  srcLong = juce::jmax (src.getWidth(), src.getHeight());
    const int  srcW    = src.getWidth();
    const int  srcH    = src.getHeight();
    const int  canvasLong  = juce::jmax (1, juce::jmax (canvas.getWidth(), canvas.getHeight()));
    const int  canvasShort = juce::jmax (1, juce::jmin (canvas.getWidth(), canvas.getHeight()));

    //   贴画长边最大像素 ≈ canvas 长边 * 0.7 → 长边格子数 = maxPx / cellSize
    const int  maxPxLong   = juce::jmax (cellSize * 4, (int) (canvasLong  * 0.7));
    const int  maxPxShort  = juce::jmax (cellSize * 4, (int) (canvasShort * 0.7));
    // 同时还要兼顾"短边也不能超过 canvas 短边 * 0.7"——对窄长条图不出大块
    //   srcW >= srcH 时：长边=W  短边=H；否则反过来
    const bool wIsLong = (srcW >= srcH);
    const int  maxLongCellsByLong  = juce::jmax (1, maxPxLong  / cellSize);
    const int  shortByRatio = wIsLong
                                ? juce::jmax (1, (int) std::round ((double) maxLongCellsByLong * srcH / juce::jmax (1, srcW)))
                                : juce::jmax (1, (int) std::round ((double) maxLongCellsByLong * srcW / juce::jmax (1, srcH)));
    const int  maxShortCellsAllowed = juce::jmax (1, maxPxShort / cellSize);
    int maxCellsOnLongSide = maxLongCellsByLong;
    if (shortByRatio > maxShortCellsAllowed)
    {
        // 按短边反推长边 cell 数（保持原图比例）
        const double ratio = wIsLong
                                ? ((double) srcW / juce::jmax (1, srcH))
                                : ((double) srcH / juce::jmax (1, srcW));
        maxCellsOnLongSide = juce::jmax (1, (int) std::round (maxShortCellsAllowed * ratio));
    }
    // 再夹一个硬性上限，防止极端大图（例如 cellSize=1 时）生成上千格
    maxCellsOnLongSide = juce::jlimit (1, 400, maxCellsOnLongSide);
    // 不让生成的格子数超过"原图长边 / cellSize"（像素粒度上限）
    maxCellsOnLongSide = juce::jmin (maxCellsOnLongSide, juce::jmax (1, srcLong / juce::jmax (1, cellSize)));

    int cellsW = 0, cellsH = 0;
    juce::Image pixel;
    if (fixedCellsW > 0 && fixedCellsH > 0)
    {
        const int maxAllowedCells = juce::jmin (2048, juce::jmax (1, 4096 / juce::jmax (1, cellSize)));
        int clampedW = fixedCellsW;
        int clampedH = fixedCellsH;
        if (clampedW > maxAllowedCells || clampedH > maxAllowedCells)
        {
            const double s = juce::jmin ((double) maxAllowedCells / (double) juce::jmax (1, clampedW),
                                         (double) maxAllowedCells / (double) juce::jmax (1, clampedH));
            clampedW = juce::jmax (1, (int) std::floor ((double) clampedW * s));
            clampedH = juce::jmax (1, (int) std::floor ((double) clampedH * s));
        }
        pixel  = buildPerlerImageFixed (src, cellSize, clampedW, clampedH);
        cellsW = clampedW;
        cellsH = clampedH;
    }
    else
    {
        // 先算格子数并吸附到 8px 网格，再一次性 buildPerlerImageFixed，消除旧版双重降采样构建
        const int longCells = juce::jmax (1, juce::jmin (maxCellsOnLongSide, juce::jmax (1, srcLong / cellSize)));
        int rawCellsW = 1, rawCellsH = 1;
        if (srcW >= srcH)
        {
            rawCellsW = longCells;
            rawCellsH = juce::jmax (1, (int) std::round ((double) longCells * srcH / juce::jmax (1, srcW)));
        }
        else
        {
            rawCellsH = longCells;
            rawCellsW = juce::jmax (1, (int) std::round ((double) longCells * srcW / juce::jmax (1, srcH)));
        }

        auto snapCells = [cellSize] (int cells)
        {
            const int rawPx     = juce::jmax (cellSize, cells * cellSize);
            const int snappedPx = juce::jmax (gridSize, ((rawPx + gridSize / 2) / gridSize) * gridSize);
            return juce::jmax (1, (int) std::round ((double) snappedPx / (double) cellSize));
        };
        cellsW = snapCells (rawCellsW);
        cellsH = snapCells (rawCellsH);
        pixel  = buildPerlerImageFixed (src, cellSize, cellsW, cellsH);
    }
    if (pixel.isNull()) return false;

    auto img = std::make_unique<PerlerImage>();
    img->pixelImage = pixel;
    img->cellsW     = cellsW;
    img->cellsH     = cellsH;
    img->cellSize   = cellSize;
    img->sourcePath = file.getFullPathName();

    // 位置：topLeftOverride 优先（恢复场景）；否则以鼠标落点为中心
    //   （canvas 已在函数上半段声明，此处直接复用）
    int x, y;
    const bool isRestoreCase = (topLeftOverride != nullptr);
    if (isRestoreCase)
    {
        x = topLeftOverride->x;
        y = topLeftOverride->y;
    }
    else
    {
        x = dropCanvasPos.x - pixel.getWidth() / 2;
        y = dropCanvasPos.y - pixel.getHeight() / 2;
        // 新拖入：吸附到 8px 网格（与模块保持一致）
        auto snapAxis = [this] (int v, int origin)
        {
            const int off = v - origin;
            const int snapped = ((off + gridSize / 2) / gridSize) * gridSize;
            return origin + snapped;
        };
        x = snapAxis (x, canvas.getX());
        y = snapAxis (y, canvas.getY());
    }

    // ⚠ bug1 三次修复（2026-04-23）：
    //   仅在"新拖入图片"时才 clamp 到当前 canvas；
    //   "恢复场景"（启动加载布局）下必须**原样**保留保存的 topLeft，
    //   因为 Editor 构造时窗口还没恢复到用户上次的真实尺寸（默认 960×640），
    //   此时 clamp 会把原本在大窗口右下角的图片永久缩到默认小窗口的右下
    //   （关闭再重开后图片逐次往左上漂移，无法恢复）。
    //   新拖入场景的 clamp 保留不变：鼠标落在 canvas 内，clamp 是无损的。
    if (! isRestoreCase)
    {
        x = juce::jlimit (canvas.getX(), juce::jmax (canvas.getX(), canvas.getRight()  - pixel.getWidth()),  x);
        y = juce::jlimit (canvas.getY(), juce::jmax (canvas.getY(), canvas.getBottom() - pixel.getHeight()), y);
    }
    img->topLeft = { x, y };

    const auto bounds = img->getBounds();

    // release 前先拿 raw 指针：add 之后 OwnedArray 拥有 ptr；layer 持有 ref
    auto* rawImg = img.release();
    perlerImages.add (rawImg);

    // 同步创建子组件 layer（与 perlerImages 平行；索引一致）
    //   · addAndMakeVisible 会把 layer 加入 workspace 子组件，参与 z-order；
    //     默认最新添加的在最前（后画盖在前画之上 —— 和模块 z-order 模型一致）
    //   · bounds 即图片在 workspace 坐标系的矩形
    auto layer = std::make_unique<PerlerImageLayer> (*this, *rawImg);
    layer->setBounds (bounds);
    addAndMakeVisible (*layer);
    perlerLayers.add (layer.release());

    repaint (bounds);
    notifyLayoutChanged();
    return true;
}

int ModuleWorkspace::hitTestPerlerImageAt (juce::Point<int> p) const
{
    // 倒序遍历：后加入的图片在最前方（与 drawImageAt 顺序一致）
    for (int i = perlerImages.size(); --i >= 0;)
    {
        if (auto* img = perlerImages.getUnchecked (i))
            if (img->getBounds().contains (p))
                return i;
    }
    return -1;
}

void ModuleWorkspace::clearPerlerImages()
{
    if (perlerImages.isEmpty()) return;
    // 同步清理子组件（避免 layer->img 野指针）
    pureMeterStretch_.perlerTopLefts.clear();
    perlerLayers.clear();
    perlerImages.clear();
    draggingPerlerIdx  = -1;
    resizingPerlerIdx  = -1;
    focusedPerlerIdx   = -1;
    activeResizeHandle = ResizeHandle::none;
    repaint();
    notifyLayoutChanged();
}

int ModuleWorkspace::getNumPerlerImages() const noexcept
{
    return perlerImages.size();
}

std::vector<std::pair<juce::String, juce::Image>> ModuleWorkspace::exportPerlerSnapshots() const
{
    std::vector<std::pair<juce::String, juce::Image>> out;
    out.reserve ((size_t) perlerImages.size());

    // Emit in the exact same z-order (getChildren()) as saveLayoutTree() so
    // Workshop stickerProvider(origPath, idx) matches 1:1 even after re-stacking.
    for (auto* child : getChildren())
    {
        auto* layer = dynamic_cast<PerlerImageLayer*> (child);
        if (layer == nullptr) continue;
        const int idx = perlerLayers.indexOf (layer);
        if (idx < 0 || idx >= perlerImages.size()) continue;
        auto* p = perlerImages.getUnchecked (idx);
        if (p != nullptr && p->sourcePath.isNotEmpty() && p->pixelImage.isValid())
            out.emplace_back (p->sourcePath, p->pixelImage);
    }
    return out;
}

// ----------------------------------------------------------
// 把 perlerImages[idx] 的位置/尺寸同步到 perlerLayers[idx]->setBounds
//   · 任何修改 topLeft / pixelImage / 聚焦态的路径都必须调用一次；
//     否则 Component 在 z-order 中的位置和实际图片不匹配，会出现
//     "图片没动、bounds 没跟上"导致的鼠标 hit / 绘制区域错位问题。
//   · 聚焦图片：bounds = 装饰外包框（图片 + 左 cellSize 滑条 + 右
//     opacity 滑条 + 下 PerlerBeads 复选框 + 四周手柄 / × 按钮），
//     这样装饰区的点击也能被 layer 拦截，避免被下方模块抢走。
//   · 非聚焦图片：bounds = 图片本体矩形
// ----------------------------------------------------------
void ModuleWorkspace::syncPerlerLayerBounds (int idx)
{
    if (idx < 0 || idx >= perlerImages.size() || idx >= perlerLayers.size()) return;
    auto* img   = perlerImages.getUnchecked (idx);
    auto* layer = perlerLayers [idx];
    if (img == nullptr || layer == nullptr) return;

    const auto imgBounds = img->getBounds();
    const auto layerBounds = (idx == focusedPerlerIdx) ? getDecoratedBounds (imgBounds)
                                                       : imgBounds;
    layer->setBounds (layerBounds);
    layer->repaint();
}

// ----------------------------------------------------------
// FileDragAndDropTarget 接口实现
// ----------------------------------------------------------
bool ModuleWorkspace::isInterestedInFileDrag (const juce::StringArray& files)
{
    // 诊断：拖入被拒时留一行（排查"完全拖不进图片"）—— 2s 限流，避免拖拽过程中刷屏
    auto diagRejected = [] (const juce::String& why)
    {
        static double lastMs = 0.0;
        const double now = juce::Time::getMillisecondCounterHiRes();
        if (now - lastMs < 2000.0)
            return;
        lastMs = now;
        Y2K_DIAG ("DROP", "rejected: " + why);
    };

    // Minimal mode (Y2Kmeter_milkdrop): ignore all workspace drag-and-drop (.settings / stickers / audio)
    if (minimalMode_)
        return false;

    // #09: Drag-and-drop local preset archives (.settings / .y2kpalette / .y2kpreset manifest) directly onto workspace!
    if (onLoadPresetRequested)
    {
        for (const auto& f : files)
        {
            const juce::File file (f);
            const auto ext  = file.getFileExtension().toLowerCase();
            const auto name = file.getFileName();
            if (ext == ".settings" || ext == ".y2kpalette"
                || name.equalsIgnoreCase ("manifest.json")
                || name.equalsIgnoreCase ("payload.xml")
                || (file.isDirectory() && file.getChildFile ("manifest.json").existsAsFile()))
            {
                return true;
            }
        }
    }

    // TrackCard visible on workspace: accept all 16 supported audio formats & 6 supported image formats
    bool hasVisibleTrackCard = false;
    for (auto* m : modules)
    {
        if (auto* tc = dynamic_cast<TrackCardModule*> (m))
        {
            if (tc->isVisible())
            {
                hasVisibleTrackCard = true;
                break;
            }
        }
    }
    if (hasVisibleTrackCard)
    {
        for (const auto& f : files)
        {
            if (y2k::audio_formats::isSupportedAudioPath (f)
                || y2k::audio_formats::isSupportedImagePath (f))
                return true;
        }
    }

    // 主窗口/工作区拖入音频或歌单文件：兼容全 16 种音频后缀及宿主歌单后缀，不受布局锁定限制
    if (onAudioFilesDropped)
    {
        for (const auto& f : files)
        {
            const juce::File file (f);
            if (y2k::audio_formats::isSupportedAudioPath (f)
                || (canHandleDroppedAudioFile && canHandleDroppedAudioFile (file)))
                return true;
        }
    }

    // 锁定态 / 纯仪表隐藏态：拒绝拖入画布贴画（避免新增拼豆贴画改变布局）
    if (isLayoutLocked())
    {
        diagRejected ("layoutLocked=1");
        return false;
    }

    for (const auto& f : files)
    {
        if (y2k::audio_formats::isSupportedImagePath (f))
            return true;
    }

    diagRejected ("unsupported ext: " + files.joinIntoString (", "));
    return false;
}

void ModuleWorkspace::fileDragEnter (const juce::StringArray&, int, int)
{
    canvasFileDrag_ = true;
    canvasAddButton_->setVisible (false);
}
void ModuleWorkspace::fileDragMove  (const juce::StringArray&, int, int) {}
void ModuleWorkspace::fileDragExit  (const juce::StringArray&) { canvasFileDrag_ = false; }

void ModuleWorkspace::filesDropped (const juce::StringArray& files, int x, int y)
{
    canvasFileDrag_ = false;
    if (minimalMode_)
        return;
    const juce::Point<int> dropPos { x, y };
    juce::File droppedPresetArchive;
    juce::StringArray audioFiles;
    bool anyImage = false;

    auto findTopmostTrackCardAt = [&] (juce::Point<int> pt) -> TrackCardModule*
    {
        for (int ci = getNumChildComponents() - 1; ci >= 0; --ci)
        {
            if (auto* tc = dynamic_cast<TrackCardModule*> (getChildComponent (ci)))
                if (tc->isVisible() && tc->getBounds().contains (pt))
                    return tc;
        }
        for (int mi = modules.size() - 1; mi >= 0; --mi)
        {
            if (auto* tc = dynamic_cast<TrackCardModule*> (modules[mi]))
                if (tc->isVisible() && tc->getBounds().contains (pt))
                    return tc;
        }
        return nullptr;
    };

    TrackCardModule* hitCard = findTopmostTrackCardAt (dropPos);

    for (const auto& f : files)
    {
        const juce::File file (f);
        if (onLoadPresetRequested && droppedPresetArchive == juce::File{})
        {
            const auto extP  = file.getFileExtension().toLowerCase();
            const auto nameP = file.getFileName();
            if (extP == ".settings" || extP == ".y2kpalette"
                || nameP.equalsIgnoreCase ("manifest.json")
                || nameP.equalsIgnoreCase ("payload.xml")
                || (file.isDirectory() && file.getChildFile ("manifest.json").existsAsFile()))
            {
                droppedPresetArchive = file;
                continue;
            }
        }

        const bool isImgFile   = y2k::audio_formats::isSupportedImageFile (file);
        const bool isAudioFile = y2k::audio_formats::isSupportedAudioFile (file);

        // Dropping an image or audio file onto a visible TrackCardModule forwards directly to TrackCardModule
        if (hitCard != nullptr && (isImgFile || isAudioFile))
        {
            const auto localPt = dropPos - hitCard->getPosition();
            hitCard->filesDropped (juce::StringArray { f }, localPt.x, localPt.y);
            repaint();
            continue;
        }

        if (onAudioFilesDropped
            && (isAudioFile || (canHandleDroppedAudioFile && canHandleDroppedAudioFile (file))))
        {
            audioFiles.add (f);
            continue;
        }

        if (isLayoutLocked() || ! isImgFile)
            continue;

        if (addPerlerImageFromFile (file, dropPos))
            anyImage = true;
    }
    if (anyImage)
    {
        repaint();
        commitUndoFromBaseline (y2k::tr ("Add sticker"), {}, true);
    }
    if (droppedPresetArchive != juce::File{} && onLoadPresetRequested)
    {
        lastPresetDirectory_ = droppedPresetArchive.isDirectory()
                                   ? droppedPresetArchive
                                   : droppedPresetArchive.getParentDirectory();
        PinkXP::RememberedFolder::set ("preset", droppedPresetArchive);
        juce::Component::SafePointer<ModuleWorkspace> safeSelf (this);
        juce::MessageManager::callAsync ([safeSelf, droppedPresetArchive]()
        {
            if (auto* ws = safeSelf.getComponent())
                if (auto cb = ws->onLoadPresetRequested)
                    cb (droppedPresetArchive);
        });
    }
    if (! audioFiles.isEmpty() && onAudioFilesDropped)
    {
        juce::Component::SafePointer<ModuleWorkspace> safeSelf (this);
        juce::MessageManager::callAsync ([safeSelf, audioFiles]()
        {
            if (auto* ws = safeSelf.getComponent())
                if (auto cb = ws->onAudioFilesDropped)
                    cb (audioFiles);
        });
    }
}

// ----------------------------------------------------------
// 鼠标拖动 / 抬起 —— 图片拖动态处理
// ----------------------------------------------------------
void ModuleWorkspace::mouseDrag (const juce::MouseEvent& e)
{
    // 0) cellSize 左侧滑块拖动态：仅更新 pendingCellSize，mouseUp 才真正 rebuild
    //    （rebuild 很重；拖动过程中只做"拇指位置"的 repaint 以给用户反馈）
    if (cellSizeDraggingIdx >= 0 && cellSizeDraggingIdx < perlerImages.size()
        && focusedPerlerIdx == cellSizeDraggingIdx)
    {
        auto* img = perlerImages.getUnchecked (cellSizeDraggingIdx);
        if (img == nullptr) return;

        const auto fb = img->getBounds();
        const int newCellSize = cellSizeFromSliderY (fb, e.getPosition().y);

        // 只在上次 pending 值真的变了才重绘
        if (newCellSize != pendingCellSize)
        {
            pendingCellSize = newCellSize;
            // 只重绘聚焦图片左侧的滑块装饰范围
            //   · X：滑块左侧数字标签 (labelW=36)、右侧 1px cushion
            //   · Y：上下各加 8px，避免死来死去的接缝脑残影
            const auto sliderArea = getCellSizeSliderBounds (fb)
                                        .expanded (cellSizeSliderW + 42, 8);
            repaint (sliderArea);
        }
        return;
    }

    // 0') 右侧 opacity 滑块拖动态：实时写 opacity + 重绘滑条和图片本体
    if (opacityDraggingIdx >= 0 && opacityDraggingIdx < perlerImages.size()
        && focusedPerlerIdx == opacityDraggingIdx)
    {
        auto* img = perlerImages.getUnchecked (opacityDraggingIdx);
        if (img == nullptr) return;

        const auto fb = img->getBounds();
        const float newAlpha = opacityFromSliderY (fb, e.getPosition().y);
        if (std::abs (newAlpha - img->opacity) > 1.0e-3f)
        {
            img->opacity = newAlpha;
            const auto sliderArea = getOpacitySliderBounds (fb).expanded (cellSizeSliderW + 4, 8);
            repaint (sliderArea);
            if (auto* layer = perlerLayers[opacityDraggingIdx]) layer->repaint();
        }
        return;
    }

    // 1) 缩放拖动态：更新预览框（不重量化）
    if (resizingPerlerIdx >= 0 && resizingPerlerIdx < perlerImages.size()
        && activeResizeHandle != ResizeHandle::none)
    {
        auto* img = perlerImages.getUnchecked (resizingPerlerIdx);
        if (img == nullptr) return;

        const int cellSize = juce::jmax (1, img->cellSize);
        const auto canvas  = getCanvasArea();
        const auto mouse   = e.getPosition();
        const auto h       = activeResizeHandle;

        const bool isCorner = (h == ResizeHandle::topLeft
                               || h == ResizeHandle::topRight
                               || h == ResizeHandle::bottomLeft
                               || h == ResizeHandle::bottomRight);

        const bool dragW = (h == ResizeHandle::left || h == ResizeHandle::right || isCorner);
        const bool dragH = (h == ResizeHandle::top  || h == ResizeHandle::bottom || isCorner);

        int newX = resizeStartRect.getX();
        int newY = resizeStartRect.getY();
        int newW = resizeStartRect.getWidth();
        int newH = resizeStartRect.getHeight();

        if (isCorner)
        {
            // ====== 功能1：角落 handle → 按起始矩形的宽高比等比缩放 ======

            const bool left = (h == ResizeHandle::topLeft   || h == ResizeHandle::bottomLeft);
            const bool top  = (h == ResizeHandle::topLeft   || h == ResizeHandle::topRight);

            // 以鼠标坐标 vs 锚点（起始时记下的对角点）推出原始矩形
            const auto anchor = resizeAnchorPos;

            // 先按鼠标计算裸宽高（无比例约束）
            int rawW = std::abs (mouse.x - anchor.x);
            int rawH = std::abs (mouse.y - anchor.y);

            // 再按起始比例把 rawW/rawH 约束为等比（取较大的那个维度主导）
            const double startAspect = (resizeStartRect.getHeight() > 0)
                                          ? (double) resizeStartRect.getWidth() / (double) resizeStartRect.getHeight()
                                          : 1.0;

            if (startAspect > 0.0)
            {
                // 若按 rawW 推出的 H 比 rawH 大，则以 W 为主导；反之以 H 为主导
                const double hFromW = (double) rawW / startAspect;
                if (hFromW >= (double) rawH)
                {
                    rawH = (int) std::round (hFromW);
                }
                else
                {
                    rawW = (int) std::round ((double) rawH * startAspect);
                }
            }

            // 量化到 cellSize 的整数倍，且 ≥ cellSize
            int cellsAcross = juce::jmax (1, (rawW + cellSize / 2) / cellSize);
            int cellsDown   = juce::jmax (1, (rawH + cellSize / 2) / cellSize);

            // 再次锁比：以 cellsW/cellsH 的起始比例把某一个维度重算
            const double cellsAspect = (resizeStartCellsH > 0)
                                          ? (double) resizeStartCellsW / (double) resizeStartCellsH
                                          : 1.0;
            if (cellsAspect > 0.0)
            {
                const double hFromW = (double) cellsAcross / cellsAspect;
                if (hFromW >= (double) cellsDown)
                    cellsDown = juce::jmax (1, (int) std::round (hFromW));
                else
                    cellsAcross = juce::jmax (1, (int) std::round ((double) cellsDown * cellsAspect));
            }

            newW = cellsAcross * cellSize;
            newH = cellsDown   * cellSize;
            newX = left ? (anchor.x - newW) : anchor.x;
            newY = top  ? (anchor.y - newH) : anchor.y;

            // 夹到 canvas 内：若超出则按能容纳的最大比例缩回
            //   先算出允许的最大 cells（按比例同步收缩）
            int maxCellsW = juce::jmax (1, (canvas.getWidth())  / cellSize);
            int maxCellsH = juce::jmax (1, (canvas.getHeight()) / cellSize);
            if (cellsAcross > maxCellsW || cellsDown > maxCellsH)
            {
                const double sx = (double) maxCellsW / cellsAcross;
                const double sy = (double) maxCellsH / cellsDown;
                const double s  = juce::jmin (sx, sy);
                cellsAcross = juce::jmax (1, (int) std::floor (cellsAcross * s));
                cellsDown   = juce::jmax (1, (int) std::floor (cellsDown   * s));
                newW = cellsAcross * cellSize;
                newH = cellsDown   * cellSize;
                newX = left ? (anchor.x - newW) : anchor.x;
                newY = top  ? (anchor.y - newH) : anchor.y;
            }
            // 若偏移后超出 canvas，再整体平移回来（保持尺寸不变）
            if (newX < canvas.getX())      newX = canvas.getX();
            if (newY < canvas.getY())      newY = canvas.getY();
            if (newX + newW > canvas.getRight())
                newX = juce::jmax (canvas.getX(), canvas.getRight() - newW);
            if (newY + newH > canvas.getBottom())
                newY = juce::jmax (canvas.getY(), canvas.getBottom() - newH);
        }
        else
        {
            // ====== 四边 handle → 非等比，保持原有行为 ======
            if (dragW)
            {
                const bool left = (h == ResizeHandle::left);
                if (left)
                {
                    const int proposedX = juce::jlimit (canvas.getX(), resizeStartRect.getRight() - cellSize, mouse.x);
                    const int cellsAcross = juce::jmax (1, (resizeStartRect.getRight() - proposedX + cellSize / 2) / cellSize);
                    newW = cellsAcross * cellSize;
                    newX = resizeStartRect.getRight() - newW;
                }
                else
                {
                    const int proposedR = juce::jlimit (resizeStartRect.getX() + cellSize, canvas.getRight(), mouse.x);
                    const int cellsAcross = juce::jmax (1, (proposedR - resizeStartRect.getX() + cellSize / 2) / cellSize);
                    newW = cellsAcross * cellSize;
                    newX = resizeStartRect.getX();
                }
            }

            if (dragH)
            {
                const bool top = (h == ResizeHandle::top);
                if (top)
                {
                    const int proposedY = juce::jlimit (canvas.getY(), resizeStartRect.getBottom() - cellSize, mouse.y);
                    const int cellsDown  = juce::jmax (1, (resizeStartRect.getBottom() - proposedY + cellSize / 2) / cellSize);
                    newH = cellsDown * cellSize;
                    newY = resizeStartRect.getBottom() - newH;
                }
                else
                {
                    const int proposedB = juce::jlimit (resizeStartRect.getY() + cellSize, canvas.getBottom(), mouse.y);
                    const int cellsDown  = juce::jmax (1, (proposedB - resizeStartRect.getY() + cellSize / 2) / cellSize);
                    newH = cellsDown * cellSize;
                    newY = resizeStartRect.getY();
                }
            }
        }

        newW = juce::jmax (cellSize, newW);
        newH = juce::jmax (cellSize, newH);

        const auto oldPreview = resizePreviewRect;
        resizePreviewRect   = juce::Rectangle<int> (newX, newY, newW, newH);
        resizePreviewCellsW = newW / cellSize;
        resizePreviewCellsH = newH / cellSize;

        // Bug2 修复：脏区需覆盖"预览框 + 8 手柄 + 下方文字提示"完整区域，
        //   且累积合并所有历史预览区，避免底图残留导致文字乱码叠影。
        // Bug1 修复：还需把左侧 cellSize 滑块（含 42px 数字标签）的区域算进脏区，
        //   否则 resize 过程中滑块会随图片位置移动而残留旧影。
        const int textPadBelow  = 20;   // 下方文字区域预留高度（14 文字 + 4 边距 + 2 冗余）
        const int textPadRight  = 220;  // 文字最多可能 200px 宽 + 余量
        const int handlePad     = handleSize + 2;
        const int leftPadSlider = cellSizeSliderW + cellSizeSliderGap + 42 + 4; // 滑块 + 标签

        auto dirtyFrom = [handlePad, textPadBelow, textPadRight, leftPadSlider]
                         (const juce::Rectangle<int>& r)
        {
            if (r.isEmpty()) return juce::Rectangle<int>();
            auto d = r.expanded (handlePad);
            // 向左扩展包含 cellSize 滑块区域
            d.setX (d.getX() - leftPadSlider);
            d.setWidth (d.getWidth() + leftPadSlider);
            // 下方文字提示（W × H）
            d = d.getUnion (juce::Rectangle<int> (r.getX(), r.getBottom() + 2,
                                                  textPadRight, textPadBelow));
            return d;
        };

        const auto oldDirty = dirtyFrom (oldPreview);
        const auto newDirty = dirtyFrom (resizePreviewRect);

        // 合并到全局累积脏区（本轮拖动开始时清空）
        resizeDirtyUnion = resizeDirtyUnion.getUnion (oldDirty).getUnion (newDirty);

        // 本帧重绘：旧预览区 + 新预览区（无需每次都 repaint 整个累积区）
        if (! oldDirty.isEmpty()) repaint (oldDirty);
        if (! newDirty.isEmpty()) repaint (newDirty);
        return;
    }

    // 2) 平移拖动态
    if (draggingPerlerIdx < 0 || draggingPerlerIdx >= perlerImages.size())
        return;

    auto* img = perlerImages.getUnchecked (draggingPerlerIdx);
    if (img == nullptr) return;

    const auto canvas = getCanvasArea();
    int nx = e.getPosition().x - perlerDragOffset.x;
    int ny = e.getPosition().y - perlerDragOffset.y;

    // 吸附到 8px 网格（与模块拖动行为保持一致）
    //   · 以 canvas 原点为基准，四舍五入到 gridSize 的整数倍
    //   · 这样贴画边缘能与模块边缘、以及 Grid 叠加层的网格线对齐
    auto snapAxis = [this] (int v, int origin)
    {
        const int off = v - origin;
        const int snapped = ((off + gridSize / 2) / gridSize) * gridSize;
        return origin + snapped;
    };
    nx = snapAxis (nx, canvas.getX());
    ny = snapAxis (ny, canvas.getY());

    nx = juce::jlimit (canvas.getX(), juce::jmax (canvas.getX(), canvas.getRight()  - img->pixelImage.getWidth()),  nx);
    ny = juce::jlimit (canvas.getY(), juce::jmax (canvas.getY(), canvas.getBottom() - img->pixelImage.getHeight()), ny);

    if (nx == img->topLeft.x && ny == img->topLeft.y)
        return;

    // 脏区必须涵盖聚焦图片的"所有装饰"（左 cellSize 滑条 / 右 opacity 滑条 /
    //   上手柄 + × / 下 PerlerBeads 复选框 / 两侧的数字标签），否则任何一个
    //   装饰留在旧位置都会有拖影。
    //   · 统一使用成员函数 getDecoratedBounds —— 它已精确覆盖所有装饰（包括
    //     opacity 滑条右侧的百分比标签），与 layer bounds、syncPerlerLayerBounds
    //     完全对齐，单一真相源。
    const auto oldBounds = getDecoratedBounds (img->getBounds());
    img->topLeft = { nx, ny };
    syncPerlerLayerBounds (draggingPerlerIdx);
    const auto newBounds = getDecoratedBounds (img->getBounds());
    repaint (oldBounds.getUnion (newBounds));
}

void ModuleWorkspace::mouseUp (const juce::MouseEvent&)
{
    // 0) cellSize 滑块拖动结束：此时才真正 rebuild（Bug4）
    if (cellSizeDraggingIdx >= 0)
    {
        const int idx = cellSizeDraggingIdx;
        const int cs  = pendingCellSize;
        cellSizeDraggingIdx = -1;
        pendingCellSize     = -1;
        setMouseCursor (juce::MouseCursor::NormalCursor);

        if (cs > 0 && idx >= 0 && idx < perlerImages.size())
        {
            auto* img = perlerImages.getUnchecked (idx);
            if (img != nullptr && cs != img->cellSize)
            {
                rebuildPerlerImageCellSize (idx, cs);
                repaint(); // 整区刷新，避免旧贴画残影
            }
            else
            {
                // 未发生值变化：仅清除滑块区域（拇指位置重置）
                if (img != nullptr)
                {
                    const auto sliderArea = getCellSizeSliderBounds (img->getBounds())
                                                .expanded (cellSizeSliderW + 42, 8);
                    repaint (sliderArea);
                }
            }
        }
        notifyLayoutChanged();
        commitUndoFromBaseline (y2k::tr ("Edit sticker"), {}, true);
        return;
    }

    // 0') opacity 滑块拖动结束：仅清状态并持久化新值（无 rebuild）
    if (opacityDraggingIdx >= 0)
    {
        opacityDraggingIdx = -1;
        setMouseCursor (juce::MouseCursor::NormalCursor);
        notifyLayoutChanged();   // 透明度作为 perlerImage 状态的一部分需要保存
        commitUndoFromBaseline (y2k::tr ("Edit sticker"), {}, true);
        return;
    }

    // 1) 缩放拖动结束：重新量化图片
    if (resizingPerlerIdx >= 0 && resizingPerlerIdx < perlerImages.size())
    {
        const int idx  = resizingPerlerIdx;
        int newW = resizePreviewCellsW;
        int newH = resizePreviewCellsH;
        auto newRect = resizePreviewRect;

        auto* img = perlerImages.getUnchecked (idx);
        if (img != nullptr && newW > 0 && newH > 0)
        {
            // 功能1：图片缩放后把"屏幕像素尺寸"吸附到 8px 网格
            //   · 算出目标屏幕像素宽高 = cellsN * cellSize，snap 到 gridSize 的整数倍
            //   · 反推新的 cellsN = round(targetPx / cellSize)，至少 1 格
            //   · 这样不同 cellSize 都能尽量让图片整体边缘对齐 8px 网格；
            //     cellSize 与 gridSize 不整除时也尽量接近
            const int cs = juce::jmax (1, img->cellSize);
            auto snapCells = [cs] (int cells)
            {
                const int rawPx     = juce::jmax (cs, cells * cs);
                const int snappedPx = juce::jmax (gridSize, ((rawPx + gridSize / 2) / gridSize) * gridSize);
                return juce::jmax (1, (int) std::round ((double) snappedPx / (double) cs));
            };
            newW = snapCells (newW);
            newH = snapCells (newH);
            // 同步更新预览矩形的尺寸（仅用于脏区 / 下方提示），位置保留
            newRect.setWidth  (newW * cs);
            newRect.setHeight (newH * cs);

            const auto oldBounds = img->getBounds().expanded (handleSize + 2);
            const auto oldCheck  = getPerlerBeadsCheckboxBounds (img->getBounds()).expanded (2);
            img->topLeft = newRect.getPosition();
            rebuildPerlerImage (idx, newW, newH);
            syncPerlerLayerBounds (idx);   // rebuild 后 pixelImage / topLeft 均可能变动
            const auto newBounds = img->getBounds().expanded (handleSize + 2);
            const auto newCheck  = getPerlerBeadsCheckboxBounds (img->getBounds()).expanded (2);
            // Bug2：把整个缩放过程中累积的脏区都刷一遍，彻底清除底图文字残影
            //      （同时把新/旧的 PerlerBeads 复选框行合并进去，防止复选框位置变化留下残影）
            auto refresh = oldBounds.getUnion (newBounds).getUnion (resizeDirtyUnion);
            if (! oldCheck.isEmpty()) refresh = refresh.getUnion (oldCheck);
            if (! newCheck.isEmpty()) refresh = refresh.getUnion (newCheck);
            if (! refresh.isEmpty()) repaint (refresh);
            notifyLayoutChanged();
            commitUndoFromBaseline (y2k::tr ("Edit sticker"), {}, true);
        }

        resizingPerlerIdx   = -1;
        activeResizeHandle  = ResizeHandle::none;
        resizePreviewRect   = {};
        resizePreviewCellsW = resizePreviewCellsH = 0;
        resizeDirtyUnion    = {};
        setMouseCursor (juce::MouseCursor::NormalCursor);
        return;
    }

    // 2) 平移拖动结束
    if (draggingPerlerIdx >= 0)
    {
        draggingPerlerIdx = -1;
        setMouseCursor (juce::MouseCursor::NormalCursor);
        notifyLayoutChanged();
        commitUndoFromBaseline (y2k::tr ("Edit sticker"), {}, true);
    }
}

// ----------------------------------------------------------
// 鼠标移动 / 离开 —— 聚焦图片的 × 按钮 hover 效果 + 光标切换
// ----------------------------------------------------------
void ModuleWorkspace::mouseMove (const juce::MouseEvent& e)
{
    if (canvasAddButton_) canvasAddButton_->refresh();
    // v1.8.6：每次鼠标移动都通知外部——比 mouseEnter 更可靠（resize 后
    //   mouseEnter 可能因 JUCE 内部 isMouseOverOrDragging 状态被跳过）。
    //   必须放在所有 early return 之前，确保无拼豆聚焦时也能触发 hover show。
    if (onMouseMoved) onMouseMoved();

    if (isLayoutLocked() || focusedPerlerIdx < 0 || focusedPerlerIdx >= perlerImages.size())
    {
        if (deleteBtnHovered)
        {
            deleteBtnHovered = false;
            repaint();
        }
        setMouseCursor (juce::MouseCursor::NormalCursor);
        return;
    }

    auto* fimg = perlerImages.getUnchecked (focusedPerlerIdx);
    if (fimg == nullptr) return;

    const auto fb  = fimg->getBounds();
    const auto xr  = getDeleteBtnRect (fb);

    // 按住 Alt 悬停在贴画上时直接显示拖动抓手（与 Alt+拖动跳过手柄/×/滑块的行为一致）
    if (e.mods.isAltDown() && ! isLayoutLocked())
    {
        if (deleteBtnHovered)
        {
            deleteBtnHovered = false;
            repaint (xr.expanded (2));
        }
        setMouseCursor (fb.contains (e.getPosition())
                            ? juce::MouseCursor::DraggingHandCursor
                            : juce::MouseCursor::NormalCursor);
        return;
    }

    const bool hoverX = xr.contains (e.getPosition());
    if (hoverX != deleteBtnHovered)
    {
        deleteBtnHovered = hoverX;
        repaint (xr.expanded (2));
    }

    // 光标：在滑块/手柄/x/图片体上切换
    if (hoverX)
    {
        setMouseCursor (juce::MouseCursor::NormalCursor);
        return;
    }
    if (getCellSizeSliderBounds (fb).contains (e.getPosition()))
    {
        setMouseCursor (juce::MouseCursor::UpDownResizeCursor);
        return;
    }
    if (getOpacitySliderBounds (fb).contains (e.getPosition()))
    {
        setMouseCursor (juce::MouseCursor::UpDownResizeCursor);
        return;
    }
    const auto h = hitTestHandle (fb, e.getPosition());
    switch (h)
    {
        case ResizeHandle::topLeft:
        case ResizeHandle::bottomRight:
            setMouseCursor (juce::MouseCursor::TopLeftCornerResizeCursor);
            return;
        case ResizeHandle::topRight:
        case ResizeHandle::bottomLeft:
            setMouseCursor (juce::MouseCursor::TopRightCornerResizeCursor);
            return;
        case ResizeHandle::top:
        case ResizeHandle::bottom:
            setMouseCursor (juce::MouseCursor::UpDownResizeCursor);
            return;
        case ResizeHandle::left:
        case ResizeHandle::right:
            setMouseCursor (juce::MouseCursor::LeftRightResizeCursor);
            return;
        default: break;
    }
    if (fb.contains (e.getPosition()))
        setMouseCursor (juce::MouseCursor::DraggingHandCursor);
    else
        setMouseCursor (juce::MouseCursor::NormalCursor);
}

void ModuleWorkspace::mouseEnter (const juce::MouseEvent&)
{
    if (onMouseEntered) onMouseEntered();
}

void ModuleWorkspace::mouseExit (const juce::MouseEvent& e)
{
    if (deleteBtnHovered)
    {
        deleteBtnHovered = false;
        if (! PinkXP::isChromaKeySkin() && ! pureMeterMode_ && focusedPerlerIdx >= 0 && focusedPerlerIdx < perlerImages.size())
            if (auto* fimg = perlerImages.getUnchecked (focusedPerlerIdx))
                repaint (getDeleteBtnRect (fimg->getBounds()).expanded (2));
    }
    setMouseCursor (juce::MouseCursor::NormalCursor);

    // v1.8.6：鼠标离开 workspace → 通知外部检查是否真正离开窗口
    //   传递事件发生时的屏幕坐标（比 Desktop::getMainMouseSource() 更可靠）
    if (onMouseExited) onMouseExited (e.getScreenPosition().toInt());
}

// ----------------------------------------------------------
// 聚焦框几何帮助函数
// ----------------------------------------------------------
juce::Rectangle<int> ModuleWorkspace::getHandleRect (juce::Rectangle<int> b, ResizeHandle h) const
{
    const int s = handleSize;
    const int hs = s / 2;
    // 手柄放在选中框的"边上"，中心点落在边 / 角上
    const int xL = b.getX()      - hs;
    const int xR = b.getRight()  - hs;
    const int xC = b.getCentreX() - hs;
    const int yT = b.getY()       - hs;
    const int yB = b.getBottom()  - hs;
    const int yC = b.getCentreY() - hs;

    switch (h)
    {
        case ResizeHandle::topLeft:     return { xL, yT, s, s };
        case ResizeHandle::top:         return { xC, yT, s, s };
        case ResizeHandle::topRight:    return { xR, yT, s, s };
        case ResizeHandle::left:        return { xL, yC, s, s };
        case ResizeHandle::right:       return { xR, yC, s, s };
        case ResizeHandle::bottomLeft:  return { xL, yB, s, s };
        case ResizeHandle::bottom:      return { xC, yB, s, s };
        case ResizeHandle::bottomRight: return { xR, yB, s, s };
        default:                        return {};
    }
}

juce::Rectangle<int> ModuleWorkspace::getDeleteBtnRect (juce::Rectangle<int> b) const
{
    // 与 ModulePanel 标题栏右上角的 × 按钮风格一致：
    //   ·  18×18 凸起按钮
    //   ·  右上角外侧"半露"，让用户更容易从框外目视到并点击
    const int s = deleteBtnSize;
    return { b.getRight() - s / 2 - 2, b.getY() - s / 2 + 2, s, s };
}

// ----------------------------------------------------------
// cellSize 左侧滑块几何（仅在图片聚焦态可见/可交互）
// ----------------------------------------------------------
juce::Rectangle<int> ModuleWorkspace::getCellSizeSliderBounds (juce::Rectangle<int> imgBounds) const
{
    // 滑槽高度随图片高度自适应（但有合理的上下限，避免过小/过长）
    const int targetH = juce::jlimit (80, 260, imgBounds.getHeight());
    const int sliderH = targetH;
    const int y = imgBounds.getCentreY() - sliderH / 2;
    const int x = imgBounds.getX() - cellSizeSliderGap - cellSizeSliderW;

    juce::Rectangle<int> r { x, y, cellSizeSliderW, sliderH };

    // 不允许超出 canvas 左边界（极端情况下图片贴在 canvas 左侧）
    const auto canvas = getCanvasArea();
    if (r.getX() < canvas.getX())
    {
        // canvas 左侧空间不够 → 把滑块贴到图片左侧外沿最近的可用位置
        r.setX (canvas.getX());
    }
    return r;
}

juce::Rectangle<int> ModuleWorkspace::getCellSizeThumbBounds (juce::Rectangle<int> imgBounds, int cellSize) const
{
    const auto track = getCellSizeSliderBounds (imgBounds);
    if (track.isEmpty()) return {};

    const int cs = juce::jlimit (minCellSize, maxCellSize, cellSize);
    // cellSize 越大 → 拇指越靠上（语义：滑块向上代表更大的像素块）
    //   反之若觉得反直觉，未来可翻转；这里按"上 = 大"默认
    const double t = (double) (cs - minCellSize) / (double) juce::jmax (1, (maxCellSize - minCellSize));
    const int thumbH = cellSizeSliderThumb;
    // 内边距 2px
    const int yTop    = track.getY()      + 2;
    const int yBottom = track.getBottom() - 2 - thumbH;
    const int ty      = (int) std::round (yBottom - t * (yBottom - yTop));

    return { track.getX() - 2, ty, track.getWidth() + 4, thumbH };
}

int ModuleWorkspace::cellSizeFromSliderY (juce::Rectangle<int> imgBounds, int y) const
{
    const auto track = getCellSizeSliderBounds (imgBounds);
    if (track.isEmpty()) return defaultCellSize;

    const int thumbH = cellSizeSliderThumb;
    const int yTop    = track.getY()      + 2;
    const int yBottom = track.getBottom() - 2 - thumbH;
    const int range   = juce::jmax (1, yBottom - yTop);

    // yBottom 对应 minCellSize，yTop 对应 maxCellSize
    const double t = (double) (yBottom - juce::jlimit (yTop, yBottom, y)) / (double) range;
    const int cs = (int) std::round (t * (maxCellSize - minCellSize)) + minCellSize;
    return juce::jlimit (minCellSize, maxCellSize, cs);
}

// ----------------------------------------------------------
// 聚焦态"右侧"opacity 滑块几何（样式与左侧 cellSize 滑块对称）
//   · x = 图片右边外沿 + cellSizeSliderGap
//   · 上 = 不透明(1.0)，下 = 完全透明(0.0)
// ----------------------------------------------------------
juce::Rectangle<int> ModuleWorkspace::getOpacitySliderBounds (juce::Rectangle<int> imgBounds) const
{
    const int targetH = juce::jlimit (80, 260, imgBounds.getHeight());
    const int sliderH = targetH;
    const int y = imgBounds.getCentreY() - sliderH / 2;
    const int x = imgBounds.getRight() + cellSizeSliderGap;

    juce::Rectangle<int> r { x, y, cellSizeSliderW, sliderH };

    // 不越过 canvas 右边界（极端情况下图片贴在 canvas 右侧）
    const auto canvas = getCanvasArea();
    if (r.getRight() > canvas.getRight())
        r.setX (juce::jmax (canvas.getX(), canvas.getRight() - cellSizeSliderW));
    return r;
}

juce::Rectangle<int> ModuleWorkspace::getOpacityThumbBounds (juce::Rectangle<int> imgBounds, float opacity) const
{
    const auto track = getOpacitySliderBounds (imgBounds);
    if (track.isEmpty()) return {};

    const float a = juce::jlimit (0.0f, 1.0f, opacity);
    const int thumbH = cellSizeSliderThumb;
    const int yTop    = track.getY()      + 2;
    const int yBottom = track.getBottom() - 2 - thumbH;
    // opacity = 1 → 最顶（yTop）；opacity = 0 → 最底（yBottom）
    const int ty = (int) std::round (yBottom - a * (double) (yBottom - yTop));

    return { track.getX() - 2, ty, track.getWidth() + 4, thumbH };
}

float ModuleWorkspace::opacityFromSliderY (juce::Rectangle<int> imgBounds, int y) const
{
    const auto track = getOpacitySliderBounds (imgBounds);
    if (track.isEmpty()) return 1.0f;

    const int thumbH = cellSizeSliderThumb;
    const int yTop    = track.getY()      + 2;
    const int yBottom = track.getBottom() - 2 - thumbH;
    const int range   = juce::jmax (1, yBottom - yTop);
    // yBottom 对应 0.0，yTop 对应 1.0
    const float t = (float) (yBottom - juce::jlimit (yTop, yBottom, y)) / (float) range;
    return juce::jlimit (0.0f, 1.0f, t);
}

// ----------------------------------------------------------
// 装饰外包框：图片矩形 + 左 cellSize 滑条 + 右 opacity 滑条 + 上手柄/×
//   + 下 PerlerBeads 复选框。用于：
//     · 聚焦态下 layer 子组件的 bounds（让装饰区点击能被 layer 拦截）
//     · repaint 脏区计算
// ----------------------------------------------------------
juce::Rectangle<int> ModuleWorkspace::getDecoratedBounds (juce::Rectangle<int> imgBounds) const
{
    // 左侧：cellSize 滑条 + 间距 + 数字标签（~42px "Npx"）+ 一点 cushion
    const int leftPad  = cellSizeSliderW + cellSizeSliderGap + 42 /* label */ + 4;
    // 右侧：opacity 滑条 + 间距 + 百分比标签（labelW=36，在滑条右侧画）+ cushion
    //   · 百分比标签必须包含在脏区内，否则拖动图片时数字会有"拖影"（残留绘制）
    //   · 同时还要保证包含缩放手柄 / × 按钮（虽然它们通常在图片内侧，rightPad
    //     不影响它们，但保留 max 以便未来布局变化时兜底）
    const int rightPad = juce::jmax (handleSize, deleteBtnSize)
                         + cellSizeSliderW + cellSizeSliderGap
                         + 36 /* opacity % label */ + 2 + 4;
    // 上：缩放手柄 + × 按钮
    const int topPad   = juce::jmax (handleSize, deleteBtnSize) + 4;
    // 下：缩放手柄 + PerlerBeads 复选框行
    const int botPad   = juce::jmax (handleSize + 4,
                                     perlerBeadsRowGap + perlerBeadsRowH + 4);
    return { imgBounds.getX() - leftPad,
             imgBounds.getY() - topPad,
             imgBounds.getWidth()  + leftPad + rightPad,
             imgBounds.getHeight() + topPad  + botPad };
}

// ----------------------------------------------------------
// PerlerBeads 复选框几何（仅在图片聚焦态可见 / 可交互）
// ----------------------------------------------------------
juce::Rectangle<int> ModuleWorkspace::getPerlerBeadsCheckboxBounds (juce::Rectangle<int> imgBounds) const
{
    // 整行命中区：位于图片正下方，行高 perlerBeadsRowH，
    //   宽度 = 方框 + 4px 间距 + "PerlerBeads" 文字宽度（11pt bold 约需 105px，
    //   原 90px 偏小会裁掉末尾 "ds"），整体左对齐图片左边
    const int rowW = perlerBeadsBoxSize + 4 + 105;
    const int rowH = perlerBeadsRowH;
    const int x    = imgBounds.getX();
    const int y    = imgBounds.getBottom() + perlerBeadsRowGap;
    juce::Rectangle<int> r { x, y, rowW, rowH };

    // 不越过 canvas 下边界：若空间不足，回到图片底边内侧（让用户仍能看到复选框）
    const auto canvas = getCanvasArea();
    if (r.getBottom() > canvas.getBottom())
        r.setY (juce::jmax (canvas.getY(), imgBounds.getBottom() - rowH - 2));
    return r;
}

juce::Rectangle<int> ModuleWorkspace::getPerlerBeadsCheckboxBoxRect (juce::Rectangle<int> imgBounds) const
{
    const auto row = getPerlerBeadsCheckboxBounds (imgBounds);
    const int s    = perlerBeadsBoxSize;
    // 方框垂直居中于整行，水平贴在行首
    return { row.getX(), row.getCentreY() - s / 2, s, s };
}

// ----------------------------------------------------------
// 以 "圆环模式" 渲染一张拼豆贴画（见 PerlerImage::perlerBeadsMode）
//   · 读取 pixelImage 每个 cell 的中心像素颜色
//   · 外圆填充 cell，内圆镂空 → 使用非零环绕填充得到环形（内径 ≈ cell * 0.2）
// ----------------------------------------------------------
void ModuleWorkspace::drawPerlerImageAsBeads (juce::Graphics& g, const PerlerImage& img, float opacity) const
{
    if (img.pixelImage.isNull()) return;

    const float alpha = juce::jlimit (0.0f, 1.0f, opacity);
    if (alpha <= 0.0f) return;

    const int cs = juce::jmax (1, img.cellSize);
    const int cw = juce::jmax (0, img.cellsW);
    const int ch = juce::jmax (0, img.cellsH);
    if (cw <= 0 || ch <= 0) return;

    const int x0 = img.topLeft.x;
    const int y0 = img.topLeft.y;

    const float rawScale = (float) g.getInternalContext().getPhysicalPixelScaleFactor();
    constexpr int kMaxBeadsCacheSide = 2048;
    const int baseW = juce::jmax (1, cw * cs);
    const int baseH = juce::jmax (1, ch * cs);
    const float maxSafeScale = (float) kMaxBeadsCacheSide / (float) juce::jmax (baseW, baseH);
    const float clampedScale = juce::jlimit (0.1f, 4.0f, juce::jmin (rawScale, maxSafeScale));
    const float scale        = juce::jmax (0.1f, std::round (clampedScale * 100.0f) * 0.01f);

    const bool cacheHit = img.beadsCacheImage.isValid()
                       && img.beadsCacheCellsW   == cw
                       && img.beadsCacheCellsH   == ch
                       && img.beadsCacheCellSize == cs
                       && std::abs (img.beadsCacheScale - scale) < 1.0e-3f;

    if (! cacheHit)
    {
        const int physW = juce::jlimit (1, kMaxBeadsCacheSide, (int) std::ceil ((float) baseW * scale));
        const int physH = juce::jlimit (1, kMaxBeadsCacheSide, (int) std::ceil ((float) baseH * scale));

        // 从 pixelImage 提取每格中心像素（未预乘 ARGB）
        std::vector<std::uint32_t> cellColours ((size_t) cw * (size_t) ch, 0u);
        {
            const juce::Image::BitmapData pixels (img.pixelImage, juce::Image::BitmapData::readOnly);
            for (int cy = 0; cy < ch; ++cy)
            {
                const int sy = juce::jlimit (0, pixels.height - 1, cy * cs + cs / 2);
                auto* dstRow = cellColours.data() + (size_t) cy * (size_t) cw;
                for (int cx = 0; cx < cw; ++cx)
                {
                    const int sx = juce::jlimit (0, pixels.width - 1, cx * cs + cs / 2);
                    const auto col = pixels.getPixelColour (sx, sy);
                    dstRow[cx] = (std::uint32_t) col.getARGB();
                }
            }
        }

        juce::Image cacheImg (juce::Image::ARGB, physW, physH, false, juce::SoftwareImageType());
        {
            juce::Image::BitmapData dstBits (cacheImg, juce::Image::BitmapData::writeOnly);
            y2k::perler::rasterizeBeadGrid (cellColours.data(), cw, ch, cs, scale,
                                            dstBits.data, physW, physH, dstBits.lineStride, true);
        }

        img.beadsCacheImage    = std::move (cacheImg);
        img.beadsCacheCellsW   = cw;
        img.beadsCacheCellsH   = ch;
        img.beadsCacheCellSize = cs;
        img.beadsCacheScale    = scale;
    }

    juce::Graphics::ScopedSaveState ss (g);
    g.setOpacity (alpha);
    g.setImageResamplingQuality (juce::Graphics::lowResamplingQuality);
    if (std::abs (scale - 1.0f) < 1.0e-3f)
    {
        g.drawImageAt (img.beadsCacheImage, x0, y0, false);
    }
    else
    {
        const float sx = std::round ((float) x0 * scale) / scale;
        const float sy = std::round ((float) y0 * scale) / scale;
        g.drawImageTransformed (img.beadsCacheImage,
                                juce::AffineTransform::scale (1.0f / scale).translated (sx, sy),
                                false);
    }
}

ModuleWorkspace::ResizeHandle ModuleWorkspace::hitTestHandle (juce::Rectangle<int> b, juce::Point<int> p) const
{
    for (auto h : { ResizeHandle::topLeft, ResizeHandle::top, ResizeHandle::topRight,
                    ResizeHandle::left,    ResizeHandle::right,
                    ResizeHandle::bottomLeft, ResizeHandle::bottom, ResizeHandle::bottomRight })
    {
        if (getHandleRect (b, h).contains (p))
            return h;
    }
    return ResizeHandle::none;
}

// ----------------------------------------------------------
// 按指定格子数量化（与 buildPerlerImage 主体相同，只是 cells 固定不推导）
// ----------------------------------------------------------
juce::Image ModuleWorkspace::buildPerlerImageFixed (const juce::Image& source,
                                                    int cellSize,
                                                    int targetCellsW,
                                                    int targetCellsH)
{
    if (source.isNull() || cellSize <= 0 || targetCellsW <= 0 || targetCellsH <= 0)
        return {};

    const int srcW = source.getWidth();
    const int srcH = source.getHeight();
    if (srcW <= 0 || srcH <= 0) return {};

    const double stepX = (double) srcW / (double) targetCellsW;
    const double stepY = (double) srcH / (double) targetCellsH;

    // 与 buildPerlerImage 一致：透明底且固定用 SoftwareImageType，直接写 BitmapData 像素块
    juce::Image outImage (juce::Image::ARGB, targetCellsW * cellSize, targetCellsH * cellSize,
                          true, juce::SoftwareImageType());
    juce::Image::BitmapData srcBits (source,   juce::Image::BitmapData::readOnly);
    juce::Image::BitmapData dstBits (outImage, juce::Image::BitmapData::writeOnly);

    for (int cy = 0; cy < targetCellsH; ++cy)
    {
        const int y0 = juce::jlimit (0, srcH - 1, (int) std::floor (cy * stepY));
        const int y1 = juce::jlimit (y0 + 1, srcH, (int) std::floor ((cy + 1) * stepY));
        const int yh = y1 - y0;

        for (int cx = 0; cx < targetCellsW; ++cx)
        {
            const int x0 = juce::jlimit (0, srcW - 1, (int) std::floor (cx * stepX));
            const int x1 = juce::jlimit (x0 + 1, srcW, (int) std::floor ((cx + 1) * stepX));
            const int xw = x1 - x0;

            juce::uint64 sumR = 0, sumG = 0, sumB = 0;
            int count = 0;
            for (int yy = y0; yy < y0 + yh; ++yy)
            {
                for (int xx = x0; xx < x0 + xw; ++xx)
                {
                    const auto px = srcBits.getPixelColour (xx, yy);
                    if (px.getAlpha() < 16) continue;
                    sumR += px.getRed();
                    sumG += px.getGreen();
                    sumB += px.getBlue();
                    ++count;
                }
            }

            if (count <= 0) continue;

            const auto packed = y2k::perler::packPremulARGB (
                (std::uint8_t) (sumR / (juce::uint64) count),
                (std::uint8_t) (sumG / (juce::uint64) count),
                (std::uint8_t) (sumB / (juce::uint64) count),
                255u);

            const int dstX0 = cx * cellSize;
            const int dstY0 = cy * cellSize;
            for (int dy = 0; dy < cellSize; ++dy)
            {
                auto* row = reinterpret_cast<std::uint32_t*> (dstBits.getLinePointer (dstY0 + dy)) + dstX0;
                for (int dx = 0; dx < cellSize; ++dx)
                    row[dx] = packed;
            }
        }
    }
    return outImage;
}

// ----------------------------------------------------------
// 缩放结束后，用新格子数重新量化指定图片
// ----------------------------------------------------------
void ModuleWorkspace::rebuildPerlerImage (int idx, int newCellsW, int newCellsH)
{
    if (idx < 0 || idx >= perlerImages.size()) return;
    auto* img = perlerImages.getUnchecked (idx);
    if (img == nullptr) return;

    const int cellSize = juce::jmax (1, img->cellSize);
    newCellsW = juce::jmax (1, newCellsW);
    newCellsH = juce::jmax (1, newCellsH);
    const int maxAllowedCells = juce::jmin (2048, juce::jmax (1, 4096 / cellSize));
    if (newCellsW > maxAllowedCells || newCellsH > maxAllowedCells)
    {
        const double s = juce::jmin ((double) maxAllowedCells / (double) newCellsW,
                                     (double) maxAllowedCells / (double) newCellsH);
        newCellsW = juce::jmax (1, (int) std::floor ((double) newCellsW * s));
        newCellsH = juce::jmax (1, (int) std::floor ((double) newCellsH * s));
    }

    juce::Image newPixel;

    // 优先用源图重新量化（画质最佳）
    if (img->sourcePath.isNotEmpty())
    {
        const juce::File f (img->sourcePath);
        if (f.existsAsFile())
        {
            const auto src = y2k::winwic::decodeFileSafe (f, 8192);
            if (! src.isNull())
                newPixel = buildPerlerImageFixed (src, cellSize, newCellsW, newCellsH);
        }
    }

    // 源图不可用：基于当前 pixelImage 再量化（作为降级方案，画质会有累积损失）
    if (newPixel.isNull())
        newPixel = buildPerlerImageFixed (img->pixelImage, cellSize, newCellsW, newCellsH);

    if (newPixel.isNull()) return;

    img->pixelImage = newPixel;
    img->cellsW     = newCellsW;
    img->cellsH     = newCellsH;
    img->invalidateBeadsCache();

    // 不越出 canvas（缩放后可能溢出右/下边缘）
    const auto canvas = getCanvasArea();
    int nx = juce::jlimit (canvas.getX(), juce::jmax (canvas.getX(), canvas.getRight()  - newPixel.getWidth()),  img->topLeft.x);
    int ny = juce::jlimit (canvas.getY(), juce::jmax (canvas.getY(), canvas.getBottom() - newPixel.getHeight()), img->topLeft.y);
    img->topLeft = { nx, ny };
    syncPerlerLayerBounds (idx);   // pixelImage / topLeft 变动，同步 layer
}

// ----------------------------------------------------------
// ----------------------------------------------------------
// Bug5: Modify cellSize (clarity) -- lock the pixel size on screen,
//   only change the size of each perler block (thus changing cell count).
//   oldSize  = cellsW_old * cellSize_old x cellsH_old * cellSize_old
//   newCells = round(screenW / newCellSize), nearest multiple
//   final screen size may deviate +/-(newCellSize-1)px, visually negligible.
//   restore topLeft anchored to image center -> "size unchanged, pixels finer/coarser".
// ----------------------------------------------------------
void ModuleWorkspace::rebuildPerlerImageCellSize (int idx, int newCellSize)
{
    if (idx < 0 || idx >= perlerImages.size()) return;
    auto* img = perlerImages.getUnchecked (idx);
    if (img == nullptr) return;

    newCellSize = juce::jlimit (minCellSize, maxCellSize, newCellSize);
    if (newCellSize == img->cellSize) return;

    // Key: lock screen pixel size (keep image size unchanged as user expects)
    const int screenW = juce::jmax (1, img->cellsW) * juce::jmax (1, img->cellSize);
    const int screenH = juce::jmax (1, img->cellsH) * juce::jmax (1, img->cellSize);

    // Compute new cell count by new cellSize (round to nearest)
    int newCellsW = juce::jmax (1, (int) std::round ((double) screenW / (double) newCellSize));
    int newCellsH = juce::jmax (1, (int) std::round ((double) screenH / (double) newCellSize));

    // Hard upper bound -- allow large high-detail stickers (e.g. 952x952 at cellSize=1)
    // without silently shrinking them to 400px, while bounding pathological extreme grids.
    const int hardMax = 2048;
    if (newCellsW > hardMax || newCellsH > hardMax)
    {
        const double sx = (double) hardMax / juce::jmax (1, newCellsW);
        const double sy = (double) hardMax / juce::jmax (1, newCellsH);
        const double s  = juce::jmin (sx, sy);
        newCellsW = juce::jmax (1, (int) std::floor (newCellsW * s));
        newCellsH = juce::jmax (1, (int) std::floor (newCellsH * s));
    }

    juce::Image newPixel;

    // Prefer requantize from source image (best quality)
    if (img->sourcePath.isNotEmpty())
    {
        const juce::File f (img->sourcePath);
        if (f.existsAsFile())
        {
            const auto src = y2k::winwic::decodeFileSafe (f, 8192);
            if (! src.isNull())
                newPixel = buildPerlerImageFixed (src, newCellSize, newCellsW, newCellsH);
        }
    }

    // Source unavailable: requantize from current pixelImage (fallback)
    if (newPixel.isNull())
        newPixel = buildPerlerImageFixed (img->pixelImage, newCellSize, newCellsW, newCellsH);

    if (newPixel.isNull()) return;

    // Anchor to original image center -> visually keep size unchanged
    const auto oldCenter = img->getBounds().getCentre();

    img->pixelImage = newPixel;
    img->cellsW     = newCellsW;
    img->cellsH     = newCellsH;
    img->invalidateBeadsCache();
    img->cellSize   = newCellSize;

    int nx = oldCenter.x - newPixel.getWidth()  / 2;
    int ny = oldCenter.y - newPixel.getHeight() / 2;

    // Clamp to canvas
    const auto canvas = getCanvasArea();
    nx = juce::jlimit (canvas.getX(), juce::jmax (canvas.getX(), canvas.getRight()  - newPixel.getWidth()),  nx);
    ny = juce::jlimit (canvas.getY(), juce::jmax (canvas.getY(), canvas.getBottom() - newPixel.getHeight()), ny);
    img->topLeft = { nx, ny };
    syncPerlerLayerBounds (idx);   // cellSize 更改后 pixelImage 尺寸和 topLeft 都变，同步 layer
}

// ----------------------------------------------------------
// 删除聚焦图片
// ----------------------------------------------------------
void ModuleWorkspace::deleteFocusedPerlerImage()
{
    if (focusedPerlerIdx < 0 || focusedPerlerIdx >= perlerImages.size()) return;

    // Bug1：脏区必须同时覆盖图片本体 + 8 个缩放手柄 + 左侧 cellSize 滑条
    //       + 图片下方的 PerlerBeads 复选框行
    //       （滑条几何位于图片左外部约 20~60px，原来仅 repaint(bounds) 不够大，
    //        导致图片删除后滑条/数字 label / 复选框的像素残留在 canvas 上）
    const auto imgBounds   = perlerImages.getUnchecked (focusedPerlerIdx)->getBounds();
    const auto sliderRect  = getCellSizeSliderBounds (imgBounds);
    const auto checkRect   = getPerlerBeadsCheckboxBounds (imgBounds);
    // 滑条左侧还有 "Npx" 数字 label（见 paintOverChildren：labelX = slider.getX() - 36 - 2，
    // 宽 36），这里直接把左扩量开大到 ~64px 足以覆盖 label + 预期拇指
    auto dirty = imgBounds.expanded (handleSize + 4);
    if (! sliderRect.isEmpty())
        dirty = dirty.getUnion (sliderRect.expanded (64, 4));
    if (! checkRect.isEmpty())
        dirty = dirty.getUnion (checkRect.expanded (4));

    const juce::ValueTree beforeUndo = (! suspendNotifications && ! undoSuspended_)
                                           ? saveLayoutTree() : juce::ValueTree();

    // 同步删除对应的 layer 子组件
    //   · 先删 layer（OwnedArray 会自动 delete Component，也会从 workspace
    //     的子组件列表移除），再删数据结构，避免 layer->img 的悬垂指针
    if (auto* doomed = perlerImages.getUnchecked (focusedPerlerIdx))
        pureMeterStretch_.perlerTopLefts.erase (doomed);
    perlerLayers.remove (focusedPerlerIdx);
    perlerImages.remove (focusedPerlerIdx);
    focusedPerlerIdx    = -1;
    draggingPerlerIdx   = -1;
    resizingPerlerIdx   = -1;
    cellSizeDraggingIdx = -1;
    pendingCellSize     = -1;
    activeResizeHandle  = ResizeHandle::none;
    deleteBtnHovered    = false;
    deleteBtnPressed    = false;
    repaint (dirty);
    notifyLayoutChanged();
    if (beforeUndo.isValid())
        recordUndoStep (beforeUndo, saveLayoutTree(), y2k::tr ("Delete sticker"), {}, true);
}

// ----------------------------------------------------------
// 键盘：Ctrl+Z / Ctrl+Shift+Z / Ctrl+Y 撤回重做 + Delete 删除聚焦图片
// ----------------------------------------------------------
bool ModuleWorkspace::keyPressed (const juce::KeyPress& key)
{
    if (handleUndoRedoKeyPress (key))
        return true;

    if (focusedPerlerIdx >= 0
        && (key == juce::KeyPress::deleteKey || key == juce::KeyPress::backspaceKey))
    {
        deleteFocusedPerlerImage();
        return true;
    }
    return juce::Component::keyPressed (key);
}

void ModuleWorkspace::updatePerlerCursorFor (juce::Point<int> /*canvasPos*/)
{
    // 保留占位：未来可根据命中的 handle 设置 LeftRight/UpDown/Diagonal 光标
}

// ==========================================================
// v3.5 全局撤回 / 重做（Ctrl+Z / Ctrl+Shift+Z / Ctrl+Y）
// ==========================================================
namespace
{
    bool arePerlerNodesEqual (const juce::ValueTree& a, const juce::ValueTree& b)
    {
        std::vector<juce::ValueTree> pa, pb;
        for (int i = 0; i < a.getNumChildren(); ++i)
            if (a.getChild (i).hasType (kLayoutPerler))
                pa.push_back (a.getChild (i));
        for (int i = 0; i < b.getNumChildren(); ++i)
            if (b.getChild (i).hasType (kLayoutPerler))
                pb.push_back (b.getChild (i));
        if (pa.size() != pb.size())
            return false;
        for (size_t i = 0; i < pa.size(); ++i)
            if (! pa[i].isEquivalentTo (pb[i]))
                return false;
        return true;
    }
}

// Keep global appearance and docked geometry separate from the layout tree.
// A preview never owns the audio source, module parameters, stickers or z-order.
struct ModuleWorkspace::AppearanceSnapshot
{
    PinkXP::SkinId skin = PinkXP::getCurrentSkin();
    int pixel = PinkXP::getSkinVariant (PinkXP::SkinId::pinkXP);
    int metal = PinkXP::getSkinVariant (PinkXP::SkinId::chrome);
    bool match = y2k::ui::skinMenu::matchColours();
    bool followIcon = PinkXP::followsThemeIcon();
    PalettePanel::SavedPalette palette = PalettePanel::currentPalette();
    std::map<std::pair<juce::String, ModuleType>, juce::Rectangle<int>> bounds;

    AppearanceSnapshot() = default; // Visual settings only, for the in-panel restore control.
    explicit AppearanceSnapshot (const ModuleWorkspace& ws)
    {
        for (auto* panel : ws.modules)
            if (panel != nullptr)
                bounds.emplace (std::make_pair (panel->getModuleId(), panel->getModuleType()), panel->getBounds());
    }

    bool sameVisuals (const AppearanceSnapshot& other) const
    {
        return skin == other.skin && pixel == other.pixel && metal == other.metal
            && match == other.match && followIcon == other.followIcon
            && PalettePanel::samePalette (palette, other.palette);
    }
};

void ModuleWorkspace::beginAppearancePreview()
{
    if (appearancePreview_ != nullptr) return;
    closePaletteForOnboarding();
    flushPendingWheelResizeUndo();
    flushPendingLayoutChange();
    if (presetRestoreBanner_ != nullptr) presetRestoreBanner_->appearanceChanged();
    hidePresetRestoreBanner();
    appearancePreview_ = std::make_shared<AppearanceSnapshot> (*this);
}

bool ModuleWorkspace::appearanceColoursOrStyleChanged() const
{
    return appearancePreview_ != nullptr && ! appearancePreview_->sameVisuals (AppearanceSnapshot {});
}

void ModuleWorkspace::restoreAppearanceColoursAndStyle()
{
    if (appearancePreview_ != nullptr)
        restoreAppearance (*appearancePreview_, false);
}

void ModuleWorkspace::restoreAppearance (const AppearanceSnapshot& state, bool restoreArrangement)
{
    const juce::ScopedValueSetter<bool> suspendNotif (suspendNotifications, true);
    const juce::ScopedValueSetter<bool> suspendUndo (undoSuspended_, true);
    namespace menu = y2k::ui::skinMenu;
    if (menu::matchColours() != state.match) menu::setMatchColours (state.match);
    PinkXP::restoreSkin (state.skin, state.pixel, state.metal);
    if (! PalettePanel::samePalette (state.palette, PalettePanel::currentPalette()))
        PalettePanel::restorePalette (state.palette, false);
    if (PinkXP::followsThemeIcon() != state.followIcon)
        PinkXP::setFollowsThemeIcon (state.followIcon);

    if (! restoreArrangement) return;
    for (auto* panel : modules)
    {
        if (panel == nullptr) continue;
        const auto it = state.bounds.find ({ panel->getModuleId(), panel->getModuleType() });
        if (it != state.bounds.end() && panel->getBounds() != it->second)
            panel->setBounds (it->second);
    }
    captureResizeReference();
    ModulePanel::relayoutOpenControlDrawers();
    syncUndoBaseline();
    repaint();
}

void ModuleWorkspace::endAppearancePreview (bool commit)
{
    if (appearancePreview_ == nullptr) return;
    // Dismiss flushes the last high-resolution colour update from a live drag.
    closePaletteForOnboarding();
    if (palettePanel != nullptr) palettePanel->useAppearanceHistory (false);
    const auto before = appearancePreview_;
    const auto after = std::make_shared<AppearanceSnapshot> (*this);
    const bool moved = before->bounds != after->bounds;
    const bool changed = moved || ! before->sameVisuals (*after);
    if (! commit || ! changed)
    {
        if (changed) restoreAppearance (*before, moved);
        // A cancelled preview must not consume a previous footer-strip restore.
        if (presetRestoreBanner_ != nullptr) presetRestoreBanner_->resumeAfterCancelledPreview();
        appearancePreview_.reset();
        return;
    }

    appearancePreview_.reset();
    discardStyleVisit();
    UndoEntry entry;
    entry.beforeAppearance = before;
    entry.afterAppearance = after;
    entry.description = "Appearance";
    entry.structural = moved;
    entry.timestampMs = juce::Time::getMillisecondCounter();
    if (presetRestoreBanner_ && presetRestoreBanner_->isCanvasUndo()) hidePresetRestoreBanner();
    undoStack_.push_back (std::move (entry));
    if (undoStack_.size() > kMaxUndoSteps) undoStack_.erase (undoStack_.begin());
    redoStack_.clear();
    if (moved)
    {
        setActiveLayoutPresetId (-1);
        if (onUserEditedLayout) onUserEditedLayout();
        syncUndoBaseline();
        finishArrangementChange();
    }
}

void ModuleWorkspace::resetUndoHistory()
{
    undoStack_.clear();
    redoStack_.clear();
    undoTransactionDepth_ = 0;
    undoTransactionBefore_ = juce::ValueTree();
    undoTransactionBeforeWindow_ = juce::ValueTree();
    undoTransactionCaptureWindow_ = false;
    pendingPreChangeTree_  = juce::ValueTree();
    gainDragPreChangeTree_ = juce::ValueTree();
    gainDragDirty_         = false;
    undoBaselineTree_ = saveLayoutTree();
}

void ModuleWorkspace::syncUndoBaseline()
{
    undoBaselineTree_ = saveLayoutTree();
}

void ModuleWorkspace::breakUndoCoalesce() noexcept
{
    if (! undoStack_.empty())
        undoStack_.back().coalesceKey.clear();
}

void ModuleWorkspace::beginUndoTransaction (const juce::String& description,
                                            bool structural,
                                            bool captureWindow)
{
    flushPendingWheelResizeUndo();
    if (undoTransactionDepth_ == 0)
    {
        undoTransactionBefore_        = saveLayoutTree();
        undoTransactionBeforeWindow_  = (captureWindow && onCaptureHostWindowState)
                                            ? onCaptureHostWindowState() : juce::ValueTree();
        undoTransactionDesc_          = description;
        undoTransactionStructural_    = structural;
        undoTransactionCaptureWindow_ = captureWindow;
        undoSuspended_                = true;
    }
    ++undoTransactionDepth_;
}

void ModuleWorkspace::endUndoTransaction()
{
    if (undoTransactionDepth_ <= 0)
        return;

    --undoTransactionDepth_;
    if (undoTransactionDepth_ > 0)
        return;

    undoSuspended_ = false;
    const auto after = saveLayoutTree();
    const auto afterWin = (undoTransactionCaptureWindow_ && onCaptureHostWindowState)
                              ? onCaptureHostWindowState() : juce::ValueTree();
    if (undoTransactionBefore_.isValid())
    {
        const juce::ScopedValueSetter<bool> txGuard (committingTransaction_, true);
        recordUndoStep (undoTransactionBefore_, after, undoTransactionDesc_, {},
                        undoTransactionStructural_, undoTransactionBeforeWindow_, afterWin);
    }
    else
        undoBaselineTree_ = after;

    undoTransactionBefore_        = juce::ValueTree();
    undoTransactionBeforeWindow_  = juce::ValueTree();
    undoTransactionDesc_.clear();
    undoTransactionCaptureWindow_ = false;
}

void ModuleWorkspace::recordUndoStep (const juce::ValueTree& before,
                                      const juce::ValueTree& after,
                                      const juce::String& description,
                                      const juce::String& coalesceKey,
                                      bool structural,
                                      const juce::ValueTree& beforeWindow,
                                      const juce::ValueTree& afterWindow,
                                      const juce::String& targetModuleId,
                                      const juce::String& targetFocusHint)
{
    if (undoSuspended_ || suspendNotifications || appearancePreview_ != nullptr)
        return;

    if (! before.isValid() || ! after.isValid())
    {
        undoBaselineTree_ = after;
        return;
    }

    const bool winChanged = beforeWindow.isValid() && afterWindow.isValid()
                            && ! beforeWindow.isEquivalentTo (afterWindow);
    if (before.isEquivalentTo (after) && ! winChanged)
    {
        undoBaselineTree_ = after;
        return;
    }

    const juce::uint32 nowMs = juce::Time::getMillisecondCounter();

    // 同一连续滑块的密集修改（如拖动滑条 60 次 onValueChange）合并为单条撤回记录
    if (coalesceKey.isNotEmpty()
        && ! undoStack_.empty()
        && undoStack_.back().coalesceKey == coalesceKey
        && (nowMs - undoStack_.back().timestampMs) <= 800u)
    {
        undoStack_.back().afterTree   = after.createCopy();
        undoStack_.back().timestampMs = nowMs;
        if (targetModuleId.isNotEmpty())
            undoStack_.back().targetModuleId = targetModuleId;
        if (targetFocusHint.isNotEmpty())
            undoStack_.back().targetFocusHint = targetFocusHint;
        if (undoStack_.back().afterTree.isEquivalentTo (undoStack_.back().beforeTree))
            undoStack_.pop_back();
        redoStack_.clear();
        undoBaselineTree_ = after;
        return;
    }

    UndoEntry entry;
    entry.beforeTree        = before.createCopy();
    entry.afterTree         = after.createCopy();
    if (beforeWindow.isValid()) entry.beforeWindowState = beforeWindow.createCopy();
    if (afterWindow.isValid())  entry.afterWindowState  = afterWindow.createCopy();
    entry.description       = description;
    entry.coalesceKey       = coalesceKey;
    entry.targetModuleId    = targetModuleId;
    entry.targetFocusHint   = targetFocusHint;
    entry.timestampMs       = nowMs;
    entry.structural        = structural;

    if (presetRestoreBanner_ && presetRestoreBanner_->isCanvasUndo()) hidePresetRestoreBanner();
    undoStack_.push_back (std::move (entry));
    if (undoStack_.size() > kMaxUndoSteps)
        undoStack_.erase (undoStack_.begin());

    redoStack_.clear();
    undoBaselineTree_ = after;

    if (! committingTransaction_ && structural)
    {
        setActiveLayoutPresetId (-1);
        hidePresetRestoreBanner();
        if (onUserEditedLayout)
            onUserEditedLayout();
    }
}

void ModuleWorkspace::flushPendingWheelResizeUndo()
{
    if (! wheelResizeUndoPending_)
        return;
    wheelResizeUndoTimer_.stopTimer();
    wheelResizeUndoPending_ = false;
    const auto desc = std::move (wheelResizeUndoDesc_);
    const auto key  = std::move (wheelResizeUndoKey_);
    const auto mid  = std::move (wheelResizeUndoModuleId_);
    commitUndoFromBaseline (desc, key, true, mid);
}

void ModuleWorkspace::commitUndoFromBaseline (const juce::String& description,
                                              const juce::String& coalesceKey,
                                              bool structural,
                                              const juce::String& targetModuleId,
                                              const juce::String& targetFocusHint)
{
    if (wheelResizeUndoPending_)
        flushPendingWheelResizeUndo();
    if (undoSuspended_ || suspendNotifications || appearancePreview_ != nullptr)
        return;

    const auto after = saveLayoutTree();
    if (! undoBaselineTree_.isValid())
    {
        undoBaselineTree_ = after;
        return;
    }

    recordUndoStep (undoBaselineTree_, after, description, coalesceKey, structural,
                    {}, {}, targetModuleId, targetFocusHint);
}

void ModuleWorkspace::restoreSnapshotInPlace (const juce::ValueTree& targetTree)
{
    if (! targetTree.hasType (kLayoutRoot) || factory == nullptr)
        return;

    const juce::ScopedValueSetter<bool> suspendNotif (suspendNotifications, true);
    const juce::ScopedValueSetter<bool> suspendUndo  (undoSuspended_, true);

    layoutChangeCoalescer.stopTimer();
    layoutChangePending = false;
    wheelResizeUndoTimer_.stopTimer();
    wheelResizeUndoPending_ = false;
    pendingPreChangeTree_  = juce::ValueTree();
    gainDragPreChangeTree_ = juce::ValueTree();
    gainDragDirty_         = false;
    clearPureMeterStretchBackup();
    invalidateResizeReference();

    // 1) 恢复网格可见性
    if (targetTree.hasProperty ("gridVisible"))
    {
        const bool targetGrid = (bool) targetTree.getProperty ("gridVisible");
        if (targetGrid != gridOverlayVisible)
        {
            gridOverlayVisible = targetGrid;
            canvasBgCacheDirty = true;
        }
    }

    // 2) 恢复全局分析输入增益
    if (targetTree.hasProperty ("inputGainDb"))
        setInputGainDb ((float) (double) targetTree.getProperty ("inputGainDb", 0.0));

    // 3) 收集目标模块列表并比对当前存活模块（同 id + 同 type 就地保留，不销毁重建）
    struct TargetMod
    {
        juce::ValueTree node;
        ModuleType      type {};
        juce::String    id;
    };
    std::vector<TargetMod> targets;
    targets.reserve ((size_t) targetTree.getNumChildren());

    for (int i = 0; i < targetTree.getNumChildren(); ++i)
    {
        const auto node = targetTree.getChild (i);
        if (! node.hasType (kLayoutModule))
            continue;
        if ((bool) node.getProperty (kPropFloating, false))
            continue;

        bool ok = false;
        const auto type = stringToModuleType (node.getProperty (kPropType).toString(), &ok);
        if (! ok || type == ModuleType::virtuPet)
            continue;

        targets.push_back ({ node, type, node.getProperty (kPropId).toString() });
    }

    // 标记哪些当前存活模块需要保留
    std::unordered_map<juce::String, ModulePanel*> keepById;
    for (auto* m : modules)
    {
        if (m == nullptr) continue;
        for (const auto& t : targets)
        {
            if (t.id.isNotEmpty() && m->getModuleId() == t.id && m->getModuleType() == t.type)
            {
                keepById[t.id] = m;
                break;
            }
        }
    }

    // 移除不在目标快照中的模块（VirtuPet 与布局撤回解耦，原地保留不增删）
    for (int i = modules.size(); --i >= 0;)
    {
        auto* m = modules.getUnchecked (i);
        const bool keep = (m != nullptr
                           && (m->getModuleType() == ModuleType::virtuPet
                               || keepById.find (m->getModuleId()) != keepById.end()));
        if (! keep)
        {
            if (maximizedPanel.getComponent() == m)
                maximizedPanel = nullptr;
            if (m != nullptr)
                m->setControlPanelOpen (false);
            modules.remove (i);
        }
    }

    // 重建被删模块 + 就地更新保留模块（恢复几何、z-order、最大化态与各自 <state>）
    maximizedPanel = nullptr;
    maximizedRestoreBounds = {};
    maximizedAppliedSize   = {};
    maximizedCanvasSize    = {};

    int maxId = 0;
    for (const auto& t : targets)
    {
        ModulePanel* panel = nullptr;
        auto it = keepById.find (t.id);
        const bool isKept = (it != keepById.end());

        if (isKept)
        {
            panel = it->second;
            if (t.id.isNotEmpty())
                maxId = juce::jmax (maxId, t.id.getIntValue());
        }
        else
        {
            auto created = factory (t.type);
            if (created == nullptr)
                continue;
            if (t.id.isNotEmpty())
            {
                created->setModuleId (t.id);
                maxId = juce::jmax (maxId, t.id.getIntValue());
            }
            else
            {
                created->setModuleId (juce::String (nextIdCounter++));
            }
            panel = created.get();
            addAndMakeVisible (*panel);
            hookPanel (*panel);
            modules.add (created.release());
        }

        const int x = (int) t.node.getProperty (kPropX, 0);
        const int y = (int) t.node.getProperty (kPropY, 0);
        const int w = juce::jmax (panel->getMinWidth(),  (int) t.node.getProperty (kPropW, panel->getDefaultWidth()));
        const int h = juce::jmax (panel->getMinHeight(), (int) t.node.getProperty (kPropH, panel->getDefaultHeight()));
        const juce::Rectangle<int> targetBounds { x, y, w, h };

        if (panel->getBounds() != targetBounds)
            panel->setBounds (targetBounds);

        if (t.type == ModuleType::virtuPet)
        {
            if (auto* virtuPet = dynamic_cast<VirtuPetModule*> (panel))
            {
                const auto savedRole    = t.node.getProperty (kPropVirtuPetRoleName).toString();
                const float savedHunger = (float) (double) t.node.getProperty (kPropVirtuPetHunger, 75.0);
                const float savedHealth = (float) (double) t.node.getProperty (kPropVirtuPetHealth, 75.0);
                virtuPet->restorePersistentState (savedRole, savedHunger, savedHealth);
            }
        }

        const auto stateChild = t.node.getChildWithName ("state");
        const auto curState   = panel->savePersistentState();
        const bool needRestore = (! isKept) || (! stateChild.isEquivalentTo (curState));
        if (needRestore)
        {
            if (stateChild.isValid())
            {
                if (auto* milk = dynamic_cast<MilkdropModule*> (panel))
                    milk->restoreLiveSnapshot (stateChild, true);
                else
                    panel->restorePersistentState (stateChild);
            }
            else
                panel->restoreCommonStateFrom ({});
        }

        if ((bool) t.node.getProperty (kPropMaximized, false))
        {
            maximizedPanel = panel;
            maximizedRestoreBounds = {
                (int) t.node.getProperty (kPropRestoreX, x),
                (int) t.node.getProperty (kPropRestoreY, y),
                juce::jmax (panel->getMinWidth(),  (int) t.node.getProperty (kPropRestoreW, panel->getDefaultWidth())),
                juce::jmax (panel->getMinHeight(), (int) t.node.getProperty (kPropRestoreH, panel->getDefaultHeight()))
            };
            maximizedAppliedSize = { panel->getWidth(), panel->getHeight() };
            const auto canvasNow = getCanvasArea();
            maximizedCanvasSize  = { canvasNow.getWidth(), canvasNow.getHeight() };
        }

        panel->toFront (false);
    }

    nextIdCounter = juce::jmax (nextIdCounter, maxId + 1);

    // 4) 仅当拼豆贴画节点确实变化时才重建贴画（避免普通参数撤回触发磁盘重新解码图片）
    const auto curTree = saveLayoutTree();
    if (! arePerlerNodesEqual (curTree, targetTree))
    {
        perlerLayers.clear();
        perlerImages.clear();
        focusedPerlerIdx    = -1;
        draggingPerlerIdx   = -1;
        resizingPerlerIdx   = -1;
        cellSizeDraggingIdx = -1;
        pendingCellSize     = -1;
        opacityDraggingIdx  = -1;
        activeResizeHandle  = ResizeHandle::none;

        for (int i = 0; i < targetTree.getNumChildren(); ++i)
        {
            const auto node = targetTree.getChild (i);
            if (! node.hasType (kLayoutPerler))
                continue;
            const auto path = node.getProperty (kPropPath).toString();
            if (path.isEmpty()) continue;
            const juce::File f (path);
            if (! f.existsAsFile()) continue;

            const int  cw    = (int) node.getProperty (kPropCellsW,   0);
            const int  ch    = (int) node.getProperty (kPropCellsH,   0);
            const int  cs    = (int) node.getProperty (kPropCellSize, 0);
            const int  px    = (int) node.getProperty (kPropX,        0);
            const int  py    = (int) node.getProperty (kPropY,        0);
            const bool beads = (bool) node.getProperty (kPropPerlerBeads, false);
            const float op   = (float) (double) node.getProperty (kPropOpacity, 1.0);
            const juce::Point<int> tl { px, py };
            if (addPerlerImageFromFile (f, { 0, 0 }, cw, ch, &tl, cs) && perlerImages.size() > 0)
            {
                auto* last = perlerImages.getLast();
                if (beads) last->perlerBeadsMode = true;
                last->opacity = juce::jlimit (0.0f, 1.0f, op);
            }
        }
    }

    raisePerlerLayersAboveModules();
    captureResizeReference();
    if (isToolbarShown())
        raiseToolbarOverlay();

    ModulePanel::relayoutOpenControlDrawers();
    undoBaselineTree_ = saveLayoutTree();
    repaint();
}

void ModuleWorkspace::revealUndoTarget (const UndoEntry& entry)
{
    const juce::ScopedValueSetter<bool> suspendUndo (undoSuspended_, true);

    if (entry.targetModuleId.isNotEmpty())
    {
        if (gainPopupVisible)
            setGainPopupVisible (false);

        for (auto* m : modules)
        {
            if (m != nullptr && m->getModuleId() == entry.targetModuleId)
            {
                m->revealUndoTarget (entry.targetFocusHint);
                break;
            }
        }
        return;
    }

    if (entry.targetFocusHint == "workspace:inputGain")
    {
        if (! gainPopupVisible && isToolbarShown())
            setGainPopupVisible (true);
    }
}

bool ModuleWorkspace::undo()
{
    if (appearancePreview_ != nullptr) return false;
    flushPendingWheelResizeUndo();
    if (undoStack_.empty())
    {
        showStatusToast (y2k::tr ("Nothing to undo"));
        return false;
    }

    if (isLayoutLocked() && undoStack_.back().structural)
    {
        showStatusToast (y2k::tr ("Layout is locked - unlock to undo layout changes."));
        return false;
    }

    UndoEntry entry = std::move (undoStack_.back());
    if (presetRestoreBanner_ && presetRestoreBanner_->isCanvasUndo()) hidePresetRestoreBanner();
    undoStack_.pop_back();

    // 先恢复宿主主窗口尺寸/位置/约束（如切换布局预设前），再恢复模块坐标，避免旧模块被新窗口尺寸误夹紧
    if (entry.beforeWindowState.isValid() && onRestoreHostWindowState)
    {
        const juce::ScopedValueSetter<bool> suspendNotif (suspendNotifications, true);
        const juce::ScopedValueSetter<bool> suspendUndo  (undoSuspended_, true);
        onRestoreHostWindowState (entry.beforeWindowState);
    }

    if (entry.beforeAppearance != nullptr)
        restoreAppearance (*entry.beforeAppearance, entry.structural);
    else
    {
        restoreSnapshotInPlace (entry.beforeTree);
        revealUndoTarget (entry);
    }
    redoStack_.push_back (entry);
    if (redoStack_.size() > kMaxUndoSteps)
        redoStack_.erase (redoStack_.begin());

    if (entry.beforeAppearance == nullptr || entry.structural)
        notifyLayoutChanged();
    showStatusToast (y2k::trf ("Undo: {0}", y2k::tr (entry.description)));
    return true;
}

bool ModuleWorkspace::redo()
{
    if (appearancePreview_ != nullptr) return false;
    flushPendingWheelResizeUndo();
    if (redoStack_.empty())
    {
        showStatusToast (y2k::tr ("Nothing to redo"));
        return false;
    }

    if (isLayoutLocked() && redoStack_.back().structural)
    {
        showStatusToast (y2k::tr ("Layout is locked - unlock to redo layout changes."));
        return false;
    }

    UndoEntry entry = std::move (redoStack_.back());
    redoStack_.pop_back();

    if (entry.afterWindowState.isValid() && onRestoreHostWindowState)
    {
        const juce::ScopedValueSetter<bool> suspendNotif (suspendNotifications, true);
        const juce::ScopedValueSetter<bool> suspendUndo  (undoSuspended_, true);
        onRestoreHostWindowState (entry.afterWindowState);
    }

    if (entry.afterAppearance != nullptr)
        restoreAppearance (*entry.afterAppearance, entry.structural);
    else
    {
        restoreSnapshotInPlace (entry.afterTree);
        revealUndoTarget (entry);
    }
    undoStack_.push_back (entry);
    if (undoStack_.size() > kMaxUndoSteps)
        undoStack_.erase (undoStack_.begin());

    if (entry.afterAppearance == nullptr || entry.structural)
        notifyLayoutChanged();
    showStatusToast (y2k::trf ("Redo: {0}", y2k::tr (entry.description)));
    return true;
}

bool ModuleWorkspace::handleUndoRedoKeyPress (const juce::KeyPress& key)
{
    if (minimalMode_)
        return false;

    // 若用户正在便签 / 音频换算 / 调色板命名 / 滑块文本框里打字，把 Ctrl+Z 留给 TextEditor 原生文字撤回
    if (dynamic_cast<juce::TextEditor*> (juce::Component::getCurrentlyFocusedComponent()) != nullptr)
        return false;

    const auto mods = key.getModifiers();
    const bool ctrlOrCmd = mods.isCommandDown() || mods.isCtrlDown();
    if (! ctrlOrCmd || mods.isAltDown())
        return false;

    const int kc = key.getKeyCode();
    if (! mods.isShiftDown() && (kc == 'Z' || kc == 'z'))
    {
        // In DAW plugin hosts, let Ctrl+Z bubble up to the DAW when our own undo stack is empty.
        if (pluginHostMode_ && ! canUndo())
            return false;
        undo();
        return true;
    }
    if ((mods.isShiftDown() && (kc == 'Z' || kc == 'z'))
        || (! mods.isShiftDown() && (kc == 'Y' || kc == 'y')))
    {
        if (pluginHostMode_ && ! canRedo())
            return false;
        redo();
        return true;
    }
    return false;
}

void ModuleWorkspace::showStatusToast (const juce::String& text, juce::uint32 holdMs)
{
    if (text.isEmpty())
        return;

    const auto oldBounds = lastToastBounds_;
    toastText_    = text;
    toastStartMs_ = juce::Time::getMillisecondCounter();
    toastHoldMs_  = juce::jmax ((juce::uint32) 300, holdMs);
    toastTimer_.startTimer (33);

    if (! oldBounds.isEmpty())
        repaint (oldBounds.expanded (4));
    repaint (getCanvasArea().withHeight (juce::jmin (48, getCanvasArea().getHeight())));
}

void ModuleWorkspace::clearStatusToast()
{
    if (toastText_.isEmpty() && ! toastTimer_.isTimerRunning())
        return;

    toastTimer_.stopTimer();
    const auto dirty = lastToastBounds_;
    toastText_.clear();
    toastStartMs_    = 0;
    toastHoldMs_     = kToastHoldMs;
    lastToastBounds_ = {};
    if (! dirty.isEmpty())
        repaint (dirty.expanded (4));
}

bool ModuleWorkspace::isStatusToastActive() const noexcept
{
    if (toastText_.isEmpty())
        return false;
    const juce::uint32 elapsed = juce::Time::getMillisecondCounter() - toastStartMs_;
    return elapsed < (toastHoldMs_ + kToastFadeMs);
}

void ModuleWorkspace::setPureMeterHoverHintAlpha (float alpha)
{
    if (chromeVisible || minimalMode_ || ! pureMeterMode_ || PinkXP::isClickThroughBackdrop())
        alpha = 0.0f;
    alpha = juce::jlimit (0.0f, 1.0f, alpha);
    if (alpha < 0.005f)
        alpha = 0.0f;

    if (std::abs (pureMeterHoverHintAlpha_ - alpha) < 0.004f)
        return;

    const auto oldBounds = lastPureMeterHoverHintBounds_;
    pureMeterHoverHintAlpha_ = alpha;
    if (pureMeterHoverHintAlpha_ <= 0.0f)
        lastPureMeterHoverHintBounds_ = {};

    const auto topStrip = getCanvasArea().withHeight (juce::jmin (PinkXP::ui (48),
                                                                  juce::jmax (0, getCanvasArea().getHeight())));
    auto dirty = oldBounds.isEmpty() ? topStrip : oldBounds.getUnion (topStrip);
    if (! dirty.isEmpty())
    {
        dirty = dirty.expanded (6);
        repaint (dirty);
        if (! isOpaque())
            if (auto* parent = getParentComponent())
                parent->repaint (dirty + getPosition());
    }
}

void ModuleWorkspace::drawPureMeterHoverHint (juce::Graphics& g)
{
    if (hideRestoreBannerForCapture_ || cornerShowRevealed_ || chromeVisible || minimalMode_ || ! pureMeterMode_
        || PinkXP::isClickThroughBackdrop() || pureMeterHoverHintAlpha_ <= 0.01f
        || isStatusToastActive())
        return;

    const auto canvas = getCanvasArea();
    if (canvas.getWidth() < 80 || canvas.getHeight() < 36)
        return;

    const juce::String hintText = y2k::tr ("Focus Mode - Right-click, press Esc, or click Show in the top-right corner to exit");
    const auto font  = PinkXP::getFont (11.0f, juce::Font::bold);
    const int textW  = juce::GlyphArrangement::getStringWidthInt (font, hintText);
    const int padX   = PinkXP::ui (12);
    const int pillW  = juce::jlimit (PinkXP::ui (96),
                                     juce::jmax (PinkXP::ui (96), canvas.getWidth() - 16),
                                     textW + padX * 2 + PinkXP::ui (6));
    const int pillH  = PinkXP::ui (24);
    const juce::Rectangle<int> pill (canvas.getCentreX() - pillW / 2,
                                     canvas.getY() + PinkXP::ui (8),
                                     pillW, pillH);
    lastPureMeterHoverHintBounds_ = pill.expanded (3);

    juce::Graphics::ScopedSaveState ss (g);
    g.reduceClipRegion (canvas.getIntersection (pill.expanded (3)));
    const bool device = PinkXP::Millennium::enabled();
    if (device) g.beginTransparencyLayer (pureMeterHoverHintAlpha_);
    else g.setOpacity (pureMeterHoverHintAlpha_);

    if (device)
    {
        using namespace PinkXP::Millennium;
        drawKey (g,pill,PinkXP::face,Relief::raised);
        const int side = PinkXP::ui (12);
        drawMark (g,pill.withSizeKeepingCentre (side,side).withX (pill.getX()+PinkXP::ui (6)),PinkXP::readableInkOn (PinkXP::face));
    }
    else if (PinkXP::Liquid::enabled())
        PinkXP::Liquid::drawPopupPanel (g, pill, PinkXP::face, PinkXP::sel);
    else
    {
        // 硬阴影（2px 偏移，零模糊，遵循地下像素美学）
        g.setColour (PinkXP::ink.withAlpha (0.35f));
        g.fillRect (pill.translated (2, 2));

        PinkXP::drawRaised (g, pill, PinkXP::face);
        // 左侧主题强调竖条
        g.setColour (PinkXP::sel);
        g.fillRect (pill.getX() + 2, pill.getY() + 2, PinkXP::ui (4), pill.getHeight() - 4);
    }

    const auto textRect = pill.withTrimmedLeft (PinkXP::ui (device ? 21 : 8)).withTrimmedRight (PinkXP::ui (6));
    g.setFont (font);
    g.setColour (PinkXP::readableInkOn (PinkXP::face));
    g.drawFittedText (hintText, textRect, juce::Justification::centred, 1, 0.72f);
    if (device) g.endTransparencyLayer();
}

void ModuleWorkspace::ToastTimer::timerCallback()
{
    const juce::uint32 elapsed = juce::Time::getMillisecondCounter() - owner.toastStartMs_;
    if (elapsed >= owner.toastHoldMs_ + kToastFadeMs)
    {
        stopTimer();
        const auto dirty = owner.lastToastBounds_;
        owner.toastText_.clear();
        owner.lastToastBounds_ = {};
        if (! dirty.isEmpty())
            owner.repaint (dirty.expanded (4));
        return;
    }

    if (elapsed >= owner.toastHoldMs_ && ! owner.lastToastBounds_.isEmpty())
        owner.repaint (owner.lastToastBounds_.expanded (4));
}

void ModuleWorkspace::drawStatusToast (juce::Graphics& g)
{
    if (toastText_.isEmpty() || cornerShowRevealed_)
        return;

    const juce::uint32 elapsed = juce::Time::getMillisecondCounter() - toastStartMs_;
    if (elapsed >= toastHoldMs_ + kToastFadeMs)
        return;

    float alpha = 1.0f;
    if (elapsed > toastHoldMs_)
        alpha = juce::jlimit (0.0f, 1.0f, 1.0f - (float) (elapsed - toastHoldMs_) / (float) kToastFadeMs);

    const auto canvas = getCanvasArea();
    if (canvas.getWidth() < 80 || canvas.getHeight() < 36)
        return;

    const auto font = PinkXP::getFont (11.0f, juce::Font::bold);
    const int textW = juce::GlyphArrangement::getStringWidthInt (font, toastText_);
    const int padX  = PinkXP::ui (12);
    const int pillW = juce::jlimit (PinkXP::ui (96), juce::jmax (PinkXP::ui (96), canvas.getWidth() - 16),
                                    textW + padX * 2 + PinkXP::ui (6));
    const int pillH = PinkXP::ui (24);
    const juce::Rectangle<int> pill (canvas.getCentreX() - pillW / 2,
                                     canvas.getY() + PinkXP::ui (8),
                                     pillW, pillH);
    lastToastBounds_ = pill;

    juce::Graphics::ScopedSaveState ss (g);
    g.reduceClipRegion (canvas.getIntersection (pill.expanded (3)));
    const bool device = PinkXP::Millennium::enabled();
    if (device) g.beginTransparencyLayer (alpha);
    else g.setOpacity (alpha);

    if (device)
    {
        using namespace PinkXP::Millennium;
        drawKey (g,pill,PinkXP::face,Relief::raised);
        const int side = PinkXP::ui (12);
        drawMark (g,pill.withSizeKeepingCentre (side,side).withX (pill.getX()+PinkXP::ui (6)),PinkXP::readableInkOn (PinkXP::face));
    }
    else if (PinkXP::Liquid::enabled())
        PinkXP::Liquid::drawPopupPanel (g, pill, PinkXP::face, PinkXP::sel);
    else
    {
        PinkXP::drawRaised (g, pill, PinkXP::face);
        // 左侧主题强调竖条
        g.setColour (PinkXP::sel);
        g.fillRect (pill.getX() + 2, pill.getY() + 2, PinkXP::ui (4), pill.getHeight() - 4);
    }

    const auto textRect = pill.withTrimmedLeft (PinkXP::ui (device ? 21 : 8)).withTrimmedRight (PinkXP::ui (6));
    g.setFont (font);
    g.setColour (PinkXP::readableInkOn (PinkXP::face));
    g.drawFittedText (toastText_, textRect, juce::Justification::centred, 1, 0.85f);
    if (device) g.endTransparencyLayer();
}

ModuleWorkspace::PresetRestoreBanner& ModuleWorkspace::ensureRestoreBanner()
{
    if (presetRestoreBanner_ == nullptr)
    {
        presetRestoreBanner_ = std::make_unique<PresetRestoreBanner> (*this);
        addChildComponent (*presetRestoreBanner_);
    }
    return *presetRestoreBanner_;
}

void ModuleWorkspace::presentRestoreBanner (int timeoutMs)
{
    presetRestoreBanner_->setVisible (true);
    layoutPresetRestoreBanner();
    if (isToolbarShown())
        raiseToolbarOverlay();
    else
        presetRestoreBanner_->toFront (false);
    if (timeoutMs > 0) presetRestoreBannerTimer_.startTimer (timeoutMs);
    else presetRestoreBannerTimer_.stopTimer();
    repaint (presetRestoreBanner_->getBounds().expanded (4));
}

bool ModuleWorkspace::selectVisualStyle (int menuItemId)
{
    if (appearancePreview_ != nullptr) return previewVisualStyle (menuItemId);
    if (menuItemId == y2k::ui::skinMenu::restoreStyleItem)
        return presetRestoreBanner_ != nullptr && presetRestoreBanner_->restoreStyle();
    if (minimalMode_ || menuItemId == y2k::ui::skinMenu::matchColoursItem)
        return y2k::ui::skinMenu::applyChoice (menuItemId);
    return ensureRestoreBanner().chooseStyle (menuItemId);
}

void ModuleWorkspace::showStyleOptions (juce::Component& previewButton)
{
    themeBar.showStyleOptions (&previewButton);
}

bool ModuleWorkspace::previewVisualStyle (int menuItemId)
{
    if (appearancePreview_ != nullptr)
    {
        namespace menu = y2k::ui::skinMenu;
        // This session already owns the full palette snapshot. Do not push
        // individual preview clicks onto the global palette or strip history.
        const bool refreshPair = menuItemId == menu::currentChoice() && ! menu::themePaletteSelected();
        bool alreadySaved = true;
        if (! menu::applyChoice (menuItemId, &alreadySaved)) return false;
        if (refreshPair && menu::matchColours()) PinkXP::applyMatchingSkinPalette();
        return true;
    }
    if (menuItemId == y2k::ui::skinMenu::restoreStyleItem)
        return selectVisualStyle (menuItemId);
    return ensureRestoreBanner().chooseStyle (menuItemId, true);
}

bool ModuleWorkspace::previewVisualPalette (PinkXP::ThemeId id)
{
    if (appearancePreview_ != nullptr)
    {
        if (id == PinkXP::ThemeId::custom || y2kpal::findBuiltinPresetSpec ((int) id) == nullptr)
            return false;
        if (id == PinkXP::getCurrentThemeId() && ! y2k::ui::skinMenu::matchColours()) return true;
        y2k::ui::skinMenu::setMatchColours (false);
        if (id != PinkXP::getCurrentThemeId())
            PinkXP::restorePresetDecor (id, -1, PinkXP::getCurrentThemeSpec().titleIcon);
        PinkXP::applyTheme (id);
        return true;
    }
    return ensureRestoreBanner().previewPalette (id);
}

void ModuleWorkspace::setQuickStylePicker (juce::Component& picker)
{
    quickStylePicker_ = &picker;
    if (presetRestoreBanner_ != nullptr && presetRestoreBanner_->isStyle())
        layoutPresetRestoreBanner();
}

void ModuleWorkspace::finishVisualPreview()
{
    quickStylePicker_ = nullptr;
    if (appearancePreview_ == nullptr && presetRestoreBanner_ != nullptr)
        presetRestoreBanner_->finishPreview();
}

bool ModuleWorkspace::canRestoreVisualStyle() const noexcept
{
    return appearancePreview_ == nullptr && presetRestoreBanner_ != nullptr && presetRestoreBanner_->canRestoreStyle();
}

void ModuleWorkspace::discardStyleVisit() noexcept
{
    if (presetRestoreBanner_ != nullptr && presetRestoreBanner_->isStyle())
    {
        presetRestoreBanner_->clearVisit();
        hidePresetRestoreBanner();
    }
}

void ModuleWorkspace::setActiveLayoutPresetId (int presetId) noexcept
{
    // Loading another layout or Workshop item may reuse the same ID and colours.
    discardStyleVisit();
    activeLayoutPresetId_ = presetId;
}

void ModuleWorkspace::showPresetRestoreBanner (const juce::String& switchedToName)
{
    if (minimalMode_ || ! onRestorePrePresetLayoutClicked
        || ! onCanRestorePrePresetLayout || ! onCanRestorePrePresetLayout())
        return;
    ensureRestoreBanner().setContent (PresetRestoreBanner::Mode::restorePrePreset, switchedToName, {});
    presentRestoreBanner (8500);
}

void ModuleWorkspace::showShortCodeImportBanner (const juce::String& previewSummary,
                                                 const juce::String& canonicalToken)
{
    if (minimalMode_ || canonicalToken.trim().isEmpty())
        return;

    toastTimer_.stopTimer();
    toastText_.clear();
    toastStartMs_ = 0;
    ensureRestoreBanner().setContent (PresetRestoreBanner::Mode::importShortCode, previewSummary, canonicalToken);
    presentRestoreBanner (12000);
}

bool ModuleWorkspace::isPresetBannerHovered() const noexcept
{
    return isPresetRestoreBannerVisible() && presetRestoreBanner_->canStep()
        && presetRestoreBanner_->isMouseOverOrDragging (true);
}

void ModuleWorkspace::hidePresetRestoreBanner()
{
    presetRestoreBannerTimer_.stopTimer();
    if (presetRestoreBanner_ != nullptr && presetRestoreBanner_->isVisible())
    {
        const auto dirty = presetRestoreBanner_->getBounds();
        // Dismissal and timeout leave the last visit available in the Style menu.
        presetRestoreBanner_->setVisible (false);
        repaint (dirty.expanded (4));
    }
}

bool ModuleWorkspace::isPresetRestoreBannerVisible() const noexcept
{
    return presetRestoreBanner_ != nullptr && presetRestoreBanner_->isVisible();
}

juce::Rectangle<int> ModuleWorkspace::visiblePresetBannerBounds() const
{
    if (isPresetRestoreBannerVisible() && presetRestoreBanner_->shouldDraw())
        return presetRestoreBanner_->plate().translated (presetRestoreBanner_->getX(), presetRestoreBanner_->getY());
    return {};
}

bool ModuleWorkspace::isShortCodeImportBannerVisible() const noexcept
{
    return presetRestoreBanner_ != nullptr
        && presetRestoreBanner_->isVisible()
        && presetRestoreBanner_->getMode() == PresetRestoreBanner::Mode::importShortCode;
}

void ModuleWorkspace::setHideRestoreBannerForCapture (bool hide) noexcept
{
    if (hideRestoreBannerForCapture_ != hide)
    {
        hideRestoreBannerForCapture_ = hide;
        if (presetRestoreBanner_ != nullptr)
            if (auto* cache = presetRestoreBanner_->getCachedComponentImage())
                cache->invalidateAll();
    }
}

void ModuleWorkspace::layoutPresetRestoreBanner()
{
    if (presetRestoreBanner_ == nullptr || ! presetRestoreBanner_->isVisible())
        return;

    auto canvas = getCanvasArea();
    // The picker is a separate, always-on-top desktop window. Treat its
    // intersection as occupied, including when it is anchored to the title.
    if (quickStylePicker_ != nullptr && quickStylePicker_->isVisible() && presetRestoreBanner_->isStyle())
    {
        const auto strip = getLocalArea (quickStylePicker_.getComponent(), quickStylePicker_->getLocalBounds());
        if (strip.intersects (canvas))
        {
            const auto above = canvas.withBottom (strip.getY());
            const auto below = canvas.withTop (strip.getBottom());
            canvas = above.getHeight() >= below.getHeight() ? above : below;
        }
    }
    if (canvas.getWidth() < PinkXP::ui (160) || canvas.getHeight() < PinkXP::ui (44))
    {
        presetRestoreBanner_->setBounds ({});
        return;
    }

    const int w = juce::jmin (PinkXP::ui (472), canvas.getWidth() - PinkXP::ui (6));
    const int h = juce::jmin (canvas.getHeight() - PinkXP::ui (6),
                              PinkXP::ui (w < PinkXP::ui (300) ? 90 : 70));
    const int x = canvas.getCentreX() - w / 2;

    // Prefer any unobstructed empty horizontal band across canvas (e.g. 9:16 open center cutout)
    // so zero module frames/controls are overlapped; otherwise fall back to top-center below titlebar.
    int y = canvas.getY() + PinkXP::ui (24);
    const int minBandH = h + PinkXP::ui (8);
    std::vector<std::pair<int, int>> intervals;
    intervals.reserve ((size_t) modules.size());
    for (auto* m : modules)
    {
        if (m == nullptr || ! m->isVisible() || m->getModuleType() == ModuleType::virtuPet)
            continue;
        const int top    = juce::jmax (canvas.getY(), m->getY());
        const int bottom = juce::jmin (canvas.getBottom(), m->getBottom());
        if (bottom > top)
            intervals.emplace_back (top, bottom);
    }

    if (! intervals.empty())
    {
        std::sort (intervals.begin(), intervals.end());
        std::vector<std::pair<int, int>> merged;
        merged.reserve (intervals.size());
        for (const auto& iv : intervals)
        {
            if (merged.empty() || iv.first > merged.back().second)
                merged.push_back (iv);
            else
                merged.back().second = juce::jmax (merged.back().second, iv.second);
        }

        int foundGapTop = -1;
        if (merged.front().first - canvas.getY() >= minBandH)
        {
            foundGapTop = canvas.getY();
        }
        else
        {
            for (size_t i = 0; i + 1 < merged.size(); ++i)
            {
                const int gapTop    = merged[i].second;
                const int gapBottom = merged[i + 1].first;
                if (gapBottom - gapTop >= minBandH)
                {
                    foundGapTop = gapTop;
                    break;
                }
            }
            if (foundGapTop < 0 && canvas.getBottom() - merged.back().second >= minBandH)
                foundGapTop = merged.back().second;
        }

        if (foundGapTop >= 0)
            y = foundGapTop + PinkXP::ui (6);
    }

    if (y + h > canvas.getBottom() - PinkXP::ui (4))
        y = juce::jmax (canvas.getY() + PinkXP::ui (4), canvas.getBottom() - h - PinkXP::ui (4));
    presetRestoreBanner_->setBounds (x, y, w, h);
}

void ModuleWorkspace::resolveCanvasRowOverlaps (bool forceAllRows)
{
    const auto canvas = getCanvasArea();
    if (minimalMode_ || canvas.getWidth() <= 0 || canvas.getHeight() <= 0)
        return;

    bool anyChanged = false;
    std::vector<ModulePanel*> eligible;
    std::vector<juce::Rectangle<int>> rects;
    eligible.reserve ((size_t) modules.size());
    rects.reserve ((size_t) modules.size());

    for (auto* m : modules)
    {
        if (m == nullptr)
            continue;

        if (! m->isVisible() || m->usesCustomFramelessChrome()
            || m->getModuleType() == ModuleType::virtuPet
            || isModuleMaximized (*m))
        {
            auto b = m->getBounds();
            if (! m->usesCustomFramelessChrome())
            {
                if (b.getWidth()  > canvas.getWidth())  b.setWidth (canvas.getWidth());
                if (b.getHeight() > canvas.getHeight()) b.setHeight (canvas.getHeight());
            }
            if (b.getX() < canvas.getX())          b.setX (canvas.getX());
            if (b.getY() < canvas.getY())          b.setY (canvas.getY());
            if (b.getX() > canvas.getRight()  - 1) b.setX (juce::jmax (canvas.getX(), canvas.getRight()  - b.getWidth()));
            if (b.getY() > canvas.getBottom() - 1) b.setY (juce::jmax (canvas.getY(), canvas.getBottom() - b.getHeight()));
            if (b != m->getBounds())
            {
                m->setBounds (b);
                anyChanged = true;
            }
            continue;
        }

        auto b = m->getBounds();
        if (b.getX() < canvas.getX()) b.setX (canvas.getX());
        if (b.getY() < canvas.getY()) b.setY (canvas.getY());
        eligible.push_back (m);
        rects.push_back (b);
    }

    if (eligible.empty())
    {
        if (anyChanged && ! suspendNotifications && ! undoSuspended_)
            syncUndoBaseline();
        return;
    }

    if (canvas.getWidth() < PinkXP::ui (120) || canvas.getHeight() < PinkXP::ui (64))
    {
        for (size_t i = 0; i < eligible.size(); ++i)
        {
            auto b = rects[i];
            if (b.getWidth()  > canvas.getWidth())  b.setWidth (canvas.getWidth());
            if (b.getHeight() > canvas.getHeight()) b.setHeight (canvas.getHeight());
            if (b.getX() > canvas.getRight()  - 1)  b.setX (juce::jmax (canvas.getX(), canvas.getRight()  - b.getWidth()));
            if (b.getY() > canvas.getBottom() - 1)  b.setY (juce::jmax (canvas.getY(), canvas.getBottom() - b.getHeight()));
            if (b != eligible[i]->getBounds())
            {
                eligible[i]->setBounds (b);
                anyChanged = true;
            }
        }
        if (anyChanged && ! suspendNotifications && ! undoSuspended_)
            syncUndoBaseline();
        return;
    }

    // 1) Group eligible modules into horizontal row bands by titlebar Y proximity
    std::vector<int> order (eligible.size());
    for (size_t i = 0; i < order.size(); ++i)
        order[i] = (int) i;

    std::sort (order.begin(), order.end(), [&] (int a, int b)
    {
        if (rects[(size_t) a].getY() != rects[(size_t) b].getY())
            return rects[(size_t) a].getY() < rects[(size_t) b].getY();
        if (rects[(size_t) a].getX() != rects[(size_t) b].getX())
            return rects[(size_t) a].getX() < rects[(size_t) b].getX();
        return a < b;
    });

    struct RowBand
    {
        int anchorY = 0;
        std::vector<int> indices;
    };
    const int rowBandTol = juce::jmax (12, PinkXP::ui (22));
    std::vector<RowBand> rows;
    for (int idx : order)
    {
        const int y = rects[(size_t) idx].getY();
        if (rows.empty() || std::abs (y - rows.back().anchorY) >= rowBandTol)
            rows.push_back ({ y, { idx } });
        else
            rows.back().indices.push_back (idx);
    }

    auto effMinWidth = [&] (int idx) -> int
    {
        // Titlebar [⚙][-][×] buttons (~60px) + readable title require >= 96px minimum width when side-by-side
        const int rawMin = juce::jmax (PinkXP::ui (96), eligible[(size_t) idx]->getMinWidth());
        return juce::jmin (canvas.getWidth(), rawMin);
    };

    auto packSubRowAcrossCanvas = [&] (const std::vector<int>& sub)
    {
        if (sub.empty())
            return;
        if (sub.size() == 1)
        {
            const int idx = sub[0];
            rects[(size_t) idx].setX (canvas.getX());
            rects[(size_t) idx].setWidth (canvas.getWidth());
            return;
        }

        int sumMin = 0;
        double sumExtra = 0.0;
        std::vector<int> minWs (sub.size());
        std::vector<double> extras (sub.size());
        for (size_t j = 0; j < sub.size(); ++j)
        {
            minWs[j]  = effMinWidth (sub[j]);
            sumMin   += minWs[j];
            extras[j] = (double) juce::jmax (0, rects[(size_t) sub[j]].getWidth() - minWs[j]);
            sumExtra += extras[j];
        }

        int curX = canvas.getX();
        int remAvail = canvas.getWidth();
        int remMin   = sumMin;
        double remExtra = sumExtra;

        for (size_t j = 0; j < sub.size(); ++j)
        {
            const int idx = sub[j];
            int w = remAvail;
            if (j + 1 < sub.size())
            {
                const int slack = juce::jmax (0, remAvail - remMin);
                const double frac = (remExtra > 0.5)
                                        ? (extras[j] / remExtra)
                                        : (1.0 / (double) (sub.size() - j));
                const int rawW = minWs[j] + juce::roundToInt ((double) slack * frac);
                const int snappedW = ((rawW + 4) / 8) * 8;
                const int maxAllowed = juce::jmax (minWs[j], remAvail - (remMin - minWs[j]));
                w = juce::jlimit (minWs[j], maxAllowed, snappedW);
            }
            rects[(size_t) idx].setX (curX);
            rects[(size_t) idx].setWidth (w);
            curX     += w;
            remAvail -= w;
            remMin   -= minWs[j];
            remExtra -= extras[j];
        }
    };

    // 2) Resolve horizontal overflow / peer titlebar overlap per row band (shrinking proportionally or wrapping cleanly)
    for (size_t rIdx = 0; rIdx < rows.size(); ++rIdx)
    {
        auto& row = rows[rIdx];
        std::sort (row.indices.begin(), row.indices.end(), [&] (int a, int b)
        {
            if (rects[(size_t) a].getX() != rects[(size_t) b].getX())
                return rects[(size_t) a].getX() < rects[(size_t) b].getX();
            if (rects[(size_t) a].getRight() != rects[(size_t) b].getRight())
                return rects[(size_t) a].getRight() < rects[(size_t) b].getRight();
            return a < b;
        });

        bool rowOverflowsX = false;
        bool rowHasPeerOverlap = false;
        for (size_t j = 0; j < row.indices.size(); ++j)
        {
            const auto& rc = rects[(size_t) row.indices[j]];
            if (rc.getRight() > canvas.getRight())
                rowOverflowsX = true;
            if (j > 0 && rects[(size_t) row.indices[j - 1]].getRight() > rc.getX())
                rowHasPeerOverlap = true;
        }

        if (! rowOverflowsX && ! (forceAllRows && rowHasPeerOverlap))
            continue;

        if (row.indices.size() == 1)
        {
            auto& rc = rects[(size_t) row.indices[0]];
            if (rc.getWidth() > canvas.getWidth())
            {
                rc.setX (canvas.getX());
                rc.setWidth (canvas.getWidth());
            }
            else if (rc.getRight() > canvas.getRight())
            {
                rc.setX (juce::jmax (canvas.getX(), canvas.getRight() - rc.getWidth()));
            }
            continue;
        }

        int sumMinW = 0;
        for (int idx : row.indices)
            sumMinW += effMinWidth (idx);

        if (sumMinW <= canvas.getWidth())
        {
            packSubRowAcrossCanvas (row.indices);
        }
        else
        {
            // Total minimum widths exceed canvas width: pack greedy non-overlapping sub-rows and wrap below!
            std::vector<std::vector<int>> subRows;
            int curSum = 0;
            for (int idx : row.indices)
            {
                const int mw = effMinWidth (idx);
                if (subRows.empty() || curSum + mw > canvas.getWidth())
                {
                    subRows.push_back ({ idx });
                    curSum = mw;
                }
                else
                {
                    subRows.back().push_back (idx);
                    curSum += mw;
                }
            }

            int origRowTop = rects[(size_t) row.indices[0]].getY();
            int origRowBottom = rects[(size_t) row.indices[0]].getBottom();
            for (int idx : row.indices)
            {
                origRowTop    = juce::jmin (origRowTop,    rects[(size_t) idx].getY());
                origRowBottom = juce::jmax (origRowBottom, rects[(size_t) idx].getBottom());
            }

            int curTopY = origRowTop;
            for (size_t s = 0; s < subRows.size(); ++s)
            {
                packSubRowAcrossCanvas (subRows[s]);
                int subH = 0;
                for (int idx : subRows[s])
                    subH = juce::jmax (subH, juce::jmax (eligible[(size_t) idx]->getMinHeight(),
                                                         rects[(size_t) idx].getHeight()));
                for (int idx : subRows[s])
                {
                    rects[(size_t) idx].setY (curTopY);
                    rects[(size_t) idx].setHeight (subH);
                }
                curTopY += subH;
            }

            const int addedH = juce::jmax (0, curTopY - origRowBottom);
            if (addedH > 0)
            {
                for (size_t nextR = rIdx + 1; nextR < rows.size(); ++nextR)
                {
                    rows[nextR].anchorY += addedH;
                    for (int idx : rows[nextR].indices)
                        rects[(size_t) idx].setY (rects[(size_t) idx].getY() + addedH);
                }
            }
        }
    }

    // 3) Resolve vertical overflow when maxBottom exceeds canvas.getBottom()
    //    Scales vertical bands proportionally (preserving any intentional center cutout gap such as 9:16 16:9 cutout)
    //    and enforces non-overlapping band order so shrinking a tall 9:16 window never slides bottom rows onto middle rows!
    int maxBottom = canvas.getY();
    for (const auto& rc : rects)
        maxBottom = juce::jmax (maxBottom, rc.getBottom());

    if (maxBottom > canvas.getBottom())
    {
        std::sort (order.begin(), order.end(), [&] (int a, int b)
        {
            if (rects[(size_t) a].getY() != rects[(size_t) b].getY())
                return rects[(size_t) a].getY() < rects[(size_t) b].getY();
            return a < b;
        });

        struct VBand
        {
            int origY0 = 0;
            int origY1 = 0;
            int minH   = 64;
            int newY0  = 0;
            int newY1  = 0;
            std::vector<int> indices;
        };
        const int vTol = juce::jmax (8, PinkXP::ui (12));
        std::vector<VBand> vBands;
        for (int idx : order)
        {
            const auto& rc = rects[(size_t) idx];
            const int mh = juce::jmin (canvas.getHeight(), juce::jmax (PinkXP::ui (56), eligible[(size_t) idx]->getMinHeight()));
            if (vBands.empty() || std::abs (rc.getY() - vBands.back().origY0) >= vTol)
            {
                vBands.push_back ({ rc.getY(), rc.getBottom(), mh, 0, 0, { idx } });
            }
            else
            {
                auto& vb = vBands.back();
                vb.origY0 = juce::jmin (vb.origY0, rc.getY());
                vb.origY1 = juce::jmax (vb.origY1, rc.getBottom());
                vb.minH   = juce::jmax (vb.minH, mh);
                vb.indices.push_back (idx);
            }
        }

        const int totalSpan = juce::jmax (1, maxBottom - canvas.getY());
        const double scaleY = (double) canvas.getHeight() / (double) totalSpan;
        auto mapSnapY = [&] (int y, bool isLastBottom) -> int
        {
            if (isLastBottom && y >= maxBottom)
                return canvas.getBottom();
            if (y <= canvas.getY())
                return canvas.getY();
            const int rel = juce::roundToInt ((double) (y - canvas.getY()) * scaleY);
            const int snapped = ((rel + 4) / 8) * 8;
            return juce::jlimit (canvas.getY(), canvas.getBottom(), canvas.getY() + snapped);
        };

        int prevBottom = canvas.getY();
        for (size_t b = 0; b < vBands.size(); ++b)
        {
            auto& vb = vBands[b];
            const bool isLast = (b + 1 == vBands.size());
            int y0 = juce::jmax (prevBottom, mapSnapY (vb.origY0, false));
            int y1 = mapSnapY (vb.origY1, isLast);
            if (y1 - y0 < vb.minH)
                y1 = y0 + vb.minH;
            vb.newY0 = y0;
            vb.newY1 = y1;
            prevBottom = y1;
        }

        // If minH expansion pushed the final band past canvas.getBottom(), squeeze inter-band empty gaps first,
        // then squeeze band heights above minH if needed, and finally clamp within canvas.
        int overflowY = vBands.back().newY1 - canvas.getBottom();
        if (overflowY > 0 && vBands.size() >= 2)
        {
            int totalGap = juce::jmax (0, vBands[0].newY0 - canvas.getY());
            for (size_t b = 1; b < vBands.size(); ++b)
                totalGap += juce::jmax (0, vBands[b].newY0 - vBands[b - 1].newY1);

            if (totalGap > 0)
            {
                const int cutTotal = juce::jmin (overflowY, totalGap);
                int shifted = 0;
                const int g0 = juce::jmax (0, vBands[0].newY0 - canvas.getY());
                if (g0 > 0)
                    shifted += juce::roundToInt ((double) cutTotal * (double) g0 / (double) totalGap);
                vBands[0].newY0 -= shifted;
                vBands[0].newY1 -= shifted;

                int remCut = cutTotal - shifted;
                int remGap = totalGap - g0;
                for (size_t b = 1; b < vBands.size(); ++b)
                {
                    const int gb = juce::jmax (0, (vBands[b].newY0 - shifted) - vBands[b - 1].newY1);
                    int take = 0;
                    if (gb > 0 && remGap > 0)
                        take = (b + 1 == vBands.size()) ? juce::jmin (gb, remCut)
                                                        : juce::jmin (gb, juce::roundToInt ((double) remCut * (double) gb / (double) remGap));
                    shifted += take;
                    remCut  -= take;
                    remGap  -= gb;
                    vBands[b].newY0 -= shifted;
                    vBands[b].newY1 -= shifted;
                }
            }
            overflowY = vBands.back().newY1 - canvas.getBottom();
        }

        if (overflowY > 0)
        {
            // Squeeze any extra height above minH across bands from bottom to top
            for (int b = (int) vBands.size() - 1; b >= 0 && overflowY > 0; --b)
            {
                auto& vb = vBands[(size_t) b];
                const int extraH = juce::jmax (0, (vb.newY1 - vb.newY0) - vb.minH);
                if (extraH > 0)
                {
                    const int shrink = juce::jmin (extraH, overflowY);
                    vb.newY1 -= shrink;
                    for (size_t nb = (size_t) b + 1; nb < vBands.size(); ++nb)
                    {
                        vBands[nb].newY0 -= shrink;
                        vBands[nb].newY1 -= shrink;
                    }
                    overflowY -= shrink;
                }
            }
        }

        for (const auto& vb : vBands)
        {
            int y0 = juce::jlimit (canvas.getY(), canvas.getBottom(), vb.newY0);
            int h  = juce::jmin (canvas.getHeight(), juce::jmax (PinkXP::ui (36), vb.newY1 - vb.newY0));
            if (y0 + h > canvas.getBottom())
                y0 = juce::jmax (canvas.getY(), canvas.getBottom() - h);
            for (int idx : vb.indices)
            {
                rects[(size_t) idx].setY (y0);
                rects[(size_t) idx].setHeight (h);
            }
        }
    }

    for (size_t i = 0; i < eligible.size(); ++i)
    {
        if (rects[i] != eligible[i]->getBounds())
        {
            eligible[i]->setBounds (rects[i]);
            anyChanged = true;
        }
    }

    if (anyChanged && ! suspendNotifications && ! undoSuspended_)
        syncUndoBaseline();

    captureResizeReference();
}

void ModuleWorkspace::invalidateResizeReference() noexcept
{
    resizeRef_.valid = false;
    resizeRef_.refCanvas = {};
    resizeRef_.lastAppliedCanvas = {};
    resizeRef_.refBounds.clear();
    resizeRef_.lastAppliedBounds.clear();
}

void ModuleWorkspace::captureResizeReference()
{
    const auto canvas = getCanvasArea();
    if (minimalMode_ || canvas.getWidth() < PinkXP::ui (120) || canvas.getHeight() < PinkXP::ui (64))
    {
        invalidateResizeReference();
        return;
    }

    int maxRight  = canvas.getRight();
    int maxBottom = canvas.getBottom();
    resizeRef_.refBounds.clear();
    resizeRef_.lastAppliedBounds.clear();

    for (auto* m : modules)
    {
        if (m == nullptr || ! m->isVisible() || isModuleMaximized (*m))
            continue;
        const auto b = m->getBounds();
        resizeRef_.refBounds[m]         = b;
        resizeRef_.lastAppliedBounds[m] = b;
        maxRight  = juce::jmax (maxRight,  b.getRight());
        maxBottom = juce::jmax (maxBottom, b.getBottom());
    }

    resizeRef_.refCanvas         = { canvas.getX(), canvas.getY(),
                                     juce::jmax (1, maxRight  - canvas.getX()),
                                     juce::jmax (1, maxBottom - canvas.getY()) };
    resizeRef_.lastAppliedCanvas = canvas;
    resizeRef_.valid             = true;
}

void ModuleWorkspace::adaptModulesToCanvasResize()
{
    const auto canvas = getCanvasArea();
    if (minimalMode_ || canvas.getWidth() <= 0 || canvas.getHeight() <= 0)
        return;

    std::vector<ModulePanel*> eligible;
    eligible.reserve ((size_t) modules.size());
    for (auto* m : modules)
    {
        if (m == nullptr || ! m->isVisible() || isModuleMaximized (*m))
            continue;
        eligible.push_back (m);
    }

    if (eligible.empty())
    {
        resizeRef_.lastAppliedCanvas = canvas;
        return;
    }

    // 极小过渡画布保护（<120×64）：仅做边界夹紧且绝不覆写参考快照，避免污染用户布局
    if (canvas.getWidth() < PinkXP::ui (120) || canvas.getHeight() < PinkXP::ui (64))
    {
        // Hosts may briefly report thumbnail dimensions while closing a view.
        // Clamping children here also changes the bounds used by getState()
        // and would rebase the next resize on the collapsed rectangles.
        if (pluginHostMode_)
            return;

        bool tinyChanged = false;
        for (auto* m : eligible)
        {
            auto b = m->getBounds();
            if (! m->usesCustomFramelessChrome())
            {
                if (b.getWidth()  > canvas.getWidth())  b.setWidth  (canvas.getWidth());
                if (b.getHeight() > canvas.getHeight()) b.setHeight (canvas.getHeight());
            }
            if (b.getX() < canvas.getX())          b.setX (canvas.getX());
            if (b.getY() < canvas.getY())          b.setY (canvas.getY());
            if (b.getX() > canvas.getRight()  - 1) b.setX (juce::jmax (canvas.getX(), canvas.getRight()  - b.getWidth()));
            if (b.getY() > canvas.getBottom() - 1) b.setY (juce::jmax (canvas.getY(), canvas.getBottom() - b.getHeight()));
            if (b != m->getBounds())
            {
                m->setBounds (b);
                tinyChanged = true;
            }
        }
        if (tinyChanged)
        {
            if (PinkXP::isInteractiveWindowResizeActive())
                deferredResizeCommitPending_ = true;
            else if (! suspendNotifications && ! undoSuspended_)
                syncUndoBaseline();
        }
        return;
    }

    // 检测模块集合或坐标是否被外部代码直接修改（如单测/预设脚本直接调 m->setBounds），
    // 若发生变化则先以变更前的画布（或当前画布）重建参考快照，绝不用过期基线覆盖新布局。
    bool needRebaseline = (! resizeRef_.valid
                           || resizeRef_.refCanvas.getWidth() <= 0
                           || resizeRef_.refCanvas.getHeight() <= 0
                           || resizeRef_.refBounds.size() != eligible.size());
    if (! needRebaseline)
    {
        for (auto* m : eligible)
        {
            const auto it = resizeRef_.lastAppliedBounds.find (m);
            if (it == resizeRef_.lastAppliedBounds.end() || it->second != m->getBounds())
            {
                needRebaseline = true;
                break;
            }
        }
    }

    if (needRebaseline)
    {
        const bool hasPrevCanvas = (! resizeRef_.lastAppliedCanvas.isEmpty()
                                    && resizeRef_.lastAppliedCanvas.getWidth()  >= PinkXP::ui (120)
                                    && resizeRef_.lastAppliedCanvas.getHeight() >= PinkXP::ui (64));
        const auto baseCanvas = hasPrevCanvas ? resizeRef_.lastAppliedCanvas : canvas;
        int maxRight  = baseCanvas.getRight();
        int maxBottom = baseCanvas.getBottom();
        resizeRef_.refBounds.clear();
        resizeRef_.lastAppliedBounds.clear();
        for (auto* m : eligible)
        {
            const auto b = m->getBounds();
            resizeRef_.refBounds[m]         = b;
            resizeRef_.lastAppliedBounds[m] = b;
            maxRight  = juce::jmax (maxRight,  b.getRight());
            maxBottom = juce::jmax (maxBottom, b.getBottom());
        }
        resizeRef_.refCanvas         = { baseCanvas.getX(), baseCanvas.getY(),
                                         juce::jmax (1, maxRight  - baseCanvas.getX()),
                                         juce::jmax (1, maxBottom - baseCanvas.getY()) };
        resizeRef_.lastAppliedCanvas = baseCanvas;
        resizeRef_.valid             = true;
    }

    // 若画布尺寸未变且所有模块均已在画布内，直接跳过
    if (canvas == resizeRef_.lastAppliedCanvas && resizeRef_.refCanvas == canvas)
        return;

    std::vector<y2k::layout::ResponsiveItem> items;
    items.reserve (eligible.size());
    for (auto* m : eligible)
    {
        const auto refIt = resizeRef_.refBounds.find (m);
        const auto refRc = (refIt != resizeRef_.refBounds.end()) ? refIt->second : m->getBounds();
        const bool fixed = m->usesCustomFramelessChrome() || m->getModuleType() == ModuleType::virtuPet;
        y2k::layout::ResponsiveItem item;
        item.refBounds = refRc;
        item.fixedSize = fixed;
        item.minWidth  = fixed ? refRc.getWidth()  : juce::jmax (PinkXP::ui (80), m->getMinWidth());
        item.minHeight = fixed ? refRc.getHeight() : juce::jmax (PinkXP::ui (56), m->getMinHeight());
        items.push_back (item);
    }

    const auto solved = y2k::layout::solveResponsiveLayout (resizeRef_.refCanvas, canvas, items);

    bool anyChanged = false;
    resizeRef_.lastAppliedBounds.clear();
    for (size_t i = 0; i < eligible.size(); ++i)
    {
        auto* m = eligible[i];
        const auto nextRc = solved[i];
        resizeRef_.lastAppliedBounds[m] = nextRc;
        if (nextRc != m->getBounds())
        {
            m->setBounds (nextRc);
            anyChanged = true;
        }
    }
    resizeRef_.lastAppliedCanvas = canvas;

    if (anyChanged)
    {
        if (PinkXP::isInteractiveWindowResizeActive())
        {
            // 实时边界拖拽期绝不每帧序列化整棵 ValueTree（saveLayoutTree / XML），
            // 统一推迟到松手或停顿结算时一次性提交 Undo 基线与持久化。
            deferredResizeCommitPending_ = true;
        }
        else
        {
            if (! suspendNotifications && ! undoSuspended_)
                syncUndoBaseline();
            notifyLayoutChanged();
        }
    }
}

void ModuleWorkspace::setExplicitSwResizeActive (bool active) noexcept
{
    if (explicitSwResizeActive_ == active)
        return;

    explicitSwResizeActive_ = active;
    if (! active)
    {
        for (juce::Component* tbCtrl : {
                 static_cast<juce::Component*> (&audioSourceLabel),
                 static_cast<juce::Component*> (&audioSourceBox),
                 static_cast<juce::Component*> (&fpsLabel),
                 static_cast<juce::Component*> (&fpsBtn),
                 static_cast<juce::Component*> (&langBox),
                 static_cast<juce::Component*> (&workshopBtn_),
                 static_cast<juce::Component*> (&pluginViewBtn_),
                #if defined(Y2K_PETJAM_INTEGRATED)
                 static_cast<juce::Component*> (&petStorageBtn_),
                #endif
                 static_cast<juce::Component*> (&layoutPresetBox),
                 static_cast<juce::Component*> (&wallpaperBtn),
                 static_cast<juce::Component*> (&stickBtn),
                 static_cast<juce::Component*> (&stickExitBtn),
                 static_cast<juce::Component*> (&stickToggleBtn),
                 static_cast<juce::Component*> (&toolbarOverflowBtn),
                 static_cast<juce::Component*> (&shareCardBtn),
                 static_cast<juce::Component*> (&gainBtn),
                 static_cast<juce::Component*> (&hideBtn) })
        {
            if (auto* ci = tbCtrl->getCachedComponentImage())
                ci->releaseResources();
        }
        for (auto* m : modules)
            if (m != nullptr)
                m->clearLiveResizeSprites();
    }
}

bool ModuleWorkspace::hasOpaqueBottomToolbar() const noexcept
{
    return ! minimalMode_
        && isToolbarShown()
        && ! PinkXP::isTransparentBackdrop()
        && toolbarBackdrop != nullptr
        && toolbarBackdrop->isVisible();
}

void ModuleWorkspace::onInteractiveWindowResizeEnded()
{
    setExplicitSwResizeActive (false);
    canvasBgCacheDirty = true;

    // 拖拽期跳过了 Waveform/Spectrogram 的历史缓冲重建，松手后按最终精确像素一次性补建
    for (auto* m : modules)
    {
        if (m == nullptr || ! m->isVisible())
            continue;
        const auto mt = m->getModuleType();
        if (mt == ModuleType::waveform || mt == ModuleType::spectrogram)
            m->resized();
    }

    if (deferredResizeCommitPending_)
    {
        deferredResizeCommitPending_ = false;
        if (! suspendNotifications && ! undoSuspended_)
            syncUndoBaseline();
        notifyLayoutChanged();
    }

    repaint();
}

juce::StringArray ModuleWorkspace::getActiveModuleDisplayNames() const
{
    std::vector<const ModulePanel*> visible;
    visible.reserve ((size_t) modules.size());
    for (auto* m : modules)
        if (m != nullptr && m->isVisible())
            visible.push_back (m);

    std::stable_sort (visible.begin(), visible.end(), [] (const ModulePanel* a, const ModulePanel* b)
    {
        const int dy = a->getY() - b->getY();
        if (std::abs (dy) > 24)
            return a->getY() < b->getY();
        return a->getX() < b->getX();
    });

    juce::StringArray names;
    for (const auto* m : visible)
    {
        const auto name = getModuleDisplayName (m->getModuleType()).trim();
        if (name.isNotEmpty() && ! names.contains (name))
            names.add (name);
    }
    return names;
}
