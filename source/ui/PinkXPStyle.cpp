#include "source/ui/LiquidGlass.h"
#include "source/ui/PinkXPStyle.h"
#include "source/ui/AcidMetal.h"
#include "source/ui/PixelDesktop.h"
#include "source/ui/Paper.h"
#include "source/ui/SignalChrome.h"
#include "source/ui/SkinCraft.h"
#include "source/ui/MillenniumGlyphs.h"
#include "source/ui/DevicePanel.h"
#include "source/ui/modules/MillenniumModuleIcons.h"
#include "source/ui/UiPrefs.h"
#include "source/steam/Y2KAchievements.h"
#include <Y2KmeterAssets.h>
#include "Y2KSkinFontData.h"
#include "source/i18n/Localisation.h"
#include "source/perf/PerformanceCounterSystem.h"
#include "source/ui/palette/PaletteGenerator.h"
#include "source/ui/palette/SkinPalettes.h"
#include "source/Y2KLogging.h"
#include "source/diag/Y2KDiagLog.h"
#include "source/ui/WindowsFullScreenGuard.h"

// 全屏菜单宿主判定需要识别"哪一层是 OpenGL 渲染表面宿主"
//   （Editor 在构造末尾 openGLContext.attachTo(*this)）。
#include <juce_opengl/juce_opengl.h>

#include <unordered_map>
#include <algorithm>
#include <iterator>
#include <map>
#include <tuple>
#include <atomic>
#include <cmath>
#include <cstring>

// ==========================================================
// PinkXPStyle.cpp —— 像素风配色/绘制/LookAndFeel 的实现
// ==========================================================

// 前向声明：syncPinkXPColours 的完整定义在文件下方的匿名 namespace 里，
//   但 applyTheme 在它之前就需要调用它，这里先给一个局部声明供链接。
namespace
{
    void syncPinkXPColours (juce::LookAndFeel& lf);
}

// ==========================================================
// 字体配置：按视觉风格（Skin）选英文字体；其它界面语言按语言包 @font 切换，
//   中文在非像素风格下改用 Noto Sans SC（见 loadActiveTypeface）
// ==========================================================
namespace PinkXP
{
    enum class ActiveFontKind { languagePack, skinLatin, skinCjk };
    static std::atomic<juce::uint32> nextFontGeneration { 0 };

    // The complete set of colour slots lives in one list for both directions.
    // Only the 32 resolved colours cross threads, never a mutable LookAndFeel.
    static auto paletteSlots()
    {
        return std::array {
            &pink50, &pink100, &pink200, &pink300, &pink400, &pink500, &pink600, &pink700,
            &hl, &face, &shdw, &dark, &ink, &sel, &selInk, &desktop, &desktop2, &content,
            &btnFace, &accent2, &chartAnchor, &danger, &warn, &ok,
            &chartRamp[0], &chartRamp[1], &chartRamp[2], &chartRamp[3],
            &chartRamp[4], &chartRamp[5], &chartRamp[6], &chartRamp[7]
        };
    }

    struct InstanceStyle final : juce::UICallbackContext
    {
        InstanceStyle()
        {
            // Capture the unbound defaults before the first editor can change
            // them. New instances must not inherit the current editor's colours.
            static const auto defaults = []
            {
                const auto slots = paletteSlots();
                decltype (colours) result;
                for (size_t i = 0; i < slots.size(); ++i)
                    result[i] = *slots[i];
                return result;
            }();
            colours = defaults;
        }
        void enter() override;
        void leave() override;

        void publish()
        {
            const auto slots = paletteSlots();
            const juce::SpinLock::ScopedLockType guard (paletteLock);
            for (size_t i = 0; i < slots.size(); ++i)
                colours[i] = *slots[i];
        }
        void bindPalette()
        {
            const auto slots = paletteSlots();
            const juce::SpinLock::ScopedLockType guard (paletteLock);
            for (size_t i = 0; i < slots.size(); ++i)
                *slots[i] = colours[i];
        }

        juce::SpinLock paletteLock;
        std::array<juce::Colour, std::tuple_size_v<decltype (paletteSlots())>> colours;
        std::unique_ptr<PinkXPLookAndFeel> lookAndFeel;
        std::atomic<bool> followIcon { y2k::prefs::getBool ("followThemeIcon", true) };
        juce::Typeface::Ptr typeface;
        SkinId             currentSkin        = SkinId::pixelClassic;
        int pixelVariant = 0, metalVariant = 0;
        bool variantChange = false;
        BackdropMode       backdropMode       = BackdropMode::normal;
        std::atomic<float> transparentOpacity { 1.0f };
        std::atomic<juce::uint32> styleEditGeneration { 1 };
        std::atomic<bool> themeLivePreviewActive { false };
        std::atomic<int>  interactiveWindowResizeDepth { 0 };
        float fontScale     = 1.0f;
        float minFontHeight = 0.0f;
        bool  fontMetricsLoaded = false;
        std::atomic<juce::uint32> fontGeneration { ++nextFontGeneration };
        juce::Typeface::Ptr symbolTypeface;
        juce::String        symbolTypefaceId;
        ActiveFontKind activeFontKind = ActiveFontKind::languagePack;
        SkinId         loadedFontSkin = SkinId::pixelClassic;
        juce::String   loadedFontId;
        std::atomic<bool> externalFont { false };
        float uiScale = 1.0f;
        bool stickDockActive = false;
        bool stickDockBottom = false;
        ThemeId currentThemeId = ThemeId::blackPink;
        juce::Colour customPrimary { 0xffec4d85 };
        juce::Colour customSecondary { 0xffffffff };
        y2kpal::ThemeSpec customSpec;
        juce::String customThemeName;
        Theme customTheme;
        PresetDecor presetDecor;
        Theme       decoratedPreset;
    };

    static thread_local InstanceStyle* boundStyle = nullptr;
    static InstanceStyle& instanceStyle()
    {
        if (boundStyle != nullptr) return *boundStyle;
        static InstanceStyle standalone;
        return standalone;
    }

    std::shared_ptr<juce::UICallbackContext> createInstanceStyle()
    {
        return std::make_shared<InstanceStyle>();
    }

    void InstanceStyle::enter() { boundStyle = this; bindPalette(); }
    void InstanceStyle::leave() { boundStyle = nullptr; instanceStyle().bindPalette(); }
    void syncRenderPalette() { if (boundStyle == nullptr) instanceStyle().bindPalette(); }

    static juce::SpinLock& activeTypefaceLock()
    {
        static auto& lk = *new juce::SpinLock();
        return lk;
    }

    // 外观代次（主题 / 皮肤 / 配色任一变化 +1）：整组件位图缓存据此整体失效。
    static std::atomic<juce::uint32> gAppearanceGeneration { 1 };

    // 当前语言字号换算（initCustomTypeface 时从 y2k::i18n 读取）

    // 英文 UI 字体（随风格）的 Typeface —— 装饰符号的渲染基底
    //   （SymbolGlyphs 用；releaseTypefaceCache 里与语言字体缓存一起释放）

    // 便签专用系统 CJK 字体缓存（macOS 显式绑定 Hiragino Sans GB 避开 PingFang SC；
    //   在 releaseTypefaceCache 中与其它 Typeface 一同释放，避免静态析构崩溃）
    static juce::Typeface::Ptr gNoteTypeface;
    static juce::Typeface::Ptr gNoteBoldTypeface;
    static juce::Typeface::Ptr gNoteItalicTypeface;
    static juce::Typeface::Ptr gNoteBoldItalicTypeface;
    static juce::Typeface::Ptr gInfinityTypeface;

    // loadActiveTypeface 缓存：fontId → Typeface（同一字体只解析一次；
    //   中文像素字体 12 MB，重复 createSystemTypefaceFor 代价很高；
    //   跨 UI 线程与 OpenGL 渲染线程访问，由 typefaceCacheLock() 同步保护）
    static juce::CriticalSection& typefaceCacheLock()
    {
        static auto& lk = *new juce::CriticalSection();
        return lk;
    }
    static std::vector<std::pair<juce::String, juce::Typeface::Ptr>> gTypefaceCache;

    // ---- 风格字体表 ----
    //   scale：在语言包 @fontScale 之上再乘的字号系数 —— UI 尺寸按 Silkscreen
    //   调校，换字体后用它把视觉字高拉回接近（Silkscreen = 1.0，零回归）。
    //   Chinese display subsets are only used for short labels. Body text
    //   and user names always have a full face to fall back to.
    enum class ChineseFace { pixel, sans, condensed, round, tech };
    struct SkinFontSpec
    {
        const char* id;
        const char* data;
        int         size;
        float       scale;
        ChineseFace chinese;
    };

    static SkinFontSpec skinFontSpec (SkinId s) noexcept
    {
        using namespace Y2KSkinFontData;
        using C = ChineseFace;
        switch (s)
        {
            case SkinId::blueberryMD: return { "display:Audiowide", Audiowide_ttf, Audiowide_ttfSize, .90f, C::condensed };
            case SkinId::airPop:      return { "display:Audiowide", Audiowide_ttf, Audiowide_ttfSize, .90f, C::round };
            case SkinId::redline:     return { "skin:Exo2",     Exo2_ttf,     Exo2_ttfSize,     .98f, C::tech };
            case SkinId::dolphinDeck: return { "skin:Orbitron", Orbitron_ttf, Orbitron_ttfSize, .86f, C::tech };
            case SkinId::miniDV:      return { "skin:Inter",    Inter_ttf,    Inter_ttfSize,   1.00f, C::condensed };
            case SkinId::midnightVCD: return { "skin:VT323",    VT323_ttf,    VT323_ttfSize,   1.30f, C::pixel };
            case SkinId::purikura:    return { "skin:Nunito",   Nunito_ttf,   Nunito_ttfSize,  1.07f, C::round };
            case SkinId::basementRave:return { "display:Barlow", BarlowSemiCondensed_ttf, BarlowSemiCondensed_ttfSize, 1.04f, C::condensed };
            case SkinId::flipPhone:   return skinFontSpec (SkinId::pixelClassic);
            case SkinId::chrome:      return { "skin:Exo2",     Exo2_ttf,     Exo2_ttfSize,    0.95f, C::condensed };
            case SkinId::modern:
            case SkinId::fluent:      return { "skin:Inter",    Inter_ttf,    Inter_ttfSize,   1.00f, C::sans };
            case SkinId::glass:       return { "skin:Nunito",   Nunito_ttf,   Nunito_ttfSize,  1.02f, C::round };
            case SkinId::neon:        return { "skin:Orbitron", Orbitron_ttf, Orbitron_ttfSize, .86f, C::tech };
            case SkinId::crt:         return { "skin:VT323",    VT323_ttf,    VT323_ttfSize,   1.30f, C::pixel };
            case SkinId::greenScreen:
                return (instanceStyle().currentSkin != SkinId::greenScreen)
                           ? skinFontSpec (instanceStyle().currentSkin)
                           : SkinFontSpec { "skin:Inter", Inter_ttf, Inter_ttfSize, 1.00f, C::sans };
            case SkinId::pixelClassic:
            case SkinId::pinkXP:
            default:
                return { "builtin:Silkscreen", Y2KmeterAssets::SilkscreenRegular_ttf,
                         Y2KmeterAssets::SilkscreenRegular_ttfSize, 1.0f, C::pixel };
        }
    }

    // 非像素风格的中文字体（Noto Sans SC Regular）：
    //   CJK 字面约占 Font 高度（ascent+descent = 1.448em）的 63%，比像素字
    //   （@fontScale 0.85 后约 77%）小，这里放大回接近的视觉字高；
    //   矢量字体小字号依然清晰，最小字号只做轻度兜底。
    static constexpr float kCjkSkinFontScale     = 1.12f;
    static constexpr float kCjkSkinMinFontHeight = 10.0f;
    static constexpr const char* kCjkSkinFontId  = "skin:NotoSansSC";


    struct FontChoice
    {
        const void*    data = nullptr;
        size_t         size = 0;
        juce::String   id;
        ActiveFontKind kind = ActiveFontKind::skinLatin;
    };


    static bool currentLanguageIsChinese()
    {
        return y2k::i18n::getCurrentLanguageCode().startsWithIgnoreCase ("zh");
    }

    // "当前风格 + 当前语言"应使用的字体
    static FontChoice chooseActiveFont()
    {
        FontChoice c;
        const auto spec = skinFontSpec (instanceStyle().currentSkin);

        if (y2k::i18n::getCurrentFontData (c.data, c.size, c.id))
        {
            c.kind = ActiveFontKind::languagePack;
            // An explicit @font path in a custom language pack takes priority.
            if (isMillenniumSkin (instanceStyle().currentSkin) && c.id.startsWith ("file:")) return c;
            if (spec.chinese != ChineseFace::pixel && currentLanguageIsChinese())
            {
                c.data = Y2KSkinFontData::NotoSansSC_otf;
                c.size = (size_t) Y2KSkinFontData::NotoSansSC_otfSize;
                c.id   = kCjkSkinFontId;
                c.kind = ActiveFontKind::skinCjk;
            }
            return c;
        }

        c.data = spec.data;
        c.size = (size_t) spec.size;
        c.id   = spec.id;
        c.kind = ActiveFontKind::skinLatin;
        return c;
    }

    static void refreshFontMetricsFromLanguage()
    {
        const auto& lang = y2k::i18n::getCurrentLanguage();
        const float langScale = lang.fontScale > 0.0f ? lang.fontScale : 1.0f;

        switch (instanceStyle().activeFontKind)
        {
            case ActiveFontKind::skinCjk:
                instanceStyle().fontScale     = kCjkSkinFontScale;
                instanceStyle().minFontHeight = kCjkSkinMinFontHeight;
                break;

            case ActiveFontKind::skinLatin:
                // 英文字体：语言包换算 × 风格字号系数（像素复古 = 1.0，与旧版一致）
                instanceStyle().fontScale     = langScale * skinFontSpec (instanceStyle().loadedFontSkin).scale;
                instanceStyle().minFontHeight = lang.minFontHeight;
                break;

            case ActiveFontKind::languagePack:
            default:
                instanceStyle().fontScale     = langScale;
                instanceStyle().minFontHeight = lang.minFontHeight;
                break;
        }
        instanceStyle().fontMetricsLoaded = true;
    }

    namespace
    {
        constexpr const char* kFollowThemeIcon = "followThemeIcon";

        std::atomic<bool>& followThemeIconPreference()
        {
            return instanceStyle().followIcon;
        }

        void displayThemeIcons (bool follow)
        {
            if (followThemeIconPreference().exchange (follow, std::memory_order_relaxed) == follow)
                return;
            ++instanceStyle().styleEditGeneration;
            // Redraw title artwork without restarting GL trails or MilkDrop.
            const juce::ScopedValueSetter<bool> changingVariant (instanceStyle().variantChange, true);
            notifyThemeSubscribers();
        }

        bool legacyThemeUsesDefaultIcon()
        {
            if (! isCustomThemeActive())
            {
                const auto decor = getPresetDecor();
                return ! decor.active || decor.id != getCurrentThemeId() || decor.titleIconIndex < 0;
            }

            // Old colour codes always contained an icon, even if the user only
            // moved the hue slider. Detect an icon-only edit (including icon 0)
            // before looking for the original desktop decoration.
            const auto spec = getCurrentThemeSpec();
            auto withoutIcon = spec;
            bool inherited = false;
            for (const auto& preset : y2kpal::getBuiltinPresetSpecs())
            {
                const auto& base = preset.spec;
                withoutIcon.titleIcon = base.titleIcon;
                if (withoutIcon.canonicalEquals (base))
                    return spec.titleIcon == base.titleIcon;
                inherited |= spec.pattern == base.pattern && spec.patternTint == base.patternTint
                          && spec.titleIcon == base.titleIcon;
            }
            return inherited || spec.titleIcon == y2kpal::ThemeSpec{}.titleIcon;
        }
    }

    bool followsThemeIcon()
    {
        return followThemeIconPreference().load (std::memory_order_relaxed);
    }

    void setFollowsThemeIcon (bool follow)
    {
        y2k::prefs::setBool (kFollowThemeIcon, follow);
        displayThemeIcons (follow);
    }

    void restoreThemeIconMode (int savedMode, bool localStartup)
    {
        if (savedMode == 0 || savedMode == 1)
            return displayThemeIcons (savedMode == 1);

        // Builds preceding the per-preset field wrote a preference only after
        // a manual click. Imports must not read or alter that machine preference.
        if (localStartup)
        {
            const auto old = y2k::prefs::getString (kFollowThemeIcon, {});
            if (old.isNotEmpty())
                return displayThemeIcons (old == "1" || old.equalsIgnoreCase ("true"));
        }
        displayThemeIcons (legacyThemeUsesDefaultIcon());
    }

    void initCustomTypeface(juce::Typeface::Ptr ptr)
    {
        // Read the file on UI setup, before any GL paint callback needs the preference.
        (void) followsThemeIcon();
        {
            const juce::SpinLock::ScopedLockType sl (activeTypefaceLock());
            instanceStyle().typeface = ptr;
            refreshFontMetricsFromLanguage();
            instanceStyle().fontGeneration = ++nextFontGeneration;
        }

        // 全平台字体一致性注入：
        //   让所有走 JUCE 默认字体路径的控件（未显式 setFont 的 Label/Menu 等）
        //   也统一使用自定义 Typeface。macOS 下若不注入会回退系统字体；Windows
        //   下同样收益（彻底避免 JUCE 8 新字体栈在某些控件上回退到系统字体）。
        if (boundStyle == nullptr)
            juce::LookAndFeel::getDefaultLookAndFeel().setDefaultSansSerifTypeface (ptr);

        // 主界面实际使用的是 PinkXPLookAndFeel，需同步注入同一 Typeface；
        // 否则会出现"弹窗字体已变更，但主界面仍回退系统字体"的不一致。
        getPinkXPLookAndFeel().setDefaultSansSerifTypeface (ptr);

        // Clear JUCE's internal typeface cache AFTER updating default sans-serif typeface
        // so implicit lookups (getNoteFont, tooltips, dialogs) never stay pinned to a prior typeface.
        juce::Typeface::clearTypefaceCache();
    }

    static juce::Typeface::Ptr typefaceFromCache (const juce::String& fontId,
                                                  const void* data, size_t size)
    {
        {
            const juce::ScopedLock sl (typefaceCacheLock());
            for (auto& kv : gTypefaceCache)
                if (kv.first == fontId)
                    return kv.second;
        }

        if (data == nullptr || size == 0)
            return nullptr;

        auto tf = juce::Typeface::createSystemTypefaceFor (data, size);
        if (tf != nullptr)
        {
            const juce::ScopedLock sl (typefaceCacheLock());
            for (auto& kv : gTypefaceCache)
                if (kv.first == fontId)
                    return kv.second;
            gTypefaceCache.emplace_back (fontId, tf);
        }
        return tf;
    }

    juce::Typeface::Ptr loadActiveTypeface()
    {
        const auto choice = chooseActiveFont();

        instanceStyle().activeFontKind = choice.kind;
        instanceStyle().loadedFontSkin = instanceStyle().currentSkin;
        instanceStyle().loadedFontId   = choice.id;
        instanceStyle().externalFont.store (choice.id.startsWith ("file:"));
        instanceStyle().fontMetricsLoaded = false;   // 字号换算随字体种类变化，下次取字体时重算

        return typefaceFromCache (choice.id, choice.data, choice.size);
    }

    bool activeTypefaceStale()
    {
        if (instanceStyle().loadedFontId.isEmpty())
            return false;   // 还没加载过（Editor 构造的异步加载会按当前风格取）

        // 同一字体但字号系数不同（如 modern ↔ greenScreen 都是 Inter，系数相同；
        //   像素复古 ↔ CRT 的中文都是语言包字体）也算过期：换算要跟着刷新
        return chooseActiveFont().id != instanceStyle().loadedFontId
            || (instanceStyle().activeFontKind == ActiveFontKind::skinLatin
                && skinFontSpec (instanceStyle().loadedFontSkin).scale != skinFontSpec (instanceStyle().currentSkin).scale);
    }

    // 定义见下方（Font 实例缓存 / 静态文本位图缓存）
    static void releaseFontInstanceCache();
    static void releaseStaticTextCache();
    static void glyphInkCacheClear();   // 字形墨迹缓存（定义见下方 FontOptics 段）

    // ---- 文本光学度量缓存（实现见下方 getFontOptics）----
    //   键含 typeface 指针，换字体 / 释放 Typeface 时必须清空（见 releaseTypefaceCache），
    //   否则会拿旧指针做键、甚至命中已析构 Typeface 的度量。
    namespace
    {
        struct FontOpticsKey
        {
            const juce::Typeface* typeface = nullptr;
            int  heightQ = 0;      // 高度量化到 0.05px
            bool cjk     = false;

            bool operator== (const FontOpticsKey& o) const noexcept
            {
                return typeface == o.typeface && heightQ == o.heightQ && cjk == o.cjk;
            }
            bool operator< (const FontOpticsKey& o) const noexcept
            {
                if (typeface != o.typeface) return typeface < o.typeface;
                if (heightQ  != o.heightQ)  return heightQ < o.heightQ;
                return cjk < o.cjk;
            }
        };

        // 有意不析构（同其它字体缓存；正常释放走 releaseTypefaceCache）
        juce::SpinLock& fontOpticsCacheLock()
        {
            static auto& lk = *new juce::SpinLock();
            return lk;
        }

        std::map<FontOpticsKey, FontOptics>& fontOpticsCache()
        {
            static auto& cache = *new std::map<FontOpticsKey, FontOptics>();
            return cache;
        }
    }

    static void releaseFontOpticsCache()
    {
        {
            const juce::SpinLock::ScopedLockType sl (fontOpticsCacheLock());
            fontOpticsCache().clear();
        }

        // 字形墨迹缓存（键含 Typeface 指针，定义见下方 glyphInkCache）
        glyphInkCacheClear();
    }

    void releaseTypefaceCache()
    {
        // 先释放持有 Font / 位图的缓存，再释放 Typeface：缓存若拖到进程 exit 的
        //   静态析构阶段才释放，CoreTextTypeface 析构时 JUCE 内部互斥量已销毁，
        //   会以 "mutex lock failed" 终止进程。
        releaseFontInstanceCache();
        releaseStaticTextCache();
        releaseFontOpticsCache();
        const juce::ScopedLock sl (typefaceCacheLock());
        gTypefaceCache.clear();
        instanceStyle().symbolTypeface = nullptr;
        instanceStyle().symbolTypefaceId.clear();
        gNoteTypeface = nullptr;
        gNoteBoldTypeface = nullptr;
        gNoteItalicTypeface = nullptr;
        gNoteBoldItalicTypeface = nullptr;
        gInfinityTypeface = nullptr;
        instanceStyle().loadedFontId.clear();
        instanceStyle().externalFont.store (false);
    }

    juce::uint32 getAppearanceGeneration() noexcept
    {
        return gAppearanceGeneration.load();
    }

    juce::uint32 getStyleEditGeneration() noexcept
    {
        return instanceStyle().styleEditGeneration.load();
    }

    juce::uint32 getFontGeneration() noexcept
    {
        return instanceStyle().fontGeneration.load();
    }

    // ==========================================================
    // UI 密度缩放（低分辨率适配）
    // ==========================================================

    // stick 驻留态（Windows AppBar）：供 LnF 调整 PopupMenu / ComboBox 的弹出锚点

    void setStickDockState (bool active, bool bottom) noexcept
    {
        instanceStyle().stickDockActive = active;
        instanceStyle().stickDockBottom = active && bottom;
    }

    bool isStickDockActive() noexcept { return instanceStyle().stickDockActive; }
    bool isStickDockBottom() noexcept { return instanceStyle().stickDockBottom; }

    // ==========================================================
    // 全屏菜单宿主（Windows 专项）—— 详见头文件说明
    //
    //   判定完全基于"打开菜单这一刻的真实几何/组件结构"，不维护任何全局状态，
    //   因此不存在"进了全屏忘了复位"的残留风险：
    //     · 窗口不铺满整块显示器 → 返回 nullptr → 菜单仍是独立顶层窗口；
    //     · 退出伪全屏（setBounds 回原尺寸）后，几何条件自动失效，行为立刻复原。
    // ==========================================================
    juce::Component* getInWindowMenuHost (juce::Component* targetComponent)
    {
       #if JUCE_WINDOWS
        if (targetComponent == nullptr)
            return nullptr;

        // VST3/AU 下顶层窗口归宿主所有：往宿主窗口里塞子组件会污染宿主界面
        if (! juce::JUCEApplicationBase::isStandaloneApp())
            return nullptr;

        // 从起点一路向上，取【最外层】的 GL 渲染表面宿主。
        // 命中项就是 Editor（openGLContext.attachTo(*this) 的挂载点）；
        // 取最外层是为了跳过浮动 Milkdrop 等嵌套 GL 上下文。
        auto findGlHost = [] (juce::Component* start) -> juce::Component*
        {
            juce::Component* host = nullptr;

            for (auto* c = start; c != nullptr; c = c->getParentComponent())
                if (juce::OpenGLContext::getContextAttachedTo (*c) != nullptr)
                    host = c;

            return host;
        };

        auto* host = findGlHost (targetComponent);

        // 兜底：调用方若把 targetComponent 传成了顶层窗口本身
        //（历史实现如此），就从窗口内容组件重新向下找一次。
        if (host == nullptr)
            if (auto* rw = dynamic_cast<juce::ResizableWindow*> (targetComponent->getTopLevelComponent()))
                host = findGlHost (rw->getContentComponent());

        if (host == nullptr)
            return nullptr;

        auto* top = host->getTopLevelComponent();
        if (top == nullptr || top == host)
            return nullptr;

        // 关键闸门：只有当主窗口在物理像素上真正铺满【整块显示器】（触发 Windows FSO/真全屏）时才启用。
        //   · 正常假全屏（任务栏可见时的 userArea，或隐藏任务栏时让出 1 物理像素的假全屏）不会触发
        //     Windows 真全屏，菜单走独立顶层窗口（透明模式下保持 100% 不透明且可伸出窗口外）；
        //   · 用 Win32 物理 GetWindowRect vs rcMonitor 判定，避免 150%/200% DPI 逻辑取整把 1px 护栏抹平。
        if (auto* topPeer = top->getPeer())
            if (auto* hwnd = reinterpret_cast<HWND> (topPeer->getNativeHandle()))
                return y2k::winfs::isWin32HwndCoveringMonitorPx (hwnd) ? host : nullptr;

        const auto windowBounds = top->getScreenBounds();
        if (windowBounds.isEmpty())
            return nullptr;

        for (const auto& d : juce::Desktop::getInstance().getDisplays().displays)
            if (d.totalArea.getIntersection (windowBounds) == d.totalArea)
                return host;

        return nullptr;
       #else
        juce::ignoreUnused (targetComponent);
        return nullptr;
       #endif
    }

    float uiScale() noexcept { return instanceStyle().uiScale; }

    void setUiScale (float s) noexcept
    {
        instanceStyle().uiScale = juce::jlimit (0.75f, 1.3f, s);
    }

    int ui (int px) noexcept
    {
        return juce::jmax (1, juce::roundToInt ((float) px * uiScale()));
    }

    float uiScaleForDisplay (const juce::Rectangle<int>& displayArea) noexcept
    {
        const int w = displayArea.getWidth();
        const int h = displayArea.getHeight();
        const int minDim = juce::jmin (w, h);

        // 按"显示屏逻辑分辨率"分级（传 totalArea —— 不要传 userArea：
        //   后者会被任务栏 / 自己的 AppBar 驻留压缩，stick 条拉高时会误判为矮屏）。
        // JUCE 的显示器尺寸已是 DPI 缩放后的逻辑像素：
        //   · ≤720 / ≤768 矮屏：1280×720、1024×768 等 → 0.75 紧凑
        //   · ≤800：1366×768、1280×800 等 → 0.8
        //   · ≤900：1440×900、1600×900 等 → 0.9
        //   · 更高分辨率 → 1.0 原始
        if (h <= 720 || minDim <= 768)  return 0.75f;
        if (h <= 800)                   return 0.80f;
        if (h <= 900)                   return 0.90f;
        return 1.0f;
    }

    // ==========================================================
    // 系统回退族：自定义字体缺字时的兜底
    //   · 界面字体（Silkscreen / ChillBitmap）→ CJK 回退族。
    //     mac 上必须显式避开 PingFang SC —— JUCE 8.0.12 + CoreText 下
    //     PingFang SC 的 CJK 字形描不出来（实测整段空白），而系统默认回退
    //     恰好会挑它。
    //   · 符号字体（Silkscreen）→ 符号族 + CJK 回退族：即使某处漏拆 run，
    //     CJK 也会落到能渲染的字体，而不是空白。
    //   列表里不存在的字族 JUCE 会自动跳过，因此可以安全地多写几档。
    // ==========================================================
    static const std::vector<juce::String>& uiFallbackFamilies()
    {
        // 进程内只构造一次（getFont 在绘制热路径上；列表以 const 引用返回，
        //   withFallbacks 内部会做一次轻量拷贝）
        static const std::vector<juce::String> families
        {
           #if JUCE_MAC
            "Hiragino Sans GB", "Hiragino Sans", "Apple SD Gothic Neo", "Arial Unicode MS", "Heiti SC"
           #elif JUCE_WINDOWS
            "Microsoft YaHei UI", "Malgun Gothic", "Yu Gothic UI", "Segoe UI", "Microsoft YaHei", "SimSun"
           #else
            "Noto Sans CJK SC", "Noto Sans CJK JP", "Noto Sans CJK KR", "DejaVu Sans"
           #endif
        };
        return families;
    }

    static const std::vector<juce::String>& symbolFallbackFamilies()
    {
        static const std::vector<juce::String> families
        {
           #if JUCE_MAC
            // Apple Symbols 覆盖 ♥★◆●▲▸↑↓… 等大部分装饰符号；
            // 它缺的 ✓✎✦✿❀❤ 由 Arial Unicode MS 补；Hiragino Sans GB 兜底 CJK
            "Apple Symbols", "Arial Unicode MS", "Hiragino Sans GB", "Lucida Grande"
           #elif JUCE_WINDOWS
            "Segoe UI Symbol", "Segoe UI Emoji", "Microsoft YaHei UI", "Arial Unicode MS"
           #else
            "Noto Sans Symbols2", "DejaVu Sans"
           #endif
        };
        return families;
    }

    // 内部工厂：按原始 height 生成字体
    //
    // 关键说明（JUCE 8 + macOS 字体回退问题修复）：
    //   旧的 juce::Font(typeface) + setBold/setItalic 路径，在 JUCE 8 的
    //   新字体栈下会按"family name + bold/italic"再去系统里查字型变体。
    //   Silkscreen 根本没有 bold/italic 变体，于是 macOS 下就回退到系统字体，
    //   只有 plain 样式（如抬头 iisaacbeats.cn 那一行）仍能命中自定义 Typeface，
    //   其余 bold/italic 文本全部变成系统字体——这正是本次字体异常的根因。
    //
    //   修复：改用 juce::FontOptions(instanceStyle().typeface).withHeight(height)，
    //   直接锁定 Typeface 实例，不走 family name 再查询的回退路径；
    //   并忽略 styleFlags（Silkscreen 只有一种字形，bold/italic 仅靠
    //   调用方做伪粗/伪斜即可，不应触发 Typeface 替换）。
    //
    // 踩坑记录（Debug 崩溃）：
    //   最初写法 juce::FontOptions(height).withTypeface(instanceStyle().typeface) 在 Debug 下会
    //   触发 juce_FontOptions.h:126 附近的 jassert：
    //       jassert (x == nullptr || style.isEmpty());
    //   原因是 FontOptions(float) 会级联调用 (String&, String&, float) 版本，
    //   把 style 字段先塞成 "Regular"（Font::plain 转出来的字体样式名），此时
    //   再 withTypeface(非空指针) 就会命中 assert。Release 版 jassert 是空操作，
    //   看似正常；Debug 下 int3 直接卡死在启动阶段（软件窗口都没弹出来）。
    //   正确写法：使用 FontOptions(Typeface::Ptr) 构造函数，让 name/style
    //   从一开始就和 typeface 保持一致（withTypeface 内部同样是这样做的），
    //   然后 withHeight() 覆盖字号即可。
    // ----------------------------------------------------------
    // Font 实例缓存（mac GL 性能）
    //   JUCE 的 GlyphCache / drawText 排版缓存都以 Font 为 std::map 键，每个 glyph
    //   查找都要比较多次 Font。每次 getFont 都新建 Font 时，比较需逐字段进行
    //   （含 fallback 字体名 vector 逐项字符串比较）；复用同一实例后，命中时
    //   Font::compare 走"同一共享实例"快速路径（见 JUCE juce_Font.cpp 补丁）。
    //   Font 写时复制（setX 会先 dupe），共享实例对调用方无副作用。
    //   失效：字体代次 / 语言字号换算 / 最小字号 / UI 密度任一变化即整体清空。
    // ----------------------------------------------------------
    namespace
    {
        struct FontCacheState
        {
            juce::SpinLock lock;
            std::map<std::tuple<int, float, int>, juce::Font> fonts;
            juce::uint32 generation = 0;
            float fontScale = 0.0f, minFontHeight = -1.0f, uiScaleValue = 0.0f;
        };

        FontCacheState& fontCacheState()
        {
            // 有意不析构（进程退出的静态析构阶段 JUCE 字体系统已拆除）；
            //   正常释放走 releaseTypefaceCache → releaseFontInstanceCache
            static auto& s = *new FontCacheState();
            return s;
        }

        template <typename Make>
        juce::Font cachedFont (int kind, float height, int styleFlags, Make&& make)
        {
            auto& s = fontCacheState();
            const juce::SpinLock::ScopedLockType sl (s.lock);

            const auto gen = instanceStyle().fontGeneration.load();
            if (s.generation != gen || s.fontScale != instanceStyle().fontScale
                || s.minFontHeight != instanceStyle().minFontHeight || s.uiScaleValue != instanceStyle().uiScale)
            {
                s.fonts.clear();
                s.generation    = gen;
                s.fontScale     = instanceStyle().fontScale;
                s.minFontHeight = instanceStyle().minFontHeight;
                s.uiScaleValue  = instanceStyle().uiScale;
            }

            const auto key = std::make_tuple (kind, height, styleFlags);
            if (const auto it = s.fonts.find (key); it != s.fonts.end())
                return it->second;

            if (s.fonts.size() > 256)
                s.fonts.clear();

            return s.fonts.emplace (key, make()).first->second;
        }
    }

    static void releaseFontInstanceCache()
    {
        auto& s = fontCacheState();
        const juce::SpinLock::ScopedLockType sl (s.lock);
        s.fonts.clear();
    }

    static juce::Font makeFontRawUncached(float height, int styleFlags)
    {
        juce::Typeface::Ptr tf;
        float fontScale = 1.0f;
        {
            const juce::SpinLock::ScopedLockType sl (activeTypefaceLock());
            tf        = instanceStyle().typeface;
            fontScale = instanceStyle().fontScale;
        }

        // 界面语言字号换算：不同字体的 em 框 / 字面比例差异很大
        //   （Silkscreen 大写仅占字高 ~55%，中文像素字体方块字占满整个字高），
        //   由语言包 @fontScale 统一校正，保证同一 height 下视觉大小接近。
        height *= fontScale;

        if (tf != nullptr)
        {
            // 单一自定义 Typeface 兜底所有样式，避免 bold/italic 场景回退系统字体。
            // 显式回退族：自定义字体缺字（尤其 CJK）时不去问系统默认（mac 会挑到
            // 描不出来的 PingFang SC）。
            juce::ignoreUnused (styleFlags);
            return juce::Font (juce::FontOptions (tf)
                                   .withFallbacks (uiFallbackFamilies())
                                   .withHeight (height));
        }
        return juce::Font (juce::FontOptions (height, styleFlags)
                               .withFallbacks (uiFallbackFamilies()));
    }

    static juce::Font makeFontRaw(float height, int styleFlags)
    {
        if (! instanceStyle().fontMetricsLoaded)
            refreshFontMetricsFromLanguage();

        return cachedFont (0, height, styleFlags,
                           [&] { return makeFontRawUncached (height, styleFlags); });
    }

    // 通用字体：高度 >= 8 时做 1.5x 放大（UI 主字号），极小字 (<8) 保持原样
    // 坐标轴/刻度数字请显式使用 getAxisFont 以不放大
    juce::Font getFont(float height, int styleFlags)
    {
        if (! instanceStyle().fontMetricsLoaded)
            refreshFontMetricsFromLanguage();

        return cachedFont (1, height, styleFlags, [&]
        {
            const float scaled = (height >= 8.0f) ? height * 1.5f : height;
            auto f = makeFontRawUncached(scaled * uiScale(), styleFlags);

            // 语言包最小字号（CJK 像素字过小会糊成一团；坐标轴字体不受此限制）
            if (instanceStyle().minFontHeight > 0.0f && f.getHeight() < instanceStyle().minFontHeight)
                f = f.withHeight (instanceStyle().minFontHeight);
            return f;
        });
    }

    juce::Font getNoteFont (float height, int styleFlags)
    {
        const bool wantBold      = (styleFlags & juce::Font::bold) != 0;
        const bool wantItalic    = (styleFlags & juce::Font::italic) != 0;
        const bool wantUnderline = (styleFlags & juce::Font::underlined) != 0;

        auto makePinned = [height, wantUnderline] (const juce::Typeface::Ptr& tf)
        {
            auto opts = juce::FontOptions (tf)
                            .withFallbacks (uiFallbackFamilies())
                            .withHeight (height);
            if (wantUnderline)
                opts = opts.withUnderline (true);
            return juce::Font (opts);
        };

        const juce::ScopedLock sl (typefaceCacheLock());
        auto& slot = (wantBold && wantItalic) ? gNoteBoldItalicTypeface
                   : wantBold                 ? gNoteBoldTypeface
                   : wantItalic               ? gNoteItalicTypeface
                                              : gNoteTypeface;

        if (slot == nullptr)
        {
            const int resolvedFlags = (wantBold ? juce::Font::bold : 0)
                                    | (wantItalic ? juce::Font::italic : 0);
           #if JUCE_MAC
            // macOS：显式绑定 Hiragino Sans GB Typeface 并附带非 PingFang 回退族，
            // 既避免 PinkXPLookAndFeel::getTypefaceForFont() 强制替回仅含拉丁字形的像素字，
            // 也规避 JUCE 8 + CoreText 下 PingFang SC 中文渲染为空白（0 像素）的回归。
            const juce::String macStyle = wantBold ? "W6" : "W3";
            slot = juce::Typeface::createSystemTypefaceFor (
                juce::Font (juce::FontOptions ("Hiragino Sans GB", macStyle, 16.0f)));
            if (slot == nullptr && gNoteTypeface == nullptr)
                gNoteTypeface = juce::Typeface::createSystemTypefaceFor (
                    juce::Font (juce::FontOptions ("Hiragino Sans GB", 16.0f, juce::Font::plain)));
            if (slot == nullptr)
                slot = gNoteTypeface;
           #elif JUCE_WINDOWS
            // Windows：显式锁定系统 CJK+Latin 字体（优先 Microsoft YaHei UI / Microsoft YaHei / Segoe UI）
            // 写入 FontOptions::typeface，避免：
            //   1) PinkXPLookAndFeel::getTypefaceForFont() 强制劫持为仅含拉丁字形的 Silkscreen；
            //   2) 高分屏（125%/150%/200% DPI）启动期 TextEditor 先按系统字体排版，
            //      异步加载 Silkscreen + clearTypefaceCache() 后 Font::setHeight() 触发 resetTypeface()
            //      导致用 Silkscreen 字表渲染 Verdana glyph ID 而把便签英文变成乱码；
            //   3) 调用方 .boldened() 触发 JUCE 8 Font::setStyleFlags() 清空 typeface 退化为未锁定字体。
            for (const char* family : { "Microsoft YaHei UI", "Microsoft YaHei", "Segoe UI" })
            {
                if (! juce::Font::findAllTypefaceStyles (family).isEmpty())
                {
                    slot = juce::Typeface::createSystemTypefaceFor (
                        juce::Font (juce::FontOptions (family, 16.0f, resolvedFlags)));
                    if (slot != nullptr)
                        break;
                }
            }
            if (slot == nullptr && gNoteTypeface != nullptr)
                slot = gNoteTypeface;
            if (slot == nullptr)
                slot = juce::Typeface::findSystemTypeface();
           #else
            juce::ignoreUnused (resolvedFlags);
            if (gNoteTypeface == nullptr)
                gNoteTypeface = juce::Typeface::findSystemTypeface();
            slot = gNoteTypeface;
           #endif
        }

        if (slot != nullptr)
            return makePinned (slot);

        auto opts = juce::FontOptions (height, styleFlags)
                        .withFallbacks (uiFallbackFamilies());
        if (wantUnderline)
            opts = opts.withUnderline (true);
        return juce::Font (opts);
    }

    // ==========================================================
    // SymbolGlyphs —— 装饰符号字形集中管理（见头文件说明）
    // ==========================================================
    namespace
    {
        // 中文像素字体（ChillBitmap）中"cmap 有条目但渲染为空"的装饰符号。
        // 实测空白：✓ ✔ ✎ ♡ ♥ ★ ☆ ⌁ ● ◎ ○ ◆ ■ ✦ ▲ ▼ ▸ ▾ ◀ ▶ ↑ ↓ ← → ↗ ↙ ∞ ⚠ · × …
        // 以及常见补充（► ◄ ✖ ✕ ★…）。刻意**不收录** ASCII 字母数字与基本标点
        // （+ - % / : ( ) 等在中文字体里有正常字形），也**不收录**中文标点。
        const juce::String kBrokenSymbolGlyphs = juce::CharPointer_UTF8 (
            "\xe2\x9c\x93" "\xe2\x9c\x94" "\xe2\x9c\x96" "\xe2\x9c\x95"  // ✓ ✔ ✖ ✕
            "\xe2\x9c\x8e"                                                // ✎
            "\xe2\x99\xa1" "\xe2\x99\xa5" "\xe2\x98\x85" "\xe2\x98\x86"  // ♡ ♥ ★ ☆
            "\xe2\x8c\x81"                                                // ⌁
            "\xe2\x97\x8f" "\xe2\x97\x8e" "\xe2\x97\x8b" "\xe2\x97\x89"  // ● ◎ ○ ◉
            "\xe2\x97\x86" "\xe2\x97\x87" "\xe2\x96\xa0" "\xe2\x96\xa1"  // ◆ ◇ ■ □
            "\xe2\x9c\xa6" "\xe2\x9c\xa7"                                // ✦ ✧
            "\xe2\x96\xb2" "\xe2\x96\xbc" "\xe2\x96\xb8" "\xe2\x96\xbe"  // ▲ ▼ ▸ ▾
            "\xe2\x97\x80" "\xe2\x96\xb6" "\xe2\x97\x84" "\xe2\x96\xba"  // ◀ ▶ ◄ ►
            "\xe2\x86\x91" "\xe2\x86\x93" "\xe2\x86\x90" "\xe2\x86\x92"  // ↑ ↓ ← →
            "\xe2\x86\x97" "\xe2\x86\x99" "\xe2\x86\x96" "\xe2\x86\x98"  // ↗ ↙ ↖ ↘
            "\xe2\x88\x9e"                                                // ∞
            "\xe2\x9a\xa0"                                                // ⚠
            "\xe2\x98\xb0"                                                // ☰
            "\xc2\xb7" "\xc3\x97" "\xe2\x80\xa2" "\xe2\x80\xa6"          // · × • …
            "\xe2\x9c\xbf" "\xe2\x9d\x80" "\xe2\x9d\xa4"                // ✿ ❀ ❤
            );
        // 刻意**不收录**：— – “ ” ‘ ’ ‹ ›（中英文字体都有正常字形，
        //   收进来只会让中文句子在每个破折号 / 引号处被切开）。

        // 是否包含需要走当前语言字体渲染的非 ASCII 字符（CJK / 西里尔文 / 西葡重音拉丁等）：
        //   这些字符绝不能交给英文 UI 字体（如 Silkscreen）整串渲染，必须按 run 拆分，
        //   仅把 kBrokenSymbolGlyphs 里的装饰符号切给符号回退字体。
        bool requiresLanguageFont (const juce::String& text) noexcept
        {
            for (auto p = text.getCharPointer(); ! p.isEmpty();)
            {
                const juce_wchar c = p.getAndAdvance();
                if (c >= 0x0080 && ! kBrokenSymbolGlyphs.containsChar (c))
                    return true;
            }
            return false;
        }
    }

    juce::Typeface::Ptr SymbolGlyphs::getSymbolTypeface()
    {
        // 英文 UI 字体随风格切换：英文界面下与 instanceStyle().typeface 是同一个缓存对象
        //   （指针相等 → needsSymbolFont 直接 no-op，零额外字体）
        const auto spec = skinFontSpec (instanceStyle().currentSkin);
        {
            const juce::ScopedLock sl (typefaceCacheLock());
            if (instanceStyle().symbolTypeface != nullptr && instanceStyle().symbolTypefaceId == spec.id)
                return instanceStyle().symbolTypeface;
        }

        auto tf = typefaceFromCache (spec.id, spec.data, (size_t) spec.size);
        const juce::ScopedLock sl (typefaceCacheLock());
        instanceStyle().symbolTypeface   = tf;
        instanceStyle().symbolTypefaceId = spec.id;
        return instanceStyle().symbolTypeface;
    }

    juce::Font SymbolGlyphs::makeSymbolFont (float height)
    {
        // 英文 UI 字体 + 显式回退族：Silkscreen 本身没有装饰符号字形，
        //   实际字形由 Apple Symbols / Segoe UI Symbol 等提供；
        //   漏拆 run 混入的 CJK 也能落到可渲染的字体，而不是空白。
        if (auto sym = getSymbolTypeface())
            return juce::Font (juce::FontOptions (sym)
                                   .withFallbacks (symbolFallbackFamilies())
                                   .withHeight (height));

        return juce::Font (juce::FontOptions (height, juce::Font::plain)
                               .withFallbacks (symbolFallbackFamilies()));
    }

    bool SymbolGlyphs::needsSymbolFont (const juce::String& text)
    {
        if (text.isEmpty())
            return false;

        // 当前语言字体尚未就绪 / 与英文 UI 字体相同（英文界面）→ 无需切换
        if (instanceStyle().typeface == nullptr)
            return false;
        const auto sym = getSymbolTypeface();
        if (sym == nullptr || sym == instanceStyle().typeface)
            return false;

        // 混排（含 CJK / 西里尔文 / 重音拉丁）：不能整串换为英文 UI 字体
        //   —— 交给 splitRuns / drawText 按 run 绘制。
        if (requiresLanguageFont (text))
            return false;

        return text.containsAnyOf (kBrokenSymbolGlyphs);
    }

    bool SymbolGlyphs::isSymbolsOnly (const juce::String& text) noexcept
    {
        if (text.isEmpty())
            return false;

        for (auto p = text.getCharPointer(); ! p.isEmpty();)
        {
            const juce_wchar c = p.getAndAdvance();
            if (juce::CharacterFunctions::isLetterOrDigit (c)) return false; // 拉丁字母/数字
            if (c >= 0x2E80) return false;                                   // CJK 及宽字符块
            if (c == ' ')     return false;
        }
        return true;
    }

    bool SymbolGlyphs::cjkFontActive()
    {
        if (instanceStyle().typeface == nullptr)
            return false;
        const auto sym = getSymbolTypeface();
        return sym != nullptr && sym != instanceStyle().typeface;
    }

    // ==========================================================
    // 文本光学度量 / 居中修正（见头文件 FontOptics 说明）
    // ==========================================================
    namespace
    {
        // 真实墨迹包围盒（坐标相对基线：上方为负）。
        //   注意：GlyphArrangement::getBoundingBox / PositionedGlyph::getBounds 返回的是
        //   **行框**（advance 宽 × ascent+descent），不是字形轮廓 —— 用它做"居中"等于
        //   按行框居中（_ 依旧贴底、* 依旧顶天）。这里取每个 glyph 的轮廓 Path 再求 bounds，
        //   才是"眼睛看到的墨迹"。
        juce::Rectangle<float> glyphInkBounds (const juce::GlyphArrangement& ga)
        {
            juce::Path outline;
            for (const auto& gl : ga)
                if (! gl.isWhitespace())
                    gl.createPath (outline);

            return outline.isEmpty() ? juce::Rectangle<float>() : outline.getBounds();
        }

        juce::Rectangle<float> measureInk (const juce::Font& font, const juce::String& text)
        {
            juce::GlyphArrangement ga;
            ga.addLineOfText (font, text, 0.0f, 0.0f);
            if (ga.getNumGlyphs() <= 0)
                return {};
            return glyphInkBounds (ga);
        }

        // 单个 glyph 的墨迹缓存（图标按钮每次 paint 都要用；按 typeface + 高度 + 字符缓存）
        juce::SpinLock& glyphInkCacheLock()
        {
            static auto& lk = *new juce::SpinLock();
            return lk;
        }

        std::map<std::tuple<const juce::Typeface*, int, juce::String>, juce::Rectangle<float>>&
            glyphInkCache()
        {
            static auto& cache = *new std::map<std::tuple<const juce::Typeface*, int, juce::String>,
                                               juce::Rectangle<float>>();
            return cache;
        }

        juce::Rectangle<float> cachedGlyphInk (const juce::Font& font, const juce::String& text)
        {
            const auto key = std::make_tuple (font.getTypefacePtr().get(),
                                              (int) std::lround (font.getHeight() * 20.0f),
                                              text);

            {
                const juce::SpinLock::ScopedLockType sl (glyphInkCacheLock());
                auto& cache = glyphInkCache();
                if (auto it = cache.find (key); it != cache.end())
                    return it->second;
            }

            const auto ink = measureInk (font, text);
            const juce::SpinLock::ScopedLockType sl (glyphInkCacheLock());
            auto& cache = glyphInkCache();
            if (cache.size() > 512)
                cache.clear();
            return cache.emplace (key, ink).first->second;
        }
    }

    static void glyphInkCacheClear()
    {
        const juce::SpinLock::ScopedLockType sl (glyphInkCacheLock());
        glyphInkCache().clear();
    }

    namespace
    {

        // 字形带在该字体里的位置（相对行框中心，单位 = 行高）。
        //   = 行框居中时基线的偏移 +(ascent-descent)/2 与字形带中心相对基线的偏移之和；
        //   正数表示"按行框居中时，字形带落在框中心下方"。
        float measureBandFactor (const juce::Font& font, bool cjk)
        {
            const float h = font.getHeight();
            if (h <= 0.0f)
                return 0.0f;

            const float lineHalf = (font.getAscent() - font.getDescent()) * 0.5f;
            float bandTop = 0.0f, bandBottom = 0.0f;

            if (cjk)
            {
                // 方块字带：实测 "国" 的墨迹（CJK 字形占满 em 框，上下沿即字面）
                const auto ink = measureInk (font, juce::String::charToString ((juce_wchar) 0x56FD));
                if (! ink.isEmpty())
                {
                    bandTop    = ink.getY();
                    bandBottom = ink.getBottom();
                }
            }

            if (bandTop == 0.0f && bandBottom == 0.0f)
            {
                // 拉丁字形带：上沿 = 大写高（小写词也按大写字顶对齐 → 基线一致），
                //   下沿 = 下伸墨迹的一半（无下伸部的词补半格，整排文字不会视觉偏下）
                const auto capInk  = measureInk (font, "H");
                const auto descInk = measureInk (font, "g");
                bandTop    = capInk.isEmpty()  ? -h * 0.70f : capInk.getY();
                bandBottom = descInk.isEmpty() ?  0.0f      : descInk.getBottom() * 0.5f;
            }

            return (lineHalf + (bandTop + bandBottom) * 0.5f) / h;
        }

        // 基准位置：像素复古（Silkscreen）现行的视觉位置。
        //   拉丁字体一律对齐到它 → 默认皮肤外观零变化，其它字体向像素风看齐。
        float pixelReferenceFactor()
        {
            static const float factor = [] () -> float
            {
                using namespace Y2KSkinFontData;
                auto tf = typefaceFromCache ("builtin:Silkscreen",
                                             Y2KmeterAssets::SilkscreenRegular_ttf,
                                             (size_t) Y2KmeterAssets::SilkscreenRegular_ttfSize);
                if (tf == nullptr)
                    return 0.0f;

                const juce::Font reference (juce::FontOptions (tf).withHeight (200.0f));
                return measureBandFactor (reference, false);
            }();
            return factor;
        }
    }

    const FontOptics& getFontOptics (const juce::Font& font)
    {
        const FontOpticsKey key {
            font.getTypefacePtr().get(),
            (int) std::lround (font.getHeight() * 20.0f),
            SymbolGlyphs::cjkFontActive()
        };

        {
            const juce::SpinLock::ScopedLockType sl (fontOpticsCacheLock());
            auto& cache = fontOpticsCache();
            if (auto it = cache.find (key); it != cache.end())
                return it->second;
        }

        FontOptics o;
        const float h = font.getHeight();

        o.lineAscent  = font.getAscent();
        o.lineDescent = font.getDescent();

        const auto capInk  = measureInk (font, "H");
        const auto descInk = measureInk (font, "g");
        o.capHeight    = capInk.isEmpty()  ? h * 0.70f : -capInk.getY();
        o.descenderInk = descInk.isEmpty() ? 0.0f      :  descInk.getBottom();

        o.latinBandTop    = -o.capHeight;
        o.latinBandBottom =  o.descenderInk * 0.5f;
        o.cjkBandTop      =  o.latinBandTop;
        o.cjkBandBottom   =  o.latinBandBottom;

        // 字形带位置（相对行框中心，行高为单位）
        const float latinFactor = measureBandFactor (font, false);
        float       cjkFactor   = latinFactor;
        const bool  cjkFont     = key.cjk;

        if (cjkFont)
        {
            const auto cjkInk = measureInk (font, juce::String::charToString ((juce_wchar) 0x56FD));
            if (! cjkInk.isEmpty())
            {
                o.cjkBandTop    = cjkInk.getY();
                o.cjkBandBottom = cjkInk.getBottom();
                cjkFactor       = measureBandFactor (font, true);
            }
        }

        // 目标位置：
        //   · 拉丁字体（英文界面）→ 像素复古的现行位置（默认皮肤零回归）；
        //   · CJK 字体（中文界面）→ 精确居中（方块字是正方形，居中口径无歧义，
        //     也修掉"中文按钮文字看着偏下"）。
        //   同一字体只给一个修正量（CJK 字体用方块字带，拉丁字体用拉丁带），
        //   保证"中英混排的同一行"共享基线，不会各按各的字形带上下跳。
        const float targetFactor = cjkFont ? 0.0f : pixelReferenceFactor();
        o.nudge = (targetFactor - (cjkFont ? cjkFactor : latinFactor)) * h;

        const juce::SpinLock::ScopedLockType sl (fontOpticsCacheLock());
        return fontOpticsCache().emplace (key, o).first->second;   // std::map：插入不失效已有引用
    }

    float opticalNudge (const juce::Font& font)
    {
        return getFontOptics (font).nudge;
    }

    juce::Font fitFontToHeight (juce::Font font, float maxHeight)
    {
        if (maxHeight > 1.0f && font.getHeight() > maxHeight)
            font.setHeight (maxHeight);
        return font;
    }

    juce::Font SymbolGlyphs::getFont (const juce::String& text, float height, int styleFlags)
    {
        const auto base = PinkXP::getFont (height, styleFlags);
        if (! needsSymbolFont (text))
            return base;
        return makeSymbolFont (base.getHeight());
    }

    juce::Font Paper::numberFont (float height)
    {
        using namespace Y2KSkinFontData;
        return cachedFont (10, height, 0, [&]
        {
            const auto tf = typefaceFromCache ("display:Barlow", BarlowSemiCondensed_ttf, BarlowSemiCondensed_ttfSize);
            return juce::Font ((tf != nullptr ? juce::FontOptions (tf) : juce::FontOptions())
                               .withHeight (height * uiScale()));
        });
    }

    juce::Font Metal::readoutFont (const juce::String& shown, int height)
    {
        const auto font = requiresLanguageFont (shown) ? getFont (11.f, juce::Font::bold)
                                                       : captionFont (shown, 10.5f);
        return fitFontToHeight (font, float (juce::jmax (1, height - 2 * ui (2))));
    }

    // One face per finish, selected by the actual text. Height is measured in
    // JUCE line units: the condensed face has a 1.0 em line, the other two
    // have a 1.448 em line. Keep the apparent size close to the body font.
    static juce::Font chineseDisplayFont (const juce::String& text, const juce::Font& base,
                                          float captionHeight = 0.f)
    {
        using namespace Y2KSkinFontData;
        enum { roundCN = 6, condensedCN = 7, techCN = 13 };
        int key;
        SkinFontSpec spec {};
        float labelScale;
        // The older metal, glass and neon finishes suppress their display
        // faces on a chroma key. Keep their existing background policy.
        if (! Millennium::enabled() && ! Metal::enabled() && ! Liquid::enabled() && ! SignalChrome::enabled())
            return base;
        const auto face = skinFontSpec (getCurrentSkin()).chinese;
        if (face == ChineseFace::condensed)
        {
            key = condensedCN;
            spec = { "display:Condensed", Y2KMeterCondensed_ttf, Y2KMeterCondensed_ttfSize, 1.23f, ChineseFace::sans };
            labelScale = .74f;
        }
        else if (face == ChineseFace::round)
        {
            key = roundCN;
            spec = { "display:Round", Y2KMeterRound_ttf, Y2KMeterRound_ttfSize, 1.62f, ChineseFace::sans };
            labelScale = 1.03f;
        }
        else if (face == ChineseFace::tech)
        {
            key = techCN;
            spec = { "display:Tech", Y2KMeterTech_ttf, Y2KMeterTech_ttfSize, 1.68f, ChineseFace::sans };
            labelScale = 1.f;
        }
        else if (getCurrentSkin() == SkinId::crt && SignalChrome::enabled())
        {
            // Normal CRT buttons already use the active pixel face. A custom
            // popup can supply a system font for imported preset names.
            if (base.getTypefacePtr() == getFont (12.f).getTypefacePtr()) return base;
            labelScale = .84f;
            key = 0;
        }
        else return base;

        bool hasHan = false;
        for (auto it = text.getCharPointer(); ! it.isEmpty() && ! hasHan;)
        {
            const auto cp = it.getAndAdvance();
            hasHan = cp >= 0x3400 && cp <= 0x9fff;
        }
        if (! hasHan || ! currentLanguageIsChinese()) return base;

        const float line = captionHeight > 0.f && key != 0 ? captionHeight * uiScale() * spec.scale
                                                           : base.getHeight() * labelScale;
        const auto font = key == 0 ? getFont (12.f).withHeight (line) : cachedFont (key, line, 0, [&]
        {
            const auto tf = typefaceFromCache (spec.id, spec.data, (size_t) spec.size);
            if (tf == nullptr) return base;
            return juce::Font (juce::FontOptions (tf).withFallbacks (uiFallbackFamilies()).withHeight (line));
        });
        // A user-supplied name can contain arbitrary characters. Keep its
        // original typeface for the whole line if the subset cannot draw it.
        // Skip decorative symbols routed to makeSymbolFont() by SymbolGlyphs
        // (e.g. ▸ ▾ ↑ ↓ ✎ ×) so mixed controls like "我的颜色 ▸" and "高级 ▸"
        // keep the active theme's Chinese display typeface.
        const auto tf = font.getTypefacePtr();
        for (auto it = text.getCharPointer(); ! it.isEmpty();)
        {
            const auto cp = it.getAndAdvance();
            if (kBrokenSymbolGlyphs.containsChar (cp))
                continue;
            if (tf == nullptr || ! tf->getNominalGlyphForCodepoint (cp).has_value())
                return base;
        }
        return font;
    }

    // Device legends are always Latin, even on a localised panel. Use the
    // requested physical line height, without applying a language scale again.
    juce::Font instrumentFont (float lineHeight)
    {
        const auto id = getCurrentSkin();
        if (! isMillenniumSkin (id) || instanceStyle().externalFont.load()) return getAxisFont (lineHeight).withHeight (lineHeight);
        constexpr int millenniumLatin = 14;
        const int key = millenniumLatin + (int) id - (int) SkinId::blueberryMD;
        return cachedFont (key, lineHeight, 0, [&]
        {
            const auto spec = skinFontSpec (id);
            // The bundled variable Nunito opens at weight 200 in JUCE.
            // Use the rounded Medium face's complete ASCII set for these
            // short labels. Longer multilingual text keeps its full font.
            const auto tf = id == SkinId::purikura
                ? typefaceFromCache ("display:Round", Y2KSkinFontData::Y2KMeterRound_ttf,
                                     Y2KSkinFontData::Y2KMeterRound_ttfSize)
                : typefaceFromCache (spec.id, spec.data, (size_t) spec.size);
            return juce::Font ((tf != nullptr ? juce::FontOptions (tf) : juce::FontOptions())
                                  .withFallbacks (uiFallbackFamilies()).withHeight (lineHeight));
        });
    }

    juce::Font controlLabelFont (const juce::String& shown, const juce::Font& base)
    {
        if (Millennium::enabled() && instanceStyle().externalFont.load()) return base;
        // FFT, BPM and other English controls remain device labels in Chinese.
        // Do not replace a custom editor font, an icon or a translated sentence.
        if (Millennium::enabled() && ! shown.isEmpty()
            && (currentLanguageIsChinese()
                || (getCurrentSkin() == SkinId::purikura && instanceStyle().activeFontKind == ActiveFontKind::skinLatin))
            && ! requiresLanguageFont (shown) && ! SymbolGlyphs::isSymbolsOnly (shown)
            && ! SymbolGlyphs::needsSymbolFont (shown)
            && base.getTypefacePtr() == getFont (12.f).getTypefacePtr())
            return instrumentFont (base.getHeight() * skinFontSpec (getCurrentSkin()).scale / instanceStyle().fontScale);
        return chineseDisplayFont (shown, base);
    }

    juce::Font captionFont (const juce::String& text, float height)
    {
        const auto fallback = [&] { return SymbolGlyphs::getFont (text, height, juce::Font::bold); };
        if (text.isEmpty() || SymbolGlyphs::needsSymbolFont (text)
            || (Millennium::enabled() && instanceStyle().externalFont.load()))
            return fallback();

        // Choose by the actual caption. The Latin logotype must survive a switch
        // to Chinese, while a user-named module may need the full language font.
        using namespace Y2KSkinFontData;
        const bool latin = ! requiresLanguageFont (text);
        const bool chinese = ! latin && currentLanguageIsChinese();
        SkinFontSpec spec {};
        enum DisplayFace { pixel = 2, luna, mirror, glass, desktopCN = 8, paperLatin, neonLatin = 11, crtLatin };
        int key;
        if (Millennium::enabled() && latin)
            return instrumentFont (height * uiScale() * 1.43f * skinFontSpec (getCurrentSkin()).scale);
        if (SignalChrome::enabled() && latin)
        {
            const bool crt = getCurrentSkin() == SkinId::crt;
            key = crt ? crtLatin : neonLatin;
            spec = skinFontSpec (getCurrentSkin());
            spec.scale = crt ? 1.90f : 1.28f;
        }
        else if (Metal::enabled() && latin)
        {
            key = mirror;
            spec = { "display:Audiowide", Audiowide_ttf, Audiowide_ttfSize, 1.24f, ChineseFace::sans };
        }
        else if (Desktop::enabled() && Desktop::luna() && latin)
        {
            key = luna;
            spec = { "display:Barlow", BarlowSemiCondensed_ttf, BarlowSemiCondensed_ttfSize, 1.61f, ChineseFace::sans };
        }
        else if (((Desktop::enabled() && Desktop::luna()) || Paper::enabled()) && chinese)
        {
            key = desktopCN;
            spec = { kCjkSkinFontId, NotoSansSC_otf, NotoSansSC_otfSize, 1.72f, ChineseFace::sans };
        }
        else if (Paper::enabled() && latin)
        {
            key = paperLatin;
            spec = skinFontSpec (SkinId::modern);
            spec.scale = 1.53f;
        }
        else if (Desktop::enabled() && latin)
        {
            key = pixel;
            spec = skinFontSpec (SkinId::pinkXP);
            spec.scale = 1.48f;
        }
        else if (Liquid::enabled() && latin)
        {
            key = glass;
            spec = skinFontSpec (SkinId::glass);
            spec.scale = 1.55f;
        }
        else if (chinese)
            return chineseDisplayFont (text, fallback(), height);
        else return fallback();

        const auto font = cachedFont (key, height, 0, [&]
        {
            const auto tf = typefaceFromCache (spec.id, spec.data, (size_t) spec.size);
            const auto h = height * uiScale() * spec.scale;
            return juce::Font ((tf != nullptr ? juce::FontOptions (tf) : juce::FontOptions())
                                 .withFallbacks (uiFallbackFamilies()).withHeight (h));
        });
        return font;
    }

    juce::Font SymbolGlyphs::rebase (const juce::Font& base, const juce::String& text)
    {
        if (! needsSymbolFont (text))
            return base;
        return makeSymbolFont (base.getHeight());
    }

    juce::Font SymbolGlyphs::buttonFont (const juce::String& text, float height, int styleFlags)
    {
        // English labels such as SKIN, Grid and FPS also occur inside a CJK
        // interface. Measure and paint them in the same face as the title.
        if (Metal::enabled() && ! requiresLanguageFont (text) && ! isSymbolsOnly (text))
            return captionFont (text, height * .92f);

        // CJK 方块字撑满字面框，按钮里视觉比英文大 —— 在语言包 @fontScale
        //   的全局校正之外，按钮文字再收紧 10%（英文界面 0.9 系数不生效）。
        return controlLabelFont (text, getFont (text, cjkFontActive() ? height * 0.9f : height, styleFlags));
    }

    juce::Font SymbolGlyphs::iconFont (float height, int styleFlags)
    {
        // 图标字符在任何语言下都必须与英文界面完全一致（字形 + 尺寸 + 位置）。
        //   因此高度只走"语言无关"的换算：1.5x 主字号放大 + uiScale 密度缩放，
        //   **不**应用语言包 @fontScale / @minFontHeight（否则中文模式下图标会
        //   比英文模式缩小、居中位置跟着微移）。
        //   英文界面下 instanceStyle().fontScale=1 / 无 minFontHeight，本路径与 getFont 结果相同。
        const float scaled = (height >= 8.0f) ? height * 1.5f : height;
        const float h = scaled * uiScale();

        // 英文 UI 字体不可用时 makeSymbolFont 会退回同族系统字体，
        //   不会得到"当前语言字体"（否则中英文界面图标风格会不一致）。
        juce::ignoreUnused (styleFlags);
        return makeSymbolFont (h);
    }

    void SymbolGlyphs::drawIconGlyph (juce::Graphics& g,
                                      const juce::String& glyph,
                                      juce::Rectangle<int> area,
                                      float fontHeight,
                                      juce::Colour colour,
                                      int pixelSkinDx,
                                      int pixelSkinDy)
    {
        const auto shown = y2k::tr (glyph);

        // 高度上限：图标字不许超出按钮（VT323 这类高行框字体会把 _ * 顶出按钮）。
        //   +1 容差：像素复古的 iconFont(11)=16.5 落在 16px 按钮里，保持旧观感。
        const auto font = fitFontToHeight (iconFont (fontHeight, juce::Font::bold),
                                           (float) area.getHeight() + 1.0f);
        g.setColour (colour);

        // 像素复古：保持旧版逐像素外观（行框居中 + 调用方手调偏移）
        if (usesPixelBevel (instanceStyle().currentSkin))
        {
            g.setFont (font);
            g.drawText (shown, area.translated (pixelSkinDx, pixelSkinDy),
                        juce::Justification::centred, false);
            return;
        }

        // 其它风格：按字形**轮廓墨迹**包围盒居中 —— 与字体 metrics 无关。
        //   用轮廓而不是 getBoundingBox（行框），否则 _ 还是贴底、* 还是顶天。
        const auto ink = cachedGlyphInk (font, shown);
        if (ink.isEmpty())
        {
            g.setFont (font);
            g.drawText (shown, area, juce::Justification::centred, false);
            return;
        }

        juce::GlyphArrangement ga;
        ga.addLineOfText (font, shown, 0.0f, 0.0f);
        if (ga.getNumGlyphs() <= 0)
        {
            g.setFont (font);
            g.drawText (shown, area, juce::Justification::centred, false);
            return;
        }

        const float dx = std::floor ((float) area.getCentreX() - ink.getCentreX() + 0.5f);
        const float dy = std::floor ((float) area.getCentreY() - ink.getCentreY() + 0.5f);
        ga.moveRangeOfGlyphs (0, -1, dx, dy);
        ga.draw (g);
    }

    juce::Font SymbolGlyphs::infinityFont (float height, int styleFlags)
    {
        // 字号口径与 iconFont 完全一致：语言无关（1.5x + uiScale），
        //   这样中英文界面里 ∞ 的大小与位置逐像素相同。
        const float scaled = (height >= 8.0f) ? height * 1.5f : height;
        const float h = scaled * uiScale();

        // 显式绑定包含非空 ∞ (U+221E) 字形的系统 Typeface，杜绝中文模式下被
        //   LookAndFeel::getTypefaceForFont 劫持成 ChillBitmap（其 cmap 中 ∞ 为空白字形）。
        juce::ignoreUnused (styleFlags);
        juce::Typeface::Ptr infTf;
        {
            const juce::ScopedLock sl (typefaceCacheLock());
            if (gInfinityTypeface == nullptr)
            {
                const juce::String infStr = juce::String::fromUTF8 ("\xE2\x88\x9E");
                static const char* const kCandidates[] = {
                    "Arial Unicode MS", "Segoe UI Symbol", "Segoe UI",
                    "Apple Symbols", "Lucida Grande", "Arial", "DejaVu Sans"
                };
                for (const char* family : kCandidates)
                {
                    if (juce::Font::findAllTypefaceStyles (family).isEmpty())
                        continue;
                    auto cand = juce::Font::getDefaultTypefaceForFont (
                        juce::Font (juce::FontOptions (family, 16.0f, juce::Font::plain)));
                    if (cand != nullptr)
                    {
                        const juce::Font probeFont (juce::FontOptions (cand).withHeight (20.0f));
                        if (! measureInk (probeFont, infStr).isEmpty())
                        {
                            gInfinityTypeface = cand;
                            break;
                        }
                    }
                }
            }
            infTf = gInfinityTypeface;
        }

        if (infTf != nullptr)
            return juce::Font (juce::FontOptions (infTf)
                                   .withFallbacks (symbolFallbackFamilies())
                                   .withHeight (h));

        return makeSymbolFont (h);
    }

    // ==========================================================
    // 混排文本 run 化
    //   Silkscreen 没有任何装饰符号字形（靠系统回退），ChillBitmap 没有任何
    //   拉丁字形；两者都**不能**整串绘制混排文本。这里按字符类别切分：
    //     · 装饰符号 → 英文 UI 字体（+ 符号回退族）
    //     · 其余（CJK / 拉丁 / 标点）→ 当前语言字体
    //   英文界面下两字体相同，splitRuns 直接返回单 run（零开销）。
    // ==========================================================
    std::vector<SymbolGlyphs::Run> SymbolGlyphs::splitRuns (const juce::String& text)
    {
        std::vector<Run> runs;
        if (text.isEmpty())
            return runs;

        // 英文界面 / 字体尚未就绪：单 run
        if (! cjkFontActive())
        {
            runs.push_back ({ text, false });
            return runs;
        }

        // 纯 ASCII / 纯符号：保持既有"整串选字体"行为，避免无谓拆分
        if (! requiresLanguageFont (text))
        {
            runs.push_back ({ text, needsSymbolFont (text) });
            return runs;
        }

        // 混排：按下标切分（避免逐字符构造 String，本函数在绘制热路径上）。
        //   用 String::operator[] 按 UTF-16 单元遍历，与 substring 的下标口径
        //   一致（CharPointer 的 getAndAdvance 会把代理对合并成一个码点，
        //   下标就会和 substring 错位 —— emoji 命名主题会踩到）。
        int chunkStart = 0;
        bool chunkIsSymbol = false;
        bool started = false;

        for (int i = 0; i < text.length(); ++i)
        {
            const juce_wchar c = text[i];
            const bool isSymbol = kBrokenSymbolGlyphs.containsChar (c);

            if (! started)
            {
                chunkIsSymbol = isSymbol;
                started = true;
            }
            else if (isSymbol != chunkIsSymbol)
            {
                runs.push_back ({ text.substring (chunkStart, i), chunkIsSymbol });
                chunkStart = i;
                chunkIsSymbol = isSymbol;
            }
        }

        if (chunkStart < text.length())
            runs.push_back ({ text.substring (chunkStart), chunkIsSymbol });

        return runs;
    }

    float SymbolGlyphs::getTextWidth (const juce::String& text, const juce::Font& baseFont)
    {
        float width = 0.0f;

        for (const auto& run : splitRuns (text))
        {
            const auto& font = run.symbol ? makeSymbolFont (baseFont.getHeight()) : baseFont;
            width += juce::GlyphArrangement::getStringWidth (font, run.text);
        }

        return width;
    }

    void SymbolGlyphs::drawText (juce::Graphics& g,
                                 const juce::String& text,
                                 juce::Rectangle<int> area,
                                 juce::Justification justification,
                                 const juce::Font& baseFont)
    {
        if (text.isEmpty() || area.isEmpty())
            return;

        // 多行：退回整串绘制（需要换行的文本极少包含装饰符号）
        if (text.containsChar ('\n'))
        {
            g.setFont (rebase (baseFont, text));
            g.drawFittedText (text, area, justification,
                              juce::jmax (1, (int) ((float) area.getHeight() / juce::jmax (1.0f, baseFont.getHeight()))),
                              1.0f);
            return;
        }

        const auto runs = splitRuns (text);

        // 垂直居中统一走"字形带"光学居中（跨字体一致，见 FontOptics）。
        //   JUCE 原生 drawText 是按行框居中的，不同字体墨迹在行框里的位置不同，
        //   同一控件换皮肤后文字会上下漂 0.5~2px。
        const int vFlags = justification.getOnlyVerticalFlags();
        const bool vCentred = (vFlags & juce::Justification::verticallyCentred) != 0;
        const float nudge = vCentred ? opticalNudge (baseFont) : 0.0f;

        // 单 run 且不是符号：走原生 drawText（保留省略号 / 压缩等行为）
        if (runs.size() == 1 && ! runs[0].symbol)
        {
            g.setFont (baseFont);
            g.drawText (text, area.toFloat().translated (0.0f, nudge), justification, false);
            return;
        }

        std::vector<std::pair<juce::Font, float>> runFonts;
        float totalWidth = 0.0f;

        for (const auto& run : runs)
        {
            const auto font = run.symbol ? makeSymbolFont (baseFont.getHeight()) : baseFont;
            const float w = juce::GlyphArrangement::getStringWidth (font, run.text);
            runFonts.emplace_back (font, w);
            totalWidth += w;
        }

        float x = (float) area.getX();
        const int hFlags = justification.getOnlyHorizontalFlags();
        if ((hFlags & juce::Justification::horizontallyCentred) != 0)
            x += ((float) area.getWidth() - totalWidth) * 0.5f;
        else if ((hFlags & juce::Justification::right) != 0)
            x += (float) area.getWidth() - totalWidth;

        float top = (float) area.getY();
        if (vCentred)
            top += ((float) area.getHeight() - baseFont.getHeight()) * 0.5f;
        else if ((vFlags & juce::Justification::bottom) != 0)
            top += (float) area.getHeight() - baseFont.getHeight();

        const float baseline = top + baseFont.getAscent() + nudge;

        // 用 addLineOfText（无 maxWidth 截断）而不是 drawText：
        //   Graphics::drawText 的 curtailment 会按 Silkscreen 的 advance 判断
        //   "放不下"，而实际回退字形（如 ♥ 整 em 宽）更宽 —— 16px 图标框里
        //   爱心/五角星会被整颗丢弃，正是 mac 上调色板图标与主题图标空白的原因。
        juce::Graphics::ScopedSaveState save (g);
        g.reduceClipRegion (area);

        juce::GlyphArrangement arrangement;
        for (size_t i = 0; i < runs.size(); ++i)
        {
            arrangement.addLineOfText (runFonts[i].first, runs[i].text, x, baseline);
            x += runFonts[i].second;
        }
        arrangement.draw (g);
    }

    void SymbolGlyphs::appendRuns (juce::AttributedString& as,
                                   const juce::String& text,
                                   const juce::Font& baseFont,
                                   juce::Colour colour)
    {
        for (const auto& run : splitRuns (text))
        {
            const auto& font = run.symbol ? makeSymbolFont (baseFont.getHeight()) : baseFont;
            as.append (run.text, font, colour);
        }
    }

    // ======================================================
    // 静态文本位图缓存（v2.9.6 性能）
    //   mac 上 Editor GL（CPE）渲染下，drawText 每帧触发 HarfBuzz 塑形 +
    //   逐 glyph 的 GL 调用，NSOpenGL 驱动（Metal 转译层）下开销是
    //   Windows 的约 10 倍。标题栏、轴标签等「内容不变但组件每帧全量
    //   重绘」的静态文本是 GL 线程最大热点。
    //   这里把静态文本一次性 CPU 光栅化成 ARGB Image，之后每帧只需
    //   一次 drawImageAt（单纹理 quad），热点降一个数量级。
    //   缓存 key 含文本/字号/颜色/缩放，主题切换后 key 变化自然失效；
    //   容量上限保护避免极端主题组合下内存失控。
    //
    //   v3.x（mac 性能）：位图按"设备像素缩放"光栅化（StaticText）。Retina 下
    //   Graphics 变换含 2x 缩放，1x 位图既会被放大发虚，又走不了 JUCE 的整数
    //   平移 blit 快速路径（退化成 clipToPath → EdgeTable → 变换采样）。
    //   设备分辨率位图配合 drawAt 的设备像素对齐，绘制只剩一次纹理 blit。
    // ======================================================
    namespace
    {
        struct StaticTextKey
        {
            juce::String shown;
            float fontHeight;
            int styleFlags;
            juce::uint32 colour, shadow;
            float uiScaleValue;
            int fontKind;
            bool padded;
            juce::uint32 generation;
            float scale;

            bool operator== (const StaticTextKey& o) const noexcept
            {
                return fontHeight == o.fontHeight && styleFlags == o.styleFlags
                    && colour == o.colour && shadow == o.shadow
                    && uiScaleValue == o.uiScaleValue && fontKind == o.fontKind
                    && padded == o.padded
                    && generation == o.generation && scale == o.scale
                    && shown == o.shown;
            }
        };

        struct StaticTextKeyHash
        {
            size_t operator() (const StaticTextKey& k) const noexcept
            {
                size_t h = (size_t) k.shown.hash();
                auto mix = [&h] (size_t v) { h ^= v + 0x9e3779b97f4a7c15ull + (h << 6) + (h >> 2); };
                mix (std::hash<float>{} (k.fontHeight));
                mix ((size_t) k.styleFlags);
                mix ((size_t) k.colour);
                mix ((size_t) k.shadow);
                mix (std::hash<float>{} (k.uiScaleValue));
                mix ((size_t) k.fontKind);
                mix ((size_t) (k.padded ? 1 : 0));
                mix ((size_t) k.generation);
                mix (std::hash<float>{} (k.scale));
                return h;
            }
        };

        using StaticTextCache = std::unordered_map<StaticTextKey, StaticText, StaticTextKeyHash>;

        static std::atomic<juce::uint32>& staticTextCacheEpoch() noexcept
        {
            static std::atomic<juce::uint32> ep { 1u };
            return ep;
        }

        // 有意不析构（同 fontCacheState）；正常释放走 releaseTypefaceCache
        juce::CriticalSection& staticTextCacheLock()
        {
            static auto& cs = *new juce::CriticalSection();
            return cs;
        }

        StaticTextCache& staticTextCache()
        {
            static auto& cache = *new StaticTextCache();
            return cache;
        }

        // 设备像素缩放：量化到 0.25 档，限制缓存键数量（窗口跨屏时才会变化）
        float quantiseDeviceScale (float s) noexcept
        {
            if (! std::isfinite (s) || s <= 0.0f)
                return 1.0f;
            return juce::jlimit (1.0f, 4.0f, std::round (s * 4.0f) / 4.0f);
        }

        // padForSymbols：含符号 run 时位图四周留白、文字不贴边（回退字形常比
        //   主字体的 ascent/advance 更大）；仅 drawCachedSymbolText 使用，
        //   其余调用方的位图尺寸 / 排版保持不变。
        StaticText buildStaticText (const juce::String& text,
                                    float fontHeight,
                                    int styleFlags,
                                    juce::Colour colour,
                                    juce::Colour shadowColour,
                                    StaticTextFont fontKind,
                                    float scale,
                                    bool translate = true,
                                    bool padForSymbols = false);

        juce::Font makeStaticTextFont (StaticTextFont kind, const juce::String& shown,
                                       float fontHeight, int styleFlags)
        {
            switch (kind)
            {
                case StaticTextFont::axis:       return getAxisFont (fontHeight, styleFlags);
                case StaticTextFont::symbolAuto: return SymbolGlyphs::getFont (shown, fontHeight, styleFlags);
                case StaticTextFont::button:     return SymbolGlyphs::buttonFont (shown, fontHeight, styleFlags);
                case StaticTextFont::icon:       return SymbolGlyphs::iconFont (fontHeight, styleFlags);
                case StaticTextFont::ui:
                default:                         return getFont (fontHeight, styleFlags);
            }
        }

        StaticTextFont kindFor (bool axisFont) noexcept
        {
            return axisFont ? StaticTextFont::axis : StaticTextFont::ui;
        }

        juce::Point<float> layoutStaticText (const StaticText& t,
                                             juce::Rectangle<float> area,
                                             juce::Justification justification);
    }

    static void releaseStaticTextCache()
    {
        const juce::ScopedLock sl (staticTextCacheLock());
        staticTextCache().clear();
        staticTextCacheEpoch().fetch_add (1u, std::memory_order_release);
    }

    void StaticText::drawAt (juce::Graphics& g, float x, float y) const
    {
        if (! image.isValid())
            return;

        if (scale == 1.0f)
        {
            g.drawImageAt (image, juce::roundToInt (x), juce::roundToInt (y), false);
            return;
        }

        // 对齐到设备像素：补偿 1/scale * scale 负向 1-ULP 截断（如 (5/1.5)*1.5=4.9999995），
        //   使 JUCE renderImage 的 ((int)(tx*256) & 224) == 0 恒成立，100% 走无变换整数 blit 快速路径。
        const float px = std::round (x * scale);
        const float py = std::round (y * scale);
        const float sx = (px + (px >= 0.0f ? 2.0e-3f : -2.0e-3f)) / scale;
        const float sy = (py + (py >= 0.0f ? 2.0e-3f : -2.0e-3f)) / scale;
        g.drawImageTransformed (image,
                                juce::AffineTransform::scale (1.0f / scale).translated (sx, sy),
                                false);
    }

    StaticText cachedStaticText (juce::Graphics& g,
                                 const juce::String& text,
                                 float fontHeight,
                                 int styleFlags,
                                 juce::Colour colour,
                                 juce::Colour shadowColour,
                                 bool axisFont)
    {
        const float scale = quantiseDeviceScale (g.getInternalContext().getPhysicalPixelScaleFactor());
        return buildStaticText (text, fontHeight, styleFlags, colour, shadowColour, kindFor (axisFont), scale);
    }

    void drawCachedText (juce::Graphics& g,
                         const juce::String& text,
                         juce::Rectangle<int> area,
                         juce::Justification justification,
                         float fontHeight,
                         int styleFlags,
                         juce::Colour colour,
                         bool axisFont)
    {
        drawCachedText (g, text, area.toFloat(), justification, fontHeight, styleFlags, colour, axisFont);
    }

    void drawCachedText (juce::Graphics& g,
                         const juce::String& text,
                         juce::Rectangle<float> area,
                         juce::Justification justification,
                         float fontHeight,
                         int styleFlags,
                         juce::Colour colour,
                         bool axisFont)
    {
        if (text.isEmpty() || area.isEmpty())
            return;

        // 位图烘焙不透明色，绘制时用当前填充色的 alpha 调制（renderImage 语义）
        //   → 与 drawText 的"字形覆盖率 × 颜色 alpha"等价，且不同 alpha 共享同一位图。
        g.setColour (colour);
        const auto t = cachedStaticText (g, text, fontHeight, styleFlags,
                                         colour.withAlpha (1.0f),
                                         juce::Colours::transparentBlack, axisFont);

        // 放不下：drawText 会整颗丢弃溢出的 glyph —— 退回原路径保持完全一致
        if (! t.isValid() || t.textWidth > area.getWidth())
        {
            const auto previousFont = g.getCurrentFont();
            const juce::ScopeGuard restoreFont { [&] { g.setFont (previousFont); } };
            g.setFont (axisFont ? getAxisFont (fontHeight, styleFlags)
                                : getFont (fontHeight, styleFlags));
            g.drawText (y2k::tr (text), area, justification, false);
            return;
        }

        const auto pos = layoutStaticText (t, area, justification);
        t.drawAt (g, pos.x, pos.y);
    }

    void drawCachedSymbolText (juce::Graphics& g,
                               const juce::String& text,
                               juce::Rectangle<int> area,
                               juce::Justification justification,
                               float fontHeight,
                               int styleFlags,
                               juce::Colour colour,
                               StaticTextFont fontKind,
                               juce::Colour shadowColour,
                               bool translate)
    {
        if (text.isEmpty() || area.isEmpty())
            return;

        // 无阴影：位图烘焙不透明色、按填充色 alpha 调制（不同 alpha 共享位图）；
        //   有阴影：两层颜色原样烘焙，以不透明填充色绘制。
        const bool hasShadow = ! shadowColour.isTransparent();
        g.setColour (hasShadow ? colour.withAlpha (1.0f) : colour);

        const float scale = quantiseDeviceScale (g.getInternalContext().getPhysicalPixelScaleFactor());
        const auto t = buildStaticText (text, fontHeight, styleFlags,
                                        hasShadow ? colour : colour.withAlpha (1.0f),
                                        shadowColour, fontKind, scale, translate, true);

        // 缓存失败 / 横向放不下（单 run 普通文本在原路径会丢 glyph）：走原路径保持一致
        if (! t.isValid() || t.textWidth > (float) area.getWidth())
        {
            const auto shown = translate ? y2k::tr (text) : text;
            const auto font = makeStaticTextFont (fontKind, shown, fontHeight, styleFlags);
            if (hasShadow)
            {
                g.setColour (shadowColour);
                SymbolGlyphs::drawText (g, shown, area.translated (1, 1), justification, font);
            }
            g.setColour (colour);
            SymbolGlyphs::drawText (g, shown, area, justification, font);
            return;
        }

        // SymbolGlyphs::drawText 语义：超出部分按 area 裁剪（不丢 glyph）
        const auto pos = layoutStaticText (t, area.toFloat(), justification);
        const bool fits = pos.x >= (float) area.getX()
                       && pos.y >= (float) area.getY()
                       && pos.x + (float) t.getWidth()  <= (float) area.getRight()
                       && pos.y + (float) t.getHeight() <= (float) area.getBottom();
        if (fits)
        {
            t.drawAt (g, pos.x, pos.y);
            return;
        }

        juce::Graphics::ScopedSaveState save (g);
        g.reduceClipRegion (area);
        t.drawAt (g, pos.x, pos.y);
    }

    namespace
    {
    juce::Point<float> layoutStaticText (const StaticText& t,
                                         juce::Rectangle<float> area,
                                         juce::Justification justification)
    {
        // 与 Graphics::drawText 相同的排版：文本行（宽 textWidth、高 fontH）按
        //   justification 放入 area；位图内文字左缘在 originX、行顶在 textTop。
        float x = area.getX() - t.originX;
        const int hFlags = justification.getOnlyHorizontalFlags();
        if ((hFlags & juce::Justification::horizontallyCentred) != 0)
            x += (area.getWidth() - t.textWidth) * 0.5f;
        else if ((hFlags & juce::Justification::right) != 0)
            x += area.getWidth() - t.textWidth;

        // 垂直：位图内文字垂直居中排在 [boxTop, boxTop + boxHeight) 的框里。居中时
        //   直接对齐两个框的中心（与行高的具体口径无关；仅有 ≤ 半个设备像素的对齐取整）。
        float y = area.getY();
        const int vFlags = justification.getOnlyVerticalFlags();
        if ((vFlags & juce::Justification::verticallyCentred) != 0)
            y += (area.getHeight() - t.boxHeight) * 0.5f - t.boxTop;
        else if ((vFlags & juce::Justification::bottom) != 0)
            y += area.getHeight() - t.lineHeight - t.textTop;
        else
            y -= t.textTop;

        return { x, y };
    }
    } // namespace

    juce::Image cachedStaticTextImage (const juce::String& text,
                                       float fontHeight,
                                       int styleFlags,
                                       juce::Colour colour,
                                       juce::Colour shadowColour,
                                       bool axisFont)
    {
        return buildStaticText (text, fontHeight, styleFlags, colour, shadowColour, kindFor (axisFont), 1.0f).image;
    }

    namespace
    {
    StaticText rasterizeStaticTextBitmap (const juce::String& shown,
                                          float fontHeight,
                                          int styleFlags,
                                          juce::Colour colour,
                                          juce::Colour shadowColour,
                                          StaticTextFont fontKind,
                                          float scale,
                                          bool padForSymbols)
    {
        const juce::Font font = makeStaticTextFont (fontKind, shown, fontHeight, styleFlags);

        bool hasSymbolRun = false;
        if (padForSymbols)
            for (const auto& run : SymbolGlyphs::splitRuns (shown))
                hasSymbolRun = hasSymbolRun || run.symbol;

        const int padX = hasSymbolRun ? (int) std::ceil (font.getHeight() * 0.15f) + 1 : 0;
        const int padY = hasSymbolRun ? (int) std::ceil (font.getHeight() * 0.35f) : 0;

        const float textW = SymbolGlyphs::getTextWidth (shown, font);
        if ((int) std::ceil (textW) <= 0 || (int) std::ceil (font.getHeight()) <= 0)
            return {};
        const int w = (int) std::ceil (textW) + 4 + 2 * padX;
        const int h = (int) std::ceil (font.getHeight()) + 3 + 2 * padY;

        const int pw = juce::jmax (1, (int) std::ceil ((float) w * scale));
        const int ph = juce::jmax (1, (int) std::ceil ((float) h * scale));
        juce::Image img (juce::Image::ARGB, pw, ph, true, juce::SoftwareImageType());
        {
            juce::Graphics g2 (img);
            if (scale != 1.0f)
                g2.addTransform (juce::AffineTransform::scale (scale));

            const auto just = hasSymbolRun ? juce::Justification::centred
                                           : juce::Justification::centredLeft;
            if (! shadowColour.isTransparent())
            {
                g2.setColour (shadowColour);
                SymbolGlyphs::drawText (g2, shown, { 1, 1, w - 2, h - 2 }, just, font);
            }
            g2.setColour (colour);
            SymbolGlyphs::drawText (g2, shown, { 0, 0, w - 2, h - 2 }, just, font);
        }

        StaticText t;
        t.image      = img;
        t.scale      = scale;
        t.width      = w;
        t.height     = h;
        t.textWidth  = textW;
        t.boxTop     = (float) padY;
        t.boxHeight  = (float) (h - 2 - 2 * padY);
        t.lineHeight = font.getHeight();
        t.textTop    = ((float) (h - 2) - t.lineHeight) * 0.5f;
        t.originX    = hasSymbolRun ? ((float) (w - 2) - textW) * 0.5f : 0.0f;
        return t;
    }

    StaticText buildStaticText (const juce::String& text,
                                float fontHeight,
                                int styleFlags,
                                juce::Colour colour,
                                juce::Colour shadowColour,
                                StaticTextFont fontKind,
                                float scale,
                                bool translate,
                                bool padForSymbols)
    {
        if (text.isEmpty())
            return {};

        const juce::uint32 fontGen = getFontGeneration();
        const juce::uint32 langGen = y2k::i18n::getGeneration();
        const juce::uint32 epoch   = staticTextCacheEpoch().load (std::memory_order_acquire);
        const float        uiSc    = uiScale();
        const juce::uint32 colArgb = colour.getARGB();
        const juce::uint32 shdArgb = shadowColour.getARGB();

        // L1 thread_local 256 槽无锁直映缓存：命中时同时跳过 y2k::tr SpinLock 与 staticTextCacheLock
        struct L1TextSlot
        {
            juce::String rawText;
            float        fontHeight   = 0.0f;
            int          styleFlags   = 0;
            juce::uint32 colArgb      = 0;
            juce::uint32 shdArgb      = 0;
            float        uiScaleValue = 0.0f;
            float        scale        = 0.0f;
            juce::uint32 fontGen      = 0;
            juce::uint32 langGen      = 0;
            juce::uint32 epoch        = 0;
            uint8_t      flags        = 0; // bits 0..3: fontKind, 4: translate, 5: padForSymbols
            StaticText   value;
        };
        thread_local L1TextSlot l1Cache[256];

        const uint8_t l1Flags = (uint8_t) (((int) fontKind & 0x0f)
                                           | (translate ? 0x10 : 0)
                                           | (padForSymbols ? 0x20 : 0));
        uint32_t l1Hash = (uint32_t) text.hash() ^ (colArgb * 2654435761u) ^ (shdArgb * 2246822519u)
                        ^ ((uint32_t) (fontHeight * 16.0f) * 3266489917u)
                        ^ ((uint32_t) (scale * 16.0f) * 668265263u)
                        ^ ((uint32_t) l1Flags * 374761393u) ^ (fontGen * 2654435761u) ^ langGen;
        l1Hash ^= l1Hash >> 16;
        l1Hash *= 0x85ebca6bu;
        l1Hash ^= l1Hash >> 13;
        auto& l1 = l1Cache[l1Hash & 255u];

        if (l1.epoch == epoch && l1.fontGen == fontGen && l1.langGen == langGen
            && l1.flags == l1Flags && l1.colArgb == colArgb && l1.shdArgb == shdArgb
            && l1.fontHeight == fontHeight && l1.styleFlags == styleFlags
            && l1.uiScaleValue == uiSc && l1.scale == scale && l1.rawText == text
            && l1.value.isValid())
        {
            return l1.value;
        }

        const auto storeL1 = [&] (const StaticText& v)
        {
            if (v.isValid())
            {
                l1.rawText      = text;
                l1.fontHeight   = fontHeight;
                l1.styleFlags   = styleFlags;
                l1.colArgb      = colArgb;
                l1.shdArgb      = shdArgb;
                l1.uiScaleValue = uiSc;
                l1.scale        = scale;
                l1.fontGen      = fontGen;
                l1.langGen      = langGen;
                l1.epoch        = epoch;
                l1.flags        = l1Flags;
                l1.value        = v;
            }
        };

        // 界面语言：位图里画的是译文（键里也是译文 + 字体代次，切语言 / 换字体自然失效）
        const juce::String shown = translate ? y2k::tr (text) : text;

        // drawCachedSymbolText：多行文本走 drawFittedText，不做位图缓存（调用方回退原路径）
        if (shown.isEmpty() || (padForSymbols && shown.containsChar ('\n')))
            return {};

        StaticTextKey key { shown, fontHeight, styleFlags,
                            colArgb, shdArgb,
                            uiSc, (int) fontKind, padForSymbols,
                            fontGen, scale };

        // 持锁查找缓存，防止跨上下文/跨线程访问破坏 unordered_map
        {
            const juce::ScopedLock sl (staticTextCacheLock());
            auto& cache = staticTextCache();
            const auto it = cache.find (key);
            if (it != cache.end())
            {
                storeL1 (it->second);
                return it->second;
            }
        }

        // 实时拖动调色预览期：未命中时直接返回空，让调用方走 GPU 直接字形绘制，
        // 避免高频临时颜色每帧分配软件位图 + 上传纹理并冲爆 1024 槽位触发整表淘汰。
        if (isThemeLivePreviewActive())
            return {};

        StaticText t = rasterizeStaticTextBitmap (shown, fontHeight, styleFlags,
                                                  colour, shadowColour, fontKind, scale, padForSymbols);
        if (! t.isValid())
            return {};

        // 容量保护：超限时仅渐进淘汰 1/4 条目（避免整表 clear() 瞬间打断全部在用 ImagePixelData* GL 纹理）
        {
            const juce::ScopedLock sl (staticTextCacheLock());
            auto& cache = staticTextCache();
            if (cache.size() >= 1536)
            {
                size_t toDrop = cache.size() / 4;
                for (auto it = cache.begin(); it != cache.end() && toDrop > 0; --toDrop)
                    it = cache.erase (it);
                staticTextCacheEpoch().fetch_add (1u, std::memory_order_release);
            }
            cache.emplace (std::move (key), t);
        }
        storeL1 (t);
        return t;
    }
    } // namespace

    void DynamicTextSlot::draw (juce::Graphics& g,
                                const juce::String& text,
                                juce::Rectangle<float> area,
                                juce::Justification justification,
                                float fontHeight,
                                int styleFlags,
                                juce::Colour colour,
                                bool axisFont,
                                bool translate)
    {
        if (text.isEmpty() || area.isEmpty())
            return;

        g.setColour (colour);
        const float scale          = quantiseDeviceScale (g.getInternalContext().getPhysicalPixelScaleFactor());
        const float uiSc           = uiScale();
        const juce::uint32 fontGen = getFontGeneration();
        const juce::uint32 langGen = y2k::i18n::getGeneration();
        const juce::Colour opaque  = colour.withAlpha (1.0f);
        const juce::uint32 rgbKey  = opaque.getARGB();

        if (! (baked.isValid()
               && lastFontGen == fontGen && lastLangGen == langGen
               && lastAxisFont == axisFont && lastTranslate == translate
               && lastRgb == rgbKey && lastFontHeight == fontHeight
               && lastStyleFlags == styleFlags && lastUiScale == uiSc
               && lastScale == scale && lastText == text))
        {
            if (isThemeLivePreviewActive())
            {
                const auto previousFont = g.getCurrentFont();
                const juce::ScopeGuard restoreFont { [&] { g.setFont (previousFont); } };
                g.setFont (axisFont ? getAxisFont (fontHeight, styleFlags)
                                    : getFont (fontHeight, styleFlags));
                g.drawText (translate ? y2k::tr (text) : text, area, justification, false);
                return;
            }

            const juce::String shown = translate ? y2k::tr (text) : text;
            baked          = rasterizeStaticTextBitmap (shown, fontHeight, styleFlags,
                                                        opaque, juce::Colours::transparentBlack,
                                                        kindFor (axisFont), scale, false);
            lastText       = text;
            lastFontHeight = fontHeight;
            lastStyleFlags = styleFlags;
            lastRgb        = rgbKey;
            lastUiScale    = uiSc;
            lastScale      = scale;
            lastFontGen    = fontGen;
            lastLangGen    = langGen;
            lastAxisFont   = axisFont;
            lastTranslate  = translate;
        }

        if (! baked.isValid() || baked.textWidth > area.getWidth())
        {
            const auto previousFont = g.getCurrentFont();
            const juce::ScopeGuard restoreFont { [&] { g.setFont (previousFont); } };
            g.setFont (axisFont ? getAxisFont (fontHeight, styleFlags)
                                : getFont (fontHeight, styleFlags));
            g.drawText (translate ? y2k::tr (text) : text, area, justification, false);
            return;
        }

        const auto pos = layoutStaticText (baked, area, justification);
        baked.drawAt (g, pos.x, pos.y);
    }

    // 坐标轴/刻度专用字体：不放大，保持原始尺寸
    juce::Font getAxisFont(float height, int styleFlags)
    {
        return makeFontRaw(height, styleFlags);
    }

    juce::String formatFreqHz(float hz)
    {
        if (hz >= 1000.0f)
            return juce::String(hz / 1000.0f, 1) + " kHz";
        return juce::String((int) std::lround(hz)) + " Hz";
    }

    juce::String noteNameForHz(float hz)
    {
        if (! std::isfinite(hz) || hz < 16.0f || hz > 20000.0f)
            return {};

        static const char* names[12] = { "C", "C#", "D", "D#", "E", "F",
                                         "F#", "G", "G#", "A", "A#", "B" };
        const float midi = 69.0f + 12.0f * std::log2(hz / 440.0f);
        if (! std::isfinite(midi) || midi < 12.0f || midi > 132.0f)
            return {};

        const int n   = juce::roundToInt(midi);
        const int pc  = ((n % 12) + 12) % 12;
        const int oct = n / 12 - 1;
        return juce::String(names[pc]) + juce::String(oct);
    }

    // ==========================================================
    // 前景色可读性兜底（WCAG 相对亮度 / 对比度）
    // ==========================================================
    namespace
    {
        float srgbToLinear (juce::uint8 v) noexcept
        {
            struct SrgbLut
            {
                float table[256];
                SrgbLut() noexcept
                {
                    for (int i = 0; i < 256; ++i)
                    {
                        const float s = (float) i / 255.0f;
                        table[i] = (s <= 0.04045f) ? (s / 12.92f)
                                                   : std::pow ((s + 0.055f) / 1.055f, 2.4f);
                    }
                }
            };
            static const SrgbLut lut;
            return lut.table[v];
        }

        float relativeLuminance (juce::Colour c) noexcept
        {
            return 0.2126f * srgbToLinear (c.getRed())
                 + 0.7152f * srgbToLinear (c.getGreen())
                 + 0.0722f * srgbToLinear (c.getBlue());
        }

        float contrastRatio (juce::Colour a, juce::Colour b) noexcept
        {
            const float la = relativeLuminance (a);
            const float lb = relativeLuminance (b);
            return (juce::jmax (la, lb) + 0.05f) / (juce::jmin (la, lb) + 0.05f);
        }
    }

    juce::Colour readableInkOn (juce::Colour fill, float minContrast)
    {
        struct ReadableSlot
        {
            uint32_t     gen = 0;
            uint32_t     bgRgb = 0;
            uint32_t     cBits = 0;
            uint32_t     inkSig = 0;
            juce::Colour out;
        };
        thread_local ReadableSlot cache[32];

        const uint32_t gen = getAppearanceGeneration();
        const uint32_t bgRgb = fill.getARGB() & 0x00ffffffu;
        uint32_t cBits = 0;
        std::memcpy (&cBits, &minContrast, sizeof (uint32_t));
        const uint32_t inkSig = ink.getARGB() ^ (selInk.getARGB() * 2654435761u);
        uint32_t h = (bgRgb * 2654435761u) ^ (cBits * 2246822519u) ^ inkSig;
        h ^= h >> 16;
        h *= 0x85ebca6bu;
        auto& slot = cache[h & 31u];
        if (slot.gen == gen && slot.bgRgb == bgRgb && slot.cBits == cBits && slot.inkSig == inkSig)
            return slot.out;

        const auto bg = fill.withAlpha (1.0f);

        // 主题 ink 优先 —— 其余 10 套预设主题都在 11:1 以上，保持原有配色观感
        juce::Colour best = ink;
        if (contrastRatio (ink, bg) < minContrast)
        {
            // 兜底：Starlight(1.48:1) / Cyber Lilac(1.04:1) 这类"face 与 ink 同为深色"，
            //   以及用户把 Control 调得与 Text 接近的自定义主题。挑对比度最高的候选，
            //   保证文字至少可读（这两套主题会落到纯白）。
            const juce::Colour candidates[] = { ink, selInk,
                                                juce::Colours::black, juce::Colours::white };
            best = juce::Colours::white;
            float bestRatio = 0.0f;
            for (const auto c : candidates)
            {
                const auto r = contrastRatio (c, bg);
                if (r > bestRatio) { bestRatio = r; best = c; }
            }
        }
        slot.gen    = gen;
        slot.bgRgb  = bgRgb;
        slot.cBits  = cBits;
        slot.inkSig = inkSig;
        slot.out    = best;
        return best;
    }

    void drawHoverRuler(juce::Graphics& g, juce::Rectangle<int> canvas,
                        juce::Point<int> pos, const juce::String& readoutSource)
    {
        if (readoutSource.isEmpty() || canvas.isEmpty())
            return;

        juce::Graphics::ScopedSaveState savedState (g);

        if (! g.reduceClipRegion (canvas)) return;

        // 读数里的文字部分按界面语言翻译（数字走模板：如 "PAN L{0}"）
        const juce::String readout = y2k::tr (readoutSource);

        const int x = pos.x;
        const int y = pos.y;
        const auto& tokens = getSkinTokens();

        // 1) 十字标尺线（跟随当前视觉风格）
        if (Millennium::enabled())
        {
            if (!g.reduceClipRegion (canvas)) return;
            Millennium::drawCursor (g, canvas, x, y);
        }
        else switch (tokens.frameStyle)
        {
            case FrameStyle::neonTube:
                g.setColour (sel.withAlpha (0.22f));
                g.fillRect (x - 1, canvas.getY(), 3, canvas.getHeight());
                g.fillRect (canvas.getX(), y - 1, canvas.getWidth(), 3);
                g.setColour (sel.interpolatedWith (juce::Colours::white, 0.40f).withAlpha (0.88f));
                g.fillRect (x, canvas.getY(), 1, canvas.getHeight());
                g.fillRect (canvas.getX(), y, canvas.getWidth(), 1);
                // 中心赛博准星四角标
                g.setColour (accent2.interpolatedWith (juce::Colours::white, 0.35f).withAlpha (0.90f));
                g.fillRect (x - 5, y - 5, 3, 1); g.fillRect (x - 5, y - 5, 1, 3);
                g.fillRect (x + 3, y - 5, 3, 1); g.fillRect (x + 5, y - 5, 1, 3);
                g.fillRect (x - 5, y + 5, 3, 1); g.fillRect (x - 5, y + 3, 1, 3);
                g.fillRect (x + 3, y + 5, 3, 1); g.fillRect (x + 5, y + 3, 1, 3);
                break;

            case FrameStyle::crtPhosphor:
            {
                // Tektronix 示波器磷光十字准星 + 中心区 16px 垂直标尺刻度
                g.setColour (sel.withAlpha (0.62f));
                g.fillRect (x, canvas.getY(), 1, canvas.getHeight());
                g.fillRect (canvas.getX(), y, canvas.getWidth(), 1);
                g.setColour (sel.withAlpha (0.78f));
                for (int d = 16; d <= 48; d += 16)
                {
                    if (x - d >= canvas.getX())     g.fillRect (x - d, y - 1, 1, 3);
                    if (x + d <  canvas.getRight()) g.fillRect (x + d, y - 1, 1, 3);
                    if (y - d >= canvas.getY())     g.fillRect (x - 1, y - d, 3, 1);
                    if (y + d <  canvas.getBottom())g.fillRect (x - 1, y + d, 3, 1);
                }
                g.setColour (sel);
                g.fillRect (x - 4, y, 9, 1);
                g.fillRect (x, y - 4, 1, 9);
                break;
            }

            case FrameStyle::frostedGlass:
            {
                // 磨砂玻璃清透十字标尺 + 晶莹玻璃准星环
                g.setColour (ink.withAlpha (0.32f));
                if (y - 4 > canvas.getY())
                    g.drawVerticalLine (x, (float) canvas.getY(), (float) (y - 4));
                if (y + 5 < canvas.getBottom())
                    g.drawVerticalLine (x, (float) (y + 5), (float) canvas.getBottom());
                if (x - 4 > canvas.getX())
                    g.drawHorizontalLine (y, (float) canvas.getX(), (float) (x - 4));
                if (x + 5 < canvas.getRight())
                    g.drawHorizontalLine (y, (float) (x + 5), (float) canvas.getRight());
                g.setColour (juce::Colours::white.withAlpha (0.28f));
                g.drawEllipse ((float) x - 3.5f, (float) y - 3.5f, 7.0f, 7.0f, 1.0f);
                g.setColour (sel.withAlpha (0.85f));
                g.drawEllipse ((float) x - 2.5f, (float) y - 2.5f, 5.0f, 5.0f, 1.25f);
                break;
            }

            case FrameStyle::pixelBevel:
                g.setColour (ink.withAlpha (0.58f));
                for (int py = canvas.getY(); py < canvas.getBottom(); py += 3)
                    g.fillRect (x, py, 1, juce::jmin (2, canvas.getBottom() - py));
                for (int px = canvas.getX(); px < canvas.getRight(); px += 3)
                    g.fillRect (px, y, juce::jmin (2, canvas.getRight() - px), 1);
                g.setColour (ink.withAlpha (0.85f));
                g.fillRect (x - 2, y, 5, 1);
                g.fillRect (x, y - 2, 1, 5);
                break;

            case FrameStyle::modernStudio:
            case FrameStyle::chromaNone:
            {
                // 演播室克制十字标尺：细线在光标中心留 4px 镂空 + 强调色微准星，不挡波形/峰值
                g.setColour (ink.withAlpha (0.36f));
                if (y - 4 > canvas.getY())
                    g.drawVerticalLine (x, (float) canvas.getY(), (float) (y - 4));
                if (y + 5 < canvas.getBottom())
                    g.drawVerticalLine (x, (float) (y + 5), (float) canvas.getBottom());
                if (x - 4 > canvas.getX())
                    g.drawHorizontalLine (y, (float) canvas.getX(), (float) (x - 4));
                if (x + 5 < canvas.getRight())
                    g.drawHorizontalLine (y, (float) (x + 5), (float) canvas.getRight());
                g.setColour (sel.withAlpha (0.85f));
                g.drawEllipse ((float) x - 2.5f, (float) y - 2.5f, 5.0f, 5.0f, 1.2f);
                break;
            }

            case FrameStyle::machinedChrome:
            {
                // 激光蚀刻金属十字标尺 + 强调色中心细准星
                g.setColour (ink.withAlpha (0.48f));
                g.drawVerticalLine (x, (float) canvas.getY(), (float) canvas.getBottom());
                g.drawHorizontalLine (y, (float) canvas.getX(), (float) canvas.getRight());
                g.setColour (sel.withAlpha (0.90f));
                g.fillRect (x - 3, y, 7, 1);
                g.fillRect (x, y - 3, 1, 7);
                break;
            }

            default:
                g.setColour (ink.withAlpha (0.46f));
                g.drawVerticalLine (x, (float) canvas.getY(), (float) canvas.getBottom());
                g.drawHorizontalLine (y, (float) canvas.getX(), (float) canvas.getRight());
                break;
        }

        // 2) 读数框：绘制在鼠标右上方，尺寸按文本估算
        const int   fontH = 10;
        const int   padX  = 6;
        const int   padY  = 4;
        const auto  readoutFont = getFont ((float) fontH, juce::Font::plain);
        const int   textH = juce::jmax (16, (int) std::ceil (readoutFont.getHeight()));
        const int   boxH  = juce::jmin (canvas.getHeight(), textH + padY * 2);
        const auto  labelWidth = SymbolGlyphs::getTextWidth (readout, readoutFont);
        const int   textW = juce::jmin (canvas.getWidth(), juce::jmax (40, (int) std::ceil (labelWidth) + 1 + padX * 2));

        int bx = x + 12;
        int by = y - boxH - 8;
        if (bx + textW > canvas.getRight())
            bx = x - textW - 12;
        if (by < canvas.getY())
            by = y + 8;
        bx = juce::jlimit (canvas.getX(), juce::jmax (canvas.getX(), canvas.getRight() - textW), bx);
        by = juce::jlimit (canvas.getY(), juce::jmax (canvas.getY(), canvas.getBottom() - boxH), by);

        const juce::Rectangle<int> box (bx, by, textW, boxH);
        const bool darkCanvas = content.getPerceivedBrightness() < 0.48f;
        const juce::Colour boxFill = darkCanvas
            ? content.interpolatedWith (juce::Colours::black, 0.22f).withAlpha (0.94f)
            : content.interpolatedWith (ink, 0.06f).withAlpha (0.95f);
        const juce::Colour textCol = readableInkOn (boxFill);

        if (Millennium::enabled())
            Millennium::drawKey (g, box.getIntersection (canvas), boxFill.withAlpha (1.f), Millennium::Relief::raised);
        else switch (tokens.frameStyle)
        {
            case FrameStyle::pixelBevel:
                g.setColour (boxFill);
                g.fillRect (box);
                fillRectOutline1Px (g, box, darkCanvas ? hl.withAlpha (0.85f) : dark.withAlpha (0.78f));
                break;

            case FrameStyle::machinedChrome:
            {
                // 拉丝铝仪器铭牌：4-Stop 金属折痕 + 1px 锐利顶高光 + 1px 铣削深外框
                const bool isDarkBox = boxFill.getPerceivedBrightness() < 0.45f;
                const float fa = boxFill.getFloatAlpha();
                juce::ColourGradient grad (boxFill.interpolatedWith (juce::Colours::white, isDarkBox ? 0.14f : 0.34f).withAlpha (fa),
                                           0.0f, (float) box.getY(),
                                           boxFill.interpolatedWith (juce::Colours::black, 0.10f).withAlpha (fa),
                                           0.0f, (float) box.getBottom(), false);
                grad.addColour (0.38, boxFill.interpolatedWith (juce::Colours::white, isDarkBox ? 0.20f : 0.20f).withAlpha (fa));
                grad.addColour (0.42, boxFill.interpolatedWith (juce::Colours::black, 0.08f).withAlpha (fa));
                g.setGradientFill (grad);
                g.fillRect (box);
                fillRectOutline1Px (g, box, dark);
                g.setColour (juce::Colours::white.withAlpha (isDarkBox ? 0.32f : 0.65f));
                g.fillRect (box.getX() + 1, box.getY() + 1, juce::jmax (0, box.getWidth() - 2), 1);
                g.fillRect (box.getX() + 1, box.getY() + 1, 1, juce::jmax (0, box.getHeight() - 2));
                break;
            }

            case FrameStyle::frostedGlass:
            {
                if (Liquid::enabled())
                {
                    Liquid::drawSurface (g, box.toFloat(), Liquid::Surface::key, boxFill, accent2,
                                         juce::jmin (8.f, (float) box.getHeight() * .38f));
                    break;
                }
                const auto bf = box.toFloat();
                const float rad = juce::jmin (tokens.badgeRadius, bf.getHeight() * 0.45f);
                g.setColour (juce::Colours::black.withAlpha (0.22f));
                g.fillRoundedRectangle (bf.translated (0.0f, 1.5f), rad);
                g.setColour (boxFill);
                g.fillRoundedRectangle (bf, rad);
                const auto dome = bf.withHeight (bf.getHeight() * 0.44f).reduced (1.0f, 0.5f);
                juce::ColourGradient dg (juce::Colours::white.withAlpha (0.24f), 0.0f, dome.getY(),
                                         juce::Colours::white.withAlpha (0.03f), 0.0f, dome.getBottom(), false);
                g.setGradientFill (dg);
                g.fillRoundedRectangle (dome, juce::jmax (1.0f, rad - 1.0f));
                g.setColour (darkCanvas ? juce::Colours::white.withAlpha (0.48f) : dark.withAlpha (0.36f));
                g.drawRoundedRectangle (bf.reduced (0.5f), rad, 1.0f);
                break;
            }

            case FrameStyle::neonTube:
            {
                const auto bf = box.toFloat();
                const float rad = 2.0f;
                const auto rimCol = (!darkCanvas && sel.getPerceivedBrightness() > 0.72f) ? shdw : sel;
                g.setColour (boxFill);
                g.fillRoundedRectangle (bf, rad);
                g.setColour (rimCol.withAlpha (0.42f));
                g.drawRoundedRectangle (bf.expanded (0.5f), rad + 0.5f, 1.4f);
                g.setColour (darkCanvas ? rimCol.interpolatedWith (juce::Colours::white, 0.22f) : rimCol);
                g.drawRoundedRectangle (bf.reduced (0.5f), rad, 1.0f);
                drawPixelCorners (g, box, darkCanvas ? accent2.interpolatedWith (juce::Colours::white, 0.25f).withAlpha (0.85f) : rimCol, 3, 1);
                break;
            }

            case FrameStyle::crtPhosphor:
            {
                const auto rimCol = (!darkCanvas && sel.getPerceivedBrightness() > 0.72f) ? shdw : sel;
                g.setColour (boxFill);
                g.fillRect (box);
                g.setColour (juce::Colours::black.withAlpha (darkCanvas ? 0.08f : 0.04f));
                for (int sy = box.getY() + 1; sy < box.getBottom(); sy += 2)
                    g.fillRect (box.getX(), sy, box.getWidth(), 1);
                fillRectOutline1Px (g, box, rimCol);
                drawPixelCorners (g, box, darkCanvas ? rimCol.interpolatedWith (juce::Colours::white, 0.20f) : rimCol, 3, 1);
                break;
            }

            case FrameStyle::modernStudio:
            case FrameStyle::chromaNone:
            default:
            {
                if (Paper::enabled())
                {
                    Paper::drawControl (g, box, boxFill, false, false);
                    break;
                }
                const auto bf = box.toFloat();
                const float rad = juce::jmin (4.5f, bf.getHeight() * 0.45f);
                g.setColour (juce::Colours::black.withAlpha (0.18f));
                g.fillRoundedRectangle (bf.translated (0.0f, 1.5f), rad);
                g.setColour (boxFill);
                g.fillRoundedRectangle (bf, rad);
                g.setColour (skinHairlineOn (boxFill, 0.22f));
                g.drawRoundedRectangle (bf.reduced (0.5f), rad, 1.0f);
                break;
            }
        }

        g.setColour (textCol);
        // Fit the complete, translated run (including units, note names and
        // fallback symbols). Never let the trailing glyph fall off a narrow plot.
        const auto label = box.reduced (juce::jmin (padX, textW / 6), 0);
        if (label.isEmpty()) return;
        if (const auto width = (int) std::ceil (labelWidth) + 1; width > label.getWidth())
        {
            const float sx = (float) label.getWidth() / (float) width;
            g.addTransform (juce::AffineTransform::scale (sx, 1.f).translated ((float) label.getX(), 0.f));
            SymbolGlyphs::drawText (g, readout, { 0, label.getY(), width, label.getHeight() },
                                    juce::Justification::centred, readoutFont);
        }
        else
            SymbolGlyphs::drawText (g, readout, label, juce::Justification::centred, readoutFont);
    }

    // ==========================================================
    // 视觉风格（Skin）—— 与颜色主题正交，只决定形状与质感
    //   pinkXP 分支保持旧代码逐像素不变（默认风格外观零回归）。
    //   instanceStyle().currentSkin 定义在文件开头（字体选择同样依赖它）。
    // ==========================================================
    const std::vector<SkinInfo>& getAllSkins()
    {
        static const std::vector<SkinInfo> skins {
            { SkinId::pixelClassic, "Pixel Classic" },
            { SkinId::pinkXP, "Windows Classic" },
            { SkinId::chrome, "Millennium Chrome" },
            { SkinId::modern, "Modern Minimal" },
            { SkinId::glass,  "Liquid Glass" },
            { SkinId::neon,   "Neon Cyber" },
            { SkinId::crt,    "CRT Terminal" },
            { SkinId::blueberryMD,  "Blueberry MD" },
            { SkinId::midnightVCD,  "Midnight VCD" },
            { SkinId::dolphinDeck,  "Dolphin Deck" },
            { SkinId::purikura,     "Shibuya Purikura" },
            { SkinId::basementRave, "B1 Rave" },
            { SkinId::flipPhone,    "Flip Phone" },
            { SkinId::airPop,       "Air Pop" },
            { SkinId::miniDV,       "Mini DV" },
            { SkinId::redline,      "Redline 02" },
        };
        return skins;
    }

    SkinId getCurrentSkin() noexcept { return instanceStyle().currentSkin; }

    SkinId skinFromInt (int raw) noexcept
    {
        if (isMillenniumSkin (static_cast<SkinId> (raw)))
            return static_cast<SkinId> (raw);
        switch (raw)
        {
            case (int) SkinId::pixelClassic: return SkinId::pixelClassic;
            case (int) SkinId::pinkXP:      return SkinId::pinkXP;
            case (int) SkinId::chrome:      return SkinId::chrome;
            case (int) SkinId::modern:      return SkinId::modern;
            case (int) SkinId::glass:       return SkinId::glass;
            case (int) SkinId::neon:        return SkinId::neon;
            case (int) SkinId::crt:         return SkinId::crt;
            case (int) SkinId::fluent:      return SkinId::modern;  // 兼容旧存档：fluent(6) -> modern(2)
            case (int) SkinId::greenScreen: return SkinId::pinkXP;  // 遗留绿幕值：背景模式另走 BackdropMode
            default:                        return SkinId::pinkXP;
        }
    }

    bool isSkinVariantChange() noexcept { return instanceStyle().variantChange; }

    int getSkinVariant (SkinId id) noexcept
    {
        return id == SkinId::pinkXP ? instanceStyle().pixelVariant : id == SkinId::chrome ? instanceStyle().metalVariant : 0;
    }

    // Keep all historical skin bits, including the legacy pixel style. The
    // alternative pixel and metal finishes are distinct choices in the menu.
    static int selectedSkinBit() noexcept
    {
        // Achievement bits 9 and 10 belong to Luna and Mercury in existing saves.
        if (isMillenniumSkin (instanceStyle().currentSkin)) return (int) instanceStyle().currentSkin + 2;
        if (getSkinVariant (instanceStyle().currentSkin) == 1)
        {
            if (instanceStyle().currentSkin == SkinId::pinkXP) return 9;
            if (instanceStyle().currentSkin == SkinId::chrome) return 10;
        }
        return (int) instanceStyle().currentSkin;
    }

    void applySkin (SkinId id)
    {
        applySkinVariant (id, -1);
    }

    void applySkinVariant (SkinId id, int variant)
    {
        const int previous = selectedSkinBit();
        restoreSkin (id, id == SkinId::pinkXP ? variant : -1, id == SkinId::chrome ? variant : -1);
        const int selected = selectedSkinBit();
        if (selected != previous)
            y2k::ach::reportSkinSwitched (selected);
    }

    void restoreSavedSkin (int rawSkin, int pixelVariant, int metalVariant)
    {
        // A new document can have exactly the same visible style.
        ++instanceStyle().styleEditGeneration;
        // Do not inherit the previous document's variant when this file names
        // the family explicitly. A partial import leaves unrelated choices alone.
        if (rawSkin == (int) SkinId::pinkXP) pixelVariant = pixelVariant == 1 ? 1 : 0;
        if (rawSkin == (int) SkinId::chrome) metalVariant = metalVariant == 1 ? 1 : 0;
        restoreSkin (skinFromInt (rawSkin), pixelVariant, metalVariant);
    }

    void applyMatchingSkinPalette()
    {
        const auto skin = getCurrentSkin();
        const auto variant = getSkinVariant (skin);
        if (const auto* p = skinPaletteDetail::builtin (skin, variant))
        {
            // Keep the official swatch selected, carrying over the user's icon only.
            const auto id = static_cast<ThemeId> (p->themeId);
            restorePresetDecor (id, -1, getCurrentThemeSpec().titleIcon);
            applyTheme (id);
            return;
        }
        if (auto spec = skinPaletteSpec (skin, variant))
        {
            // Keep the saved symbol even while module artwork is displayed.
            spec->titleIcon = getCurrentThemeSpec().titleIcon;
            applyThemeFromSpec (*spec, skinPaletteName (skin, variant));
        }
    }

    static void syncChartRamp (const Theme& t)
    {
        // These light palettes use dark ink on tinted stock. The bright
        // chromatic ramp loses their mid-level detail. Match the actual pair
        // so editing either colour or loading a different palette releases it.
        for (auto id : { SkinId::purikura, SkinId::basementRave, SkinId::flipPhone,
                         SkinId::airPop, SkinId::miniDV, SkinId::redline })
        {
            const auto* p = skinPaletteDetail::find (id, 0);
            if (p == nullptr || t.content != juce::Colour (0xff000000u | p->surface)
                || t.swatch != juce::Colour (0xff000000u | p->chart))
                continue;
            constexpr float levels[] { .02f, .16f, .50f, .72f, .83f, .91f, .965f, 1.f };
            for (size_t i = 0; i < std::size (levels); ++i)
                chartRamp[i] = t.content.interpolatedWith (t.swatch, levels[i]);
            return;
        }
        if (getCurrentSkin() == SkinId::modern && usesPaperPair())
        {
            // Darken the middle of the ink scale while keeping silence off-white.
            constexpr juce::uint32 shades[] { 0xffe6e6e1, 0xffacafae, 0xff898d8e, 0xff747978,
                                              0xff5d6160, 0xff484e50, 0xff363a3a, 0xff171c1d };
            for (size_t i = 0; i < std::size (shades); ++i)
                chartRamp[i] = juce::Colour (shades[i]);
        }
        else if (t.chartRamp[0].isTransparent())
        {
            chartRamp[0] = t.pink50;  chartRamp[1] = t.pink100;
            chartRamp[2] = t.pink200; chartRamp[3] = t.pink300;
            chartRamp[4] = t.pink400; chartRamp[5] = t.pink500;
            chartRamp[6] = t.pink600; chartRamp[7] = t.pink700;
        }
        else
            for (size_t i = 0; i < std::size (chartRamp); ++i)
                chartRamp[i] = t.chartRamp[i];
    }

    void restoreSkin (SkinId id, int pixelVariant, int metalVariant)
    {
        // 遗留兼容：applySkin(SkinId::greenScreen) 仅切背景模式，不改变当前视觉风格
        if (id == SkinId::greenScreen)
        {
            applyBackdropMode (BackdropMode::greenScreen);
            return;
        }
        if (id == SkinId::fluent)
            id = SkinId::modern;
        const int before = getSkinVariant (instanceStyle().currentSkin);
        const int previousPixel = instanceStyle().pixelVariant, previousMetal = instanceStyle().metalVariant;
        if (pixelVariant == 0 || pixelVariant == 1) instanceStyle().pixelVariant = pixelVariant;
        if (metalVariant == 0 || metalVariant == 1) instanceStyle().metalVariant = metalVariant;
        if (id != instanceStyle().currentSkin || previousPixel != instanceStyle().pixelVariant || previousMetal != instanceStyle().metalVariant)
        {
            ++instanceStyle().styleEditGeneration;
            // Metal, glass and neon share the same Chinese body face. A cached
            // button bitmap must still be invalidated when their display face changes.
            instanceStyle().fontGeneration = ++nextFontGeneration;
        }
        if (id == instanceStyle().currentSkin)
        {
            // A second selection in the same family changes only the window chrome.
            // Refresh subscribers once without re-awarding a skin or changing the backdrop.
            if (before != getSkinVariant (id))
            {
                const juce::ScopedValueSetter<bool> changingVariant (instanceStyle().variantChange, true);
                syncPinkXPColours (getPinkXPLookAndFeel());
                notifyThemeSubscribers();
            }
            return;
        }
        instanceStyle().currentSkin = id;
        if (usesPaperPair()) syncChartRamp (getCurrentTheme());
        syncPinkXPColours (getPinkXPLookAndFeel());

        // 视觉风格与背景模式 100% 正交：切风格不重置 instanceStyle().backdropMode 也不销毁 ChromaHoverTracker
        invalidateDesktopTextureCache();
        notifyThemeSubscribers();
    }

    juce::Colour skinHairlineOn (juce::Colour fill, float amount) noexcept
    {
        const bool darkFill = fill.getPerceivedBrightness() < 0.5f;
        return fill.withAlpha (1.0f).interpolatedWith (darkFill ? juce::Colours::white
                                                                 : juce::Colours::black,
                                                        amount);
    }

    bool skinUsesFlatControls (SkinId id) noexcept
    {
        return getSkinTokens (id).useFlatControls;
    }

    // ==========================================================
    // 背景模式（Normal / GreenScreen / Transparent / TransparentClickThrough）与悬停显露
    // ==========================================================
    BackdropMode getBackdropMode() noexcept { return instanceStyle().backdropMode; }

    BackdropMode backdropModeFromInt (int raw) noexcept
    {
        switch (raw)
        {
            case (int) BackdropMode::greenScreen:             return BackdropMode::greenScreen;
            case (int) BackdropMode::transparent:             return BackdropMode::transparent;
            case (int) BackdropMode::transparentClickThrough: return BackdropMode::transparentClickThrough;
            case (int) BackdropMode::normal:
            default:                                          return BackdropMode::normal;
        }
    }

    void applyBackdropMode (BackdropMode mode)
    {
        if (mode == instanceStyle().backdropMode)
            return;
        instanceStyle().backdropMode = mode;

        if (mode == BackdropMode::normal || mode == BackdropMode::transparentClickThrough)
            releaseChromaHoverTracker();

        invalidateDesktopTextureCache();
        notifyThemeSubscribers();
        y2k::ach::reportBackdropSwitched ((int) mode);
    }

    bool isLegacyGreenScreenSkinInt (int raw) noexcept
    {
        return raw == (int) SkinId::greenScreen;
    }

    bool isChromaKeySkin() noexcept
    {
        return instanceStyle().backdropMode != BackdropMode::normal || isWallpaperCleanOverlay();
    }
    bool isGreenScreenBackdrop() noexcept  { return instanceStyle().backdropMode == BackdropMode::greenScreen; }
    bool isOsWindowTransparentBackdrop() noexcept
    {
        return (instanceStyle().backdropMode == BackdropMode::transparent
             || instanceStyle().backdropMode == BackdropMode::transparentClickThrough)
            && ! isWallpaperRuntimeActive();
    }
    bool isTransparentBackdrop() noexcept
    {
        return isOsWindowTransparentBackdrop() || isWallpaperCleanOverlay();
    }
    bool isClickThroughBackdrop() noexcept { return instanceStyle().backdropMode == BackdropMode::transparentClickThrough; }

    namespace
    {
        struct OpacitySub
        {
            int                        token = 0;
            TransparentOpacityCallback cb;
        };

        std::vector<OpacitySub>& opacitySubs()
        {
            static std::vector<OpacitySub> subs;
            return subs;
        }

        int gNextOpacitySubToken = 1;
    }

    float getTransparentOpacity() noexcept
    {
        return instanceStyle().transparentOpacity.load (std::memory_order_relaxed);
    }

    void setTransparentOpacity (float opacity)
    {
        const float clamped = juce::jlimit (kMinTransparentOpacity, 1.0f, opacity);
        const float prev    = instanceStyle().transparentOpacity.load (std::memory_order_relaxed);
        if (std::abs (clamped - prev) < 1.0e-4f)
            return;

        instanceStyle().transparentOpacity.store (clamped, std::memory_order_relaxed);

        std::vector<int> tokens;
        tokens.reserve (opacitySubs().size());
        for (const auto& s : opacitySubs())
            tokens.push_back (s.token);

        for (const int tok : tokens)
        {
            TransparentOpacityCallback cb;
            for (const auto& s : opacitySubs())
            {
                if (s.token == tok)
                {
                    cb = s.cb;
                    break;
                }
            }
            if (cb)
                cb (clamped);
        }
    }

    int subscribeTransparentOpacityChanged (TransparentOpacityCallback cb)
    {
        if (! cb)
            return 0;
        const int token = gNextOpacitySubToken++;
        opacitySubs().push_back ({ token, std::move (cb) });
        return token;
    }

    void unsubscribeTransparentOpacityChanged (int token)
    {
        if (token <= 0)
            return;
        auto& subs = opacitySubs();
        subs.erase (std::remove_if (subs.begin(), subs.end(),
                                    [token] (const OpacitySub& s) { return s.token == token; }),
                    subs.end());
    }

    juce::Colour chromaKeyBackdropColour() noexcept
    {
        return isTransparentBackdrop() ? juce::Colours::transparentBlack : chromaKeyGreen();
    }

    juce::Colour chromaKeyGreen() noexcept { return juce::Colour (0xff00ff00); }

    juce::Colour chromaKeyFade (juce::Colour c, float t) noexcept
    {
        if (! isChromaKeySkin())
            return c;

        constexpr float kGate = 0.06f;
        constexpr float kRamp = 0.14f;

        // 透明覆层 / 透明穿底模式：静音像素真正透明（alpha=0），过渡段平滑拉升 alpha，绝无绿边
        if (isTransparentBackdrop())
        {
            if (t <= kGate)         return c.withAlpha (0.0f);
            if (t >= kGate + kRamp) return c;
            return c.withAlpha (c.getFloatAlpha() * ((t - kGate) / kRamp));
        }

        // 绿幕模式：t <= kGate 返回纯绿，过渡段向原色线性插值
        const auto green = chromaKeyGreen();
        if (t <= kGate)          return green;
        if (t >= kGate + kRamp)  return c;
        return green.interpolatedWith (c.withAlpha (1.0f), (t - kGate) / kRamp);
    }

    namespace
    {
        const juce::Identifier& chromaRegionProp()
        {
            static const juce::Identifier id ("y2kChromaRegion");
            return id;
        }

        const juce::Identifier& chromaPinnedProp()
        {
            static const juce::Identifier id ("y2kChromaPinned");
            return id;
        }

        juce::Component* findChromaRegion (const juce::Component* c)
        {
            for (; c != nullptr; c = c->getParentComponent())
                if (c->getProperties().contains (chromaRegionProp()))
                    return const_cast<juce::Component*> (c);
            return nullptr;
        }

        struct ChromeOnlyPredEntry
        {
            juce::Component::SafePointer<juce::Component>  root;
            std::function<bool(juce::Point<int> localPos)> pred;
        };

        std::vector<ChromeOnlyPredEntry>& chromeOnlyPreds()
        {
            static std::vector<ChromeOnlyPredEntry> list;
            return list;
        }

        const std::function<bool(juce::Point<int>)>* findChromeOnlyPred (const juce::Component* reg)
        {
            auto& list = chromeOnlyPreds();
            list.erase (std::remove_if (list.begin(), list.end(),
                                        [] (const ChromeOnlyPredEntry& e) { return e.root == nullptr || ! e.pred; }),
                        list.end());
            for (const auto& e : list)
                if (e.root.getComponent() == reg)
                    return &e.pred;
            return nullptr;
        }

        struct ChromaRevealSub
        {
            int                  token = 0;
            ChromaRevealCallback cb;
        };

        std::vector<ChromaRevealSub>& chromaRevealSubs()
        {
            static std::vector<ChromaRevealSub> subs;
            return subs;
        }

        int gNextChromaRevealToken = 1;

        void notifyChromaRevealSubscribers (juce::Component* prev, juce::Component* next)
        {
            std::vector<int> tokens;
            tokens.reserve (chromaRevealSubs().size());
            for (const auto& s : chromaRevealSubs())
                tokens.push_back (s.token);

            for (const int tok : tokens)
            {
                ChromaRevealCallback cb;
                for (const auto& s : chromaRevealSubs())
                {
                    if (s.token == tok)
                    {
                        cb = s.cb;
                        break;
                    }
                }
                if (cb)
                    cb (prev, next);
            }
        }

        bool isPopupOrTooltipOverlay (const juce::Component* c)
        {
            for (; c != nullptr; c = c->getParentComponent())
            {
                if (c->getName() == "menu")
                    return true;
                if (dynamic_cast<const juce::TooltipWindow*> (c) != nullptr)
                    return true;
                if (dynamic_cast<const juce::AlertWindow*> (c) != nullptr)
                    return true;
            }
            return false;
        }

        bool hasAnyChromaDescendant (const juce::Component* c)
        {
            if (c == nullptr || ! c->isVisible())
                return false;
            if (c->getProperties().contains (chromaRegionProp()))
                return true;
            const int n = c->getNumChildComponents();
            for (int i = 0; i < n; ++i)
                if (hasAnyChromaDescendant (c->getChildComponent (i)))
                    return true;
            return false;
        }

        // 鼠标所在绿幕 / 透明区域的轮询器（消息线程 Timer，20Hz）
        //   · 透明模式下 Win32 WS_EX_LAYERED alpha==0 像素会点击穿透，导致 desk.findComponentAt
        //     返回 nullptr；此时按逆 Z 序遍历可见顶层窗口并用纯 JUCE 几何判定命中，保证鼠标
        //     滑到模块或标题栏/工具栏时仍能立即显露，而在空白缝隙处保持透明穿透。
        //   · 鼠标落在弹出菜单 / 提示窗 / 调色板等非区域浮窗上，或正在拖拽时，保持当前显露区域，
        //     防止打开 [SKIN] 菜单时工具栏突然消失。
        struct ChromaHoverTracker : private juce::Timer
        {
            juce::Component::SafePointer<juce::Component> region;

            ChromaHoverTracker()  { startTimerHz (20); }
            ~ChromaHoverTracker() override { stopTimer(); }

            void timerCallback() override
            {
                auto& desk  = juce::Desktop::getInstance();
                auto  mouse = desk.getMainMouseSource();
                if (mouse.isDragging() && region != nullptr)
                    return;

                const auto pos = mouse.getScreenPosition().roundToInt();
                auto* hit = desk.findComponentAt (pos);

                if (hit != nullptr && isPopupOrTooltipOverlay (hit))
                    return;

                bool rejectedByChromePred = false;
                auto resolveRegion = [&] (juce::Component* comp) -> juce::Component*
                {
                    auto* reg = findChromaRegion (comp);
                    if (reg == nullptr)
                        return nullptr;
                    if (const auto* pred = findChromeOnlyPred (reg))
                    {
                        const auto localPos = reg->getLocalPoint (nullptr, pos);
                        if (! (*pred) (localPos))
                        {
                            rejectedByChromePred = true;
                            return nullptr;
                        }
                    }
                    return reg;
                };

                juce::Component* next = nullptr;
                if (hit != nullptr)
                {
                    next = resolveRegion (hit);
                    if (next == nullptr && ! rejectedByChromePred)
                        return; // 落在非 chroma 浮窗（PopupMenu / PalettePanel 等）上，保持当前显露态
                }
                else if (isTransparentBackdrop())
                {
                    // Win32 WS_EX_LAYERED alpha==0 穿透：按逆 Z 序用纯 JUCE 几何检查可见顶层窗口
                    for (int i = desk.getNumComponents(); --i >= 0;)
                    {
                        auto* top = desk.getComponent (i);
                        if (top == nullptr || ! top->isVisible() || ! top->getScreenBounds().contains (pos))
                            continue;
                        if (isPopupOrTooltipOverlay (top))
                            return;

                        const auto localTop = top->getLocalPoint (nullptr, pos);
                        auto* geoHit = top->getComponentAt (localTop);
                        if (geoHit == nullptr)
                            continue;
                        if (isPopupOrTooltipOverlay (geoHit))
                            return;

                        auto* reg = findChromaRegion (geoHit);
                        if (reg == nullptr)
                        {
                            if (! hasAnyChromaDescendant (top))
                                return; // 非 chroma 独立窗口（如弹出面板），保持当前显露态
                            continue;
                        }

                        next = resolveRegion (geoHit);
                        break;
                    }
                }

                auto* prev = region.getComponent();
                if (prev == next)
                    return;

                region = next;
                if (prev != nullptr) prev->repaint();
                if (next != nullptr) next->repaint();
                notifyChromaRevealSubscribers (prev, next);
            }
        };

        std::unique_ptr<ChromaHoverTracker> gChromaTracker;
    }

    void markChromaRegion (juce::Component& c)
    {
        c.getProperties().set (chromaRegionProp(), true);
    }

    void markChromaChromeOnlyArea (juce::Component& root,
                                   std::function<bool(juce::Point<int> localPos)> isChromeHit)
    {
        markChromaRegion (root);
        auto& list = chromeOnlyPreds();
        list.erase (std::remove_if (list.begin(), list.end(),
                                    [&] (const ChromeOnlyPredEntry& e)
                                    {
                                        return e.root == nullptr || e.root.getComponent() == &root;
                                    }),
                    list.end());
        if (isChromeHit)
            list.push_back ({ &root, std::move (isChromeHit) });
    }

    void setChromaRegionPinned (juce::Component& root, bool pinned)
    {
        const bool wasPinned = (bool) root.getProperties().getWithDefault (chromaPinnedProp(), false);
        if (wasPinned == pinned)
            return;
        if (pinned)
            root.getProperties().set (chromaPinnedProp(), true);
        else
            root.getProperties().remove (chromaPinnedProp());

        root.repaint();
        notifyChromaRevealSubscribers (pinned ? nullptr : &root, pinned ? &root : nullptr);
    }

    namespace
    {
        constexpr uint32_t kVisBitAppTitleBar     = 1u << 0;
        constexpr uint32_t kVisBitBottomToolbar   = 1u << 1;
        constexpr uint32_t kVisBitCanvasBackdrop  = 1u << 2;
        constexpr uint32_t kVisBitModuleChrome    = 1u << 3;
        constexpr uint32_t kVisBitModuleBackplate = 1u << 4;
        constexpr uint32_t kVisBitModuleGuides    = 1u << 5;
        constexpr uint32_t kVisLoadedBit          = 1u << 31;

        std::atomic<uint32_t> gBackdropVisBits { 0u };

        uint32_t packBackdropVisibility (const BackdropVisibility& v) noexcept
        {
            uint32_t b = kVisLoadedBit;
            if (v.appTitleBar)     b |= kVisBitAppTitleBar;
            if (v.bottomToolbar)   b |= kVisBitBottomToolbar;
            if (v.canvasBackdrop)  b |= kVisBitCanvasBackdrop;
            if (v.moduleChrome)    b |= kVisBitModuleChrome;
            if (v.moduleBackplate) b |= kVisBitModuleBackplate;
            if (v.moduleGuides)    b |= kVisBitModuleGuides;
            return b;
        }

        BackdropVisibility unpackBackdropVisibility (uint32_t bits) noexcept
        {
            BackdropVisibility v;
            v.appTitleBar     = (bits & kVisBitAppTitleBar)     != 0u;
            v.bottomToolbar   = (bits & kVisBitBottomToolbar)   != 0u;
            v.canvasBackdrop  = (bits & kVisBitCanvasBackdrop)  != 0u;
            v.moduleChrome    = (bits & kVisBitModuleChrome)    != 0u;
            v.moduleBackplate = (bits & kVisBitModuleBackplate) != 0u;
            v.moduleGuides    = (bits & kVisBitModuleGuides)    != 0u;
            return v;
        }

        uint32_t ensureBackdropVisLoaded() noexcept
        {
            uint32_t bits = gBackdropVisBits.load (std::memory_order_acquire);
            if ((bits & kVisLoadedBit) != 0u)
                return bits;

            BackdropVisibility v;
            if (juce::MessageManager::getInstanceWithoutCreating() != nullptr)
            {
                v.appTitleBar     = y2k::prefs::getBool ("backdropShowTitleBar",     false);
                v.bottomToolbar   = y2k::prefs::getBool ("backdropShowToolbar",      false);
                v.canvasBackdrop  = y2k::prefs::getBool ("backdropShowCanvas",       false);
                v.moduleChrome    = y2k::prefs::getBool ("backdropShowModuleChrome", false);
                v.moduleBackplate = y2k::prefs::getBool ("backdropShowModuleBack",   false);
                v.moduleGuides    = y2k::prefs::getBool ("backdropShowModuleGuides", false);
                bits = packBackdropVisibility (v);
                gBackdropVisBits.store (bits, std::memory_order_release);
            }
            return bits;
        }
    }

    BackdropVisibility getBackdropVisibility() noexcept
    {
        return unpackBackdropVisibility (ensureBackdropVisLoaded());
    }

    void setBackdropVisibility (const BackdropVisibility& v)
    {
        const uint32_t nextBits = packBackdropVisibility (v);
        const uint32_t prevBits = gBackdropVisBits.exchange (nextBits, std::memory_order_acq_rel);

        y2k::prefs::setBool ("backdropShowTitleBar",     v.appTitleBar);
        y2k::prefs::setBool ("backdropShowToolbar",      v.bottomToolbar);
        y2k::prefs::setBool ("backdropShowCanvas",       v.canvasBackdrop);
        y2k::prefs::setBool ("backdropShowModuleChrome", v.moduleChrome);
        y2k::prefs::setBool ("backdropShowModuleBack",   v.moduleBackplate);
        y2k::prefs::setBool ("backdropShowModuleGuides", v.moduleGuides);

        if ((prevBits & ~kVisLoadedBit) != (nextBits & ~kVisLoadedBit))
        {
            notifyThemeSubscribers();
            notifyChromaRevealSubscribers (nullptr, nullptr);
        }
    }

    void resetBackdropVisibility()
    {
        setBackdropVisibility (BackdropVisibility {});
    }

    bool hasAnyBackdropVisibilityOverride() noexcept
    {
        return (ensureBackdropVisLoaded() & ~kVisLoadedBit) != 0u;
    }

    namespace
    {
        std::atomic<bool>     gWallpaperRuntimeActive { false };
        std::atomic<bool>     gWallpaperOptsLoaded    { false };
        std::atomic<int>      gWallpaperBackdropStyle { (int) WallpaperBackdropStyle::themeBackdrop };
        std::atomic<int>      gWallpaperRetroFilter   { (int) WallpaperRetroFilter::none };
        std::atomic<float>    gWallpaperDimming       { 0.25f };
        std::atomic<float>    gWallpaperMeterOpacity  { 1.00f };
        std::atomic<float>    gWallpaperSaturation    { 1.00f };
        std::atomic<float>    gWallpaperFilterInt     { 0.75f };
        std::atomic<bool>     gWallpaperAlwaysFs      { false };
        std::atomic<bool>     gWallpaperShowGuides    { true };
        std::atomic<bool>     gWallpaperAutoFadeSil   { false };
        std::atomic<bool>     gWallpaperAudioPulse    { false };

        struct WallpaperOptsSub
        {
            int                      token = 0;
            WallpaperOptionsCallback cb;
        };

        std::vector<WallpaperOptsSub>& wallpaperOptsSubs()
        {
            static std::vector<WallpaperOptsSub> subs;
            return subs;
        }

        int gNextWallpaperOptsSubToken = 1;

        WallpaperBackdropStyle clampWallpaperBackdropStyle (int raw) noexcept
        {
            if (raw == (int) WallpaperBackdropStyle::originalCleanOverlay)
                return WallpaperBackdropStyle::originalCleanOverlay;
            if (raw == (int) WallpaperBackdropStyle::originalWithBackplates)
                return WallpaperBackdropStyle::originalWithBackplates;
            return WallpaperBackdropStyle::themeBackdrop;
        }

        WallpaperRetroFilter clampWallpaperRetroFilter (int raw) noexcept
        {
            switch (raw)
            {
                case (int) WallpaperRetroFilter::crtScanlines:   return WallpaperRetroFilter::crtScanlines;
                case (int) WallpaperRetroFilter::y2kPixelMosaic: return WallpaperRetroFilter::y2kPixelMosaic;
                case (int) WallpaperRetroFilter::vhsTapeBleed:   return WallpaperRetroFilter::vhsTapeBleed;
                case (int) WallpaperRetroFilter::themeDuotone:   return WallpaperRetroFilter::themeDuotone;
                case (int) WallpaperRetroFilter::phosphorMono:   return WallpaperRetroFilter::phosphorMono;
                default:                                         return WallpaperRetroFilter::none;
            }
        }

        void ensureWallpaperOptionsLoaded() noexcept
        {
            if (gWallpaperOptsLoaded.load (std::memory_order_acquire))
                return;
            if (juce::MessageManager::getInstanceWithoutCreating() == nullptr)
                return;

            const int styleRaw  = y2k::prefs::getString ("wallpaperBackdropStyle", juce::String ((int) WallpaperBackdropStyle::themeBackdrop)).getIntValue();
            const int filterRaw = y2k::prefs::getString ("wallpaperRetroFilter",   juce::String ((int) WallpaperRetroFilter::none)).getIntValue();
            const int dimPct    = y2k::prefs::getString ("wallpaperDimmingPct",    "25").getIntValue();
            const int satPct    = y2k::prefs::getString ("wallpaperSaturationPct", "100").getIntValue();
            const int fltIntPct = y2k::prefs::getString ("wallpaperFilterIntensityPct", "75").getIntValue();
            const int opPct     = y2k::prefs::getString ("wallpaperMeterOpacityPct", "100").getIntValue();
            const bool alwaysFs = y2k::prefs::getBool ("wallpaperAlwaysFullScreen", false);
            const bool guides   = y2k::prefs::getBool ("wallpaperShowChartGuides",  true);
            const bool autoFade = y2k::prefs::getBool ("wallpaperAutoFadeSilence",  false);
            const bool pulse    = y2k::prefs::getBool ("wallpaperAudioPulse",       false);

            gWallpaperBackdropStyle.store ((int) clampWallpaperBackdropStyle (styleRaw), std::memory_order_relaxed);
            gWallpaperRetroFilter.store   ((int) clampWallpaperRetroFilter (filterRaw),  std::memory_order_relaxed);
            gWallpaperDimming.store       (juce::jlimit (0.0f, 0.85f, (float) dimPct    * 0.01f), std::memory_order_relaxed);
            gWallpaperSaturation.store    (juce::jlimit (0.0f, 1.50f, (float) satPct    * 0.01f), std::memory_order_relaxed);
            gWallpaperFilterInt.store     (juce::jlimit (0.10f, 1.0f, (float) fltIntPct * 0.01f), std::memory_order_relaxed);
            gWallpaperMeterOpacity.store  (juce::jlimit (0.15f, 1.0f, (float) opPct     * 0.01f), std::memory_order_relaxed);
            gWallpaperAlwaysFs.store      (alwaysFs, std::memory_order_relaxed);
            gWallpaperShowGuides.store    (guides,   std::memory_order_relaxed);
            gWallpaperAutoFadeSil.store   (autoFade, std::memory_order_relaxed);
            gWallpaperAudioPulse.store    (pulse,    std::memory_order_relaxed);
            gWallpaperOptsLoaded.store    (true,     std::memory_order_release);
        }

        void notifyWallpaperOptionsSubscribers (const WallpaperOptions& cur)
        {
            const auto copy = wallpaperOptsSubs();
            for (const auto& s : copy)
                if (s.cb)
                    s.cb (cur);
        }
    }

    WallpaperOptions getWallpaperOptions() noexcept
    {
        ensureWallpaperOptionsLoaded();
        WallpaperOptions out;
        out.backdropStyle        = clampWallpaperBackdropStyle (gWallpaperBackdropStyle.load (std::memory_order_relaxed));
        out.retroFilter          = clampWallpaperRetroFilter   (gWallpaperRetroFilter.load   (std::memory_order_relaxed));
        out.wallpaperDimming     = juce::jlimit (0.0f, 0.85f,   gWallpaperDimming.load       (std::memory_order_relaxed));
        out.wallpaperSaturation  = juce::jlimit (0.0f, 1.50f,   gWallpaperSaturation.load    (std::memory_order_relaxed));
        out.filterIntensity      = juce::jlimit (0.10f, 1.0f,   gWallpaperFilterInt.load     (std::memory_order_relaxed));
        out.meterOpacity         = juce::jlimit (0.15f, 1.0f,   gWallpaperMeterOpacity.load  (std::memory_order_relaxed));
        out.alwaysFillFullScreen = gWallpaperAlwaysFs.load    (std::memory_order_relaxed);
        out.showChartGuides      = gWallpaperShowGuides.load  (std::memory_order_relaxed);
        out.autoFadeOnSilence    = gWallpaperAutoFadeSil.load (std::memory_order_relaxed);
        out.audioReactivePulse   = gWallpaperAudioPulse.load  (std::memory_order_relaxed);
        return out;
    }

    void setWallpaperOptions (const WallpaperOptions& opts)
    {
        ensureWallpaperOptionsLoaded();
        WallpaperOptions clean = opts;
        clean.backdropStyle       = clampWallpaperBackdropStyle ((int) opts.backdropStyle);
        clean.retroFilter         = clampWallpaperRetroFilter   ((int) opts.retroFilter);
        clean.wallpaperDimming    = juce::jlimit (0.0f, 0.85f, opts.wallpaperDimming);
        clean.wallpaperSaturation = juce::jlimit (0.0f, 1.50f, opts.wallpaperSaturation);
        clean.filterIntensity     = juce::jlimit (0.10f, 1.0f, opts.filterIntensity);
        clean.meterOpacity        = juce::jlimit (0.15f, 1.0f, opts.meterOpacity);

        const WallpaperOptions prev = getWallpaperOptions();
        gWallpaperBackdropStyle.store ((int) clean.backdropStyle,    std::memory_order_relaxed);
        gWallpaperRetroFilter.store   ((int) clean.retroFilter,      std::memory_order_relaxed);
        gWallpaperDimming.store       (clean.wallpaperDimming,       std::memory_order_relaxed);
        gWallpaperSaturation.store    (clean.wallpaperSaturation,    std::memory_order_relaxed);
        gWallpaperFilterInt.store     (clean.filterIntensity,        std::memory_order_relaxed);
        gWallpaperMeterOpacity.store  (clean.meterOpacity,           std::memory_order_relaxed);
        gWallpaperAlwaysFs.store      (clean.alwaysFillFullScreen,   std::memory_order_relaxed);
        gWallpaperShowGuides.store    (clean.showChartGuides,        std::memory_order_relaxed);
        gWallpaperAutoFadeSil.store   (clean.autoFadeOnSilence,      std::memory_order_relaxed);
        gWallpaperAudioPulse.store    (clean.audioReactivePulse,     std::memory_order_relaxed);
        gWallpaperOptsLoaded.store    (true, std::memory_order_release);

        if (juce::MessageManager::getInstanceWithoutCreating() != nullptr)
        {
            y2k::prefs::setString ("wallpaperBackdropStyle",      juce::String ((int) clean.backdropStyle));
            y2k::prefs::setString ("wallpaperRetroFilter",        juce::String ((int) clean.retroFilter));
            y2k::prefs::setString ("wallpaperDimmingPct",         juce::String (juce::roundToInt (clean.wallpaperDimming * 100.0f)));
            y2k::prefs::setString ("wallpaperSaturationPct",      juce::String (juce::roundToInt (clean.wallpaperSaturation * 100.0f)));
            y2k::prefs::setString ("wallpaperFilterIntensityPct", juce::String (juce::roundToInt (clean.filterIntensity * 100.0f)));
            y2k::prefs::setString ("wallpaperMeterOpacityPct",    juce::String (juce::roundToInt (clean.meterOpacity * 100.0f)));
            y2k::prefs::setBool ("wallpaperAlwaysFullScreen", clean.alwaysFillFullScreen);
            y2k::prefs::setBool ("wallpaperShowChartGuides",  clean.showChartGuides);
            y2k::prefs::setBool ("wallpaperAutoFadeSilence",  clean.autoFadeOnSilence);
            y2k::prefs::setBool ("wallpaperAudioPulse",       clean.audioReactivePulse);
        }

        if (clean != prev)
        {
            const bool structuralRenderChange = (clean.backdropStyle != prev.backdropStyle)
                                             || (clean.showChartGuides != prev.showChartGuides)
                                             || (clean.alwaysFillFullScreen != prev.alwaysFillFullScreen);
            if (gWallpaperRuntimeActive.load (std::memory_order_acquire) && structuralRenderChange)
                notifyThemeSubscribers();
            notifyWallpaperOptionsSubscribers (clean);
        }
    }

    void resetWallpaperOptions()
    {
        setWallpaperOptions (WallpaperOptions {});
    }

    bool hasNonDefaultWallpaperOptions() noexcept
    {
        return getWallpaperOptions() != WallpaperOptions {};
    }

    void setWallpaperRuntimeActive (bool active) noexcept
    {
        const bool prev = gWallpaperRuntimeActive.exchange (active, std::memory_order_acq_rel);
        if (prev != active && juce::MessageManager::getInstanceWithoutCreating() != nullptr)
        {
            const auto opts = getWallpaperOptions();
            if (opts.backdropStyle != WallpaperBackdropStyle::themeBackdrop || ! opts.showChartGuides)
                notifyThemeSubscribers();
        }
    }

    bool isWallpaperRuntimeActive() noexcept
    {
        return gWallpaperRuntimeActive.load (std::memory_order_acquire);
    }

    bool isWallpaperOriginalBackdrop() noexcept
    {
        return isWallpaperRuntimeActive()
            && getWallpaperOptions().backdropStyle != WallpaperBackdropStyle::themeBackdrop;
    }

    bool isWallpaperCleanOverlay() noexcept
    {
        return isWallpaperRuntimeActive()
            && getWallpaperOptions().backdropStyle == WallpaperBackdropStyle::originalCleanOverlay;
    }

    int subscribeWallpaperOptionsChanged (WallpaperOptionsCallback cb)
    {
        const int tok = gNextWallpaperOptsSubToken++;
        wallpaperOptsSubs().push_back ({ tok, std::move (cb) });
        return tok;
    }

    void unsubscribeWallpaperOptionsChanged (int token)
    {
        auto& v = wallpaperOptsSubs();
        v.erase (std::remove_if (v.begin(), v.end(),
                                 [token] (const WallpaperOptsSub& s) { return s.token == token; }),
                 v.end());
    }

    bool shouldHideAppTitleBar (const juce::Component& editor)
    {
        if (isWallpaperRuntimeActive())
            return true;
        if (! isChromaKeySkin())
            return false;
        if ((ensureBackdropVisLoaded() & kVisBitAppTitleBar) != 0u)
            return false;
        return ! isChromaRevealed (editor);
    }

    bool shouldHideBottomToolbar (const juce::Component& workspace)
    {
        if (isWallpaperRuntimeActive())
            return true;
        if (! isChromaKeySkin())
            return false;
        if ((ensureBackdropVisLoaded() & kVisBitBottomToolbar) != 0u)
            return false;
        return ! isChromaRevealed (workspace);
    }

    bool shouldHideModuleChrome (const juce::Component& panel)
    {
        if (isWallpaperRuntimeActive())
            return true;
        if (! isChromaKeySkin())
            return false;
        if ((ensureBackdropVisLoaded() & kVisBitModuleChrome) != 0u)
            return false;
        return ! isChromaRevealed (panel);
    }

    bool shouldHideModuleBackplate() noexcept
    {
        if (isWallpaperRuntimeActive())
            return getWallpaperOptions().backdropStyle == WallpaperBackdropStyle::originalCleanOverlay;
        if (! isChromaKeySkin())
            return false;
        return (ensureBackdropVisLoaded() & kVisBitModuleBackplate) == 0u;
    }

    bool shouldHideModuleGuides() noexcept
    {
        if (isWallpaperRuntimeActive())
            return ! getWallpaperOptions().showChartGuides;
        if (! isChromaKeySkin())
            return false;
        return (ensureBackdropVisLoaded() & kVisBitModuleGuides) == 0u;
    }

    bool shouldHideCanvasBackdrop() noexcept
    {
        if (isWallpaperRuntimeActive())
            return getWallpaperOptions().backdropStyle != WallpaperBackdropStyle::themeBackdrop;
        if (! isChromaKeySkin())
            return false;
        return (ensureBackdropVisLoaded() & kVisBitCanvasBackdrop) == 0u;
    }

    bool isChromaRevealed (const juce::Component& c)
    {
        if (isWallpaperRuntimeActive())
            return false;
        if (! isChromaKeySkin())
            return true;

        // 透明穿底模式下永不悬停显露外壳/标题栏/工具栏，同时避免重启 20Hz 轮询定时器
        if (isClickThroughBackdrop())
            return false;

        auto* region = findChromaRegion (&c);
        if (region != nullptr && (bool) region->getProperties().getWithDefault (chromaPinnedProp(), false))
            return true;

        if (gChromaTracker == nullptr && juce::MessageManager::getInstanceWithoutCreating() != nullptr)
            gChromaTracker = std::make_unique<ChromaHoverTracker>();

        return region != nullptr && gChromaTracker != nullptr && gChromaTracker->region.getComponent() == region;
    }

    int subscribeChromaRevealChanged (ChromaRevealCallback cb)
    {
        if (! cb)
            return 0;
        const int token = gNextChromaRevealToken++;
        chromaRevealSubs().push_back ({ token, std::move (cb) });
        return token;
    }

    void unsubscribeChromaRevealChanged (int token)
    {
        if (token <= 0)
            return;
        auto& subs = chromaRevealSubs();
        subs.erase (std::remove_if (subs.begin(), subs.end(),
                                    [token] (const ChromaRevealSub& s) { return s.token == token; }),
                    subs.end());
    }

    void releaseChromaHoverTracker()
    {
        juce::Component* prev = nullptr;
        if (gChromaTracker != nullptr)
            prev = gChromaTracker->region.getComponent();
        gChromaTracker.reset();
        if (prev != nullptr)
        {
            prev->repaint();
            notifyChromaRevealSubscribers (prev, nullptr);
        }
    }

    namespace
    {
        // 现代简约（吸收原 Fluent 最佳微工艺）：
        //   小控件 4.5px 圆角（上限 48 × 320）+ 极轻顶高光 + 1px 细描边 + 底部微抬升边；
        //   大面板保持直角 —— GL 画布与挖洞外壳都是直角几何，避免四角露出底层像素。
        constexpr int   kModernRoundMaxSide = 48;    // 短边上限（按钮 / 下拉 / 卡片）
        constexpr int   kModernRoundMaxLong = 320;   // 长边上限（排除工具栏等细长条）
        constexpr float kModernRadius       = 4.5f;

        bool modernRounded (juce::Rectangle<int> r) noexcept
        {
            return juce::jmin (r.getWidth(), r.getHeight()) <= kModernRoundMaxSide
                && juce::jmax (r.getWidth(), r.getHeight()) <= kModernRoundMaxLong
                && r.getWidth() >= 8 && r.getHeight() >= 8;
        }

        void modernFillAndOutline (juce::Graphics& g, juce::Rectangle<int> r,
                                   juce::Colour fill, bool pressedLook, bool sunkenLook)
        {
            if (Paper::enabled())
            {
                Paper::drawControl (g, r, fill, pressedLook, false);
                return;
            }
            if (r.getWidth() < 2 || r.getHeight() < 2)
                return;

            const auto  rf     = r.toFloat();
            const bool  round  = modernRounded (r);
            const float rad    = juce::jmin (kModernRadius, juce::jmin (rf.getWidth(), rf.getHeight()) * 0.5f);
            const auto  ref0   = fill.isTransparent() ? face : fill;
            const bool  isDark = ref0.getPerceivedBrightness() < 0.45f;

            if (! fill.isTransparent())
            {
                const auto base = pressedLook
                                    ? fill.interpolatedWith (sel, isDark ? 0.22f : 0.16f).withAlpha (fill.getFloatAlpha())
                                    : fill;
                if (! sunkenLook && ! pressedLook)
                {
                    juce::ColourGradient grad (base.interpolatedWith (juce::Colours::white, isDark ? 0.035f : 0.045f)
                                                   .withAlpha (base.getFloatAlpha()),
                                               0.0f, rf.getY(), base, 0.0f, rf.getBottom(), false);
                    g.setGradientFill (grad);
                }
                else
                {
                    g.setColour (base);
                }
                if (round) g.fillRoundedRectangle (rf, rad);
                else       g.fillRect (r);
            }

            if (! round && r.reduced (3).contains (g.getClipBounds()))
                return;

            const auto ref = fill.isTransparent() ? face : fill;
            const auto outline = pressedLook
                                   ? sel
                                   : (isDark
                                        ? ref.withAlpha (1.0f).interpolatedWith (juce::Colours::white, sunkenLook ? 0.10f : 0.13f)
                                        : ref.withAlpha (1.0f).interpolatedWith (juce::Colours::black, sunkenLook ? 0.13f : 0.14f));
            if (round) { g.setColour (outline); g.drawRoundedRectangle (rf.reduced (0.5f), rad, 1.0f); }
            else       fillRectOutline1Px (g, r, outline);

            const int inset = round ? juce::jmax (2, (int) std::ceil (rad * 0.72f)) : 1;
            const int w     = r.getWidth() - inset * 2;
            if (w > 2 && r.getHeight() >= 6)
            {
                if (sunkenLook)
                {
                    g.setColour (juce::Colours::black.withAlpha (isDark ? 0.26f : 0.08f));
                    g.fillRect (r.getX() + inset, r.getY() + 1, w, 1);
                    g.setColour (juce::Colours::white.withAlpha (isDark ? 0.07f : 0.42f));
                    g.fillRect (r.getX() + inset, r.getBottom() - 1, w, 1);
                }
                else if (! pressedLook)
                {
                    g.setColour (juce::Colours::white.withAlpha (isDark ? 0.09f : 0.50f));
                    g.fillRect (r.getX() + inset, r.getY() + 1, w, 1);
                    g.setColour (isDark ? ref.withAlpha (1.0f).interpolatedWith (juce::Colours::black, 0.45f)
                                        : ref.withAlpha (1.0f).interpolatedWith (juce::Colours::black, 0.22f));
                    g.fillRect (r.getX() + inset, r.getBottom() - 1, w, 1);
                }
            }

            if (pressedLook && r.getWidth() >= 14 && r.getHeight() >= 10)
            {
                const int bw = juce::jlimit (10, r.getWidth() - 6, r.getWidth() * 2 / 5);
                g.setColour (sel);
                g.fillRoundedRectangle ((float) (r.getCentreX() - bw / 2), (float) r.getBottom() - 3.0f,
                                        (float) bw, 2.0f, 1.0f);
            }
        }

        // 千禧金属：自适应明暗 4-Stop 拉丝金属折痕渐变（2000-2004 Sony MiniDisc / 机架硬件质感）。
        //   小控件 = 38% 处锐利镜面折痕（暗色主题走阳极氧化枪灰、亮色主题走拉丝银铝，兼顾 WCAG 对比）；
        //   大面板 = 柔和 4-Stop 金属光泽（无硬折痕）。
        void fillChrome (juce::Graphics& g, juce::Rectangle<int> r, juce::Colour fill, bool pressedLook)
        {
            if (r.isEmpty())
                return;

            const float y0     = (float) r.getY();
            const float y1     = (float) r.getBottom();
            const float fa     = fill.getFloatAlpha();
            const bool  isDark = fill.getPerceivedBrightness() < 0.45f;
            const juce::Colour white = juce::Colours::white;
            const juce::Colour black = juce::Colours::black;

            if (pressedLook)
            {
                juce::ColourGradient grad (fill.interpolatedWith (black, isDark ? 0.22f : 0.16f).withAlpha (fa), 0.0f, y0,
                                           fill.interpolatedWith (white, isDark ? 0.08f : 0.14f).withAlpha (fa), 0.0f, y1, false);
                grad.addColour (0.50, fill.interpolatedWith (black, isDark ? 0.08f : 0.05f).withAlpha (fa));
                g.setGradientFill (grad);
            }
            else if (r.getHeight() <= 56)
            {
                juce::ColourGradient grad (fill.interpolatedWith (white, isDark ? 0.14f : 0.44f).withAlpha (fa), 0.0f, y0,
                                           fill.interpolatedWith (white, isDark ? 0.06f : 0.14f).withAlpha (fa), 0.0f, y1, false);
                grad.addColour (0.38, fill.interpolatedWith (white, isDark ? 0.22f : 0.26f).withAlpha (fa));
                grad.addColour (0.42, fill.interpolatedWith (black, isDark ? 0.10f : 0.08f).withAlpha (fa));
                g.setGradientFill (grad);
            }
            else
            {
                juce::ColourGradient grad (fill.interpolatedWith (white, isDark ? 0.10f : 0.24f).withAlpha (fa), 0.0f, y0,
                                           fill.interpolatedWith (black, isDark ? 0.12f : 0.08f).withAlpha (fa), 0.0f, y1, false);
                grad.addColour (0.36, fill.interpolatedWith (white, isDark ? 0.04f : 0.10f).withAlpha (fa));
                grad.addColour (0.68, fill.interpolatedWith (black, isDark ? 0.04f : 0.03f).withAlpha (fa));
                g.setGradientFill (grad);
            }
            g.fillRect (r);
        }

        // 千禧金属外框（总厚 2px，与像素风同宽，调用方内缩布局不变）：
        //   外 1px 深色 CNC 切边 + 内 1px 镜面高光 / 阴影（自适应暗/亮主题，凸起左上亮，凹陷反之）
        void chromeFrame (juce::Graphics& g, juce::Rectangle<int> r, bool sunkenLook)
        {
            if (r.getWidth() < 2 || r.getHeight() < 2)
                return;
            if (r.reduced (2).contains (g.getClipBounds()))
                return;

            const bool isDark = face.getPerceivedBrightness() < 0.45f;
            const auto outer  = isDark ? face.withAlpha (1.0f).interpolatedWith (juce::Colours::black, 0.72f)
                                       : dark;
            g.setColour (outer);
            g.fillRect (r.getX(), r.getY(), r.getWidth(), 1);
            g.fillRect (r.getX(), r.getBottom() - 1, r.getWidth(), 1);
            g.fillRect (r.getX(), r.getY() + 1, 1, r.getHeight() - 2);
            g.fillRect (r.getRight() - 1, r.getY() + 1, 1, r.getHeight() - 2);

            const auto in = r.reduced (1);
            if (in.isEmpty())
                return;

            const auto lit  = isDark
                                ? face.withAlpha (1.0f).interpolatedWith (juce::Colours::white, 0.34f)
                                : hl.interpolatedWith (juce::Colours::white, 0.56f);
            const auto shad = isDark
                                ? face.withAlpha (1.0f).interpolatedWith (juce::Colours::black, 0.46f)
                                : shdw;
            g.setColour (sunkenLook ? shad : lit);
            g.fillRect (in.getX(), in.getY(), in.getWidth(), 1);
            g.fillRect (in.getX(), in.getY(), 1, in.getHeight());
            g.setColour (sunkenLook ? lit : shad);
            g.fillRect (in.getX(), in.getBottom() - 1, in.getWidth(), 1);
            g.fillRect (in.getRight() - 1, in.getY(), 1, in.getHeight());
        }

        // ---------------- 柔和投影（现代 / 玻璃 / Fluent / 霓虹辉光共用）----------------
        //   占位与像素风硬阴影相同（右侧 + 底部各 offset 宽），由近到远渐隐
        void softShadow (juce::Graphics& g, juce::Rectangle<int> r, int offset, juce::Colour c0)
        {
            const auto c1 = c0.withAlpha (0.0f);
            {
                const juce::Rectangle<int> right (r.getRight(), r.getY() + offset, offset, r.getHeight());
                juce::ColourGradient grad (c0, (float) right.getX(), 0.0f,
                                           c1, (float) right.getRight(), 0.0f, false);
                g.setGradientFill (grad);
                g.fillRect (right);
            }
            {
                const juce::Rectangle<int> bottom (r.getX() + offset, r.getBottom(), r.getWidth(), offset);
                juce::ColourGradient grad (c0, 0.0f, (float) bottom.getY(),
                                           c1, 0.0f, (float) bottom.getBottom(), false);
                g.setGradientFill (grad);
                g.fillRect (bottom);
            }
        }

        // ---------------- 玻璃（Frosted Glass）----------------
        //   全部不透明绘制：ModulePanel 是 setOpaque(true)，GL 模块外壳下面只有
        //   GL 清屏色，真半透明会透出未定义像素 —— 自适应明暗：深色主题走烟熏黑曜晶，
        //   浅色主题走冰雾亚克力，配合顶部 40% 凸面玻璃穹顶渐变与 1px 冰光内沿。
        constexpr float kGlassRadius = 6.0f;

        void glassFill (juce::Graphics& g, juce::Rectangle<int> r, juce::Colour fill, bool pressedLook)
        {
            if (r.isEmpty() || fill.isTransparent())
                return;

            if (Liquid::enabled())
            {
                Liquid::drawControl (g, r, fill, pressedLook, false);
                return;
            }

            const float a      = fill.getFloatAlpha();
            const auto  white  = juce::Colours::white;
            const auto  black  = juce::Colours::black;
            const auto  rf     = r.toFloat();
            const bool  round  = modernRounded (r);
            const float rad    = juce::jmin (kGlassRadius, juce::jmin (rf.getWidth(), rf.getHeight()) * 0.5f);
            const bool  isDark = fill.getPerceivedBrightness() < 0.45f;
            const auto  base   = pressedLook ? fill.interpolatedWith (sel, isDark ? 0.24f : 0.18f) : fill;

            if (isDark)
            {
                juce::ColourGradient grad (base.interpolatedWith (white, pressedLook ? 0.04f : 0.14f).withAlpha (a),
                                           0.0f, rf.getY(),
                                           base.interpolatedWith (black, pressedLook ? 0.06f : 0.08f).withAlpha (a),
                                           0.0f, rf.getBottom(), false);
                if (! pressedLook)
                    grad.addColour (0.46, base.interpolatedWith (white, 0.04f).withAlpha (a));
                g.setGradientFill (grad);
            }
            else
            {
                juce::ColourGradient grad (base.interpolatedWith (white, pressedLook ? 0.08f : 0.38f).withAlpha (a),
                                           0.0f, rf.getY(),
                                           base.interpolatedWith (white, pressedLook ? 0.18f : 0.06f).withAlpha (a),
                                           0.0f, rf.getBottom(), false);
                if (! pressedLook)
                    grad.addColour (0.48, base.interpolatedWith (white, 0.16f).withAlpha (a));
                g.setGradientFill (grad);
            }
            if (round) g.fillRoundedRectangle (rf, rad);
            else       g.fillRect (r);

            // 上半 40% 凸面玻璃穹顶镜面反光带
            if (! pressedLook && r.getHeight() >= 8)
            {
                auto sheen = rf.reduced (1.5f, 1.0f);
                sheen.setHeight (juce::jmax (2.0f, rf.getHeight() * 0.40f));
                if (g.clipRegionIntersects (sheen.getSmallestIntegerContainer().expanded (1)))
                {
                    juce::ColourGradient dome (white.withAlpha ((isDark ? 0.12f : 0.20f) * a), 0.0f, sheen.getY(),
                                               white.withAlpha ((isDark ? 0.02f : 0.04f) * a), 0.0f, sheen.getBottom(), false);
                    g.setGradientFill (dome);
                    if (round) g.fillRoundedRectangle (sheen, juce::jmax (1.0f, rad - 1.25f));
                    else       g.fillRect (sheen);
                }
            }
            else if (pressedLook && r.getHeight() >= 10 && ! isGreenScreenBackdrop())
            {
                juce::ColourGradient belly (sel.withAlpha (0.0f), 0.0f, rf.getY(),
                                            sel.withAlpha ((isDark ? 0.26f : 0.20f) * a), 0.0f, rf.getBottom(), false);
                belly.addColour (0.50, sel.withAlpha (0.0f));
                g.setGradientFill (belly);
                if (round) g.fillRoundedRectangle (rf, rad);
                else       g.fillRect (r);
            }
        }

        // 外 1px 稳定通透暗边 + 暗色内冰光轮廓 + 内 1px 玻璃边缘高光（凸起顶亮底折光；凹陷顶暗底亮）
        void glassFrame (juce::Graphics& g, juce::Rectangle<int> r, bool sunkenLook)
        {
            if (r.getWidth() < 4 || r.getHeight() < 4)
                return;
            if (! modernRounded (r) && r.reduced (2).contains (g.getClipBounds()))
                return;

            if (Liquid::enabled())
            {
                g.setColour (readableInkOn (face).withAlpha (sunkenLook ? .24f : .12f));
                auto b = r.toFloat().reduced (.5f);
                g.drawRoundedRectangle (b, modernRounded (r) ? juce::jmin (b.getWidth(), b.getHeight()) * .5f : 0.f, 1.f);
                return;
            }

            const auto  rf     = r.toFloat();
            const bool  round  = modernRounded (r);
            const float rad    = juce::jmin (kGlassRadius, juce::jmin (rf.getWidth(), rf.getHeight()) * 0.5f);
            const bool  isDark = face.getPerceivedBrightness() < 0.45f;
            const auto  white  = juce::Colours::white;
            const auto  black  = juce::Colours::black;

            const auto outerGlass = isDark ? black.withAlpha (sunkenLook ? 0.54f : 0.40f)
                                           : dark.withAlpha (sunkenLook ? 0.40f : 0.34f);
            if (round) { g.setColour (outerGlass); g.drawRoundedRectangle (rf.reduced (0.5f), rad, 1.0f); }
            else       fillRectOutline1Px (g, r, outerGlass);

            if (isDark && ! sunkenLook && r.getWidth() >= 6 && r.getHeight() >= 6)
            {
                if (round) { g.setColour (white.withAlpha (0.12f)); g.drawRoundedRectangle (rf.reduced (1.25f), juce::jmax (0.5f, rad - 0.75f), 0.8f); }
                else       fillRectOutline1Px (g, r.reduced (1), white.withAlpha (0.12f));
            }

            const auto in    = r.reduced (1);
            const int  inset = round ? juce::jmax (2, (int) std::round (rad * 0.65f)) : 1;
            const int  w     = in.getWidth() - inset * 2;
            if (w <= 0)
                return;

            if (sunkenLook)
            {
                g.setColour (black.withAlpha (isDark ? 0.28f : 0.14f));
                g.fillRect (in.getX() + inset, in.getY(), w, 1);
                g.setColour (white.withAlpha (isDark ? 0.22f : 0.52f));
                g.fillRect (in.getX() + inset, in.getBottom() - 1, w, 1);
            }
            else
            {
                g.setColour (white.withAlpha (isDark ? 0.36f : 0.74f));
                g.fillRect (in.getX() + inset, in.getY(), w, 1);
                if (r.getHeight() >= 10)
                {
                    g.setColour (white.withAlpha (isDark ? 0.15f : 0.32f));
                    g.fillRect (in.getX() + inset, in.getBottom() - 1, w, 1);
                }
            }
        }

        // ---------------- 霓虹赛博（Neon Cyber）----------------
        //   小控件 2px 科技微圆角（大面板/模块外壳保持严格直角以匹配 GL 挖洞），
        //   外圈 1px 强调色柔光晕 + 内圈 1px 炽热白芯灯管；总厚 2px 不变。
        constexpr float kNeonRadius = 2.0f;

        juce::Colour neonCore (bool hot) noexcept
        {
            // 高明度荧光色（如 Jungle #35FD08 / 荧光黄 / 电光青）自适应收敛混白比，
            // 避免把高饱和电光灯管洗白成苍白线
            const float bright = sel.getPerceivedBrightness();
            const float mix = (bright > 0.72f) ? (hot ? 0.22f : 0.12f)
                                               : (hot ? 0.45f : 0.24f);
            return sel.interpolatedWith (juce::Colours::white, mix);
        }

        void neonFill (juce::Graphics& g, juce::Rectangle<int> r, juce::Colour fill, bool pressedLook)
        {
            if (r.isEmpty() || fill.isTransparent())
                return;
            const float a      = fill.getFloatAlpha();
            const bool  isDark = fill.getPerceivedBrightness() < 0.45f;
            const auto  smoked = fill.interpolatedWith (juce::Colours::black, isDark ? 0.20f : 0.07f);
            const auto  body   = pressedLook ? smoked.interpolatedWith (sel, isDark ? 0.24f : 0.14f) : smoked;
            g.setColour (body.withAlpha (a));
            if (modernRounded (r)) g.fillRoundedRectangle (r.toFloat(), kNeonRadius);
            else                   g.fillRect (r);
        }

        void neonFrame (juce::Graphics& g, juce::Rectangle<int> r, bool sunkenLook, bool hot)
        {
            if (r.getWidth() < 3 || r.getHeight() < 3)
                return;

            const bool round = modernRounded (r);
            if (! round && r.reduced (2).contains (g.getClipBounds()))
                return;
            const auto rf    = r.toFloat();
            const bool isDark = face.getPerceivedBrightness() < 0.45f;

            if (sunkenLook)
            {
                const auto outerCol = dark.withAlpha (isDark ? 0.90f : 0.78f);
                const auto innerCol = sel.withAlpha (0.55f);
                if (round)
                {
                    g.setColour (outerCol);
                    g.drawRoundedRectangle (rf.reduced (0.5f), kNeonRadius, 1.0f);
                    g.setColour (innerCol);
                    g.drawRoundedRectangle (rf.reduced (1.5f), juce::jmax (0.5f, kNeonRadius - 0.75f), 0.9f);
                }
                else
                {
                    fillRectOutline1Px (g, r, outerCol);
                    fillRectOutline1Px (g, r.reduced (1), innerCol);
                }
                return;
            }

            const auto auraBase = hot ? sel : sel.interpolatedWith (accent2, 0.25f);
            const auto auraCol  = auraBase.withAlpha (hot ? 0.58f : 0.34f);
            const auto coreCol  = neonCore (hot).withAlpha (hot ? 0.98f : 0.78f);
            if (round)
            {
                g.setColour (auraCol);
                g.drawRoundedRectangle (rf.reduced (0.5f), kNeonRadius, 1.35f);
                g.setColour (coreCol);
                g.drawRoundedRectangle (rf.reduced (1.25f), juce::jmax (0.5f, kNeonRadius - 0.75f), 0.95f);
            }
            else
            {
                fillRectOutline1Px (g, r, auraCol);
                fillRectOutline1Px (g, r.reduced (1), coreCol);
            }
        }

        // ---------------- CRT 终端 ----------------
        //   0px 锐利磷光单色机箱：外 1px 磷光强调边框 + 内 1px 极淡凹陷磷光线
        void crtFill (juce::Graphics& g, juce::Rectangle<int> r, juce::Colour fill, bool pressedLook)
        {
            if (r.isEmpty() || fill.isTransparent())
                return;
            const bool isDark = fill.getPerceivedBrightness() < 0.45f;
            g.setColour (pressedLook
                           ? fill.interpolatedWith (sel, isDark ? 0.24f : 0.18f).withAlpha (fill.getFloatAlpha())
                           : fill);
            g.fillRect (r);
        }

        void crtFrame (juce::Graphics& g, juce::Rectangle<int> r, bool sunkenLook, bool hot)
        {
            if (r.getWidth() < 3 || r.getHeight() < 3)
                return;
            if (r.reduced (2).contains (g.getClipBounds()))
                return;

            fillRectOutline1Px (g, r, sunkenLook ? sel.withAlpha (0.62f) : sel.withAlpha (hot ? 1.0f : 0.85f));
            fillRectOutline1Px (g, r.reduced (1), hot ? sel.withAlpha (0.76f)
                                                      : (sunkenLook ? sel.withAlpha (0.18f) : sel.withAlpha (0.20f)));
        }

        void crtScanlines (juce::Graphics& g, juce::Rectangle<int> r, float alpha)
        {
            g.setColour (juce::Colours::black.withAlpha (alpha));
            for (int y = r.getY() + 1; y < r.getBottom(); y += 2)
                g.fillRect (r.getX(), y, r.getWidth(), 1);
        }
    }

    void drawFloatingCard (juce::Graphics& g, juce::Rectangle<int> bounds, juce::Colour base, int shadow)
    {
        if (Liquid::enabled())
        {
            Liquid::drawPopupPanel (g, bounds, base, sel);
            return;
        }
        drawHardShadow (g, bounds, shadow);
        if (Millennium::enabled())
            return Millennium::drawKey (g, bounds, base, Millennium::Relief::raised);
        drawRaised (g, bounds, base);
        g.setColour (sel);
        g.drawRect (bounds, 2);
    }

    void drawDialogButton (juce::Graphics& g, juce::Rectangle<int> bounds, juce::Colour base,
                           juce::Colour border, int thickness, bool pressed, int shadow)
    {
        if (Liquid::enabled())
        {
            Liquid::drawControl (g, bounds, base, pressed, false);
            return;
        }
        if (shadow > 0) drawHardShadow (g, bounds, shadow);
        if (pressed) drawPressed (g, bounds, base);
        else         drawRaised (g, bounds, base);
        if (Millennium::enabled() && thickness > 0)
        {
            const auto len = juce::jmin (bounds.getWidth()/2, ui (28));
            g.setColour (border);
            g.fillRect (bounds.getCentreX()-len/2, bounds.getBottom()-3-thickness, len, thickness);
            return;
        }
        if (thickness > 0)
        {
            g.setColour (border);
            g.drawRect (bounds, thickness);
        }
    }

    void drawRaised(juce::Graphics& g, juce::Rectangle<int> r, juce::Colour fill)
    {
        juce::Graphics::ScopedSaveState savedState (g);
        if (Millennium::enabled()) return Millennium::drawKey (g, r, fill, Millennium::Relief::raised);
        switch (instanceStyle().currentSkin)
        {
            case SkinId::chrome:
                fillChrome (g, r, fill, false);
                chromeFrame (g, r, false);
                return;

            case SkinId::modern:
            case SkinId::fluent:
            case SkinId::greenScreen:   // 绿幕悬停显示时用现代简约外观
                modernFillAndOutline (g, r, fill, false, false);
                return;

            case SkinId::glass:
                glassFill (g, r, fill, false);
                // drawControl already supplies its own material rim, including on press.
                if (! Liquid::enabled() || fill.isTransparent()) glassFrame (g, r, false);
                return;

            case SkinId::neon:
                neonFill (g, r, fill, false);
                neonFrame (g, r, false, false);
                return;

            case SkinId::crt:
                crtFill (g, r, fill, false);
                crtFrame (g, r, false, false);
                return;

            case SkinId::pixelClassic:
            case SkinId::pinkXP:
            default:
                break;
        }

        g.setColour(fill);
        g.fillRect(r);
        drawRaisedFrame (g, r);
    }

    void drawRaisedFrame(juce::Graphics& g, juce::Rectangle<int> r)
    {
        juce::Graphics::ScopedSaveState savedState (g);
        if (Millennium::enabled()) return Millennium::drawFrame (g, r, face, Millennium::Relief::raised);
        switch (instanceStyle().currentSkin)
        {
            case SkinId::chrome:
                chromeFrame (g, r, false);
                return;
            case SkinId::modern:
            case SkinId::fluent:
            case SkinId::greenScreen:
                modernFillAndOutline (g, r, juce::Colours::transparentBlack, false, false);
                return;
            case SkinId::glass:
                glassFrame (g, r, false);
                return;
            case SkinId::neon:
                neonFrame (g, r, false, false);
                return;
            case SkinId::crt:
                crtFrame (g, r, false, false);
                return;
            case SkinId::pixelClassic:
            case SkinId::pinkXP:
            default:
                break;
        }

        if (r.reduced (3).contains (g.getClipBounds()))
            return;

        // 外层 2px 硬边框：左+上 白高光，右+下 深色
        g.setColour(hl);
        g.fillRect(r.getX(), r.getY(), r.getWidth(), 2);
        g.fillRect(r.getX(), r.getY(), 2, r.getHeight());
        g.setColour(dark);
        g.fillRect(r.getX(), r.getBottom() - 2, r.getWidth(), 2);
        g.fillRect(r.getRight() - 2, r.getY(), 2, r.getHeight());

        // 内层 1px 高光/阴影（随主题 hl 派生，避免暗色/荧光主题出现突兀粉白线）
        g.setColour(hl.interpolatedWith(face, 0.28f));
        g.fillRect(r.getX() + 2, r.getY() + 2, r.getWidth() - 4, 1);
        g.fillRect(r.getX() + 2, r.getY() + 2, 1, r.getHeight() - 4);
        g.setColour(shdw);
        g.fillRect(r.getX() + 2, r.getBottom() - 3, r.getWidth() - 4, 1);
        g.fillRect(r.getRight() - 3, r.getY() + 2, 1, r.getHeight() - 4);
    }

    void drawSunken(juce::Graphics& g, juce::Rectangle<int> r, juce::Colour fill)
    {
        juce::Graphics::ScopedSaveState savedState (g);
        if (Millennium::enabled()) return Millennium::drawKey (g, r, fill, Millennium::Relief::recessed);
        if (instanceStyle().currentSkin == SkinId::chrome)
        {
            const bool isDark = fill.getPerceivedBrightness() < 0.45f;
            const float fa = fill.getFloatAlpha();
            g.setColour (fill);
            g.fillRect (r);
            // CNC 铣削凹槽深度：顶部 3px 递减暗影 + 底部 1px 金属反光沿
            const auto in = r.reduced (2);
            if (! in.isEmpty())
            {
                const float alphas[3] = { isDark ? 0.34f : 0.24f,
                                          isDark ? 0.18f : 0.13f,
                                          isDark ? 0.08f : 0.05f };
                for (int i = 0; i < 3 && i < in.getHeight(); ++i)
                {
                    g.setColour (juce::Colours::black.withAlpha (alphas[i] * fa));
                    g.fillRect (in.getX(), in.getY() + i, in.getWidth(), 1);
                }
                if (in.getHeight() >= 4)
                {
                    g.setColour (juce::Colours::white.withAlpha ((isDark ? 0.12f : 0.42f) * fa));
                    g.fillRect (in.getX(), in.getBottom() - 1, in.getWidth(), 1);
                }
            }
            chromeFrame (g, r, true);
            return;
        }
        if (instanceStyle().currentSkin == SkinId::modern || instanceStyle().currentSkin == SkinId::fluent
            || instanceStyle().currentSkin == SkinId::greenScreen)
        {
            modernFillAndOutline (g, r, fill, false, true);
            return;
        }
        if (instanceStyle().currentSkin == SkinId::glass)
        {
            const bool  isDark = fill.getPerceivedBrightness() < 0.45f;
            const auto  rf     = r.toFloat();
            const bool  round  = modernRounded (r);
            const float rad    = juce::jmin (kGlassRadius, juce::jmin (rf.getWidth(), rf.getHeight()) * 0.5f);
            const float fa     = fill.getFloatAlpha();
            juce::ColourGradient grad (fill.interpolatedWith (juce::Colours::black, isDark ? 0.14f : 0.04f).withAlpha (fa),
                                       0.0f, rf.getY(),
                                       fill.interpolatedWith (juce::Colours::white, isDark ? 0.03f : 0.05f).withAlpha (fa),
                                       0.0f, rf.getBottom(), false);
            g.setGradientFill (grad);
            if (round) g.fillRoundedRectangle (rf, rad);
            else       g.fillRect (r);
            glassFrame (g, r, true);
            return;
        }
        if (instanceStyle().currentSkin == SkinId::neon)
        {
            const bool isDark = fill.getPerceivedBrightness() < 0.45f;
            g.setColour (fill.interpolatedWith (juce::Colours::black, isDark ? 0.16f : 0.06f)
                             .withAlpha (fill.getFloatAlpha()));
            if (modernRounded (r)) g.fillRoundedRectangle (r.toFloat(), kNeonRadius);
            else                   g.fillRect (r);
            neonFrame (g, r, true, false);
            return;
        }
        if (instanceStyle().currentSkin == SkinId::crt)
        {
            g.setColour (fill);
            g.fillRect (r);
            crtFrame (g, r, true, false);
            return;
        }

        g.setColour(fill);
        g.fillRect(r);

        g.setColour(dark);
        g.fillRect(r.getX(), r.getY(), r.getWidth(), 2);
        g.fillRect(r.getX(), r.getY(), 2, r.getHeight());
        g.setColour(hl);
        g.fillRect(r.getX(), r.getBottom() - 2, r.getWidth(), 2);
        g.fillRect(r.getRight() - 2, r.getY(), 2, r.getHeight());

        g.setColour(shdw);
        g.fillRect(r.getX() + 2, r.getY() + 2, r.getWidth() - 4, 1);
        g.fillRect(r.getX() + 2, r.getY() + 2, 1, r.getHeight() - 4);
        g.setColour(hl);
        g.fillRect(r.getX() + 2, r.getBottom() - 3, r.getWidth() - 4, 1);
        g.fillRect(r.getRight() - 3, r.getY() + 2, 1, r.getHeight() - 4);
    }

    void drawPressed(juce::Graphics& g, juce::Rectangle<int> r, juce::Colour fill)
    {
        juce::Graphics::ScopedSaveState savedState (g);
        if (Millennium::enabled()) return Millennium::drawKey (g, r, fill, Millennium::Relief::pressed);
        if (instanceStyle().currentSkin == SkinId::chrome)
        {
            fillChrome (g, r, fill, true);
            chromeFrame (g, r, true);
            return;
        }
        if (instanceStyle().currentSkin == SkinId::modern || instanceStyle().currentSkin == SkinId::fluent
            || instanceStyle().currentSkin == SkinId::greenScreen)
        {
            modernFillAndOutline (g, r, fill, true, false);
            return;
        }
        if (instanceStyle().currentSkin == SkinId::glass)
        {
            glassFill (g, r, fill, true);
            if (! Liquid::enabled() || fill.isTransparent()) glassFrame (g, r, true);
            return;
        }
        if (instanceStyle().currentSkin == SkinId::neon)
        {
            neonFill (g, r, fill, true);
            neonFrame (g, r, false, true);
            return;
        }
        if (instanceStyle().currentSkin == SkinId::crt)
        {
            crtFill (g, r, fill, true);
            crtFrame (g, r, false, true);
            return;
        }

        g.setColour(fill);
        g.fillRect(r);

        g.setColour(dark);
        g.fillRect(r.getX(), r.getY(), r.getWidth(), 2);
        g.fillRect(r.getX(), r.getY(), 2, r.getHeight());
        g.setColour(hl);
        g.fillRect(r.getX(), r.getBottom() - 2, r.getWidth(), 2);
        g.fillRect(r.getRight() - 2, r.getY(), 2, r.getHeight());

        g.setColour(shdw);
        g.fillRect(r.getX() + 2, r.getY() + 2, r.getWidth() - 4, 1);
        g.fillRect(r.getX() + 2, r.getY() + 2, 1, r.getHeight() - 4);
    }

    void drawHardShadow(juce::Graphics& g, juce::Rectangle<int> r, int offset)
    {
        if (isChromaKeySkin())
            return;   // 绿幕 / 透明背景模式：不画阴影（避免抠像脏边与透明边缘晕染）

        juce::Graphics::ScopedSaveState savedState (g);
        // 各风格的阴影占位完全相同（右侧 + 底部各 offset 宽），只改质感
        if (offset > 0)
        {
            if (Millennium::enabled())
            {
                const auto id = getCurrentSkin();
                const float radius = juce::jmin (getSkinTokens().cardRadius, r.getHeight()*.4f);
                g.setColour (juce::Colours::black.withAlpha (id == SkinId::basementRave || id == SkinId::midnightVCD
                                                           ? .72f : id == SkinId::purikura ? .56f : .30f));
                g.excludeClipRegion (r);
                g.fillRoundedRectangle (r.translated (offset,offset).toFloat(), radius);
                return;
            }
            switch (instanceStyle().currentSkin)
            {
                case SkinId::greenScreen:
                    return;   // 绿幕：不画阴影（会在抠像边缘留下一圈脏边）
                case SkinId::modern:
                case SkinId::fluent:
                    softShadow (g, r, offset, juce::Colours::black.withAlpha (0.18f));
                    return;
                case SkinId::glass:
                    softShadow (g, r, offset, juce::Colours::black.withAlpha (0.18f));
                    return;
                case SkinId::neon:
                    softShadow (g, r, offset, sel.withAlpha (0.40f));   // 彩色辉光
                    return;
                case SkinId::crt:
                    g.setColour (sel.withAlpha (0.25f));                // 荧光粉余辉
                    g.fillRect (r.getRight(), r.getY() + offset, offset, r.getHeight());
                    g.fillRect (r.getX() + offset, r.getBottom(), r.getWidth(), offset);
                    return;
                default:
                    break;
            }
        }

        g.setColour (instanceStyle().currentSkin == SkinId::chrome ? dark.withAlpha (0.55f) : dark);
        g.fillRect(r.getRight(), r.getY() + offset, offset, r.getHeight());
        g.fillRect(r.getX() + offset, r.getBottom(), r.getWidth(), offset);
    }

    // ==========================================================
    // 反馈修复（外网 #3 第二轮）：主题自带的 desktop2 在极端明暗主题下
    // 与 desktop 的明度差过小（voidGrey 黑对黑 / paperGrey 白对白 /
    // crimsonNoir 近黑对近黑），纹理完全不可见。
    //
    // 这里不再直接使用 desktop2，而是在 OKLab 空间重算纹理色：
    //   · 明度：从 desktop 的 L 向反方向推离 kMinDeltaL —— 深色桌面提亮、
    //     浅色桌面压暗，保证感知对比；
    //   · 色相：优先沿用 desktop2；desktop2 接近中性灰时借用强调色 sel，
    //     让纹理始终带主题气质而非隐形灰。
    // ==========================================================
    juce::Colour makeDesktopTextureColour()
    {
        using namespace y2kpal;

        const Rgb8 bg8 { desktop.getRed(),  desktop.getGreen(),  desktop.getBlue()  };
        const Rgb8 tn8 { desktop2.getRed(), desktop2.getGreen(), desktop2.getBlue() };

        const OkLab bgLab = linearToOkLab (rgbToLinear (fromRgb8 (bg8)));
        const OkLab tnLab = linearToOkLab (rgbToLinear (fromRgb8 (tn8)));

        // 1) 目标明度：远离背景明度（kMinDeltaL 的 OKLab 明度差肉眼可辨）
        constexpr float kMinDeltaL = 0.24f;
        const float targetL = clamp01 (bgLab.L >= 0.5f
                                        ? bgLab.L - kMinDeltaL
                                        : bgLab.L + kMinDeltaL);

        // 2) 色相/色度：desktop2 有色相则沿用，近中性则借 sel
        const float tnC = std::sqrt (tnLab.a * tnLab.a + tnLab.b * tnLab.b);
        float C, H;
        if (tnC >= 0.03f)
        {
            C = tnC;
            H = wrapHue (std::atan2 (tnLab.b, tnLab.a) * (180.0f / 3.14159265358979323846f));
        }
        else
        {
            const OkLab acLab = linearToOkLab (rgbToLinear (fromRgb8 ({ sel.getRed(),
                                                                       sel.getGreen(),
                                                                       sel.getBlue() })));
            C = std::sqrt (acLab.a * acLab.a + acLab.b * acLab.b);
            H = wrapHue (std::atan2 (acLab.b, acLab.a) * (180.0f / 3.14159265358979323846f));
        }

        OkLch out { targetL, C, H };
        out = gamutClamp (out);
        const Rgb8 rgb = okLchToRgb8 (out);
        return juce::Colour ((juce::uint32) 0xff000000u
                           | ((juce::uint32) rgb.r << 16)
                           | ((juce::uint32) rgb.g << 8)
                           |  (juce::uint32) rgb.b);
    }

    // 桌面纹理图层（像素风格与其它风格共用；颜色的 alpha 按"乘法"叠加，
    //   像素风格传入的 tex / texHi 都是不透明色，结果与旧实现逐像素一致）
    static void drawDesktopPatternLayer(juce::Graphics& g, juce::Rectangle<int> r,
                                        DesktopPattern pattern,
                                        juce::Colour tex, juce::Colour texHi);

    void drawDesktop(juce::Graphics& g, juce::Rectangle<int> r)
    {
        // y2k::perf::ScopedPerfTimer desktopTimer(y2k::perf::FunctionId::uiDrawDesktop,
        //                                         y2k::perf::Partition::uiRendering,
        //                                         y2k::perf::ThreadRole::ui);

        // 0) 非像素风格：底色 / 氛围由风格决定，用户在调色工作室选的桌面纹理
        //    以该风格的质感叠加在上面（旧版这里直接 return，纹理只在像素风下生效）。
        //    结果同样烘焙进共享桌面纹理，不逐帧绘制。绿幕必须纯绿，不叠纹理。
        if (isGreenScreenBackdrop())
        {
            g.setColour (chromaKeyGreen());
            g.fillRect (r);
            return;
        }
        if (isOsWindowTransparentBackdrop())
            return;

        drawNormalDesktop (g, r);
    }

    void drawNormalDesktop(juce::Graphics& g, juce::Rectangle<int> r)
    {
        if (r.isEmpty())
            return;

        // 用户选择的纹理 + 主题纹理色（与像素风格同一来源，按风格降低不透明度）
        const DesktopPattern userPattern = getCurrentTheme().desktopPattern;
        const juce::Colour   texBase     = makeDesktopTextureColour();
        const juce::Colour   texHiBase   = desktop.getBrightness() < 0.5f ? juce::Colours::white
                                                                          : juce::Colours::black;
        auto overlayPattern = [&] (juce::Colour tex, juce::Colour texHi)
        {
            drawDesktopPatternLayer (g, r, userPattern, tex, texHi);
        };

        if (Millennium::enabled())
        {
            g.setColour (desktop);
            g.fillRect (r);
            overlayPattern (texBase.withMultipliedAlpha (instanceStyle().currentSkin == SkinId::purikura ? .16f : .38f), texHiBase.withAlpha (.05f));
            Millennium::desktopDetail (g, r);
            return;
        }

        if (instanceStyle().currentSkin == SkinId::glass)
        {
            // 极光：桌面色 → 强调色的斜向渐变 + 三团大号柔光（模拟毛玻璃后的彩色背景）
            const auto rf = r.toFloat();
            juce::ColourGradient grad (desktop.interpolatedWith (sel, 0.28f), rf.getX(), rf.getY(),
                                       desktop.interpolatedWith (accent2, 0.30f).interpolatedWith (juce::Colours::black, 0.10f),
                                       rf.getRight(), rf.getBottom(), false);
            grad.addColour (0.5, desktop);
            g.setGradientFill (grad);
            g.fillRect (r);

            // 纹理压在柔光之下：被光团晕开，像隔着毛玻璃看到的桌面
            overlayPattern (texBase.withAlpha (0.32f), juce::Colours::white.withAlpha (0.22f));

            auto blob = [&] (float cx, float cy, float radius, juce::Colour c, float alpha)
            {
                const juce::Point<float> centre (rf.getX() + rf.getWidth() * cx, rf.getY() + rf.getHeight() * cy);
                const float rad = juce::jmax (rf.getWidth(), rf.getHeight()) * radius;
                juce::ColourGradient rg (c.withAlpha (alpha), centre.x, centre.y,
                                         c.withAlpha (0.0f), centre.x + rad, centre.y, true);
                g.setGradientFill (rg);
                g.fillEllipse (centre.x - rad, centre.y - rad, rad * 2.0f, rad * 2.0f);
            };
            blob (0.18f, 0.22f, 0.42f, sel,                  0.30f);
            blob (0.82f, 0.30f, 0.36f, accent2,              0.26f);
            blob (0.55f, 0.88f, 0.40f, juce::Colours::white, 0.14f);
            return;
        }
        if (instanceStyle().currentSkin == SkinId::neon)
        {
            // 合成波：深色天空（叠用户纹理）+ 地平线辉光 + 透视网格
            const auto black = juce::Colours::black;
            const auto rf = r.toFloat();
            const float horizon = rf.getY() + rf.getHeight() * 0.62f;

            juce::ColourGradient sky (desktop.interpolatedWith (black, 0.86f), 0.0f, rf.getY(),
                                      desktop.interpolatedWith (black, 0.62f).interpolatedWith (sel, 0.18f),
                                      0.0f, horizon, false);
            g.setGradientFill (sky);
            g.fillRect (rf.withBottom (horizon));
            juce::ColourGradient ground (desktop.interpolatedWith (black, 0.80f).interpolatedWith (accent2, 0.10f),
                                         0.0f, horizon,
                                         desktop.interpolatedWith (black, 0.92f), 0.0f, rf.getBottom(), false);
            g.setGradientFill (ground);
            g.fillRect (rf.withTop (horizon));

            // 天空：用户选择的桌面纹理画成灯管色的"霓虹招牌"（替代旧的固定星点），
            //   只铺在地平线以上，地面保留合成波透视网格
            {
                juce::Graphics::ScopedSaveState skyClip (g);
                g.reduceClipRegion (r.withBottom ((int) std::floor (horizon)));
                overlayPattern (sel.withAlpha (0.26f), neonCore (true).withAlpha (0.24f));
            }

            // 地平线辉光
            juce::ColourGradient glow (sel.withAlpha (0.0f), 0.0f, horizon - 40.0f,
                                       sel.withAlpha (0.45f), 0.0f, horizon, false);
            g.setGradientFill (glow);
            g.fillRect (rf.getX(), horizon - 40.0f, rf.getWidth(), 40.0f);
            g.setColour (neonCore (true));
            g.fillRect (rf.getX(), horizon, rf.getWidth(), 1.0f);

            // 透视网格：横线按平方间距向近处展开，竖线汇聚到地平线中点
            const auto gridCol = sel.withAlpha (0.38f);
            g.setColour (gridCol);
            const float depth = rf.getBottom() - horizon;
            for (int k = 1; k <= 14; ++k)
            {
                const float t = (float) k / 14.0f;
                const float y = horizon + depth * t * t;
                g.fillRect (rf.getX(), y, rf.getWidth(), 1.0f);
            }
            const float vx = rf.getCentreX();
            const int   spokes = 24;
            for (int k = -spokes; k <= spokes; ++k)
            {
                const float xBottom = vx + (float) k * rf.getWidth() / (float) spokes * 1.6f;
                g.drawLine (vx + (float) k * 6.0f, horizon, xBottom, rf.getBottom(), 1.0f);
            }
            return;
        }
        if (instanceStyle().currentSkin == SkinId::crt)
        {
            // 荧光屏：暗底 + 中心磷光余辉 + 扫描线 + 四角暗角
            const auto rf = r.toFloat();
            g.setColour (desktop.interpolatedWith (juce::Colours::black, 0.72f));
            g.fillRect (r);

            const float rad = juce::jmax (rf.getWidth(), rf.getHeight()) * 0.75f;
            juce::ColourGradient phosphor (sel.withAlpha (0.20f), rf.getCentreX(), rf.getCentreY(),
                                           sel.withAlpha (0.0f), rf.getCentreX() + rad, rf.getCentreY(), true);
            g.setGradientFill (phosphor);
            g.fillRect (r);

            // 纹理用磷光色，压在扫描线 / 暗角之下，像显像管上的余辉图案
            overlayPattern (sel.withAlpha (0.20f), sel.interpolatedWith (juce::Colours::white, 0.5f).withAlpha (0.22f));

            crtScanlines (g, r, 0.30f);

            juce::ColourGradient vignette (juce::Colours::black.withAlpha (0.0f), rf.getCentreX(), rf.getCentreY(),
                                           juce::Colours::black.withAlpha (0.55f),
                                           rf.getCentreX() + rad * 0.95f, rf.getCentreY(), true);
            vignette.addColour (0.6, juce::Colours::black.withAlpha (0.0f));
            g.setGradientFill (vignette);
            g.fillRect (r);
            return;
        }
        if (instanceStyle().currentSkin == SkinId::chrome)
        {
            // 拉丝金属：上亮下暗 + 一道斜上方的反光带
            juce::ColourGradient grad (desktop.interpolatedWith (juce::Colours::white, 0.10f),
                                       0.0f, (float) r.getY(),
                                       desktop.interpolatedWith (juce::Colours::black, 0.14f),
                                       0.0f, (float) r.getBottom(), false);
            grad.addColour (0.30, desktop.interpolatedWith (juce::Colours::white, 0.20f));
            grad.addColour (0.55, desktop);
            g.setGradientFill (grad);
            g.fillRect (r);

            // 纹理：金属面上的蚀刻图案（拉丝纹再盖在上面）
            overlayPattern (texBase.withAlpha (0.30f), texHiBase.withAlpha (0.14f));

            // 拉丝纹：逐行断续的极淡横线（确定性 LCG，每次烘焙结果一致）
            juce::uint32 seed = 0x9E3779B9u;
            auto next = [&seed]() noexcept { seed = seed * 1664525u + 1013904223u; return seed; };
            for (int y = r.getY(); y < r.getBottom(); ++y)
            {
                const juce::uint32 rowSeed = next();
                const float a = 0.02f + (float) ((rowSeed >> 24) & 0xffu) / 255.0f * 0.06f;
                const bool light = ((rowSeed >> 9) & 1u) != 0u;
                g.setColour ((light ? juce::Colours::white : juce::Colours::black).withAlpha (a));

                int x = r.getX() - (int) ((rowSeed >> 12) % 200u);
                while (x < r.getRight())
                {
                    const juce::uint32 s = next();
                    const int len = 80 + (int) ((s >> 16) % 400u);
                    const int gap = (int) ((s >> 8) % 60u);
                    const auto seg = juce::Rectangle<int> (x, y, len, 1).getIntersection (r);
                    if (! seg.isEmpty())
                        g.fillRect (seg);
                    x += len + gap;
                }
            }
            return;
        }
        if (instanceStyle().currentSkin == SkinId::modern || instanceStyle().currentSkin == SkinId::fluent)
        {
            g.setColour (desktop);
            g.fillRect (r);
            overlayPattern (texBase.withAlpha (0.095f), texHiBase.withAlpha (0.055f));
            return;
        }

        // 1) 底色
        g.setColour(desktop);
        g.fillRect(r);

        // 2) 纹理色（反馈 #3：按背景明度保证对比）+ 高光点缀色 → 3) 按主题纹理绘制
        if (getCurrentSkin() == SkinId::pinkXP && usesDesktopPair())
            overlayPattern (texBase.withAlpha (0.15f), texHiBase.withAlpha (0.09f));
        else
            overlayPattern (texBase, texHiBase);
    }

    void drawDesktopLivePreview (juce::Graphics& g, juce::Rectangle<int> r)
    {
        if (r.isEmpty() || isOsWindowTransparentBackdrop())
            return;

        if (isGreenScreenBackdrop())
        {
            g.setColour (chromaKeyGreen());
            g.fillRect (r);
            return;
        }

        if (Millennium::enabled())
        {
            g.setColour (desktop);
            g.fillRect (r);
            Millennium::desktopDetail (g, r);
            return;
        }
        const auto rf = r.toFloat();
        switch (instanceStyle().currentSkin)
        {
            case SkinId::glass:
            {
                juce::ColourGradient grad (desktop.interpolatedWith (sel, 0.28f), rf.getX(), rf.getY(),
                                           desktop.interpolatedWith (accent2, 0.30f).interpolatedWith (juce::Colours::black, 0.10f),
                                           rf.getRight(), rf.getBottom(), false);
                grad.addColour (0.5, desktop);
                g.setGradientFill (grad);
                g.fillRect (r);
                return;
            }

            case SkinId::neon:
            {
                const auto black = juce::Colours::black;
                const float horizon = rf.getY() + rf.getHeight() * 0.62f;
                juce::ColourGradient sky (desktop.interpolatedWith (black, 0.86f), 0.0f, rf.getY(),
                                          desktop.interpolatedWith (black, 0.62f).interpolatedWith (sel, 0.18f),
                                          0.0f, horizon, false);
                g.setGradientFill (sky);
                g.fillRect (rf.withBottom (horizon));
                juce::ColourGradient ground (desktop.interpolatedWith (black, 0.80f).interpolatedWith (accent2, 0.10f),
                                             0.0f, horizon,
                                             desktop.interpolatedWith (black, 0.92f), 0.0f, rf.getBottom(), false);
                g.setGradientFill (ground);
                g.fillRect (rf.withTop (horizon));
                g.setColour (neonCore (true));
                g.fillRect (rf.getX(), horizon, rf.getWidth(), 1.0f);
                return;
            }

            case SkinId::crt:
            {
                g.setColour (desktop.interpolatedWith (juce::Colours::black, 0.78f));
                g.fillRect (r);
                return;
            }

            case SkinId::chrome:
            {
                juce::ColourGradient grad (desktop.interpolatedWith (juce::Colours::white, 0.10f),
                                           0.0f, rf.getY(),
                                           desktop.interpolatedWith (juce::Colours::black, 0.14f),
                                           0.0f, rf.getBottom(), false);
                grad.addColour (0.30, desktop.interpolatedWith (juce::Colours::white, 0.20f));
                grad.addColour (0.55, desktop);
                g.setGradientFill (grad);
                g.fillRect (r);
                return;
            }

            case SkinId::modern:
            case SkinId::fluent:
            {
                juce::ColourGradient grad (desktop.interpolatedWith (sel, 0.07f).interpolatedWith (juce::Colours::white, 0.04f),
                                           rf.getX(), rf.getY(),
                                           desktop.interpolatedWith (juce::Colours::black, 0.05f),
                                           rf.getRight(), rf.getBottom(), false);
                g.setGradientFill (grad);
                g.fillRect (r);
                return;
            }

            case SkinId::pixelClassic:
            case SkinId::pinkXP:
            default:
            {
                g.setColour (desktop);
                g.fillRect (r);
                return;
            }
        }
    }

    static void drawDesktopPatternLayer(juce::Graphics& g, juce::Rectangle<int> r,
                                        DesktopPattern pattern,
                                        juce::Colour tex, juce::Colour texHi)
    {
        switch (pattern)
        {
            case DesktopPattern::checker:
            default:
            {
                // 棋盘格（经典 XP 风，v2.10 增大色块让纹理更醒目）
                g.setColour(tex);
                for (int y = r.getY(); y < r.getBottom(); y += 8)
                    for (int x = r.getX() + ((y / 8) % 2) * 8; x < r.getRight(); x += 16)
                        g.fillRect(x, y, 4, 4);
                break;
            }

            case DesktopPattern::pixelStars:
            {
                // 像素星星（"+" 字 + 对角小臂，v2.10 更大更密）
                const int step = 18;
                for (int y = r.getY() + 8; y < r.getBottom(); y += step)
                {
                    for (int x = r.getX() + ((y / step) % 2) * (step / 2); x < r.getRight(); x += step)
                    {
                        g.setColour(tex);
                        g.fillRect(x,     y - 2, 1, 5);          // 竖臂
                        g.fillRect(x - 2, y,     5, 1);          // 横臂
                        g.fillRect(x - 1, y - 1, 1, 1);          // 对角
                        g.fillRect(x + 1, y + 1, 1, 1);
                        g.fillRect(x + 1, y - 1, 1, 1);
                        g.fillRect(x - 1, y + 1, 1, 1);
                        // 次级小点
                        g.setColour(tex.withMultipliedAlpha(0.7f));
                        g.fillRect(x + step / 3, y + step / 3, 1, 1);
                        g.fillRect(x - step / 3, y + step / 3, 1, 1);
                    }
                }
                break;
            }

            case DesktopPattern::scanGrid:
            {
                // 网格扫描线：水平淡线 + 竖直淡线 + 每 N 行一条亮线
                g.setColour(tex.withMultipliedAlpha(0.85f));
                for (int y = r.getY(); y < r.getBottom(); y += 6)
                    g.fillRect(r.getX(), y, r.getWidth(), 1);
                g.setColour(tex.withMultipliedAlpha(0.55f));
                for (int x = r.getX(); x < r.getRight(); x += 6)
                    g.fillRect(x, r.getY(), 1, r.getHeight());
                // 扫描高亮条（每 48px）
                g.setColour(texHi.withMultipliedAlpha(0.9f));
                for (int y = r.getY(); y < r.getBottom(); y += 48)
                    g.fillRect(r.getX(), y, r.getWidth(), 1);
                break;
            }

            case DesktopPattern::bigDots:
            {
                // 大圆点（2003 MSN / 复古 iPod 感，v2.10 圆点更大 + 高光点）
                const int step = 30;
                const int radius = 7;
                for (int y = r.getY() + step / 2; y < r.getBottom(); y += step)
                {
                    for (int x = r.getX() + ((y / step) % 2) * (step / 2); x < r.getRight(); x += step)
                    {
                        g.setColour(tex);
                        g.fillEllipse((float)(x - radius), (float)(y - radius),
                                      (float)(radius * 2), (float)(radius * 2));
                        // 左上高光小点，增加立体感
                        g.setColour(texHi.withMultipliedAlpha(0.45f));
                        g.fillEllipse((float)(x - radius + 3), (float)(y - radius + 3),
                                      3.0f, 3.0f);
                    }
                }
                break;
            }

            case DesktopPattern::bubbles:
            {
                // 横条泡泡：每 20px 一条细横带 + 带上随机小泡泡（基于位置哈希稳定）
                const int stripeStep = 20;
                for (int y = r.getY() + stripeStep / 2; y < r.getBottom(); y += stripeStep)
                {
                    g.setColour(tex.withMultipliedAlpha(0.8f));
                    g.fillRect(r.getX(), y, r.getWidth(), 2);

                    // 同一横条上稀疏的珍珠泡泡
                    for (int x = r.getX() + 8; x < r.getRight(); x += 28)
                    {
                        const int h = (x * 2654435761u + y * 40503u) & 0xff;
                        if (h < 140)
                        {
                            const int rad = 2 + (h & 3);
                            g.setColour(texHi.withMultipliedAlpha(0.65f));
                            g.fillEllipse((float)(x - rad), (float)(y - rad),
                                          (float)(rad * 2), (float)(rad * 2));
                        }
                    }
                }
                break;
            }

            case DesktopPattern::diagStripes:
            {
                // 斜条纹（45°，v2.10 加粗 + 双色深浅交替）
                const int step = 16;
                for (int k = -r.getHeight(); k < r.getWidth(); k += step)
                {
                    const juce::Line<float> line(
                        (float)(r.getX() + k),                (float) r.getY(),
                        (float)(r.getX() + k + r.getHeight()), (float) r.getBottom());
                    g.setColour(tex);
                    g.drawLine(line, 4.0f);
                    const juce::Line<float> line2(
                        (float)(r.getX() + k + 2),                (float) r.getY(),
                        (float)(r.getX() + k + 2 + r.getHeight()), (float) r.getBottom());
                    g.setColour(texHi.withMultipliedAlpha(0.35f));
                    g.drawLine(line2, 1.0f);
                }
                break;
            }

            case DesktopPattern::hearts:
            {
                // 像素爱心：7x7 小桃心均匀平铺
                //    shape (每个 X 为一个 1px 填充点)：
                //      . X . . . X .
                //      X X X X X X X
                //      X X X X X X X
                //      . X X X X X .
                //      . . X X X . .
                //      . . . X . . .
                constexpr int kStep = 18;
                auto drawHeart = [&](int cx, int cy) {
                  // Row 0（top）
                  g.fillRect(cx - 2, cy - 3, 1, 1);
                  g.fillRect(cx + 2, cy - 3, 1, 1);
                  // Row 1
                  for (int i = -3; i <= 3; ++i) g.fillRect(cx + i, cy - 2, 1, 1);
                  // Row 2
                  for (int i = -3; i <= 3; ++i) g.fillRect(cx + i, cy - 1, 1, 1);
                  // Row 3
                  for (int i = -2; i <= 2; ++i) g.fillRect(cx + i, cy,     1, 1);
                  // Row 4
                  for (int i = -1; i <= 1; ++i) g.fillRect(cx + i, cy + 1, 1, 1);
                  // Row 5（bottom tip）
                  g.fillRect(cx, cy + 2, 1, 1);
                };
                g.setColour(tex);
                const int offset = kStep / 2;
                for (int y = r.getY() + 6; y < r.getBottom(); y += kStep) {
                  const int xPhase = ((y / kStep) % 2) * offset;
                  for (int x = r.getX() + 6 + xPhase; x < r.getRight(); x += kStep) {
                    drawHeart(x, y);
                  }
                }
                break;
            }

            case DesktopPattern::zigzag:
            {
                // 锯齿波纹：水平折线，每行错相位，形成波浪感
                const int period = 48;
                const int amp = 8;
                for (int y = r.getY() + 4; y < r.getBottom(); y += 26)
                {
                    g.setColour(tex.withMultipliedAlpha(0.9f));
                    for (int x = r.getX(); x < r.getRight(); x += 1)
                    {
                        const int phase = (x / period) % 2;
                        const int zy = (phase == 0)
                            ? y + ((x % period) * amp / (period / 2))
                            : y + amp - (((x % period) - period / 2) * amp / (period / 2));
                        if (zy >= r.getY() && zy < r.getBottom())
                            g.fillRect(x, zy, 1, 2);
                    }
                }
                break;
            }

            case DesktopPattern::crossHatch:
            {
                // 交叉斜线网：两组 45° 线交织，形成菱形格网
                const int step = 22;
                for (int k = -r.getHeight(); k < r.getWidth(); k += step)
                {
                    g.setColour(tex.withMultipliedAlpha(0.75f));
                    const juce::Line<float> a(
                        (float)(r.getX() + k),                (float) r.getY(),
                        (float)(r.getX() + k + r.getHeight()), (float) r.getBottom());
                    g.drawLine(a, 2.0f);
                    const juce::Line<float> b(
                        (float)(r.getX() + k),                (float) r.getBottom(),
                        (float)(r.getX() + k + r.getHeight()), (float) r.getY());
                    g.drawLine(b, 2.0f);
                }
                break;
            }

            case DesktopPattern::pixelFlower:
            {
                // 像素小花：中心点 + 上下左右四花瓣（5x5 十字花），错位平铺
                const int step = 26;
                for (int y = r.getY() + 8; y < r.getBottom(); y += step)
                {
                    for (int x = r.getX() + 8 + ((y / step) % 2) * (step / 2); x < r.getRight(); x += step)
                    {
                        g.setColour(tex);
                        g.fillRect(x - 1, y - 3, 3, 2);      // 上花瓣
                        g.fillRect(x - 1, y + 2, 3, 2);      // 下花瓣
                        g.fillRect(x - 3, y - 1, 2, 3);      // 左花瓣
                        g.fillRect(x + 2, y - 1, 2, 3);      // 右花瓣
                        g.setColour(texHi.withMultipliedAlpha(0.8f));
                        g.fillRect(x, y, 1, 1);              // 花蕊
                    }
                }
                break;
            }
        }
    }

    // ------------------------------------------------------
    // 跨实例共享桌面纹理缓存（P6）
    //   · key：当前主题 id + (width, height)
    //   · 最多保留少量尺寸的条目（常见情况是用户开 N 个相同尺寸的 Editor
    //     时，所有实例都命中同一个共享 Image）
    //   · 不使用 JUCE ImageCache：那是一个进程级 static，插件 DLL 卸载时
    //     容易发生像素内存跨 DLL 悬垂；这里改为本 .cpp TU 内部 static，
    //     生命周期与 PinkXPStyle 所在的模块一致。
    // ------------------------------------------------------
    namespace
    {
        struct DesktopTextureEntry
        {
            ThemeId       theme;
            SkinId        skin;
            int           skinVariant = 0;
            BackdropMode  backdrop;
            juce::uint32  appearanceGen = 0;
            int           width;
            int           height;
            int           patternVersion;
            juce::Image   image;
        };

        // 底纹绘制算法/参数版本：改动 drawDesktop 的视觉参数时 +1，
        // 旧版本条目视为未命中，强制重新烘焙（避免升级后仍显示旧纹理）。
        static constexpr int kDesktopPatternVersion = 7;

        // 采用普通 vector + 简单 LRU 淘汰；N 不会很大（通常 1~3 种尺寸）；
        //   跨 UI 线程与 OpenGL 渲染线程并发访问，由 getDesktopTextureCacheLock() 同步保护。
        static juce::CriticalSection& getDesktopTextureCacheLock()
        {
            static auto& lock = *new juce::CriticalSection();
            return lock;
        }

        static std::vector<DesktopTextureEntry>& getDesktopTextureCache()
        {
            static std::vector<DesktopTextureEntry> cache;
            return cache;
        }

        static constexpr size_t kMaxDesktopTextureEntries = 4;
    }

    juce::Image getSharedDesktopTexture(int width, int height)
    {
        if (width <= 0 || height <= 0 || isOsWindowTransparentBackdrop())
            return {};

        const juce::ScopedLock sl (getDesktopTextureCacheLock());
        auto& cache = getDesktopTextureCache();
        const auto currentTheme = getCurrentThemeId();
        const int  curVariant   = getSkinVariant (instanceStyle().currentSkin);
        const auto curAppGen    = getAppearanceGeneration();

        // 查找既存条目
        for (size_t i = 0; i < cache.size(); ++i)
        {
            auto& e = cache[i];
            if (e.theme == currentTheme
                && e.skin == instanceStyle().currentSkin
                && e.skinVariant == curVariant
                && e.backdrop == instanceStyle().backdropMode
                && e.appearanceGen == curAppGen
                && e.width == width
                && e.height == height
                && e.patternVersion == kDesktopPatternVersion
                && e.image.isValid())
            {
                // 命中：把条目移到末尾（简单 LRU）
                if (i + 1 != cache.size())
                {
                    DesktopTextureEntry hit = std::move(e);
                    cache.erase(cache.begin() + (std::ptrdiff_t) i);
                    cache.push_back(std::move(hit));
                }
                return cache.back().image;
            }
        }

        // 未命中：烘焙一张新的（左上角原点 = (0,0)，尺寸 = width × height）
        Y2K_LOG ("[palette] bake desktop texture: theme=" + juce::String ((int) currentTheme)
                 + " desktopGlobal=" + desktop.toString()
                 + " cacheEntries=" + juce::String ((int) cache.size()));
        juce::Image img (juce::Image::RGB, width, height, true, juce::SoftwareImageType{});
        {
            // 无跨单元溢出的严格周期底纹（checker 16×16 / scanGrid 48×48）在纯色平底皮肤（pinkXP / crt / greenScreen）下
            // 仅光栅化单个周期块再逐扫描线 memcpy 铺满整幅 4K 位图（40ms → <0.2ms，100% 字节级一致）。
            int tileW = 0, tileH = 0;
            if (isGreenScreenBackdrop())
            {
                tileW = 32;
                tileH = 32;
            }
            else if (usesPixelBevel (instanceStyle().currentSkin) || instanceStyle().currentSkin == SkinId::modern || instanceStyle().currentSkin == SkinId::fluent)
            {
                const DesktopPattern pat = getCurrentTheme().desktopPattern;
                if (pat == DesktopPattern::checker)       { tileW = 16; tileH = 16; }
                else if (pat == DesktopPattern::scanGrid) { tileW = 48; tileH = 48; }
            }

            if (tileW > 0 && tileH > 0 && width > tileW && height > tileH)
            {
                juce::Image tile (juce::Image::RGB, tileW, tileH, true, juce::SoftwareImageType{});
                {
                    juce::Graphics tg (tile);
                    drawDesktop (tg, { 0, 0, tileW, tileH });
                }
                const juce::Image::BitmapData srcBd (tile, juce::Image::BitmapData::readOnly);
                juce::Image::BitmapData dstBd (img, juce::Image::BitmapData::writeOnly);
                const size_t tileRowBytes = (size_t) tileW * (size_t) dstBd.pixelStride;
                const size_t fullRowBytes = (size_t) width * (size_t) dstBd.pixelStride;
                for (int ty = 0; ty < tileH; ++ty)
                {
                    const uint8_t* srcLine = srcBd.getLinePointer (ty);
                    uint8_t* dstLine = dstBd.getLinePointer (ty);
                    size_t off = 0;
                    while (off < fullRowBytes)
                    {
                        const size_t chunk = juce::jmin (tileRowBytes, fullRowBytes - off);
                        std::memcpy (dstLine + off, srcLine, chunk);
                        off += chunk;
                    }
                }
                for (int y = tileH; y < height; ++y)
                    std::memcpy (dstBd.getLinePointer (y), dstBd.getLinePointer (y % tileH), fullRowBytes);
            }
            else
            {
                juce::Graphics gg (img);
                drawDesktop (gg, juce::Rectangle<int> (0, 0, width, height));
            }
        }

        // LRU 容量控制：超出时弹出最旧一条
        if (cache.size() >= kMaxDesktopTextureEntries)
            cache.erase(cache.begin());

        cache.push_back({ currentTheme, instanceStyle().currentSkin, curVariant, instanceStyle().backdropMode, curAppGen, width, height, kDesktopPatternVersion, img });
        return cache.back().image;
    }

    void invalidateDesktopTextureCache()
    {
        const juce::ScopedLock sl (getDesktopTextureCacheLock());
        getDesktopTextureCache().clear();
    }

    // ------------------------------------------------------
    // drawLogo —— 在 area 中央绘制插件 logo 图片（由调用方提供 Image）
    //   半透明渲染；Image 由 Editor 成员缓存（避免 ImageCache 跨 DLL 悬垂）
    // ------------------------------------------------------
    void drawLogo(juce::Graphics& g, juce::Rectangle<int> area, const juce::Image& logo)
    {
        if (area.getWidth() < 80 || area.getHeight() < 80) return;
        if (logo.isNull()) return;

        // 目标尺寸：取 area 较小边的 80%，保持图片原始宽高比
        // （从 0.40 → 0.80，视觉面积变为原来的 ~4 倍，但边长刚好 2 倍，符合"放大 2 倍"的需求）
        const float targetSide = juce::jmin((float) area.getWidth(),
                                             (float) area.getHeight()) * 0.80f;

        const float imgAspect = (float) logo.getWidth() / (float) logo.getHeight();
        float drawW, drawH;
        if (imgAspect >= 1.0f) {  // 宽 >= 高
            drawW = targetSide;
            drawH = targetSide / imgAspect;
        } else {
            drawH = targetSide;
            drawW = targetSide * imgAspect;
        }

        const float cx = (float) area.getCentreX();
        const float cy = (float) area.getCentreY();
        juce::Rectangle<float> dst(cx - drawW * 0.5f, cy - drawH * 0.5f, drawW, drawH);

        // 40% 透明度绘制（避免喧宾夺主）
        g.setOpacity(0.40f);
        g.drawImage(logo, dst,
                    juce::RectanglePlacement::centred | juce::RectanglePlacement::onlyReduceInSize,
                    false);
        g.setOpacity(1.0f);
    }

    void drawTitleIconText(juce::Graphics& g,
                           juce::Rectangle<int> iconArea,
                           const juce::String& iconText,
                           juce::Colour colour,
                           juce::Colour shadowColour,
                           float fontHeight)
    {
        if (iconArea.getWidth() <= 2 || iconArea.getHeight() <= 2)
            return;

        // 图标框只有 16×14，而回退字形（♥/★ 的 advance / 字面高 ≈ 字号）
        //   在 uiScale=1 时约 16~19px，会被裁掉边上一条甚至整颗丢弃。
        //   绘制区放宽到 20×20（仍完整落在 22px 高的标题栏内；标题文字从
        //   +25 才开始，也不会与图标重叠）。
        const auto drawArea = iconArea.expanded (2, 3);

        // 静态位图缓存（mac 性能：标题栏随内容区逐帧重绘时不再逐帧塑形）；
        //   字体 = SymbolGlyphs::getFont(iconText, fontHeight, bold)，阴影 (1,1) 偏移
        drawCachedSymbolText (g, iconText, drawArea, juce::Justification::centred,
                              fontHeight, juce::Font::bold, colour,
                              StaticTextFont::symbolAuto, shadowColour.withAlpha (0.55f),
                              false);
    }

    void drawSelectedTitleIcon (juce::Graphics& g, juce::Rectangle<int> area, juce::Colour colour)
    {
        const auto* icon = getCurrentTheme().titleIconText;
        if (icon == nullptr || *icon == '\0' || area.isEmpty()) return;
        const float side = (float) juce::jmin (area.getWidth(), area.getHeight());
        const float height = juce::jmin (12.6f, side * .76f / juce::jmax (.5f, uiScale()));
        juce::Graphics::ScopedSaveState state (g);
        if (! g.reduceClipRegion (area)) return;
        drawCachedSymbolText (g, juce::String::fromUTF8 (icon), area.expanded (3), juce::Justification::centred,
                              height, juce::Font::bold, colour, StaticTextFont::symbolAuto,
                              juce::Colours::transparentBlack, false);
    }

    // 霓虹抬头下半部的灯色：Accent → Accent2 的 OKLab 混色（调色工作室两种强调色共同决定）
    static juce::Colour neonTitleLowerColour()
    {
        return interpolateOkLab (sel, accent2, 0.40f);
    }

    // 霓虹抬头底沿灯芯（也用作标题栏下沿亮缝）
    static juce::Colour neonTitleBottomCore()
    {
        return neonTitleLowerColour().interpolatedWith (juce::Colours::white, 0.50f);
    }

    static void drawDeviceCaption (juce::Graphics& g, juce::Rectangle<int> bounds,
                                   const juce::String& title, float fontHeight,
                                   const ModuleType* module, int rightInset)
    {
        if (bounds.isEmpty() || ! g.clipRegionIntersects (bounds)) return;
        const auto text = y2k::tr (title);
        const auto font = fitFontToHeight (captionFont (text, fontHeight), (float) juce::jmax (1, bounds.getHeight() - 2));
        const auto fg = Millennium::titleInk();
        const int reserved = ui (rightInset);
        Millennium::drawBand (g, bounds, module != nullptr, (int) std::ceil (SymbolGlyphs::getTextWidth (text, font)),
                              module != nullptr ? (int) *module : 0, reserved);
        const int side = juce::jmin (ui (16), bounds.getHeight() - 2, bounds.getWidth() - ui (4));
        if (side <= 0) return;
        const auto area = bounds.withTrimmedLeft (ui (4)).withWidth (side);
        if (g.clipRegionIntersects (area))
        {
            if (! followsThemeIcon()) drawSelectedTitleIcon (g, area, fg);
            else if (module != nullptr) Millennium::drawModuleMark (g, area, *module, fg, Millennium::titleBase());
            else Millennium::drawMark (g, area, fg);
        }
        if (text.isEmpty()) return;
        const int cutGap = module != nullptr && instanceStyle().currentSkin == SkinId::purikura ? 4 : 0;
        const auto line = bounds.withTrimmedLeft (ui (25)).withTrimmedRight (reserved + cutGap);
        juce::Graphics::ScopedSaveState state (g);
        if (line.isEmpty() || ! g.reduceClipRegion (line)) return;
        if (instanceStyle().currentSkin == SkinId::midnightVCD)
        {
            g.setColour (Millennium::titleBase().darker (1.f));
            SymbolGlyphs::drawText (g, text, line.translated (1, 1), juce::Justification::centredLeft, font);
        }
        g.setColour (fg);
        SymbolGlyphs::drawText (g, text, line, juce::Justification::centredLeft, font);
    }

    void Millennium::drawModuleCaption (juce::Graphics& g, Box bounds, const juce::String& title, float fontHeight,
                                        ModuleType type, int rightInset)
    {
        drawDeviceCaption (g, bounds, title, fontHeight, &type, rightInset);
    }

    juce::Rectangle<int> drawPinkTitleBar(juce::Graphics& g,
                                          juce::Rectangle<int> bounds,
                                          const juce::String& title,
                                          float fontHeight,
                                          const ModuleType* module, int captionRight)
    {
        if (Millennium::enabled())
        {
            drawDeviceCaption (g, bounds, title, fontHeight, module, module != nullptr ? 64 : 6);
            return bounds;
        }
        if (SignalChrome::enabled())
        {
            SignalChrome::drawTitle (g, bounds, title, fontHeight, module);
            return bounds;
        }
        if (Paper::enabled())
        {
            Paper::drawBar (g, bounds, false, module);
            if (title.isNotEmpty())
            {
                const auto text = y2k::tr (title);
                g.setColour (readableInkOn (desktop));
                SymbolGlyphs::drawText (g, text, bounds.withTrimmedLeft (ui (32)).withTrimmedRight (ui (6)),
                                        juce::Justification::centredLeft, captionFont (text, fontHeight));
            }
            return bounds;
        }
        if (Desktop::enabled() || Metal::enabled())
        {
            const bool desktop = Desktop::enabled();
            const auto text = y2k::tr (title);
            const auto font = captionFont (text, fontHeight);
            if (desktop)
            {
                Desktop::drawBar (g, bounds);
                const auto slot = bounds.withTrimmedLeft (ui (7)).withWidth (ui (16));
                if (module != nullptr && followsThemeIcon())
                    Desktop::drawModuleMark (g, slot, *module);
                else
                    Desktop::drawMark (g, slot);
            }
            else
                Metal::drawBar (g, bounds, false, -1.f, 0.f, 0, -1, module);
            if (text.isNotEmpty())
            {
                g.setColour (desktop ? Desktop::textColour() : Metal::textColour());
                SymbolGlyphs::drawText (g, text, bounds.withTrimmedLeft (ui (desktop ? 27 : 32)).withTrimmedRight (ui (6)),
                                        juce::Justification::centredLeft, font);
            }
            return bounds;
        }
        if (Liquid::enabled())
        {
            Liquid::drawBar (g, bounds, false, module);
            if (title.isNotEmpty())
            {
                const auto text = y2k::tr (title);
                g.setColour (Liquid::textColour());
                SymbolGlyphs::drawText (g, text, bounds.withTrimmedLeft (ui (28)).withTrimmedRight (ui (6)),
                                        juce::Justification::centredLeft,
                                        captionFont (text, fontHeight));
            }
            return bounds;
        }

        if (instanceStyle().currentSkin == SkinId::chrome)
        {
            // 千禧金属：4-Stop 铬质折痕标题栏（38% 锐利折痕 + 1px 镜面顶光 + 1px 铣削底边）
            const float y0 = (float) bounds.getY();
            const float y1 = (float) bounds.getBottom();
            juce::ColourGradient grad (sel.interpolatedWith (juce::Colours::white, 0.36f), 0.0f, y0,
                                       sel.interpolatedWith (juce::Colours::white, 0.08f), 0.0f, y1, false);
            grad.addColour (0.38, sel.interpolatedWith (juce::Colours::white, 0.16f));
            grad.addColour (0.42, sel.interpolatedWith (juce::Colours::black, 0.10f));
            g.setGradientFill (grad);
            g.fillRect (bounds);
            g.setColour (sel.interpolatedWith (juce::Colours::white, 0.72f));
            g.fillRect (bounds.getX(), bounds.getY(), bounds.getWidth(), 1);
            g.setColour (sel.darker (0.55f));
            g.fillRect (bounds.getX(), bounds.getBottom() - 1, bounds.getWidth(), 1);
        }
        else if (instanceStyle().currentSkin == SkinId::modern || instanceStyle().currentSkin == SkinId::greenScreen
                 || instanceStyle().currentSkin == SkinId::fluent)
        {
            // 现代简约 / 绿幕（悬停显示）：干净纯色 + 底部 1px 微分割线
            g.setColour (sel);
            g.fillRect (bounds);
            g.setColour (sel.darker (0.22f));
            g.fillRect (bounds.getX(), bounds.getBottom() - 1, bounds.getWidth(), 1);
        }
        else if (instanceStyle().currentSkin == SkinId::glass)
        {
            // 玻璃：强调色上亮下实 + 顶部 40% 凸面玻璃穹顶反光 + 1px 冰光顶沿 + 底微折光
            const float y0 = (float) bounds.getY();
            const float y1 = (float) bounds.getBottom();
            juce::ColourGradient grad (sel.interpolatedWith (juce::Colours::white, 0.34f), 0.0f, y0,
                                       sel.darker (0.06f), 0.0f, y1, false);
            grad.addColour (0.52, sel);
            g.setGradientFill (grad);
            g.fillRect (bounds);
            const auto dome = bounds.withHeight (juce::jmax (2, bounds.getHeight() * 2 / 5)).toFloat();
            juce::ColourGradient dg (juce::Colours::white.withAlpha (0.24f), 0.0f, dome.getY(),
                                     juce::Colours::white.withAlpha (0.04f), 0.0f, dome.getBottom(), false);
            g.setGradientFill (dg);
            g.fillRect (dome);
            g.setColour (juce::Colours::white.withAlpha (0.68f));
            g.fillRect (bounds.getX(), bounds.getY(), bounds.getWidth(), 1);
            g.setColour (juce::Colours::white.withAlpha (0.20f));
            g.fillRect (bounds.getX(), bounds.getBottom() - 1, bounds.getWidth(), 1);
        }
        else if (instanceStyle().currentSkin == SkinId::neon)
        {
            // 霓虹：灯箱抬头 —— 颜色完全来自调色工作室的 Accent（sel）与 Accent2（accent2）
            //   · 旧实现上沿压到 55% 明度、上下再各压一条近白灯芯 → "中间发黑、两边发亮"；
            //     暗部无论往纯黑混还是 HSV 压明度，本质都是往黑里映射，整体发脏。
            //   · 现在底色不做任何压暗：上沿 = Accent 轻提亮，中段 = Accent 本色，
            //     下沿 = Accent → Accent2 的 OKLab 混色（感知均匀、不经过灰），
            //     最暗处就是用户选的颜色本身。
            //   · 灯芯同样取自两色：上沿 Accent 灯芯，下沿 Accent2 混色灯芯 + 同色 bloom，
            //     配合 titleBarDividerColour 的同色亮缝，光顺着缝隙漏进内容区。
            const float y0 = (float) bounds.getY();
            const float y1 = (float) bounds.getBottom();
            const auto white  = juce::Colours::white;
            const auto upper  = sel;
            const auto lower  = neonTitleLowerColour();

            juce::ColourGradient grad (upper.interpolatedWith (white, 0.12f), 0.0f, y0,
                                       lower, 0.0f, y1, false);
            grad.addColour (0.40, upper);
            g.setGradientFill (grad);
            g.fillRect (bounds);

            // 顶部灯管：1px 灯芯 + 1px 同色光晕
            g.setColour (upper.interpolatedWith (white, 0.55f).withAlpha (0.80f));
            g.fillRect (bounds.getX(), bounds.getY(), bounds.getWidth(), 1);
            g.setColour (upper.interpolatedWith (white, 0.30f).withAlpha (0.30f));
            g.fillRect (bounds.getX(), bounds.getY() + 1, bounds.getWidth(), 1);

            // 底部灯管：2px 同色 bloom + 2px 灯芯
            g.setColour (lower.interpolatedWith (white, 0.25f).withAlpha (0.35f));
            g.fillRect (bounds.getX(), bounds.getBottom() - 4, bounds.getWidth(), 2);
            g.setColour (neonTitleBottomCore());
            g.fillRect (bounds.getX(), bounds.getBottom() - 2, bounds.getWidth(), 2);
        }
        else if (instanceStyle().currentSkin == SkinId::crt)
        {
            // CRT：磷光色实底 + 克制扫描线 + 1px 顶部磷光亮沿
            g.setColour (sel);
            g.fillRect (bounds);
            crtScanlines (g, bounds, 0.11f);
            g.setColour (sel.interpolatedWith (juce::Colours::white, 0.30f));
            g.fillRect (bounds.getX(), bounds.getY(), bounds.getWidth(), 1);
            g.setColour (sel.darker (0.5f));
            g.fillRect (bounds.getX(), bounds.getBottom() - 1, bounds.getWidth(), 1);
        }
        else
        {
            g.setColour(sel);
            g.fillRect(bounds);

            // 顶部 1px 高光 + 底部 1px 暗线 —— 旧版本这里写死了 0xffff9dbf / pink700，
            //   在非粉色主题（Starlight 蓝、Tangerine 橙、Aqua 蓝、Matcha 绿、CyberLilac 紫）
            //   下就会出现"一道粉色横线"的 bug。改为基于当前主题的 `sel` 色做亮/暗推演，
            //   保证任何主题下顶/底线都与标题栏底色同色系。
            g.setColour(sel.brighter(0.35f));
            g.fillRect(bounds.getX(), bounds.getY(), bounds.getWidth(), 1);
            g.setColour(sel.darker(0.45f));
            g.fillRect(bounds.getX(), bounds.getBottom() - 1, bounds.getWidth(), 1);
        }

        const auto& th = getCurrentTheme();

        // 标题投影由 SkinTokens::useTextShadow 统一控制
        const bool flatTitle = ! getSkinTokens().useTextShadow;
        const juce::Colour titleShadow = flatTitle
                                           ? juce::Colours::transparentBlack
                                           : sel.darker(0.50f).withAlpha(0.55f);

        // 左侧主题文本图标
        auto iconRect = juce::Rectangle<int>(bounds.getX() + 5,
                                             bounds.getY() + (bounds.getHeight() - 14) / 2,
                                             16, 14);
        if (module != nullptr && instanceStyle().currentSkin == SkinId::pixelClassic && followsThemeIcon())
            Desktop::drawModuleMark (g, iconRect.withSizeKeepingCentre (16, 16), *module);
        else
            drawTitleIconText(g, iconRect, juce::String::fromUTF8(th.titleIconText), selInk, sel.darker(0.50f), fontHeight + 0.6f);

        // 标题文字（跟随主题 selInk）—— 静态文本位图缓存（v2.9.6 性能：
        //   组件每帧全量重绘时标题不再逐帧塑形/逐 glyph 上传，单次 quad 绘制）
        auto textRect = bounds.reduced(6, 0);
        textRect.removeFromLeft(19); // 给左侧图标留空间
        if (captionRight >= 0)
            textRect.setRight (juce::jmin (captionRight, textRect.getRight()));
        if (textRect.getWidth() < ui (9))
            return bounds;

        juce::Graphics::ScopedSaveState titleClip (g);
        g.reduceClipRegion (textRect);

        const auto titleImg = cachedStaticText (
            g, title, fontHeight, juce::Font::bold, selInk, titleShadow);

        // 垂直定位沿用 layoutStaticText 的口径：对齐"位图内的文字排版框"
        //   （boxTop/boxHeight），而不是整张位图 —— 位图底部多留了 1px 空白，
        //   直接居中整张图会让标题永远高 1px（旧版是给 CJK 单独 +1 补偿）。
        //   字形本身的光学居中由 SymbolGlyphs::drawText 里的 FontOptics 负责。
        if (titleImg.isValid())
        {
            const float imgY = (float) textRect.getY()
                             + ((float) textRect.getHeight() - titleImg.boxHeight) * 0.5f
                             - titleImg.boxTop;
            if (captionRight >= 0 && titleImg.textWidth > (float) textRect.getWidth())
            {
                // Fit short labels and use an ellipsis instead of painting through the controls.
                const auto shown = y2k::tr (title);
                g.setColour (selInk);
                g.setFont (getFont (fontHeight, juce::Font::bold));
                g.drawFittedText (shown, textRect, juce::Justification::centredLeft, 1, 0.82f);
            }
            else
                titleImg.drawAt (g, (float) textRect.getX() - titleImg.originX, imgY);
        }
        else
        {
            // 兜底（缓存失败）：保持旧绘制路径，同样按光学居中修正
            const auto shownTitle = y2k::tr (title);
            const auto titleFont  = getFont (fontHeight, juce::Font::bold);
            const int  nudge      = (int) std::lround (opticalNudge (titleFont));
            g.setFont(titleFont);
            if (! titleShadow.isTransparent())
            {
                g.setColour(titleShadow);
                g.drawText(shownTitle, textRect.translated(1, 1 + nudge), juce::Justification::centredLeft, false);
            }
            g.setColour(selInk);
            g.drawText(shownTitle, textRect.translated(0, nudge), juce::Justification::centredLeft, false);
        }

        return bounds;
    }

    juce::Colour titleBarDividerColour() noexcept
    {
        if (Millennium::enabled()) return Millennium::edgeInk (face);
        if (Paper::enabled()) return Paper::ruleColour();
        if (Liquid::enabled()) return face.interpolatedWith (content, .6f);
        // 霓虹：用灯管亮色代替深色硬线 —— 深色线会把标题栏底部的辉光切断，
        //   整条抬头立刻"发闷"；换成亮芯后光会顺着缝隙漏进内容区。
        if (instanceStyle().currentSkin == SkinId::neon)
            return neonTitleBottomCore();

        return dark;
    }

    juce::Rectangle<int> computeTitleBarCloseButtonBounds (juce::Rectangle<int> titleBarRect,
                                                           int baseSizePx,
                                                           int rightMarginPx) noexcept
    {
        if (titleBarRect.isEmpty())
            return {};
        const int desired = ui (baseSizePx);
        const int maxFit  = juce::jmax (10, titleBarRect.getHeight() - 2);
        const int s       = juce::jmax (10, juce::jmin (desired, maxFit));
        const int margin  = ui (rightMarginPx);
        const int y       = titleBarRect.getY() + (titleBarRect.getHeight() - s) / 2;
        return { titleBarRect.getRight() - margin - s, y, s, s };
    }

    void drawTitleBarIconButton (juce::Graphics& g,
                                 juce::Rectangle<int> bounds,
                                 const juce::String& glyph,
                                 bool hovered,
                                 bool pressed,
                                 bool activeLatched,
                                 float fontHeight,
                                 int pixelSkinDx,
                                 int pixelSkinDy)
    {
        if (bounds.isEmpty())
            return;

        const auto frameStyle = getSkinTokens().frameStyle;
        const bool useCraft   = (Millennium::enabled() || frameStyle == FrameStyle::machinedChrome
                                 || frameStyle == FrameStyle::frostedGlass
                                 || frameStyle == FrameStyle::neonTube
                                 || frameStyle == FrameStyle::crtPhosphor);

        juce::Colour fill = btnFace;
        if (useCraft)
        {
            const bool active = pressed || activeLatched;
            if (Millennium::enabled())
            {
                const auto id = getCurrentSkin();
                const bool stop = glyph == "x" && (id == SkinId::redline || id == SkinId::airPop);
                const bool darkKey = id == SkinId::miniDV || id == SkinId::redline;
                fill = active || stop ? sel : darkKey ? face.interpolatedWith (juce::Colours::black, .69f) : btnFace;
            }
            else if (frameStyle == FrameStyle::machinedChrome)
                fill = active ? pink100 : btnFace;
            else if (frameStyle == FrameStyle::crtPhosphor)
                fill = active ? sel : btnFace;
            else if (frameStyle == FrameStyle::neonTube)
            {
                if (active)
                    fill = sel;
                else
                    fill = (face.getPerceivedBrightness() < 0.45f)
                               ? face.interpolatedWith (juce::Colours::black, 0.26f)
                               : btnFace;
            }
            else // frostedGlass
            {
                fill = active ? sel : btnFace;
            }

            const auto st = pressed       ? ControlState::pressed
                          : activeLatched ? ControlState::active
                          : hovered       ? ControlState::hover
                                          : ControlState::normal;
            Craft::drawControlChrome (g, bounds, fill, st);
        }
        else
        {
            if (pressed || activeLatched)
            {
                fill = activeLatched ? pink300 : pink100;
                drawPressed (g, bounds, fill);
            }
            else
            {
                fill = hovered ? pink200 : btnFace;
                drawRaised (g, bounds, fill);
            }
        }

        auto textRc = bounds;
        if (pressed || activeLatched)
            textRc.translate (1, 1);

        const juce::Colour glyphInk = readableInkOn (fill);
        if (Millennium::enabled() && (glyph == "x" || glyph == "_" || glyph == "*" || glyph == "-" || glyph == "="))
        {
            using Icon = Millennium::Glyph;
            const auto icon = glyph == "x" ? Icon::close : glyph == "_" ? Icon::minimise
                            : glyph == "*" ? Icon::pin : glyph == "=" ? Icon::dock : Icon::undock;
            const int side = juce::jmax (5, juce::jmin (textRc.getWidth(), textRc.getHeight()) - ui (6));
            const auto spot = Craft::readableAccentOn (accent2, fill, 4.f);
            return Millennium::drawGlyph (g, textRc.withSizeKeepingCentre (side,side), icon, glyphInk, spot);
        }
        SymbolGlyphs::drawIconGlyph (g, glyph, textRc, fontHeight, glyphInk, pixelSkinDx, pixelSkinDy);
    }

    void drawTitleBarCloseButton (juce::Graphics& g,
                                  juce::Rectangle<int> bounds,
                                  bool hovered,
                                  bool pressed,
                                  float fontHeight)
    {
        if (bounds.isEmpty())
            return;

        if (SignalChrome::enabled())
        {
            SignalChrome::drawAction (g, { bounds, Liquid::Glyph::close, hovered, pressed });
            return;
        }
        if (Paper::enabled())
        {
            Paper::drawAction (g, { bounds, Liquid::Glyph::close, hovered, pressed });
            return;
        }
        if (Liquid::enabled() || Desktop::enabled() || Metal::enabled())
        {
            const auto draw = Desktop::enabled() ? Desktop::drawAction : Metal::enabled() ? Metal::drawAction : Liquid::drawAction;
            draw (g, { bounds, Liquid::Glyph::close, hovered, pressed });
            return;
        }

        const float scale    = juce::jmax (0.5f, uiScale());
        const float logicalH = (float) bounds.getHeight() / scale;
        const float resolvedFontH = (fontHeight > 0.0f)
                                        ? fontHeight
                                        : (logicalH >= 17.5f
                                               ? 12.0f
                                               : (logicalH >= 15.0f
                                                      ? 11.0f
                                                      : juce::jlimit (8.5f, 11.0f, logicalH * 0.72f)));

        const int pixelDx = (logicalH >= 17.5f) ? -1 : 0;
        const int pixelDy = -1;
        drawTitleBarIconButton (g, bounds, "x", hovered, pressed, false, resolvedFontH, pixelDx, pixelDy);
    }

    TitleBarCloseButton::TitleBarCloseButton (const juce::String& name)
        : juce::Button (name)
    {
        setWantsKeyboardFocus (false);
        setMouseClickGrabsKeyboardFocus (false);
    }

    void TitleBarCloseButton::paintButton (juce::Graphics& g,
                                           bool shouldDrawButtonAsHighlighted,
                                           bool shouldDrawButtonAsDown)
    {
        drawTitleBarCloseButton (g, getLocalBounds(), shouldDrawButtonAsHighlighted, shouldDrawButtonAsDown);
    }

    // ======================================================
    // Y2K / 像素装饰工具
    // ======================================================
    void drawScanlines(juce::Graphics& g, juce::Rectangle<int> area,
                       juce::Colour colour, float alpha)
    {
        if (area.isEmpty() || alpha <= 0.0f) return;
        g.setColour(colour.withAlpha(alpha));
        for (int y = area.getY(); y < area.getBottom(); y += 2)
            g.fillRect(area.getX(), y, area.getWidth(), 1);
    }

    void drawPixelCorners(juce::Graphics& g, juce::Rectangle<int> area,
                          juce::Colour colour, int armLen, int thickness)
    {
        if (area.getWidth() < armLen * 2 || area.getHeight() < armLen * 2) return;
        g.setColour(colour);
        const int L = armLen, T = thickness;

        // 左上 L
        g.fillRect(area.getX(), area.getY(), L, T);
        g.fillRect(area.getX(), area.getY(), T, L);
        // 右上 L
        g.fillRect(area.getRight() - L, area.getY(), L, T);
        g.fillRect(area.getRight() - T, area.getY(), T, L);
        // 左下 L
        g.fillRect(area.getX(), area.getBottom() - T, L, T);
        g.fillRect(area.getX(), area.getBottom() - L, T, L);
        // 右下 L
        g.fillRect(area.getRight() - L, area.getBottom() - T, L, T);
        g.fillRect(area.getRight() - T, area.getBottom() - L, T, L);
    }

    void drawCheckerBorder(juce::Graphics& g, juce::Rectangle<int> area,
                           juce::Colour a, juce::Colour b, int cellSize)
    {
        if (area.isEmpty() || cellSize <= 0) return;

        const int x0 = area.getX(), x1 = area.getRight();
        const int y0 = area.getY(), y1 = area.getBottom();

        auto drawRow = [&](int y, bool flip)
        {
            int i = 0;
            for (int x = x0; x < x1; x += cellSize, ++i)
            {
                const bool useA = ((i % 2) == 0) ^ flip;
                g.setColour(useA ? a : b);
                g.fillRect(x, y,
                           juce::jmin(cellSize, x1 - x),
                           juce::jmin(cellSize, y1 - y));
            }
        };
        auto drawCol = [&](int x, bool flip)
        {
            int i = 0;
            for (int y = y0; y < y1; y += cellSize, ++i)
            {
                const bool useA = ((i % 2) == 0) ^ flip;
                g.setColour(useA ? a : b);
                g.fillRect(x, y,
                           juce::jmin(cellSize, x1 - x),
                           juce::jmin(cellSize, y1 - y));
            }
        };

        drawRow(y0,             false);
        drawRow(y1 - cellSize,  true);
        drawCol(x0,             false);
        drawCol(x1 - cellSize,  true);
    }

    void drawPixelStars(juce::Graphics& g, juce::Rectangle<int> area,
                        int phase, int count, juce::Colour colour)
    {
        if (area.getWidth() < 8 || area.getHeight() < 8) return;
        // 简单 LCG 伪随机（不依赖 <random>，保证每帧可复现）
        unsigned int seed = (unsigned int)(phase * 2654435761u);
        auto nextU = [&seed]() -> unsigned int
        {
            seed = seed * 1664525u + 1013904223u;
            return seed;
        };
        for (int i = 0; i < count; ++i)
        {
            const int x = area.getX() + (int)(nextU() % (unsigned int) area.getWidth());
            const int y = area.getY() + (int)(nextU() % (unsigned int) area.getHeight());
            const int brightness = (int)(nextU() % 3u); // 0/1/2 三档亮度
            const float alpha = 0.35f + 0.25f * (float) brightness;

            g.setColour(colour.withAlpha(alpha));
            // Y2K 典型 "+" 字像素星
            g.fillRect(x,     y - 1, 1, 3);
            g.fillRect(x - 1, y,     3, 1);
        }
    }

    void drawDashedBorder(juce::Graphics& g, juce::Rectangle<int> area,
                          juce::Colour colour, int dash)
    {
        if (area.isEmpty() || dash <= 0) return;
        g.setColour(colour);
        const int x0 = area.getX(), x1 = area.getRight() - 1;
        const int y0 = area.getY(), y1 = area.getBottom() - 1;

        // 顶/底
        for (int x = x0; x < x1; x += dash * 2)
            g.fillRect(x, y0, juce::jmin(dash, x1 - x), 1);
        for (int x = x0 + dash; x < x1; x += dash * 2)
            g.fillRect(x, y1, juce::jmin(dash, x1 - x), 1);
        // 左/右
        for (int y = y0; y < y1; y += dash * 2)
            g.fillRect(x0, y, 1, juce::jmin(dash, y1 - y));
        for (int y = y0 + dash; y < y1; y += dash * 2)
            g.fillRect(x1, y, 1, juce::jmin(dash, y1 - y));
    }

    void drawY2KGradient(juce::Graphics& g, juce::Rectangle<int> area,
                         juce::Colour top, juce::Colour bottom, int bands)
    {
        if (area.isEmpty() || bands <= 0) return;
        const int h = area.getHeight();
        for (int i = 0; i < bands; ++i)
        {
            const float t = (float) i / (float) juce::jmax(1, bands - 1);
            const int y1 = area.getY() + (i * h) / bands;
            const int y2 = area.getY() + ((i + 1) * h) / bands;
            g.setColour(top.interpolatedWith(bottom, t));
            g.fillRect(area.getX(), y1, area.getWidth(), juce::jmax(1, y2 - y1));
        }
    }

    // ======================================================
    // 主题系统实现（Single Source of Truth：全部由 y2kpal::ThemeSpec → generate() 构建）
    // ======================================================
    DesktopPattern patternFromSpec(y2kpal::Pattern p);

    // 标题图标候选（12 个；0..7 顺序冻结兼容旧存档，8..11 补全全部官方预设图标；UTF-8 转义字节）
    static const char* const kTitleIconCandidates[y2kpal::kTitleIconCount] = {
        "\xe2\x99\xa1",   // 0: ♡
        "\xe2\x98\x85",   // 1: ★
        "\xe2\x97\x86",   // 2: ◆
        "\xe2\x97\x8f",   // 3: ●
        "\xe2\x9c\xa6",   // 4: ✦
        "\xe2\x8c\x81",   // 5: ⌁
        "\xe2\x99\xa5",   // 6: ♥
        "\xe2\x96\xb2",   // 7: ▲
        "\xe2\x97\x8e",   // 8: ◎
        "\xe2\x96\xa0",   // 9: ■
        "\xe2\x97\x8b",   // 10: ○
        "\xe2\x9c\xbf"    // 11: ✿
    };

    static Theme buildThemeFromGenerated(const y2kpal::ThemeSpec& spec,
                                         const y2kpal::GeneratedTheme& gen,
                                         ThemeId id,
                                         const juce::String& displayName,
                                         const juce::String& keywordHint)
    {
        const auto toColour = [](y2kpal::Rgb8 c) { return juce::Colour(c.r, c.g, c.b); };

        const int iconIdx = (spec.titleIcon < (uint8_t) y2kpal::kTitleIconCount)
                              ? (int) spec.titleIcon : 0;

        Theme t;
        t.id             = id;
        t.displayName    = displayName;
        t.keywordHint    = keywordHint;
        t.pink50         = toColour(gen.pink[0]);
        t.pink100        = toColour(gen.pink[1]);
        t.pink200        = toColour(gen.pink[2]);
        t.pink300        = toColour(gen.pink[3]);
        t.pink400        = toColour(gen.pink[4]);
        t.pink500        = toColour(gen.pink[5]);
        t.pink600        = toColour(gen.pink[6]);
        t.pink700        = toColour(gen.pink[7]);
        t.hl             = toColour(gen.hl);
        t.face           = toColour(gen.face);
        t.shdw           = toColour(gen.shdw);
        t.dark           = toColour(gen.dark);
        t.ink            = toColour(gen.ink);
        t.sel            = toColour(gen.sel);
        t.selInk         = toColour(gen.selInk);
        t.desktop        = toColour(gen.desktop);
        t.desktop2       = toColour(gen.desktop2);
        t.content        = toColour(gen.content);
        t.btnFace        = toColour(gen.btnFace);
        t.swatch         = toColour(gen.chartAnchor);
        t.desktopPattern = patternFromSpec(spec.pattern);
        t.titleIconText  = kTitleIconCandidates[iconIdx];
        t.accent2        = toColour(gen.accent2);
        t.danger         = toColour(gen.danger);
        t.warn           = toColour(gen.warn);
        t.ok             = toColour(gen.ok);
        for (int i = 0; i < 8; ++i)
            t.chartRamp[(size_t) i] = toColour(gen.chartRamp[(size_t) i]);
        return t;
    }

    static Theme buildThemeFromSpec(const y2kpal::ThemeSpec& spec,
                                    ThemeId id,
                                    const juce::String& displayName,
                                    const juce::String& keywordHint)
    {
        return buildThemeFromGenerated(spec, y2kpal::generate(spec), id, displayName, keywordHint);
    }

    static const std::vector<Theme>& buildThemes()
    {
        static const std::vector<Theme> themes = []()
        {
            const auto& specs = y2kpal::getBuiltinPresetSpecs();
            std::vector<Theme> list;
            list.reserve(specs.size());
            for (const auto& def : specs)
            {
                list.push_back(buildThemeFromSpec(
                    def.spec,
                    static_cast<ThemeId>(def.themeId),
                    juce::String::fromUTF8(def.displayName),
                    juce::String::fromUTF8(def.keywordHint)));
            }
            return list;
        }();
        return themes;
    }

    const std::vector<Theme>& getAllThemes()
    {
        return buildThemes();
    }

    // 主题变更回调表
    struct ThemeSub { int token; ThemeChangedCallback cb; InstanceStyle* owner = &instanceStyle(); };
    static std::vector<ThemeSub> gThemeSubs;
    static int gNextThemeSubToken = 1;

    // 官方预设的装饰覆盖（兼容旧存档 ui.presetPattern/Icon）+ 叠加覆盖后的预设副本

    static const Theme& findPresetTheme(ThemeId id)
    {
        const auto& all = getAllThemes();
        for (const auto& t : all)
            if (t.id == id)
                return t;
        return all.front();
    }

    static void rebuildDecoratedPreset()
    {
        if (! instanceStyle().presetDecor.active || instanceStyle().presetDecor.id == ThemeId::custom)
        {
            instanceStyle().presetDecor.active = false;
            return;
        }
        instanceStyle().decoratedPreset = findPresetTheme(instanceStyle().presetDecor.id);
        instanceStyle().decoratedPreset.desktopPattern = patternFromSpec(instanceStyle().presetDecor.pattern);
        if (instanceStyle().presetDecor.titleIconIndex >= 0 && instanceStyle().presetDecor.titleIconIndex < y2kpal::kTitleIconCount)
            instanceStyle().decoratedPreset.titleIconText = kTitleIconCandidates[instanceStyle().presetDecor.titleIconIndex];
    }

    juce::Colour getCustomPrimary()  { return instanceStyle().customPrimary; }
    juce::Colour getCustomSecondary() { return instanceStyle().customSecondary; }
    bool isCustomThemeActive() { return instanceStyle().currentThemeId == ThemeId::custom; }

    ThemeId getCurrentThemeId() { return instanceStyle().currentThemeId; }

    const Theme& getCurrentTheme()
    {
        if (instanceStyle().currentThemeId == ThemeId::custom)
            return instanceStyle().customTheme;
        if (instanceStyle().presetDecor.active && instanceStyle().presetDecor.id == instanceStyle().currentThemeId)
            return instanceStyle().decoratedPreset;
        return findPresetTheme(instanceStyle().currentThemeId);
    }

    // 把 Theme 的全部槽位写入全局调色板并通知订阅者
    //   （applyTheme / applyThemeFromSpec 共用，保证写入 + 通知流程一致）
    void commitTheme(const Theme& t)
    {
        ++instanceStyle().styleEditGeneration;
        pink50 = t.pink50;   pink100 = t.pink100; pink200 = t.pink200; pink300 = t.pink300;
        pink400 = t.pink400; pink500 = t.pink500; pink600 = t.pink600; pink700 = t.pink700;

        hl  = t.hl;   face = t.face; shdw = t.shdw; dark = t.dark;
        ink = t.ink;  sel  = t.sel;  selInk = t.selInk;
        desktop  = t.desktop;
        desktop2 = t.desktop2;
        content  = t.content;
        btnFace  = t.btnFace;

        // 调色板重构扩展槽位（S3）：预设主题未填时回退到 pink 阶梯/占位色
        accent2     = t.accent2.isTransparent() ? t.swatch : t.accent2;
        chartAnchor = t.swatch.isTransparent()  ? t.sel    : t.swatch;
        danger      = t.danger.isTransparent()  ? sel      : t.danger;
        warn        = t.warn.isTransparent()    ? pink500  : t.warn;
        ok          = t.ok.isTransparent()      ? pink200  : t.ok;

        syncChartRamp (t);

        // 刷新 LookAndFeel 内部 ColourScheme 缓存 —— 让 ComboBox 的
        //   arrowColourId/textColourId 等通过 findColour() 读取的控件颜色
        //   立刻跟随新主题（否则会保留构造时的旧配色）。
        //   注：ComboBox 内嵌 Label 的显式颜色残留由 PalettePanel 在
        //   应用主题后单独刷新（全局 sendLookAndFeelChange 会递归整棵
        //   组件树，拖动滑条高频触发时是明显的卡顿源，不能放在这里）。
        syncPinkXPColours (getPinkXPLookAndFeel());

        // P6: 主题切换时让"跨实例共享桌面纹理"全部失效，下一帧各 Editor
        //     paint 会拿到 key=(newThemeId,size) 的全新共享 Image。
        //     实时拖动预览期跳过反复清空，松手退出预览时统一失效重烘焙。
        if (! isThemeLivePreviewActive())
            invalidateDesktopTextureCache();

        notifyThemeSubscribers();
    }

    void notifyThemeSubscribers()
    {
        instanceStyle().publish();
        ++gAppearanceGeneration;

        // 通知所有订阅者。每个回调单独 try/catch 隔离：任一订阅者抛异常
        //   都不能中断后续订阅者（Editor 的桌面缓存失效回调排在队列末尾，
        //   若被前面模块的异常截断，桌面纹理就会永远画旧缓存图）。
        //   按 token 逐个回查再调用：回调里若有订阅者被退订（模块析构），
        //   不会再调到已销毁对象的回调。
        std::vector<int> tokens;
        tokens.reserve (gThemeSubs.size());
        for (auto& s : gThemeSubs)
            if (s.owner == &instanceStyle())
                tokens.push_back (s.token);

        for (const int token : tokens)
        {
            ThemeChangedCallback cb;
            for (auto& live : gThemeSubs)
                if (live.token == token) { cb = live.cb; break; }

            ThemeSub s { token, std::move (cb) };
            if (!s.cb)
                continue;
            try
            {
                s.cb();
            }
            catch (const std::exception& e)
            {
                Y2K_LOG ("[palette] theme sub callback #" + juce::String (s.token)
                         + " threw: " + e.what());
            }
            catch (...)
            {
                Y2K_LOG ("[palette] theme sub callback #" + juce::String (s.token)
                         + " threw (unknown)");
            }
        }
    }

    void applyTheme(ThemeId id)
    {
        // 装饰覆盖只属于它登记的那个预设：切到别的主题即失效
        if (instanceStyle().presetDecor.active && instanceStyle().presetDecor.id != id)
            instanceStyle().presetDecor.active = false;
        instanceStyle().currentThemeId = id;
        rebuildDecoratedPreset();
        commitTheme(getCurrentTheme());
    }

    int subscribeThemeChanged(ThemeChangedCallback cb)
    {
        const int token = gNextThemeSubToken++;
        gThemeSubs.push_back({ token, std::move(cb) });
        return token;
    }

    void unsubscribeThemeChanged(int token)
    {
        for (auto it = gThemeSubs.begin(); it != gThemeSubs.end(); ++it)
        {
            if (it->token == token) { gThemeSubs.erase(it); return; }
        }
    }

    // DesktopPattern ↔ y2kpal::Pattern（ThemeSpec 存储的是生成器枚举）
    DesktopPattern patternFromSpec(y2kpal::Pattern p)
    {
        switch (p)
        {
            case y2kpal::Pattern::PixelStars:  return DesktopPattern::pixelStars;
            case y2kpal::Pattern::ScanGrid:    return DesktopPattern::scanGrid;
            case y2kpal::Pattern::BigDots:     return DesktopPattern::bigDots;
            case y2kpal::Pattern::Bubbles:     return DesktopPattern::bubbles;
            case y2kpal::Pattern::DiagStripes: return DesktopPattern::diagStripes;
            case y2kpal::Pattern::Hearts:      return DesktopPattern::hearts;
            case y2kpal::Pattern::Zigzag:      return DesktopPattern::zigzag;
            case y2kpal::Pattern::CrossHatch:  return DesktopPattern::crossHatch;
            case y2kpal::Pattern::PixelFlower: return DesktopPattern::pixelFlower;
            case y2kpal::Pattern::Checker:
            default:                           return DesktopPattern::checker;
        }
    }

    y2kpal::Pattern patternFromSpecInv(DesktopPattern p)
    {
        switch (p)
        {
            case DesktopPattern::pixelStars:  return y2kpal::Pattern::PixelStars;
            case DesktopPattern::scanGrid:    return y2kpal::Pattern::ScanGrid;
            case DesktopPattern::bigDots:     return y2kpal::Pattern::BigDots;
            case DesktopPattern::bubbles:     return y2kpal::Pattern::Bubbles;
            case DesktopPattern::diagStripes: return y2kpal::Pattern::DiagStripes;
            case DesktopPattern::hearts:      return y2kpal::Pattern::Hearts;
            case DesktopPattern::zigzag:      return y2kpal::Pattern::Zigzag;
            case DesktopPattern::crossHatch:  return y2kpal::Pattern::CrossHatch;
            case DesktopPattern::pixelFlower: return y2kpal::Pattern::PixelFlower;
            case DesktopPattern::checker:
            default:                          return y2kpal::Pattern::Checker;
        }
    }

    void applyCustomTheme(juce::Colour primary, juce::Colour secondary)
    {
        instanceStyle().customPrimary   = primary;
        instanceStyle().customSecondary = secondary;

        // v2.10 调色板重构（R20 迁移）：双色 fit 成 ThemeSpec → OKLCH 生成器。
        //   accent/background 锁定为旧双色（视觉接近旧外观），其余角色由
        //   配方生成并受护栏保护（允许因质量提升略有差异）。
        y2kpal::ThemeSpec spec;
        y2kpal::fitSpecFromThemeColors(
            { primary.getRed(),   primary.getGreen(),   primary.getBlue()   },
            { secondary.getRed(), secondary.getGreen(), secondary.getBlue() },
            spec);
        applyThemeFromSpec(spec, "Custom (migrated)");
    }

    void setThemeLivePreviewActive (bool active) noexcept
    {
        const bool prev = instanceStyle().themeLivePreviewActive.exchange (active, std::memory_order_acq_rel);
        if (prev && ! active)
            invalidateDesktopTextureCache();
    }

    bool isThemeLivePreviewActive() noexcept
    {
        return instanceStyle().themeLivePreviewActive.load (std::memory_order_acquire);
    }

    void beginInteractiveWindowResize() noexcept
    {
        instanceStyle().interactiveWindowResizeDepth.fetch_add (1, std::memory_order_acq_rel);
    }

    void endInteractiveWindowResize() noexcept
    {
        int cur = instanceStyle().interactiveWindowResizeDepth.load (std::memory_order_acquire);
        while (cur > 0)
        {
            if (instanceStyle().interactiveWindowResizeDepth.compare_exchange_weak (cur, cur - 1, std::memory_order_acq_rel))
                return;
        }
    }

    bool isInteractiveWindowResizeActive() noexcept
    {
        return instanceStyle().interactiveWindowResizeDepth.load (std::memory_order_acquire) > 0;
    }

    // ==================================================
    // Single Source of Truth：ThemeSpec → PaletteGenerator → Theme
    // ==================================================
    void applyThemeFromSpec(const y2kpal::ThemeSpec& spec, const juce::String& displayName,
                            y2kpal::GeneratedTheme* outGen)
    {
        instanceStyle().customSpec = spec.quantized();
        instanceStyle().customThemeName = displayName.isNotEmpty() ? displayName : juce::String("Custom");
        instanceStyle().presetDecor.active = false;   // 离开预设：预设装饰覆盖随之失效

        const y2kpal::GeneratedTheme gen = y2kpal::generate(instanceStyle().customSpec);
        if (outGen != nullptr)
            *outGen = gen;

        instanceStyle().customTheme = buildThemeFromGenerated(instanceStyle().customSpec, gen, ThemeId::custom,
                                               instanceStyle().customThemeName, "Custom palette");

        if (! isThemeLivePreviewActive())
            Y2K_LOG ("[palette] applyThemeFromSpec: bright=" + juce::String ((int) instanceStyle().customSpec.brightness)
                     + " hue=" + juce::String (instanceStyle().customSpec.hue, 1)
                     + " vibe=" + juce::String (instanceStyle().customSpec.vibe, 2)
                     + " neon=" + juce::String (instanceStyle().customSpec.neon, 2)
                     + " desktop=" + instanceStyle().customTheme.desktop.toDisplayString (false));

        // 预览方块/色票条使用的双色快照
        instanceStyle().customPrimary   = instanceStyle().customTheme.sel;
        instanceStyle().customSecondary = instanceStyle().customTheme.desktop;

        instanceStyle().currentThemeId = ThemeId::custom;
        commitTheme(instanceStyle().customTheme);
    }

    y2kpal::ThemeSpec getCurrentThemeSpec()
    {
        if (instanceStyle().currentThemeId == ThemeId::custom)
            return instanceStyle().customSpec;

        // SSOT：直接返回内置预设的真实 ThemeSpec（零反推、零截断、零漂移）
        const auto* def = y2kpal::findBuiltinPresetSpec((int) instanceStyle().currentThemeId);
        y2kpal::ThemeSpec spec = (def != nullptr) ? def->spec
                                                  : y2kpal::getBuiltinPresetSpecs().front().spec;

        if (instanceStyle().presetDecor.active && instanceStyle().presetDecor.id == instanceStyle().currentThemeId)
        {
            spec.pattern = instanceStyle().presetDecor.pattern;
            if (instanceStyle().presetDecor.titleIconIndex >= 0 && instanceStyle().presetDecor.titleIconIndex < y2kpal::kTitleIconCount)
                spec.titleIcon = (uint8_t) instanceStyle().presetDecor.titleIconIndex;
        }
        return spec;
    }

    int titleIconIndexOf(const char* iconText)
    {
        if (iconText == nullptr)
            return -1;
        for (int i = 0; i < y2kpal::kTitleIconCount; ++i)
            if (std::strcmp(iconText, kTitleIconCandidates[i]) == 0)
                return i;
        return -1;
    }

    PresetDecor getPresetDecor()
    {
        return instanceStyle().presetDecor;
    }

    void setPresetDecor(const PresetDecor& decor)
    {
        instanceStyle().presetDecor = decor;
        if (instanceStyle().presetDecor.titleIconIndex < -1 || instanceStyle().presetDecor.titleIconIndex >= y2kpal::kTitleIconCount)
            instanceStyle().presetDecor.titleIconIndex = -1;
        rebuildDecoratedPreset();
    }

    void restorePresetDecor (ThemeId id, int pattern, int icon)
    {
        const bool hasPattern = juce::isPositiveAndBelow (pattern, y2kpal::kPatternCount);
        const bool hasIcon = juce::isPositiveAndBelow (icon, y2kpal::kTitleIconCount);
        PresetDecor decor;
        if (hasPattern || hasIcon)
        {
            decor.active = true;
            decor.id = id;
            if (hasPattern)
                decor.pattern = static_cast<y2kpal::Pattern> (pattern);
            else if (const auto* preset = y2kpal::findBuiltinPresetSpec ((int) id))
                decor.pattern = preset->spec.pattern;
            decor.titleIconIndex = hasIcon ? icon : -1;
        }
        setPresetDecor (decor);
    }

    void applyPresetDecor(y2kpal::Pattern pattern, int titleIconIndex)
    {
        if (titleIconIndex < -1 || titleIconIndex >= y2kpal::kTitleIconCount)
            titleIconIndex = -1;

        if (instanceStyle().currentThemeId == ThemeId::custom)
        {
            y2kpal::ThemeSpec spec = instanceStyle().customSpec;
            spec.pattern = pattern;
            if (titleIconIndex >= 0)
                spec.titleIcon = (uint8_t) titleIconIndex;
            applyThemeFromSpec(spec, instanceStyle().customThemeName);
            return;
        }

        int icon = titleIconIndex;
        if (icon < 0 && instanceStyle().presetDecor.active && instanceStyle().presetDecor.id == instanceStyle().currentThemeId)
            icon = instanceStyle().presetDecor.titleIconIndex;

        instanceStyle().presetDecor.active         = true;
        instanceStyle().presetDecor.id             = instanceStyle().currentThemeId;
        instanceStyle().presetDecor.pattern        = pattern;
        instanceStyle().presetDecor.titleIconIndex = icon;
        rebuildDecoratedPreset();
        commitTheme(getCurrentTheme());
    }

    void applyUserTheme(const y2kpal::ThemeSpec& spec, const juce::String& name)
    {
        applyThemeFromSpec(spec, name);
    }

    juce::String getCustomThemeName()
    {
        return instanceStyle().customThemeName;
    }

    // ==================================================
    // 图表渐变采样（A3/S4）：OKLab 空间插值替代 sRGB 线性插值
    // ==================================================
    juce::Colour sampleChartRamp(float t)
    {
        t = juce::jlimit(0.0f, 1.0f, t);
        const float pos = t * 7.0f;
        const int   i = juce::jmin(6, (int) pos);
        const float u = pos - (float) i;
        return interpolateOkLab(chartRamp[i], chartRamp[i + 1], u);
    }

    namespace
    {
        // ---- interpolateOkLab 快速路径（性能）----
        //   立体声频段图 / 波形历史 / 语谱图在 onFrame 里逐顶点、逐列调用，原实现每次
        //   都要 6 次 pow + 6 次 cbrt（两端 sRGB → OKLab）+ 3 次 pow（输出编码），
        //   全部模块时约占消息线程 6%。
        //   · 两端颜色几乎总是同几组主题色：OKLab 结果放进线程本地直接映射小缓存；
        //   · 输出 linear → sRGB8：预先按原公式二分出 255 个"进位阈值"，查表二分
        //     8 次即得，与 toRgb8 (linearToRgb (x)) 逐值一致（浮点边界除外）。
        y2kpal::OkLab okLabOfCached (juce::Colour c) noexcept
        {
            struct Entry { juce::uint32 key = 0xffffffffu; y2kpal::OkLab lab; };
            thread_local Entry cache[64];

            const juce::uint32 key = ((juce::uint32) c.getRed() << 16)
                                   | ((juce::uint32) c.getGreen() << 8)
                                   |  (juce::uint32) c.getBlue();
            auto& e = cache[(key * 2654435761u) >> 26];

            if (e.key != key)
            {
                e.key = key;
                e.lab = y2kpal::linearToOkLab (y2kpal::rgbToLinear (
                            y2kpal::fromRgb8 ({ c.getRed(), c.getGreen(), c.getBlue() })));
            }

            return e.lab;
        }

        juce::uint8 encodeLinearToSrgb8 (float x) noexcept
        {
            struct Table
            {
                float thr[255];   // x >= thr[k] ⇔ 原公式结果 >= k + 1

                Table()
                {
                    auto encode = [] (float v)
                    {
                        return (int) std::lroundf (y2kpal::clamp01 (y2kpal::linearToSrgb (v)) * 255.0f);
                    };

                    for (int k = 0; k < 255; ++k)
                    {
                        float lo = 0.0f, hi = 1.0f;   // encode(lo) <= k < encode(hi)
                        for (int it = 0; it < 48; ++it)
                        {
                            const float mid = 0.5f * (lo + hi);
                            if (mid <= lo || mid >= hi)
                                break;
                            (encode (mid) > k ? hi : lo) = mid;
                        }
                        thr[k] = hi;
                    }
                }
            };

            static const Table table;

            if (! (x > 0.0f))   // 含 NaN
                return 0;

            return (juce::uint8) (std::upper_bound (std::begin (table.thr), std::end (table.thr), x)
                                  - std::begin (table.thr));
        }
    }

    void colourToOkLabCached (juce::Colour c, float& outL, float& outA, float& outB) noexcept
    {
        const auto lab = okLabOfCached (c);
        outL = lab.L;
        outA = lab.a;
        outB = lab.b;
    }

    juce::uint8 linearToSrgb8Fast (float linear) noexcept
    {
        return encodeLinearToSrgb8 (linear);
    }

    juce::Colour interpolateOkLab(juce::Colour a, juce::Colour b, float t)
    {
        if (t <= 0.0f)
            return a.withAlpha ((juce::uint8) 0xff);
        if (t >= 1.0f)
            return b.withAlpha ((juce::uint8) 0xff);

        const auto la = okLabOfCached (a);
        const auto lb = okLabOfCached (b);
        const y2kpal::OkLab m { la.L + (lb.L - la.L) * t,
                                la.a + (lb.a - la.a) * t,
                                la.b + (lb.b - la.b) * t };
        const auto lin = y2kpal::okLabToLinear (m);

        return juce::Colour (encodeLinearToSrgb8 (lin.r),
                             encodeLinearToSrgb8 (lin.g),
                             encodeLinearToSrgb8 (lin.b));
    }
}

// ==========================================================
// PinkXPLookAndFeel
// ==========================================================
namespace
{
    // 将当前 PinkXP 全局调色板（pink*/ink/btnFace/sel/selInk 等）同步写入
    // 指定 LookAndFeel 的 ColourScheme 缓存里。
    //   · 构造时调用一次：建立初始配色
    //   · applyTheme 切主题后再调一次：更新缓存，让通过 findColour() 取色的
    //     控件（ComboBox 的文字/箭头、PopupMenu、Slider textbox 等）立刻跟随
    //     新主题，无需各处重新 setColour。
    void syncPinkXPColours (juce::LookAndFeel& lf)
    {
        lf.setColour (juce::Slider::backgroundColourId,        PinkXP::btnFace);
        lf.setColour (juce::Slider::trackColourId,             PinkXP::sel);
        lf.setColour (juce::Slider::thumbColourId,             PinkXP::btnFace);
        lf.setColour (juce::Slider::textBoxTextColourId,       PinkXP::ink);
        lf.setColour (juce::Slider::textBoxBackgroundColourId, PinkXP::content);
        lf.setColour (juce::Slider::textBoxOutlineColourId,    juce::Colours::transparentBlack);

        lf.setColour (juce::ToggleButton::textColourId,        PinkXP::readableInkOn (PinkXP::face));
        lf.setColour (juce::TextEditor::backgroundColourId,    PinkXP::content);
        lf.setColour (juce::TextEditor::textColourId,          PinkXP::readableInkOn (PinkXP::content));
        lf.setColour (juce::TextEditor::highlightColourId,     PinkXP::sel);
        lf.setColour (juce::TextEditor::highlightedTextColourId, PinkXP::readableInkOn (PinkXP::sel));
        lf.setColour (juce::CaretComponent::caretColourId,    PinkXP::readableInkOn (PinkXP::content));
        lf.setColour (juce::Label::textColourId,               PinkXP::ink);
        lf.setColour (juce::Label::backgroundColourId,         juce::Colours::transparentBlack);

        lf.setColour (juce::TextButton::buttonColourId,        PinkXP::btnFace);
        lf.setColour (juce::TextButton::buttonOnColourId,      PinkXP::pink200);
        lf.setColour (juce::TextButton::textColourOffId,       PinkXP::ink);
        lf.setColour (juce::TextButton::textColourOnId,        PinkXP::ink);

        const bool desktop = PinkXP::Desktop::enabled();
        // JUCE uses this alpha to choose a transparent native peer and skip its white prefill.
        const auto menuPaper = desktop ? PinkXP::Desktop::menuPaper() : PinkXP::btnFace;
        lf.setColour (juce::PopupMenu::backgroundColourId,            PinkXP::Liquid::enabled() ? menuPaper.withAlpha (0.f) : menuPaper);
        lf.setColour (juce::PopupMenu::textColourId,                  desktop ? PinkXP::readableInkOn (PinkXP::Desktop::menuPaper()) : PinkXP::ink);
        lf.setColour (juce::PopupMenu::highlightedBackgroundColourId, desktop ? PinkXP::Desktop::menuHighlight() : PinkXP::sel);
        lf.setColour (juce::PopupMenu::highlightedTextColourId,       desktop ? PinkXP::readableInkOn (PinkXP::Desktop::menuHighlight()) : PinkXP::selInk);

        // ComboBox —— 跟随 Pink XP 主题（消除默认的 LookAndFeel_V4 浅蓝配色）
        lf.setColour (juce::ComboBox::backgroundColourId,     PinkXP::btnFace);
        lf.setColour (juce::ComboBox::textColourId,           PinkXP::ink);
        lf.setColour (juce::ComboBox::outlineColourId,        juce::Colours::transparentBlack);
        lf.setColour (juce::ComboBox::buttonColourId,         PinkXP::btnFace);
        lf.setColour (juce::ComboBox::arrowColourId,          PinkXP::ink);
        lf.setColour (juce::ComboBox::focusedOutlineColourId, juce::Colours::transparentBlack);
    }
}

PinkXPLookAndFeel::PinkXPLookAndFeel()
{
    syncPinkXPColours (*this);
}

static bool hasPrimaryButtonColours (const juce::Button& button)
{
    return ! button.getToggleState() && button.isColourSpecified (juce::TextButton::buttonColourId)
        && button.isColourSpecified (juce::TextButton::textColourOffId)
        && button.isColourSpecified (juce::TextButton::textColourOnId);
}

void PinkXPLookAndFeel::drawButtonBackground(juce::Graphics& g, juce::Button& button,
                                             const juce::Colour&, bool shouldDrawButtonAsHighlighted,
                                             bool shouldDrawButtonAsDown)
{
    auto bounds = button.getLocalBounds();
    const bool toggled = button.getToggleState();
    const bool pressed = shouldDrawButtonAsDown || toggled;

    // A primary action can specify a complete colour pair. Honour the
    // selected face as well as the ink, including while the mouse is down.
    if (hasPrimaryButtonColours (button))
    {
        const auto field = button.findColour (juce::TextButton::buttonColourId);
        if (pressed) PinkXP::drawPressed (g, bounds, field);
        else PinkXP::drawRaised (g, bounds, shouldDrawButtonAsHighlighted ? field.brighter (.06f) : field);
        return;
    }

    if (PinkXP::Paper::enabled())
    {
        const auto field = toggled ? PinkXP::sel : PinkXP::Paper::paper();
        PinkXP::Paper::drawControl (g, bounds, field, shouldDrawButtonAsDown, shouldDrawButtonAsHighlighted, toggled);
        return;
    }

    if (PinkXP::Desktop::enabled() && (bool) button.getProperties().getWithDefault ("y2k.dialogButton", false))
    {
        PinkXP::Desktop::drawControl (g, bounds, PinkXP::Desktop::dialogPaper(), shouldDrawButtonAsDown,
                                      shouldDrawButtonAsHighlighted, toggled);
        return;
    }

    // Pixel XP 保持 100% 原汁原味 Win95/XP 硬斜角 + 4x4 像素抖动点阵
    if (PinkXP::usesPixelBevel (PinkXP::getCurrentSkin()))
    {
        if (pressed)
        {
            PinkXP::drawPressed(g, bounds, PinkXP::pink100);
            g.setColour(PinkXP::pink200);
            for (int py = bounds.getY() + 3; py < bounds.getBottom() - 2; py += 4)
                for (int px = bounds.getX() + 3 + ((py / 4) % 2) * 2; px < bounds.getRight() - 2; px += 4)
                    g.fillRect(px, py, 2, 2);
        }
        else
        {
            PinkXP::drawRaised(g, bounds, PinkXP::btnFace);
        }
        return;
    }

    const auto state = ! button.isEnabled()           ? PinkXP::ControlState::disabled
                     : shouldDrawButtonAsDown         ? PinkXP::ControlState::pressed
                     : toggled                        ? PinkXP::ControlState::active
                     : shouldDrawButtonAsHighlighted  ? PinkXP::ControlState::hover
                                                      : PinkXP::ControlState::normal;
    const auto fill = pressed ? PinkXP::pink100 : PinkXP::btnFace;
    PinkXP::Craft::drawControlChrome (g, bounds, fill, state);
}

void PinkXPLookAndFeel::drawButtonText(juce::Graphics& g, juce::TextButton& button,
                                       bool, bool shouldDrawButtonAsDown)
{
    // 组件显式覆盖的文字色优先（RoleRow 的 Auto 开关等需要自适应对比）；
    // 未覆盖时回退 PinkXP::ink（与历史行为一致）。TextButton 的文字色 id
    // 是 textColourOffId / textColourOnId（按下/选中态用 On）。
    const bool toggled = shouldDrawButtonAsDown || button.getToggleState();
    const juce::Colour tc = button.findColour(toggled ? juce::TextButton::textColourOnId
                                                      : juce::TextButton::textColourOffId);
    const juce::Colour textColour = hasPrimaryButtonColours (button) ? tc
        : PinkXP::Paper::enabled()
        ? PinkXP::readableInkOn (button.getToggleState() ? PinkXP::sel : PinkXP::Paper::paper())
        : PinkXP::Desktop::enabled() && (bool) button.getProperties().getWithDefault ("y2k.dialogButton", false)
            ? PinkXP::Desktop::bodyInk() : tc.isOpaque() ? tc : PinkXP::ink;

    const juce::String shown = y2k::tr (button.getButtonText());

    // 纯符号文本（如关闭 ×）恒用英文 UI 字体 iconFont：字号不受 CJK 界面
    //   的 0.9 收紧影响，中英文界面字形/大小完全一致。
    //   混排文本（如「高级 ▸」）由 drawText 拆 run：CJK 留中文字体，
    //   ▸ 用英文字体 —— 整串换字体会让中文消失。
    //   组件可用属性 "y2k.iconFont" 强制整颗用英文 UI 字体（计算器等纯拉丁控件：
    //   CJK 界面的中文字体没有粗体、笔画明显比英文界面的像素字体细，同一排按钮
    //   会一半粗一半细 —— v3.4.4 bug2）。
    const bool forceIconFont = (bool) button.getProperties().getWithDefault ("y2k.iconFont", false);
    const bool symbolsOnly = forceIconFont || PinkXP::SymbolGlyphs::isSymbolsOnly (shown);

    auto area = button.getLocalBounds();
    if (area.isEmpty())
        return;
    if (! PinkXP::Paper::enabled() && (shouldDrawButtonAsDown || button.getToggleState()))
        area.translate(1, 1);

    // 字号上限：字体行高不得超过按钮高度（VT323 1.30 系数在 22px 按钮里会溢出）。
    //   字体高度与名义字号成正比 → 按比例把名义字号收回来，像素复古不受影响
    //   （Silkscreen 12 → 18px ≤ 按钮高度）。
    const float nominal = symbolsOnly ? 14.0f : 12.0f;
    const auto  probe   = symbolsOnly
                            ? PinkXP::SymbolGlyphs::iconFont (nominal, juce::Font::bold)
                            : PinkXP::SymbolGlyphs::buttonFont (shown, nominal, juce::Font::bold);
    const float maxH    = (float) juce::jmax (1, button.getHeight());
    const float fontSize = (probe.getHeight() > maxH && probe.getHeight() > 0.0f)
                               ? nominal * maxH / probe.getHeight()
                               : nominal;

    // 静态位图缓存（mac 性能）：与 SymbolGlyphs::drawText(shown, area, centred, baseFont) 等价
    //   垂直位置由位图内的光学居中（FontOptics）负责，不同字体都落在按钮视觉中心
    PinkXP::drawCachedSymbolText (g, shown, area, juce::Justification::centred,
                                  fontSize, juce::Font::bold, textColour,
                                  symbolsOnly ? PinkXP::StaticTextFont::icon
                                              : PinkXP::StaticTextFont::button,
                                  juce::Colours::transparentBlack, false);
}

namespace y2k::ui::devicePanel
{
    void checkBox (Graphics& g, Box r, bool on, bool hot, bool down, bool interactive)
    {
        if (r.getWidth() < 5 || r.getHeight() < 5) return;
        Graphics::ScopedSaveState state (g);
        if (! g.reduceClipRegion (r)) return;
        const bool hover = hot && interactive;
        const bool pressed = down && interactive;
        const auto base = on ? PinkXP::sel : PinkXP::content;
        const auto field = base.interpolatedWith (PinkXP::readableInkOn (base),
                                                   pressed ? .21f : hover ? .10f : 0.f);
        if (! interactive) g.beginTransparencyLayer (.50f);
        if (PinkXP::Desktop::enabled())
            PinkXP::Desktop::drawCheck (g, r, on, pressed, hover);
        else
        {
            if (enabled())
                drawKey (g, r, field, pressed ? Relief::pressed : on ? Relief::raised : Relief::recessed);
            else if (PinkXP::Liquid::enabled())
                PinkXP::Liquid::drawSurface (g, pressed ? r.toFloat().reduced (.65f) : r.toFloat(),
                                             on ? PinkXP::Liquid::Surface::key : PinkXP::Liquid::Surface::well,
                                             field, PinkXP::chartAnchor, r.getHeight() * .34f);
            else if (PinkXP::Metal::enabled())
                PinkXP::Metal::drawControl (g, r, field, pressed, hover, on);
            else if (PinkXP::Paper::enabled())
                PinkXP::Paper::drawControl (g, r, field, pressed, hover, on);
            else
                PinkXP::drawSunken (g, r, field);

            if (on)
            {
                const auto mark = r.reduced (juce::jlimit (1, 3, r.getHeight() / 5));
                const auto ink = PinkXP::readableInkOn (field, 5.f);
                drawGlyph (g, mark, Glyph::tick, ink, detail (field));
            }
        }
        if (! interactive) g.endTransparencyLayer();
    }

    void editorRim (Graphics& g, Box r, Ink field, bool focused)
    {
        if (field.isTransparent() || r.isEmpty()) return;
        Graphics::ScopedSaveState state (g);
        if (! g.reduceClipRegion (r)) return;
        const auto ink = PinkXP::readableInkOn (field);
        const auto accent = PinkXP::Craft::readableAccentOn (PinkXP::sel, field, 3.5f);
        if (enabled())
        {
            drawFrame (g, r, field, Relief::recessed);
            if (focused && r.getWidth() > 16 && r.getHeight() > 8)
            {
                g.setColour (detail (field));
                g.fillRect (r.reduced (6, 2).withTop (r.getBottom() - 4));
            }
            return;
        }

        // Draw only in the existing inset. Never cover the selection or caret.
        const auto skin = PinkXP::getCurrentSkin();
        const bool metal = skin == PinkXP::SkinId::chrome;
        const bool glass = skin == PinkXP::SkinId::glass;
        const bool round = glass || (metal && PinkXP::getSkinVariant (skin) == 1);
        g.setColour (focused ? accent : ink.withAlpha (glass ? .50f : .65f));
        if (round && r.getHeight() >= 8)
            g.drawRoundedRectangle (r.toFloat().reduced (focused ? 1.f : .5f),
                                    glass ? 4.f : 2.5f, focused ? 2.f : 1.f);
        else
            g.drawRect (r, 1);
        if (PinkXP::usesPixelBevel (skin) || (metal && ! round))
        {
            g.setColour (focused ? accent : PinkXP::shdw);
            g.fillRect (r.withHeight (1));
            g.fillRect (r.withWidth (1));
            g.setColour (focused ? accent : PinkXP::hl);
            g.fillRect (r.withTop (r.getBottom() - 1));
            g.fillRect (r.withLeft (r.getRight() - 1));
        }
        else if (PinkXP::SignalChrome::enabled())
        {
            PinkXP::drawPixelCorners (g, r, focused ? accent : ink, focused ? 5 : 3, focused ? 2 : 1);
        }
        if (focused && ! round && r.getHeight() >= 8)
        {
            g.setColour (accent);
            g.fillRect (r.withTop (r.getBottom() - 2));
        }
    }
}

void PinkXPLookAndFeel::drawToggleButton (juce::Graphics& g,
                                          juce::ToggleButton& button,
                                          bool shouldDrawButtonAsHighlighted,
                                          bool shouldDrawButtonAsDown)
{
    // 重要：不要退回 LookAndFeel_V4::drawToggleButton() 的 g.setFont(fontSize)！
    //   默认路径使用未锁定 Typeface 的占位字体 "<Sans-Serif>"，在像素复古（ChillBitmap）
    //   切换至现代简约（NotoSansSC）后，JUCE 内部 GlyphArrangementCache 仍会按 "<Sans-Serif>"
    //   命中旧字体的 glyph ID，并用新字体字表渲染导致中文彻底乱码。
    //   这里改用显式绑定当前 Typeface 的 PinkXP::getFont / SymbolGlyphs::buttonFont，
    //   并同步支持延迟翻译与跨皮肤光学居中。
    const float h         = (float) juce::jmax (1, button.getHeight());
    const float tickSize  = juce::jlimit (12.0f, 16.0f, h * 0.68f);
    const float tickX     = 3.0f;
    const float tickY     = (h - tickSize) * 0.5f;

    const auto box = juce::Rectangle<float> (tickX, tickY, tickSize, tickSize).toNearestInt();
    y2k::ui::devicePanel::checkBox (g, box, button.getToggleState(),
                                    shouldDrawButtonAsHighlighted || button.hasKeyboardFocus (false),
                                    shouldDrawButtonAsDown, button.isEnabled());

    const auto textArea = button.getLocalBounds()
                              .withTrimmedLeft (juce::roundToInt (tickX + tickSize) + 6)
                              .withTrimmedRight (2);
    if (textArea.isEmpty())
        return;

    const juce::String shown = y2k::tr (button.getButtonText());
    if (shown.isEmpty())
        return;

    const juce::Colour tc = button.findColour (juce::ToggleButton::textColourId);
    const juce::Colour textColour = (tc.getAlpha() > 0 ? tc : PinkXP::ink)
                                        .withMultipliedAlpha (button.isEnabled() ? 1.0f : 0.5f);

    const float nominal = 11.5f;
    const auto  probe   = PinkXP::SymbolGlyphs::buttonFont (shown, nominal, juce::Font::plain);
    const float maxH    = (float) juce::jmax (1, textArea.getHeight());
    const float fontSize = (probe.getHeight() > maxH && probe.getHeight() > 0.0f)
                               ? nominal * maxH / probe.getHeight()
                               : nominal;

    const auto font = PinkXP::SymbolGlyphs::buttonFont (shown, fontSize, juce::Font::plain);
    g.setColour (textColour);

    const auto runs = PinkXP::SymbolGlyphs::splitRuns (shown);
    const bool needsRunLayout = runs.size() > 1 || (runs.size() == 1 && runs[0].symbol);
    if (needsRunLayout && ! shown.containsChar ('\n'))
    {
        PinkXP::SymbolGlyphs::drawText (g, shown, textArea, juce::Justification::centredLeft, font);
    }
    else
    {
        const juce::Font rebased (PinkXP::SymbolGlyphs::rebase (font, shown));
        g.setFont (rebased);
        auto drawArea = textArea.toFloat();
        if (! shown.containsChar ('\n'))
            drawArea.translate (0.0f, PinkXP::opticalNudge (rebased));
        g.drawFittedText (shown, drawArea.toNearestInt(),
                          juce::Justification::centredLeft,
                          juce::jmax (1, (int) ((float) textArea.getHeight() / juce::jmax (1.0f, rebased.getHeight()))),
                          0.82f);
    }
}

void PinkXPLookAndFeel::changeToggleButtonWidthToFitText (juce::ToggleButton& button)
{
    const float h        = (float) juce::jmax (16, button.getHeight());
    const float tickSize = juce::jlimit (12.0f, 16.0f, h * 0.68f);
    const juce::String shown = y2k::tr (button.getButtonText());
    const auto font = PinkXP::SymbolGlyphs::buttonFont (shown, 11.5f, juce::Font::plain);
    const int textW = (int) std::ceil (PinkXP::SymbolGlyphs::getTextWidth (shown, font));
    button.setSize (juce::roundToInt (tickSize) + 14 + textW, button.getHeight());
}

juce::Font PinkXPLookAndFeel::getTextButtonFont(juce::TextButton&, int buttonHeight)
{
    return PinkXP::getFont(juce::jmin(14.0f, buttonHeight * 0.55f), juce::Font::bold);
}

juce::Font PinkXPLookAndFeel::getAlertWindowTitleFont()
{
    return PinkXP::getFont (12.0f, juce::Font::bold);
}

juce::Font PinkXPLookAndFeel::getAlertWindowMessageFont()
{
    return PinkXP::getFont (10.5f, juce::Font::plain);
}

juce::Font PinkXPLookAndFeel::getAlertWindowFont()
{
    return PinkXP::getFont (9.5f, juce::Font::plain);
}

juce::Font PinkXPLookAndFeel::getSliderPopupFont (juce::Slider&)
{
    return PinkXP::getFont (10.5f, juce::Font::bold);
}

juce::Font PinkXPLookAndFeel::getMenuBarFont (juce::MenuBarComponent&, int, const juce::String&)
{
    return PinkXP::getFont (11.0f, juce::Font::bold);
}

juce::Font PinkXPLookAndFeel::getTabButtonFont (juce::TabBarButton&, float height)
{
    return PinkXP::fitFontToHeight (PinkXP::getFont (10.5f, juce::Font::bold), juce::jmax (8.0f, height * 0.72f));
}

juce::Font PinkXPLookAndFeel::getSidePanelTitleFont (juce::SidePanel&)
{
    return PinkXP::getFont (12.0f, juce::Font::bold);
}

int PinkXPLookAndFeel::getTextButtonWidthToFitText (juce::TextButton& b, int buttonHeight)
{
    // 测量与 drawButtonText 用同一套"按文本选字体 + run 化 + 高度上限"，避免宽度不一致
    const juce::String shown = y2k::tr (b.getButtonText());
    const bool forceIconFont = (bool) b.getProperties().getWithDefault ("y2k.iconFont", false);
    const bool symbolsOnly = forceIconFont || PinkXP::SymbolGlyphs::isSymbolsOnly (shown);
    const float nominal = symbolsOnly ? 14.0f : juce::jmin (14.0f, buttonHeight * 0.55f);
    const juce::Font probe = symbolsOnly
        ? PinkXP::SymbolGlyphs::iconFont (nominal, juce::Font::bold)
        : PinkXP::SymbolGlyphs::buttonFont (shown, nominal, juce::Font::bold);
    const float maxH = (float) juce::jmax (1, buttonHeight);
    const float fontSize = (probe.getHeight() > maxH && probe.getHeight() > 0.0f)
                               ? nominal * maxH / probe.getHeight()
                               : nominal;
    const juce::Font font = symbolsOnly
        ? PinkXP::SymbolGlyphs::iconFont (fontSize, juce::Font::bold)
        : PinkXP::SymbolGlyphs::buttonFont (shown, fontSize, juce::Font::bold);
    return (int) std::ceil (PinkXP::SymbolGlyphs::getTextWidth (shown, font)) + buttonHeight;
}

void PinkXPLookAndFeel::drawLinearSlider(juce::Graphics& g, int x, int y, int w, int h,
                                         float sliderPos, float minSliderPos, float maxSliderPos,
                                         const juce::Slider::SliderStyle style, juce::Slider& slider)
{
    const auto& tokens = PinkXP::getSkinTokens();
    const bool isVertical = (style == juce::Slider::LinearVertical
                             || style == juce::Slider::TwoValueVertical);
    const bool isTwoValue = (style == juce::Slider::TwoValueHorizontal
                             || style == juce::Slider::TwoValueVertical);

    // Pixel XP：保持经典 Win95 凹陷白槽 + 实色选区 + 凸起方块推子
    if (tokens.frameStyle == PinkXP::FrameStyle::pixelBevel)
    {
        juce::Rectangle<int> track;
        if (isVertical)
        {
            const int tw = 8;
            track = juce::Rectangle<int>(x + (w - tw) / 2, y, tw, h);
        }
        else
        {
            const int th = 8;
            track = juce::Rectangle<int>(x, y + (h - th) / 2, w, th);
        }
        const bool rounded = PinkXP::Millennium::enabled() && tokens.sliderTrackRadius > 0.f;
        if (rounded)
        {
            g.setColour (PinkXP::content);
            g.fillRoundedRectangle (track.toFloat(), tokens.sliderTrackRadius);
            g.setColour (PinkXP::Millennium::edgeInk (PinkXP::face));
            g.drawRoundedRectangle (track.toFloat().reduced (.65f), tokens.sliderTrackRadius, 1.3f);
        }
        else
            PinkXP::drawSunken (g, track, PinkXP::content);

        const int thumbW = isVertical ? juce::jmin(w - 4, 18) : 12;
        const int thumbH = isVertical ? 12 : juce::jmin(h - 4, 18);

        auto paintThumb = [&] (juce::Rectangle<int> thumb)
        {
            if (!PinkXP::Millennium::enabled()) return PinkXP::drawRaised (g, thumb, PinkXP::btnFace);
            const auto base = slider.isMouseOverOrDragging() ? PinkXP::btnFace.interpolatedWith (PinkXP::sel, .25f) : PinkXP::btnFace;
            PinkXP::Millennium::drawGrip (g, thumb, base, isVertical, slider.isMouseButtonDown());
        };
        if (isTwoValue)
        {
            if (isVertical)
            {
                const int top    = juce::jlimit(track.getY() + 2, track.getBottom() - 2, (int) maxSliderPos);
                const int bottom = juce::jlimit(track.getY() + 2, track.getBottom() - 2, (int) minSliderPos);
                g.setColour(PinkXP::sel);
                g.fillRect(track.getX() + 2, top, track.getWidth() - 4, juce::jmax(0, bottom - top));
            }
            else
            {
                const int left  = juce::jlimit(track.getX() + 2, track.getRight() - 2, (int) minSliderPos);
                const int right = juce::jlimit(track.getX() + 2, track.getRight() - 2, (int) maxSliderPos);
                g.setColour(PinkXP::sel);
                g.fillRect(left, track.getY() + 2, juce::jmax(0, right - left), track.getHeight() - 4);
            }

            auto drawThumb = [&](float pos)
            {
                juce::Rectangle<int> thumb = isVertical
                    ? juce::Rectangle<int>(x + (w - thumbW) / 2, (int) pos - thumbH / 2, thumbW, thumbH)
                    : juce::Rectangle<int>((int) pos - thumbW / 2, y + (h - thumbH) / 2, thumbW, thumbH);
                paintThumb (thumb);
            };
            drawThumb(minSliderPos);
            drawThumb(maxSliderPos);
            return;
        }

        if (isVertical)
        {
            int fillTop = juce::jlimit(track.getY() + 2, track.getBottom() - 2, (int) sliderPos);
            g.setColour(PinkXP::sel);
            g.fillRect(track.getX() + 2, fillTop, track.getWidth() - 4, track.getBottom() - 2 - fillTop);
        }
        else
        {
            int fillRight = juce::jlimit(track.getX() + 2, track.getRight() - 2, (int) sliderPos);
            g.setColour(PinkXP::sel);
            const auto id = PinkXP::getCurrentSkin();
            if (PinkXP::hasTrioDisplayRim (id) && slider.getComponentID() == "meter-gain")
            {
                const auto inner = track.reduced (2);
                const auto filled = inner.withRight (fillRight);
                const auto signal = PinkXP::Craft::readableAccentOn (PinkXP::sel, PinkXP::content, 3.f);
                if (id == PinkXP::SkinId::airPop)
                {
                    g.setColour (signal);
                    g.fillRoundedRectangle (filled.toFloat(), 2.f);
                    g.setColour (juce::Colours::white.withAlpha (.68f));
                    g.fillRect (filled.withHeight (1));
                }
                else if (id == PinkXP::SkinId::miniDV)
                {
                    for (int tick = inner.getX(); tick < inner.getRight(); tick += 5)
                    {
                        g.setColour (tick < fillRight ? signal : PinkXP::ink.withAlpha (.38f));
                        g.fillRect (tick, inner.getY(), 1, inner.getHeight());
                    }
                    if (w > 110)
                    {
                        g.setColour (PinkXP::readableInkOn (PinkXP::btnFace));
                        g.setFont (PinkXP::captionFont ("W", 9.f));
                        const auto at = track.withY (track.getY() - 10).withHeight (10);
                        g.drawText ("W", at, juce::Justification::centredLeft);
                        g.drawText ("T", at, juce::Justification::centredRight);
                    }
                }
                else
                {
                    juce::Graphics::ScopedSaveState limit (g);
                    if (g.reduceClipRegion (filled))
                    {
                        g.setColour (signal);
                        for (int i = filled.getX() - 2; i < fillRight; i += 6)
                            g.drawLine ((float) i, (float) filled.getBottom(), i + 2.f, (float) filled.getY(), 4.f);
                    }
                }
            }
            else
                g.fillRect(track.getX() + 2, track.getY() + 2, fillRight - (track.getX() + 2), track.getHeight() - 4);
        }

        juce::Rectangle<int> thumb = isVertical
            ? juce::Rectangle<int>(x + (w - thumbW) / 2, (int) sliderPos - thumbH / 2, thumbW, thumbH)
            : juce::Rectangle<int>((int) sliderPos - thumbW / 2, y + (h - thumbH) / 2, thumbW, thumbH);
        paintThumb (thumb);
        return;
    }

    // ---- 现代简约 / 绿幕：极简演播室细槽 + 精致圆形推子头（FabFilter / MiniMeter 质感）----
    if (tokens.frameStyle == PinkXP::FrameStyle::modernStudio
        || tokens.frameStyle == PinkXP::FrameStyle::chromaNone)
    {
        const bool isDark = PinkXP::face.getPerceivedBrightness() < 0.45f;
        const float trackThick = 4.0f;
        const juce::Rectangle<float> trackF = isVertical
            ? juce::Rectangle<float> ((float) x + ((float) w - trackThick) * 0.5f, (float) y + 2.0f,
                                      trackThick, juce::jmax (2.0f, (float) h - 4.0f))
            : juce::Rectangle<float> ((float) x + 2.0f, (float) y + ((float) h - trackThick) * 0.5f,
                                      juce::jmax (2.0f, (float) w - 4.0f), trackThick);
        const float trackRad = PinkXP::Paper::enabled() ? 0.f : trackThick * 0.5f;

        const auto trackBg = isDark
                               ? PinkXP::content.interpolatedWith (juce::Colours::white, 0.10f)
                               : PinkXP::content.interpolatedWith (juce::Colours::black, 0.12f);
        g.setColour (trackBg);
        g.fillRoundedRectangle (trackF, trackRad);
        g.setColour (isDark ? juce::Colours::white.withAlpha (0.08f) : juce::Colours::black.withAlpha (0.10f));
        g.drawRoundedRectangle (trackF.reduced (0.25f), trackRad, 0.75f);

        juce::Rectangle<float> fillR;
        if (isTwoValue)
        {
            if (isVertical)
            {
                const float top    = juce::jlimit (trackF.getY(), trackF.getBottom(), maxSliderPos);
                const float bottom = juce::jlimit (trackF.getY(), trackF.getBottom(), minSliderPos);
                fillR = { trackF.getX(), top, trackF.getWidth(), juce::jmax (0.0f, bottom - top) };
            }
            else
            {
                const float left  = juce::jlimit (trackF.getX(), trackF.getRight(), minSliderPos);
                const float right = juce::jlimit (trackF.getX(), trackF.getRight(), maxSliderPos);
                fillR = { left, trackF.getY(), juce::jmax (0.0f, right - left), trackF.getHeight() };
            }
        }
        else
        {
            if (isVertical)
            {
                const float fillTop = juce::jlimit (trackF.getY(), trackF.getBottom(), sliderPos);
                fillR = { trackF.getX(), fillTop, trackF.getWidth(), juce::jmax (0.0f, trackF.getBottom() - fillTop) };
            }
            else
            {
                const float fillRight = juce::jlimit (trackF.getX(), trackF.getRight(), sliderPos);
                fillR = { trackF.getX(), trackF.getY(), juce::jmax (0.0f, fillRight - trackF.getX()), trackF.getHeight() };
            }
        }

        if (fillR.getWidth() > 0.5f && fillR.getHeight() > 0.5f)
        {
            g.setColour (slider.isEnabled() ? PinkXP::sel : PinkXP::sel.withAlpha (0.45f));
            g.fillRoundedRectangle (fillR, trackRad);
        }

        const bool over = slider.isMouseOverOrDragging();
        const bool down = slider.isMouseButtonDown();
        const float dia = juce::jlimit (10.0f, 13.0f, (float) juce::jmin (w, h) - 3.0f);

        auto drawModernThumb = [&] (float pos)
        {
            const float cx = isVertical ? ((float) x + (float) w * 0.5f)
                                        : juce::jlimit ((float) x + dia * 0.5f, (float) (x + w) - dia * 0.5f, pos);
            const float cy = isVertical ? juce::jlimit ((float) y + dia * 0.5f, (float) (y + h) - dia * 0.5f, pos)
                                        : ((float) y + (float) h * 0.5f);
            const juce::Rectangle<float> circ (cx - dia * 0.5f, cy - dia * 0.5f, dia, dia);

            if (PinkXP::Paper::enabled())
            {
                const auto key = (isVertical ? circ.reduced (0.f, 2.f) : circ.reduced (2.f, 0.f)).toNearestInt();
                PinkXP::Paper::drawControl (g, key, PinkXP::Paper::paper(), down, over);
                g.setColour (PinkXP::Paper::accent());
                if (isVertical) g.fillRect (key.getX() + 2, key.getCentreY(), key.getWidth() - 4, 1);
                else            g.fillRect (key.getCentreX(), key.getY() + 2, 1, key.getHeight() - 4);
                return;
            }

            // 克制微投影
            g.setColour (juce::Colours::black.withAlpha (isDark ? 0.38f : 0.16f));
            g.fillEllipse (circ.translated (0.0f, 1.0f));

            // 精致圆钮本体
            const auto thumbFill = isDark
                                     ? PinkXP::btnFace.interpolatedWith (juce::Colours::white, down ? 0.24f : (over ? 0.18f : 0.12f))
                                     : juce::Colours::white.interpolatedWith (PinkXP::btnFace, down ? 0.15f : 0.04f);
            g.setColour (thumbFill);
            g.fillEllipse (circ);

            // 细外环（悬停/拖动时亮起强调色）
            g.setColour ((over || down)
                           ? PinkXP::sel
                           : (isDark ? juce::Colours::white.withAlpha (0.28f) : juce::Colours::black.withAlpha (0.22f)));
            g.drawEllipse (circ.reduced (0.5f), (over || down) ? 1.35f : 1.0f);

            // 中心微强调圆点
            const float pip = juce::jmax (3.0f, dia * 0.30f);
            g.setColour (PinkXP::sel.withAlpha ((over || down) ? 1.0f : 0.78f));
            g.fillEllipse (cx - pip * 0.5f, cy - pip * 0.5f, pip, pip);
        };

        if (isTwoValue)
        {
            drawModernThumb (minSliderPos);
            drawModernThumb (maxSliderPos);
        }
        else
        {
            drawModernThumb (sliderPos);
        }
        return;
    }

    // ---- 千禧金属：CNC 铣削凹槽 + 调音台推子金属帽（带中心蚀刻握槽刻线）----
    if (tokens.frameStyle == PinkXP::FrameStyle::machinedChrome)
    {
        const bool isDark = PinkXP::face.getPerceivedBrightness() < 0.45f;
        const int trackThick = 6;
        const juce::Rectangle<int> track = isVertical
            ? juce::Rectangle<int> (x + (w - trackThick) / 2, y + 1, trackThick, juce::jmax (2, h - 2))
            : juce::Rectangle<int> (x + 1, y + (h - trackThick) / 2, juce::jmax (2, w - 2), trackThick);

        // 铣削金属凹槽：暗槽底 + 1px 深外框 + 1px 顶内暗影 + 1px 底铬反光边
        const auto grooveBg = PinkXP::content.interpolatedWith (juce::Colours::black, isDark ? 0.36f : 0.18f);
        g.setColour (grooveBg);
        g.fillRect (track);
        g.setColour (isDark ? juce::Colours::black.withAlpha (0.85f) : PinkXP::dark);
        g.drawRect (track, 1);
        if (track.getWidth() >= 4 && track.getHeight() >= 4)
        {
            g.setColour (juce::Colours::black.withAlpha (isDark ? 0.40f : 0.22f));
            g.fillRect (track.getX() + 1, track.getY() + 1, track.getWidth() - 2, 1);
            g.setColour (juce::Colours::white.withAlpha (isDark ? 0.22f : 0.58f));
            g.fillRect (track.getX() + 1, track.getBottom() - 1, track.getWidth() - 2, 1);
        }

        const int inset = 1;
        juce::Rectangle<float> fillR;
        if (isTwoValue)
        {
            if (isVertical)
            {
                const float top    = juce::jlimit ((float) (track.getY() + inset), (float) (track.getBottom() - inset), maxSliderPos);
                const float bottom = juce::jlimit ((float) (track.getY() + inset), (float) (track.getBottom() - inset), minSliderPos);
                fillR = { (float) (track.getX() + inset), top, (float) juce::jmax (1, track.getWidth() - inset * 2), juce::jmax (0.0f, bottom - top) };
            }
            else
            {
                const float left  = juce::jlimit ((float) (track.getX() + inset), (float) (track.getRight() - inset), minSliderPos);
                const float right = juce::jlimit ((float) (track.getX() + inset), (float) (track.getRight() - inset), maxSliderPos);
                fillR = { left, (float) (track.getY() + inset), juce::jmax (0.0f, right - left), (float) juce::jmax (1, track.getHeight() - inset * 2) };
            }
        }
        else
        {
            if (isVertical)
            {
                const float fillTop = juce::jlimit ((float) (track.getY() + inset), (float) (track.getBottom() - inset), sliderPos);
                fillR = { (float) (track.getX() + inset), fillTop, (float) juce::jmax (1, track.getWidth() - inset * 2), juce::jmax (0.0f, (float) (track.getBottom() - inset) - fillTop) };
            }
            else
            {
                const float fillRight = juce::jlimit ((float) (track.getX() + inset), (float) (track.getRight() - inset), sliderPos);
                fillR = { (float) (track.getX() + inset), (float) (track.getY() + inset), juce::jmax (0.0f, fillRight - (float) (track.getX() + inset)), (float) juce::jmax (1, track.getHeight() - inset * 2) };
            }
        }

        if (fillR.getWidth() > 0.5f && fillR.getHeight() > 0.5f)
            PinkXP::Craft::drawContinuousBar (g, track.toFloat(), fillR, PinkXP::sel, isVertical, false);

        // CNC 硬件推子帽（倒角矩形拉丝铝帽 + 中心蚀刻握槽刻线）
        const int capW = isVertical ? juce::jmin (w - 2, 18) : 13;
        const int capH = isVertical ? 13 : juce::jmin (h - 2, 18);
        const bool over = slider.isMouseOverOrDragging();
        const bool down = slider.isMouseButtonDown();
        const auto state = ! slider.isEnabled() ? PinkXP::ControlState::disabled
                         : down                 ? PinkXP::ControlState::pressed
                         : over                 ? PinkXP::ControlState::hover
                                                : PinkXP::ControlState::normal;

        auto drawFaderCap = [&] (float pos)
        {
            const int tx = isVertical
                ? (x + (w - capW) / 2)
                : juce::jlimit (x, juce::jmax (x, x + w - capW), juce::roundToInt (pos) - capW / 2);
            const int ty = isVertical
                ? juce::jlimit (y, juce::jmax (y, y + h - capH), juce::roundToInt (pos) - capH / 2)
                : (y + (h - capH) / 2);
            const juce::Rectangle<int> cap (tx, ty, capW, capH);

            // 极克制微投影增强机架立体感
            g.setColour (juce::Colours::black.withAlpha (isDark ? 0.35f : 0.18f));
            g.fillRect (cap.translated (1, 1));

            PinkXP::Craft::drawControlChrome (g, cap, PinkXP::btnFace, state, 0.0f);

            // 中心 CNC 蚀刻握槽刻线（悬停/拖动时亮起强调色指示）
            if (cap.getWidth() >= 8 && cap.getHeight() >= 8)
            {
                const auto notchCol = (over || down) ? PinkXP::sel
                                                     : (isDark ? juce::Colours::black.withAlpha (0.72f)
                                                               : PinkXP::dark.withAlpha (0.65f));
                const auto glintCol = juce::Colours::white.withAlpha (isDark ? 0.28f : 0.60f);
                if (isVertical)
                {
                    g.setColour (notchCol);
                    g.fillRect (cap.getX() + 3, cap.getCentreY(), cap.getWidth() - 6, 1);
                    g.setColour (glintCol);
                    g.fillRect (cap.getX() + 3, cap.getCentreY() + 1, cap.getWidth() - 6, 1);
                }
                else
                {
                    g.setColour (notchCol);
                    g.fillRect (cap.getCentreX(), cap.getY() + 3, 1, cap.getHeight() - 6);
                    g.setColour (glintCol);
                    g.fillRect (cap.getCentreX() + 1, cap.getY() + 3, 1, cap.getHeight() - 6);
                }
            }
        };

        if (isTwoValue)
        {
            drawFaderCap (minSliderPos);
            drawFaderCap (maxSliderPos);
        }
        else
        {
            drawFaderCap (sliderPos);
        }
        return;
    }

    // ---- 磨砂玻璃（Frosted Glass）：半透明磨砂胶囊轨 + 液态高光填充 + 晶莹玻璃球推子 ----
    if (tokens.frameStyle == PinkXP::FrameStyle::frostedGlass)
    {
        const bool isDark = PinkXP::face.getPerceivedBrightness() < 0.45f;
        const float trackThick = 6.0f;
        const juce::Rectangle<float> trackF = isVertical
            ? juce::Rectangle<float> ((float) x + ((float) w - trackThick) * 0.5f, (float) y + 2.0f,
                                      trackThick, juce::jmax (2.0f, (float) h - 4.0f))
            : juce::Rectangle<float> ((float) x + 2.0f, (float) y + ((float) h - trackThick) * 0.5f,
                                      juce::jmax (2.0f, (float) w - 4.0f), trackThick);
        const float trackRad = trackThick * 0.5f;

        // 磨砂玻璃凹槽轨道：上阴影 + 下冰光折射边
        juce::ColourGradient well (PinkXP::content.interpolatedWith (juce::Colours::black, isDark ? 0.28f : 0.12f),
                                   trackF.getX(), trackF.getY(),
                                   PinkXP::content.interpolatedWith (juce::Colours::white, isDark ? 0.06f : 0.14f),
                                   isVertical ? trackF.getRight() : trackF.getX(),
                                   isVertical ? trackF.getY() : trackF.getBottom(), false);
        g.setGradientFill (well);
        g.fillRoundedRectangle (trackF, trackRad);
        g.setColour (isDark ? juce::Colours::black.withAlpha (0.48f) : PinkXP::dark.withAlpha (0.34f));
        g.drawRoundedRectangle (trackF.reduced (0.35f), trackRad, 0.9f);
        g.setColour (juce::Colours::white.withAlpha (isDark ? 0.22f : 0.55f));
        if (isVertical)
            g.fillRect (trackF.getRight() - 1.0f, trackF.getY() + trackRad, 0.8f, juce::jmax (0.0f, trackF.getHeight() - trackRad * 2.0f));
        else
            g.fillRect (trackF.getX() + trackRad, trackF.getBottom() - 1.0f, juce::jmax (0.0f, trackF.getWidth() - trackRad * 2.0f), 0.8f);

        juce::Rectangle<float> fillR;
        if (isTwoValue)
        {
            if (isVertical)
            {
                const float top    = juce::jlimit (trackF.getY() + 1.0f, trackF.getBottom() - 1.0f, maxSliderPos);
                const float bottom = juce::jlimit (trackF.getY() + 1.0f, trackF.getBottom() - 1.0f, minSliderPos);
                fillR = { trackF.getX() + 1.0f, top, juce::jmax (1.0f, trackF.getWidth() - 2.0f), juce::jmax (0.0f, bottom - top) };
            }
            else
            {
                const float left  = juce::jlimit (trackF.getX() + 1.0f, trackF.getRight() - 1.0f, minSliderPos);
                const float right = juce::jlimit (trackF.getX() + 1.0f, trackF.getRight() - 1.0f, maxSliderPos);
                fillR = { left, trackF.getY() + 1.0f, juce::jmax (0.0f, right - left), juce::jmax (1.0f, trackF.getHeight() - 2.0f) };
            }
        }
        else
        {
            if (isVertical)
            {
                const float fillTop = juce::jlimit (trackF.getY() + 1.0f, trackF.getBottom() - 1.0f, sliderPos);
                fillR = { trackF.getX() + 1.0f, fillTop, juce::jmax (1.0f, trackF.getWidth() - 2.0f), juce::jmax (0.0f, (trackF.getBottom() - 1.0f) - fillTop) };
            }
            else
            {
                const float fillRight = juce::jlimit (trackF.getX() + 1.0f, trackF.getRight() - 1.0f, sliderPos);
                fillR = { trackF.getX() + 1.0f, trackF.getY() + 1.0f, juce::jmax (0.0f, fillRight - (trackF.getX() + 1.0f)), juce::jmax (1.0f, trackF.getHeight() - 2.0f) };
            }
        }

        if (fillR.getWidth() > 0.5f && fillR.getHeight() > 0.5f)
            PinkXP::Craft::drawContinuousBar (g, trackF, fillR, slider.isEnabled() ? PinkXP::sel : PinkXP::sel.withAlpha (0.45f), isVertical, false);

        // 晶莹玻璃球推子（立体折射 + 顶部高光弧 + 底部强调色内光晕）
        const bool over = slider.isMouseOverOrDragging();
        const bool down = slider.isMouseButtonDown();
        const float dia = juce::jlimit (11.0f, 14.0f, (float) juce::jmin (w, h) - 2.0f);

        auto drawGlassOrb = [&] (float pos)
        {
            const float cx = isVertical ? ((float) x + (float) w * 0.5f)
                                        : juce::jlimit ((float) x + dia * 0.5f, (float) (x + w) - dia * 0.5f, pos);
            const float cy = isVertical ? juce::jlimit ((float) y + dia * 0.5f, (float) (y + h) - dia * 0.5f, pos)
                                        : ((float) y + (float) h * 0.5f);
            const juce::Rectangle<float> circ (cx - dia * 0.5f, cy - dia * 0.5f, dia, dia);

            if (PinkXP::Liquid::enabled())
            {
                const auto colour = down ? PinkXP::sel.darker (.12f)
                                         : PinkXP::sel.interpolatedWith (juce::Colours::white, over ? .60f : .34f);
                PinkXP::Liquid::drawSurface (g, circ, PinkXP::Liquid::Surface::bead, colour,
                                            PinkXP::accent2, dia * .5f, slider.isEnabled() ? 1.f : .56f);
                return;
            }
            if ((over || down) && ! PinkXP::isGreenScreenBackdrop())
            {
                g.setColour (PinkXP::sel.withAlpha (0.26f));
                g.fillEllipse (circ.expanded (2.0f));
            }
            g.setColour (juce::Colours::black.withAlpha (isDark ? 0.42f : 0.20f));
            g.fillEllipse (circ.translated (0.0f, 1.2f));

            const auto orbBase = isDark
                                   ? PinkXP::btnFace.interpolatedWith (juce::Colours::white, down ? 0.16f : 0.10f)
                                   : juce::Colours::white.interpolatedWith (PinkXP::btnFace, 0.22f);
            const auto orbBot  = (over || down)
                                   ? orbBase.interpolatedWith (PinkXP::sel, 0.45f)
                                   : orbBase.interpolatedWith (PinkXP::sel, 0.22f);
            juce::ColourGradient orb (orbBase.interpolatedWith (juce::Colours::white, isDark ? 0.24f : 0.45f),
                                      0.0f, circ.getY(), orbBot, 0.0f, circ.getBottom(), false);
            orb.addColour (0.50, orbBase);
            g.setGradientFill (orb);
            g.fillEllipse (circ);

            // 顶部弧面玻璃穹顶高光
            const auto dome = juce::Rectangle<float> (circ.getX() + dia * 0.16f, circ.getY() + dia * 0.09f,
                                                      dia * 0.68f, dia * 0.40f);
            juce::ColourGradient dg (juce::Colours::white.withAlpha (0.86f), 0.0f, dome.getY(),
                                     juce::Colours::white.withAlpha (0.08f), 0.0f, dome.getBottom(), false);
            g.setGradientFill (dg);
            g.fillEllipse (dome);

            // 外晶边 + 中心发光核心点
            g.setColour ((over || down) ? PinkXP::sel
                                        : (isDark ? juce::Colours::white.withAlpha (0.36f) : PinkXP::dark.withAlpha (0.34f)));
            g.drawEllipse (circ.reduced (0.5f), (over || down) ? 1.25f : 0.95f);

            const float pip = juce::jmax (3.0f, dia * 0.26f);
            g.setColour (PinkXP::sel.withAlpha ((over || down) ? 0.96f : 0.72f));
            g.fillEllipse (cx - pip * 0.5f, cy - pip * 0.5f, pip, pip);
        };

        if (isTwoValue) { drawGlassOrb (minSliderPos); drawGlassOrb (maxSliderPos); }
        else            { drawGlassOrb (sliderPos); }
        return;
    }

    // ---- 霓虹赛博（Neon Cyber）：暗熏激光轨 + 双通道霓虹填充 + 菱形发光推子 ----
    if (tokens.frameStyle == PinkXP::FrameStyle::neonTube)
    {
        const bool isDark = PinkXP::face.getPerceivedBrightness() < 0.45f;
        const float trackThick = 6.0f;
        const juce::Rectangle<float> trackF = isVertical
            ? juce::Rectangle<float> ((float) x + ((float) w - trackThick) * 0.5f, (float) y + 2.0f,
                                      trackThick, juce::jmax (2.0f, (float) h - 4.0f))
            : juce::Rectangle<float> ((float) x + 2.0f, (float) y + ((float) h - trackThick) * 0.5f,
                                      juce::jmax (2.0f, (float) w - 4.0f), trackThick);
        const float trackRad = tokens.sliderTrackRadius;

        g.setColour (PinkXP::content.interpolatedWith (juce::Colours::black, isDark ? 0.34f : 0.14f));
        g.fillRoundedRectangle (trackF, trackRad);
        g.setColour (PinkXP::sel.withAlpha (0.42f));
        g.drawRoundedRectangle (trackF.reduced (0.4f), trackRad, 1.0f);

        juce::Rectangle<float> fillR;
        if (isTwoValue)
        {
            if (isVertical)
            {
                const float top    = juce::jlimit (trackF.getY() + 1.0f, trackF.getBottom() - 1.0f, maxSliderPos);
                const float bottom = juce::jlimit (trackF.getY() + 1.0f, trackF.getBottom() - 1.0f, minSliderPos);
                fillR = { trackF.getX() + 1.0f, top, juce::jmax (1.0f, trackF.getWidth() - 2.0f), juce::jmax (0.0f, bottom - top) };
            }
            else
            {
                const float left  = juce::jlimit (trackF.getX() + 1.0f, trackF.getRight() - 1.0f, minSliderPos);
                const float right = juce::jlimit (trackF.getX() + 1.0f, trackF.getRight() - 1.0f, maxSliderPos);
                fillR = { left, trackF.getY() + 1.0f, juce::jmax (0.0f, right - left), juce::jmax (1.0f, trackF.getHeight() - 2.0f) };
            }
        }
        else
        {
            if (isVertical)
            {
                const float fillTop = juce::jlimit (trackF.getY() + 1.0f, trackF.getBottom() - 1.0f, sliderPos);
                fillR = { trackF.getX() + 1.0f, fillTop, juce::jmax (1.0f, trackF.getWidth() - 2.0f), juce::jmax (0.0f, (trackF.getBottom() - 1.0f) - fillTop) };
            }
            else
            {
                const float fillRight = juce::jlimit (trackF.getX() + 1.0f, trackF.getRight() - 1.0f, sliderPos);
                fillR = { trackF.getX() + 1.0f, trackF.getY() + 1.0f, juce::jmax (0.0f, fillRight - (trackF.getX() + 1.0f)), juce::jmax (1.0f, trackF.getHeight() - 2.0f) };
            }
        }

        if (fillR.getWidth() > 0.5f && fillR.getHeight() > 0.5f)
            PinkXP::Craft::drawContinuousBar (g, trackF, fillR, slider.isEnabled() ? PinkXP::sel : PinkXP::sel.withAlpha (0.45f), isVertical, false);

        // 赛博菱形发光推子（暗熏内核 + 双通道灯管边 + 炽热白芯菱形）
        const bool over = slider.isMouseOverOrDragging();
        const bool down = slider.isMouseButtonDown();
        const float half = juce::jlimit (5.5f, 7.2f, ((float) juce::jmin (w, h) - 2.0f) * 0.5f);

        auto drawNeonDiamond = [&] (float pos)
        {
            const float cx = isVertical ? ((float) x + (float) w * 0.5f)
                                        : juce::jlimit ((float) x + half, (float) (x + w) - half, pos);
            const float cy = isVertical ? juce::jlimit ((float) y + half, (float) (y + h) - half, pos)
                                        : ((float) y + (float) h * 0.5f);
            juce::Path diamond;
            diamond.startNewSubPath (cx, cy - half);
            diamond.lineTo (cx + half, cy);
            diamond.lineTo (cx, cy + half);
            diamond.lineTo (cx - half, cy);
            diamond.closeSubPath();

            if (! PinkXP::isGreenScreenBackdrop())
            {
                g.setColour (PinkXP::sel.withAlpha ((over || down) ? 0.36f : 0.22f));
                g.strokePath (diamond, juce::PathStrokeType (3.2f, juce::PathStrokeType::mitered));
            }
            g.setColour (PinkXP::content.interpolatedWith (juce::Colours::black, isDark ? 0.35f : 0.14f));
            g.fillPath (diamond);
            g.setColour (PinkXP::sel.interpolatedWith (juce::Colours::white, (over || down) ? 0.55f : 0.30f));
            g.strokePath (diamond, juce::PathStrokeType (1.25f, juce::PathStrokeType::mitered));

            const float ch = half * 0.42f;
            juce::Path core;
            core.startNewSubPath (cx, cy - ch);
            core.lineTo (cx + ch, cy);
            core.lineTo (cx, cy + ch);
            core.lineTo (cx - ch, cy);
            core.closeSubPath();
            g.setColour ((over || down)
                           ? PinkXP::accent2.interpolatedWith (juce::Colours::white, 0.55f)
                           : PinkXP::sel.interpolatedWith (juce::Colours::white, 0.45f));
            g.fillPath (core);
        };

        if (isTwoValue) { drawNeonDiamond (minSliderPos); drawNeonDiamond (maxSliderPos); }
        else            { drawNeonDiamond (sliderPos); }
        return;
    }

    // ---- CRT 终端（CRT Terminal）：[ ] 括号磷光轨道 + 0px 方形准星推子 ----
    {
        const bool isDark = PinkXP::face.getPerceivedBrightness() < 0.45f;
        const int trackThick = 6;
        const juce::Rectangle<int> track = isVertical
            ? juce::Rectangle<int> (x + (w - trackThick) / 2, y + 2, trackThick, juce::jmax (2, h - 4))
            : juce::Rectangle<int> (x + 2, y + (h - trackThick) / 2, juce::jmax (2, w - 4), trackThick);

        g.setColour (PinkXP::content.interpolatedWith (juce::Colours::black, isDark ? 0.22f : 0.06f));
        g.fillRect (track);
        g.setColour (PinkXP::sel.withAlpha (0.58f));
        g.drawRect (track, 1);

        // 终端两端 [ ] 括号端帽
        g.setColour (PinkXP::sel.withAlpha (0.88f));
        if (isVertical)
        {
            g.fillRect (track.getX() - 2, track.getY() - 1, track.getWidth() + 4, 1);
            g.fillRect (track.getX() - 2, track.getY() - 1, 1, 3);
            g.fillRect (track.getRight() + 1, track.getY() - 1, 1, 3);
            g.fillRect (track.getX() - 2, track.getBottom(), track.getWidth() + 4, 1);
            g.fillRect (track.getX() - 2, track.getBottom() - 2, 1, 3);
            g.fillRect (track.getRight() + 1, track.getBottom() - 2, 1, 3);
        }
        else
        {
            g.fillRect (track.getX() - 1, track.getY() - 2, 1, track.getHeight() + 4);
            g.fillRect (track.getX() - 1, track.getY() - 2, 3, 1);
            g.fillRect (track.getX() - 1, track.getBottom() + 1, 3, 1);
            g.fillRect (track.getRight(), track.getY() - 2, 1, track.getHeight() + 4);
            g.fillRect (track.getRight() - 2, track.getY() - 2, 3, 1);
            g.fillRect (track.getRight() - 2, track.getBottom() + 1, 3, 1);
        }

        const int inset = 1;
        juce::Rectangle<float> fillR;
        if (isTwoValue)
        {
            if (isVertical)
            {
                const float top    = juce::jlimit ((float) (track.getY() + inset), (float) (track.getBottom() - inset), maxSliderPos);
                const float bottom = juce::jlimit ((float) (track.getY() + inset), (float) (track.getBottom() - inset), minSliderPos);
                fillR = { (float) (track.getX() + inset), top, (float) juce::jmax (1, track.getWidth() - inset * 2), juce::jmax (0.0f, bottom - top) };
            }
            else
            {
                const float left  = juce::jlimit ((float) (track.getX() + inset), (float) (track.getRight() - inset), minSliderPos);
                const float right = juce::jlimit ((float) (track.getX() + inset), (float) (track.getRight() - inset), maxSliderPos);
                fillR = { left, (float) (track.getY() + inset), juce::jmax (0.0f, right - left), (float) juce::jmax (1, track.getHeight() - inset * 2) };
            }
        }
        else
        {
            if (isVertical)
            {
                const float fillTop = juce::jlimit ((float) (track.getY() + inset), (float) (track.getBottom() - inset), sliderPos);
                fillR = { (float) (track.getX() + inset), fillTop, (float) juce::jmax (1, track.getWidth() - inset * 2), juce::jmax (0.0f, (float) (track.getBottom() - inset) - fillTop) };
            }
            else
            {
                const float fillRight = juce::jlimit ((float) (track.getX() + inset), (float) (track.getRight() - inset), sliderPos);
                fillR = { (float) (track.getX() + inset), (float) (track.getY() + inset), juce::jmax (0.0f, fillRight - (float) (track.getX() + inset)), (float) juce::jmax (1, track.getHeight() - inset * 2) };
            }
        }

        if (fillR.getWidth() > 0.5f && fillR.getHeight() > 0.5f)
            PinkXP::Craft::drawContinuousBar (g, track.toFloat(), fillR, slider.isEnabled() ? PinkXP::sel : PinkXP::sel.withAlpha (0.45f), isVertical, false);

        const int thumbW = isVertical ? juce::jmin (w - 4, 15) : 11;
        const int thumbH = isVertical ? 11 : juce::jmin (h - 4, 15);
        const bool over  = slider.isMouseOverOrDragging();
        const bool down  = slider.isMouseButtonDown();
        const auto state = ! slider.isEnabled() ? PinkXP::ControlState::disabled
                         : down                 ? PinkXP::ControlState::pressed
                         : over                 ? PinkXP::ControlState::hover
                                                : PinkXP::ControlState::normal;

        auto drawCrtThumb = [&] (float pos)
        {
            const int tx = isVertical ? (x + (w - thumbW) / 2)
                                      : juce::jlimit (x, juce::jmax (x, x + w - thumbW), juce::roundToInt (pos) - thumbW / 2);
            const int ty = isVertical ? juce::jlimit (y, juce::jmax (y, y + h - thumbH), juce::roundToInt (pos) - thumbH / 2)
                                      : (y + (h - thumbH) / 2);
            const juce::Rectangle<int> thumb (tx, ty, thumbW, thumbH);
            PinkXP::Craft::drawControlChrome (g, thumb, PinkXP::btnFace, state, 0.0f);

            // 中心磷光 + 字准星刻点
            if (thumb.getWidth() >= 7 && thumb.getHeight() >= 7)
            {
                g.setColour ((over || down) ? PinkXP::sel.interpolatedWith (juce::Colours::white, 0.35f) : PinkXP::sel);
                g.fillRect (thumb.getCentreX() - 2, thumb.getCentreY(), 5, 1);
                g.fillRect (thumb.getCentreX(), thumb.getCentreY() - 2, 1, 5);
            }
        };

        if (isTwoValue) { drawCrtThumb (minSliderPos); drawCrtThumb (maxSliderPos); }
        else            { drawCrtThumb (sliderPos); }
    }
}

juce::Font PinkXPLookAndFeel::getLabelFont(juce::Label&)
{
    return PinkXP::getFont(11.0f, juce::Font::bold);
}

// ----------------------------------------------------------
// Label：与 LookAndFeel_V2::drawLabel 同构（字体同样取 getLabelFont —— 每次
//   绘制现取，自动跟随当前界面语言字体），只多一步：文本按界面语言翻译
//   （Label 内部仍保存英文源文案，比较 / 持久化逻辑不受影响）。
// ----------------------------------------------------------
void PinkXPLookAndFeel::drawLabel (juce::Graphics& g, juce::Label& label)
{
    const auto bgCol = label.findColour (juce::Label::backgroundColourId);
    if (! bgCol.isTransparent())
        g.fillAll (bgCol);

    juce::Colour outlineCol = juce::Colours::transparentBlack;
    if (! label.isBeingEdited())
    {
        const float alpha = label.isEnabled() ? 1.0f : 0.5f;
        const juce::String shown = y2k::tr (label.getText());

        const bool readout = PinkXP::Metal::enabled() && (bool) label.getProperties().getWithDefault ("y2k.toolbarReadout", false);
        const auto justification = readout ? juce::Justification (juce::Justification::centred) : label.getJustificationType();
        const auto ink = readout ? PinkXP::Metal::drawReadout (g, label.getLocalBounds())
                                 : label.findColour (juce::Label::textColourId);
        g.setColour (ink.withMultipliedAlpha (alpha));

        const auto textArea = readout
            ? label.getLocalBounds().reduced (PinkXP::Metal::readoutInset (label.getHeight()), 0)
            : getLabelBorderSize (label).subtractedFrom (label.getLocalBounds());

        // 字号上限：行高明显超过标签可用高度时收回来（高行框字体在窄条里会溢出）。
        //   +1 容差：像素复古 11pt→16.5px 落在 16px 标签里保持旧观感，不触发收缩。
        const bool combo = dynamic_cast<juce::ComboBox*> (label.getParentComponent()) != nullptr;
        const bool useControlFace = combo || (bool) label.getProperties().getWithDefault ("y2k.controlLabelFont", false);
        const auto baseFont = [&]
        {
            if (readout) return PinkXP::Metal::readoutFont (shown, label.getHeight());
            auto font = getLabelFont (label);
            if (useControlFace)
                font = PinkXP::Metal::enabled() && ! PinkXP::requiresLanguageFont (shown)
                         ? PinkXP::captionFont (shown, 10.5f) : PinkXP::controlLabelFont (shown, font);
            return PinkXP::fitFontToHeight (font, (float) textArea.getHeight() + 1.f);
        }();

        // 只有"含装饰符号"的文本才走 run 化绘制（CJK + 符号混排时符号换英文
        //   字体，CJK 留中文字体）；其余文本保持 drawFittedText 的原有缩放 /
        //   多行行为，避免影响既有布局。
        const auto runs = PinkXP::SymbolGlyphs::splitRuns (shown);
        const bool needsRunLayout = runs.size() > 1 || (runs.size() == 1 && runs[0].symbol);

        if (needsRunLayout && ! shown.containsChar ('\n'))
        {
            auto fitFont = baseFont;
            const float measuredW = PinkXP::SymbolGlyphs::getTextWidth (shown, fitFont);
            if (measuredW > (float) textArea.getWidth() && textArea.getWidth() > 0 && measuredW > 1.0f)
                fitFont.setHeight (juce::jmax (7.0f, fitFont.getHeight() * (float) textArea.getWidth() / measuredW));
            PinkXP::SymbolGlyphs::drawText (g, shown, textArea, justification, fitFont);
        }
        else
        {
            const juce::Font font (PinkXP::SymbolGlyphs::rebase (baseFont, shown));
            g.setFont (font);

            // 单行 + 垂直居中：先按字形带做光学修正（跨字体一致），
            //   多行 / 顶底对齐保持 drawFittedText 的原行为
            auto drawArea = textArea.toFloat();
            if (! shown.containsChar ('\n')
                && (label.getJustificationType().getOnlyVerticalFlags()
                        & juce::Justification::verticallyCentred) != 0)
                drawArea.translate (0.0f, PinkXP::opticalNudge (font));

            g.drawFittedText (shown, drawArea.toNearestInt(), justification,
                              readout ? 1 : juce::jmax (1, (int) ((float) textArea.getHeight() / font.getHeight())),
                              label.getMinimumHorizontalScale());
        }

        outlineCol = label.findColour (juce::Label::outlineColourId).withMultipliedAlpha (alpha);
    }
    else if (label.isEnabled())
    {
        outlineCol = label.findColour (juce::Label::outlineColourId);
    }

    if (! outlineCol.isTransparent())
        PinkXP::fillRectOutline1Px (g, label.getLocalBounds(), outlineCol);
}

void PinkXPLookAndFeel::drawComboBoxTextWhenNothingSelected (juce::Graphics& g, juce::ComboBox& box,
                                                              juce::Label& label)
{
    g.setColour (findColour (juce::ComboBox::textColourId).withMultipliedAlpha (0.5f));

    const juce::String shown = y2k::tr (box.getTextWhenNothingSelected());
    const auto textArea = getLabelBorderSize (label).subtractedFrom (label.getBounds());
    const auto baseFont = PinkXP::fitFontToHeight (
        PinkXP::controlLabelFont (shown, label.getLookAndFeel().getLabelFont (label)),
        (float) textArea.getHeight() + 1.0f);

    const auto runs = PinkXP::SymbolGlyphs::splitRuns (shown);
    const bool needsRunLayout = runs.size() > 1 || (runs.size() == 1 && runs[0].symbol);

    if (needsRunLayout && ! shown.containsChar ('\n'))
    {
        PinkXP::SymbolGlyphs::drawText (g, shown, textArea, label.getJustificationType(), baseFont);
        return;
    }

    const juce::Font font (PinkXP::SymbolGlyphs::rebase (baseFont, shown));
    g.setFont (font);

    auto drawArea = textArea.toFloat();
    if ((label.getJustificationType().getOnlyVerticalFlags()
            & juce::Justification::verticallyCentred) != 0)
        drawArea.translate (0.0f, PinkXP::opticalNudge (font));

    g.drawFittedText (shown, drawArea.toNearestInt(), label.getJustificationType(),
                      juce::jmax (1, (int) ((float) textArea.getHeight() / font.getHeight())),
                      label.getMinimumHorizontalScale());
}

juce::Label* PinkXPLookAndFeel::createSliderTextBox(juce::Slider& slider)
{
    auto* l = juce::LookAndFeel_V4::createSliderTextBox(slider);
    l->setFont(PinkXP::getFont(11.0f, juce::Font::plain));
    l->setColour(juce::Label::textColourId,       PinkXP::ink);
    l->setColour(juce::Label::backgroundColourId, PinkXP::btnFace);
    l->setColour(juce::Label::outlineColourId,    juce::Colours::transparentBlack);
    return l;
}

int PinkXPLookAndFeel::getPopupMenuBorderSize()
{
    return PinkXP::Liquid::enabled() ? juce::jmax (4, PinkXP::ui (5))
                                     : juce::LookAndFeel_V4::getPopupMenuBorderSize();
}

int PinkXPLookAndFeel::getMenuWindowFlags()
{
    return PinkXP::Liquid::enabled() ? 0 : juce::LookAndFeel_V4::getMenuWindowFlags();
}

void PinkXPLookAndFeel::drawPopupMenuBackground(juce::Graphics& g, int width, int height)
{
    // 诊断埋点（UIPOPUP）：菜单窗口的绘制（paint）被调起。距上一次绘制超过 2s
    //   视为"一个新菜单窗口的首帧绘制"—— 与 preparePopupMenuWindow 的时间差
    //   即"窗口 setVisible → 首帧真正画出"的延迟。hover 重绘不刷屏（间隔短）。
    {
        static double s_lastMenuPaintMs = 0.0;
        const double nowMs = juce::Time::getMillisecondCounterHiRes();
        if (nowMs - s_lastMenuPaintMs > 2000.0)
            Y2K_DIAG ("UIPOPUP", "menu first paint (drawPopupMenuBackground)");
        s_lastMenuPaintMs = nowMs;
    }

    const juce::Rectangle<int> bounds (0, 0, width, height);
    if (PinkXP::Liquid::enabled())
    {
        PinkXP::Liquid::drawPopupPanel (g, bounds, PinkXP::btnFace, PinkXP::accent2);
        return;
    }
    if (PinkXP::Paper::enabled())
    {
        PinkXP::Paper::drawControl (g, bounds, PinkXP::Paper::paper(), false, false);
        return;
    }
    if (PinkXP::Desktop::enabled())
    {
        const bool luna = PinkXP::Desktop::luna();
        const auto paper = PinkXP::Desktop::menuPaper();
        const auto outline = paper.interpolatedWith (luna ? PinkXP::chartAnchor : PinkXP::dark, .78f);
        g.fillAll (paper);
        g.setColour (outline);
        g.drawRect (bounds);
        g.setColour (luna ? outline.interpolatedWith (PinkXP::hl, .44f) : PinkXP::hl);
        g.drawRect (bounds.withTrimmedBottom (1).withTrimmedRight (1));
        g.setColour (PinkXP::shdw);
        g.drawRect (bounds.reduced (1));
        if (luna)
        {
            g.setColour (paper.interpolatedWith (PinkXP::btnFace, .68f));
            g.fillRect (bounds.reduced (3).withWidth (20));
        }
        return;
    }
    if (PinkXP::Millennium::enabled())
    {
        // A short menu is still a window. Paint its whole backing, including
        // the corners outside the bezel, before the native peer composites it.
        g.fillAll (PinkXP::btnFace);
        PinkXP::Millennium::drawFrame (g, bounds, PinkXP::btnFace, PinkXP::Millennium::Relief::raised);
        return;
    }
    PinkXP::drawRaised (g, bounds, PinkXP::btnFace);
}

void PinkXPLookAndFeel::drawScrollbar(juce::Graphics& g, juce::ScrollBar& bar,
                                      int x, int y, int width, int height,
                                      bool isScrollbarVertical,
                                      int thumbStartPosition, int thumbSize,
                                      bool isMouseOver, bool isMouseDown)
{
    juce::ignoreUnused (bar);

    const juce::Rectangle<int> track (x, y, width, height);
    if (track.isEmpty())
        return;

    if (PinkXP::Millennium::enabled())
    {
        const auto base = PinkXP::content.interpolatedWith (PinkXP::btnFace, .32f);
        g.setColour (base);
        g.fillRect (track);
        if (thumbSize <= 0) return;
        auto thumb = isScrollbarVertical ? track.withY (y+thumbStartPosition).withHeight (thumbSize)
                                         : track.withX (x+thumbStartPosition).withWidth (thumbSize);
        thumb = thumb.getIntersection (track);
        if (thumb.isEmpty()) return;
        const auto cap = PinkXP::Craft::readableAccentOn (isMouseOver || isMouseDown ? PinkXP::sel : PinkXP::btnFace,base,2.2f);
        PinkXP::Millennium::drawGrip (g, thumb, cap, isScrollbarVertical, isMouseDown);
        return;
    }
    const auto& tokens = PinkXP::getSkinTokens();

    // 轨道背景与边框
    if (tokens.frameStyle == PinkXP::FrameStyle::modernStudio
        || tokens.frameStyle == PinkXP::FrameStyle::chromaNone)
    {
        // 现代简约：干净极简轨道 + 纤细悬浮胶囊滑块
        const bool isDark = PinkXP::face.getPerceivedBrightness() < 0.45f;
        g.setColour (isDark ? PinkXP::content.interpolatedWith (juce::Colours::white, 0.03f)
                            : PinkXP::content.interpolatedWith (juce::Colours::black, 0.025f));
        g.fillRect (track);

        if (thumbSize <= 0)
            return;

        auto thumb = isScrollbarVertical
                       ? juce::Rectangle<int> (x, y + thumbStartPosition, width, thumbSize)
                       : juce::Rectangle<int> (x + thumbStartPosition, y, thumbSize, height);
        const float sidePad = (isMouseOver || isMouseDown) ? 1.5f : 2.25f;
        const auto tf = isScrollbarVertical
                          ? thumb.toFloat().reduced (juce::jmin (sidePad, (float) width * 0.28f), 1.0f)
                          : thumb.toFloat().reduced (1.0f, juce::jmin (sidePad, (float) height * 0.28f));
        if (tf.getWidth() < 1.5f || tf.getHeight() < 1.5f)
            return;

        const float rad = juce::jmin (tf.getWidth(), tf.getHeight()) * 0.5f;
        const auto pillCol = isMouseDown ? PinkXP::sel
                           : isMouseOver ? PinkXP::pink500.withAlpha (0.88f)
                                         : (isDark ? juce::Colours::white.withAlpha (0.24f)
                                                   : juce::Colours::black.withAlpha (0.22f));
        g.setColour (pillCol);
        g.fillRoundedRectangle (tf, rad);
        return;
    }

    g.setColour (PinkXP::content.darker (tokens.frameStyle == PinkXP::FrameStyle::neonTube ? 0.14f : 0.05f));
    g.fillRect (track);

    if (tokens.frameStyle == PinkXP::FrameStyle::pixelBevel || tokens.frameStyle == PinkXP::FrameStyle::machinedChrome)
        PinkXP::fillRectOutline1Px (g, track, PinkXP::ink.withAlpha (0.18f));
    else if (tokens.frameStyle == PinkXP::FrameStyle::crtPhosphor)
        PinkXP::fillRectOutline1Px (g, track, PinkXP::sel.withAlpha (0.48f));
    else if (tokens.frameStyle == PinkXP::FrameStyle::neonTube)
        PinkXP::fillRectOutline1Px (g, track, PinkXP::sel.withAlpha (0.34f));
    else if (tokens.frameStyle == PinkXP::FrameStyle::frostedGlass)
        PinkXP::fillRectOutline1Px (g, track, PinkXP::skinHairlineOn (PinkXP::content, 0.16f));

    if (thumbSize <= 0)
        return;

    auto thumb = isScrollbarVertical
                   ? juce::Rectangle<int> (x, y + thumbStartPosition, width, thumbSize)
                   : juce::Rectangle<int> (x + thumbStartPosition, y, thumbSize, height);

    thumb = thumb.reduced (1);
    if (thumb.isEmpty())
        return;

    const auto base = isMouseDown ? PinkXP::pink600
                     : isMouseOver ? PinkXP::pink500
                                   : PinkXP::pink400;

    switch (tokens.frameStyle)
    {
        case PinkXP::FrameStyle::modernStudio:
        case PinkXP::FrameStyle::chromaNone:
        {
            const auto tf = thumb.toFloat().reduced (1.0f);
            if (PinkXP::Paper::enabled())
            {
                g.setColour (base);
                g.fillRect (tf);
                return;
            }
            const float rad = juce::jmin (tf.getWidth(), tf.getHeight()) * 0.5f;
            g.setColour (base);
            g.fillRoundedRectangle (tf, rad);
            return;
        }

        case PinkXP::FrameStyle::frostedGlass:
        {
            const auto tf = thumb.toFloat().reduced (0.5f);
            const float rad = juce::jmin (tf.getWidth(), tf.getHeight()) * 0.5f;
            if (PinkXP::Liquid::enabled())
            {
                PinkXP::Liquid::drawSurface (g, tf, PinkXP::Liquid::Surface::bead, base, PinkXP::accent2, rad);
                return;
            }
            juce::ColourGradient body = isScrollbarVertical
                ? juce::ColourGradient (base.interpolatedWith (juce::Colours::white, 0.20f).withAlpha (0.92f), tf.getX(), 0.0f,
                                        base.interpolatedWith (juce::Colours::white, 0.24f).withAlpha (0.92f), tf.getRight(), 0.0f, false)
                : juce::ColourGradient (base.interpolatedWith (juce::Colours::white, 0.20f).withAlpha (0.92f), 0.0f, tf.getY(),
                                        base.interpolatedWith (juce::Colours::white, 0.24f).withAlpha (0.92f), 0.0f, tf.getBottom(), false);
            body.addColour (0.50, base.withAlpha (0.92f));
            g.setGradientFill (body);
            g.fillRoundedRectangle (tf, rad);

            auto sheen = isScrollbarVertical
                           ? tf.withWidth (tf.getWidth() * 0.46f)
                           : tf.withHeight (tf.getHeight() * 0.46f);
            juce::ColourGradient dome = isScrollbarVertical
                ? juce::ColourGradient (juce::Colours::white.withAlpha (0.44f), sheen.getX(), 0.0f,
                                        juce::Colours::white.withAlpha (0.04f), sheen.getRight(), 0.0f, false)
                : juce::ColourGradient (juce::Colours::white.withAlpha (0.44f), 0.0f, sheen.getY(),
                                        juce::Colours::white.withAlpha (0.04f), 0.0f, sheen.getBottom(), false);
            g.setGradientFill (dome);
            g.fillRoundedRectangle (sheen, rad * 0.72f);

            g.setColour (juce::Colours::white.withAlpha (isMouseOver || isMouseDown ? 0.72f : 0.55f));
            g.drawRoundedRectangle (tf.reduced (0.4f), rad, 0.95f);
            return;
        }

        case PinkXP::FrameStyle::neonTube:
        {
            // 霓虹：2px 科技棱角发光灯管滑块 + 炽热中心激光脊
            const auto tf = thumb.toFloat();
            const float rad = juce::jmin (2.0f, juce::jmin (tf.getWidth(), tf.getHeight()) * 0.35f);
            g.setColour (base.interpolatedWith (juce::Colours::black, 0.26f));
            g.fillRoundedRectangle (tf, rad);
            g.setColour (PinkXP::sel.withAlpha (isMouseDown || isMouseOver ? 0.96f : 0.78f));
            g.drawRoundedRectangle (tf.reduced (0.5f), rad, 1.0f);
            if (thumb.getWidth() >= 4 && thumb.getHeight() >= 4)
            {
                g.setColour (PinkXP::sel.interpolatedWith (juce::Colours::white, 0.52f));
                if (isScrollbarVertical)
                    g.fillRect (thumb.getCentreX(), thumb.getY() + 2, 1, thumb.getHeight() - 4);
                else
                    g.fillRect (thumb.getX() + 2, thumb.getCentreY(), thumb.getWidth() - 4, 1);
            }
            return;
        }

        case PinkXP::FrameStyle::crtPhosphor:
        {
            g.setColour (isMouseDown || isMouseOver ? PinkXP::sel : PinkXP::sel.withAlpha (0.76f));
            g.fillRect (thumb);
            g.setColour (juce::Colours::black.withAlpha (0.12f));
            for (int py = thumb.getY() + 1; py < thumb.getBottom(); py += 2)
                g.fillRect (thumb.getX(), py, thumb.getWidth(), 1);
            if (thumb.getWidth() >= 4 && thumb.getHeight() >= 4)
            {
                g.setColour (PinkXP::sel.interpolatedWith (juce::Colours::white, 0.40f));
                if (isScrollbarVertical)
                    g.fillRect (thumb.getX() + 1, thumb.getCentreY(), thumb.getWidth() - 2, 1);
                else
                    g.fillRect (thumb.getCentreX(), thumb.getY() + 1, 1, thumb.getHeight() - 2);
            }
            return;
        }

        case PinkXP::FrameStyle::machinedChrome:
        {
            const bool isDark = PinkXP::face.getPerceivedBrightness() < 0.45f;
            const auto tf = thumb.toFloat();
            // 4-Stop 拉丝铝滚条脊 + 1px 外切边 + 1px 内镜面高光 + 中心 3 条蚀刻防滑纹
            juce::ColourGradient grad = isScrollbarVertical
                ? juce::ColourGradient (base.interpolatedWith (juce::Colours::white, isDark ? 0.16f : 0.42f), tf.getX(), 0.0f,
                                        base.darker (0.24f), tf.getRight(), 0.0f, false)
                : juce::ColourGradient (base.interpolatedWith (juce::Colours::white, isDark ? 0.16f : 0.42f), 0.0f, tf.getY(),
                                        base.darker (0.24f), 0.0f, tf.getBottom(), false);
            grad.addColour (0.38, base.interpolatedWith (juce::Colours::white, isDark ? 0.24f : 0.30f));
            grad.addColour (0.44, base.darker (0.08f));
            g.setGradientFill (grad);
            g.fillRect (thumb);

            PinkXP::fillRectOutline1Px (g, thumb, isDark ? juce::Colours::black.withAlpha (0.85f) : PinkXP::dark);
            if (thumb.getWidth() >= 4 && thumb.getHeight() >= 4)
            {
                g.setColour (juce::Colours::white.withAlpha (isDark ? 0.30f : 0.58f));
                if (isScrollbarVertical)
                    g.fillRect (thumb.getX() + 1, thumb.getY() + 1, 1, thumb.getHeight() - 2);
                else
                    g.fillRect (thumb.getX() + 1, thumb.getY() + 1, thumb.getWidth() - 2, 1);
            }

            // 中心 3 条 CNC 蚀刻防滑握纹
            const int longSide = isScrollbarVertical ? thumb.getHeight() : thumb.getWidth();
            const int shortSide = isScrollbarVertical ? thumb.getWidth() : thumb.getHeight();
            if (longSide >= 20 && shortSide >= 6)
            {
                for (int k = -1; k <= 1; ++k)
                {
                    if (isScrollbarVertical)
                    {
                        const int gy = thumb.getCentreY() + k * 3;
                        g.setColour (juce::Colours::black.withAlpha (0.42f));
                        g.fillRect (thumb.getX() + 2, gy, thumb.getWidth() - 4, 1);
                        g.setColour (juce::Colours::white.withAlpha (0.36f));
                        g.fillRect (thumb.getX() + 2, gy + 1, thumb.getWidth() - 4, 1);
                    }
                    else
                    {
                        const int gx = thumb.getCentreX() + k * 3;
                        g.setColour (juce::Colours::black.withAlpha (0.42f));
                        g.fillRect (gx, thumb.getY() + 2, 1, thumb.getHeight() - 4);
                        g.setColour (juce::Colours::white.withAlpha (0.36f));
                        g.fillRect (gx + 1, thumb.getY() + 2, 1, thumb.getHeight() - 4);
                    }
                }
            }
            return;
        }

        case PinkXP::FrameStyle::pixelBevel:
        default:
        {
            g.setColour (base);
            g.fillRect (thumb);
            PinkXP::fillRectOutline1Px (g, thumb, PinkXP::ink.withAlpha (0.55f));
            g.setColour (PinkXP::hl.withAlpha (0.75f));
            if (isScrollbarVertical)
                g.fillRect (thumb.getX() + 1, thumb.getY() + 1, thumb.getWidth() - 2, 1);
            else
                g.fillRect (thumb.getX() + 1, thumb.getY() + 1, 1, thumb.getHeight() - 2);
            return;
        }
    }
}

void PinkXPLookAndFeel::drawScrollbarButton (juce::Graphics& g, juce::ScrollBar& bar,
                                             int width, int height, int buttonDirection,
                                             bool isScrollbarVertical,
                                             bool shouldDrawButtonAsHighlighted,
                                             bool shouldDrawButtonAsDown)
{
    juce::ignoreUnused (bar, isScrollbarVertical);

    const juce::Rectangle<int> r (0, 0, width, height);
    if (r.isEmpty())
        return;

    const auto& tokens = PinkXP::getSkinTokens();
    const auto state = shouldDrawButtonAsDown        ? PinkXP::ControlState::pressed
                     : shouldDrawButtonAsHighlighted ? PinkXP::ControlState::hover
                                                     : PinkXP::ControlState::normal;
    const auto fill  = shouldDrawButtonAsDown ? PinkXP::pink300 : PinkXP::btnFace;

    if (PinkXP::Millennium::enabled())
    {
        using Icon = PinkXP::Millennium::Glyph;
        constexpr Icon directions[] { Icon::up, Icon::next, Icon::down, Icon::previous };
        PinkXP::Craft::drawControlChrome (g,r,fill,state);
        const auto fg = PinkXP::readableInkOn (fill);
        return PinkXP::Millennium::drawGlyph (g,r.reduced (2),directions[buttonDirection & 3],fg,fg);
    }
    if (tokens.frameStyle == PinkXP::FrameStyle::modernStudio
        || tokens.frameStyle == PinkXP::FrameStyle::chromaNone)
    {
        const bool isDark = PinkXP::face.getPerceivedBrightness() < 0.45f;
        g.setColour (isDark ? PinkXP::content.interpolatedWith (juce::Colours::white, 0.03f)
                            : PinkXP::content.interpolatedWith (juce::Colours::black, 0.025f));
        g.fillRect (r);
        if (shouldDrawButtonAsDown || shouldDrawButtonAsHighlighted)
        {
            g.setColour (shouldDrawButtonAsDown
                           ? PinkXP::sel.withAlpha (0.22f)
                           : (isDark ? juce::Colours::white.withAlpha (0.09f) : juce::Colours::black.withAlpha (0.07f)));
            g.fillRoundedRectangle (r.reduced (1).toFloat(), 2.5f);
        }
    }
    else if (tokens.frameStyle == PinkXP::FrameStyle::pixelBevel)
    {
        g.setColour (shouldDrawButtonAsDown        ? PinkXP::pink300
                   : shouldDrawButtonAsHighlighted ? PinkXP::btnFace.brighter (0.06f)
                                                   : PinkXP::btnFace);
        g.fillRect (r);
        g.setColour (PinkXP::ink.withAlpha (0.35f));
        g.drawRect (r, 1);
    }
    else
    {
        const float btnRad = tokens.pixelSnapped                              ? 0.0f
                           : (tokens.frameStyle == PinkXP::FrameStyle::frostedGlass) ? 3.5f
                           : (tokens.frameStyle == PinkXP::FrameStyle::neonTube)     ? 2.0f
                                                                                     : 2.5f;
        PinkXP::Craft::drawControlChrome (g, r, fill, state, btnRad);
    }

    const float cx = (float) r.getCentreX();
    const float cy = (float) r.getCentreY();
    const float t  = juce::jlimit (2.0f, 4.5f, (float) juce::jmin (width, height) * 0.28f);

    const auto arrowCol = (tokens.frameStyle == PinkXP::FrameStyle::crtPhosphor)
                            ? PinkXP::sel
                        : (tokens.frameStyle == PinkXP::FrameStyle::neonTube
                           && (shouldDrawButtonAsDown || shouldDrawButtonAsHighlighted))
                            ? PinkXP::sel.interpolatedWith (juce::Colours::white, 0.35f)
                            : PinkXP::ink.withAlpha (0.85f);
    g.setColour (arrowCol);

    if (tokens.frameStyle == PinkXP::FrameStyle::modernStudio
        || tokens.frameStyle == PinkXP::FrameStyle::frostedGlass
        || tokens.frameStyle == PinkXP::FrameStyle::chromaNone)
    {
        juce::Path chev;
        switch (buttonDirection)
        {
            case 0:  chev.startNewSubPath (cx - t, cy + t * 0.5f); chev.lineTo (cx, cy - t * 0.6f); chev.lineTo (cx + t, cy + t * 0.5f); break;
            case 1:  chev.startNewSubPath (cx - t * 0.5f, cy - t); chev.lineTo (cx + t * 0.6f, cy); chev.lineTo (cx - t * 0.5f, cy + t); break;
            case 2:  chev.startNewSubPath (cx - t, cy - t * 0.5f); chev.lineTo (cx, cy + t * 0.6f); chev.lineTo (cx + t, cy - t * 0.5f); break;
            default: chev.startNewSubPath (cx + t * 0.5f, cy - t); chev.lineTo (cx - t * 0.6f, cy); chev.lineTo (cx + t * 0.5f, cy + t); break;
        }
        g.strokePath (chev, juce::PathStrokeType (1.4f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        return;
    }

    juce::Path tri;
    switch (buttonDirection)
    {
        case 0:  tri.addTriangle (cx, cy - t, cx - t, cy + t, cx + t, cy + t); break;
        case 1:  tri.addTriangle (cx + t, cy, cx - t, cy - t, cx - t, cy + t); break;
        case 2:  tri.addTriangle (cx, cy + t, cx - t, cy - t, cx + t, cy - t); break;
        default: tri.addTriangle (cx - t, cy, cx + t, cy - t, cx + t, cy + t); break;
    }
    g.fillPath (tri);
}

static juce::Font popupLabelFont (const juce::String& shown, float height = 12.f)
{
    return PinkXP::controlLabelFont (shown, PinkXP::SymbolGlyphs::getFont (shown, height, juce::Font::bold));
}

void PinkXPLookAndFeel::drawPopupMenuItem(juce::Graphics& g, const juce::Rectangle<int>& area,
                                          bool isSeparator, bool isActive, bool isHighlighted,
                                          bool isTicked, bool hasSubMenu,
                                          const juce::String& text, const juce::String& /*shortcutKeyText*/,
                                          const juce::Drawable* icon, const juce::Colour* /*textColour*/)
{
    const auto& tokens = PinkXP::getSkinTokens();

    if (isSeparator && PinkXP::Millennium::enabled())
        return PinkXP::Millennium::drawDivider (g, area.reduced (7,0).withY (area.getCentreY()).withHeight (2), PinkXP::btnFace);
    if (isSeparator)
    {
        switch (tokens.frameStyle)
        {
            case PinkXP::FrameStyle::pixelBevel:
                g.setColour (PinkXP::shdw);
                g.fillRect (area.getX() + 6, area.getCentreY(), area.getWidth() - 12, 1);
                g.setColour (PinkXP::hl);
                g.fillRect (area.getX() + 6, area.getCentreY() + 1, area.getWidth() - 12, 1);
                break;

            case PinkXP::FrameStyle::machinedChrome:
                g.setColour (PinkXP::dark.withAlpha (0.45f));
                g.fillRect (area.getX() + 6, area.getCentreY(), area.getWidth() - 12, 1);
                g.setColour (juce::Colours::white.withAlpha (0.45f));
                g.fillRect (area.getX() + 6, area.getCentreY() + 1, area.getWidth() - 12, 1);
                break;

            case PinkXP::FrameStyle::neonTube:
                g.setColour (PinkXP::sel.withAlpha (0.45f));
                g.fillRect (area.getX() + 6, area.getCentreY(), area.getWidth() - 12, 1);
                break;

            case PinkXP::FrameStyle::crtPhosphor:
                g.setColour (PinkXP::sel.withAlpha (0.55f));
                for (int px = area.getX() + 6; px < area.getRight() - 6; px += 4)
                    g.fillRect (px, area.getCentreY(), 2, 1);
                break;

            default:
                g.setColour (PinkXP::skinHairlineOn (PinkXP::btnFace, 0.16f));
                g.fillRect (area.getX() + 8, area.getCentreY(), area.getWidth() - 16, 1);
                break;
        }
        return;
    }

    if (PinkXP::Paper::enabled())
    {
        const bool hot = isHighlighted && isActive;
        if (hot)
        {
            const auto field = area.reduced (2, 1);
            g.setColour (PinkXP::sel);
            g.fillRect (field);
            g.setColour (PinkXP::Craft::readableAccentOn (PinkXP::Paper::accent(), PinkXP::sel, 2.4f));
            g.fillRect (field.withWidth (PinkXP::ui (3)));
        }
        g.setColour ((hot ? PinkXP::readableInkOn (PinkXP::sel) : PinkXP::Paper::textColour())
                        .withAlpha (isActive ? 1.f : .45f));
    }
    else if (PinkXP::Desktop::enabled())
    {
        if (isHighlighted && isActive)
        {
            g.setColour (PinkXP::Desktop::menuHighlight());
            g.fillRect (area);
            g.setColour (PinkXP::readableInkOn (PinkXP::Desktop::menuHighlight()));
        }
        else
            g.setColour (PinkXP::readableInkOn (PinkXP::Desktop::menuPaper()).withAlpha (isActive ? 1.f : .45f));
    }
    else if (PinkXP::Millennium::enabled() && isHighlighted && isActive)
    {
        PinkXP::Millennium::drawKey (g, area.reduced (2, 1), PinkXP::sel, PinkXP::Millennium::Relief::pressed);
        g.setColour (PinkXP::readableInkOn (PinkXP::sel, 5.f));
    }
    else if (isHighlighted && isActive)
    {
        switch (tokens.frameStyle)
        {
            case PinkXP::FrameStyle::modernStudio:
            case PinkXP::FrameStyle::chromaNone:
                g.setColour (PinkXP::sel);
                g.fillRoundedRectangle (area.reduced (3, 1).toFloat(), 3.5f);
                g.setColour (PinkXP::selInk);
                break;

            case PinkXP::FrameStyle::frostedGlass:
            {
                const auto rf = area.reduced (3, 1).toFloat();
                if (PinkXP::Liquid::enabled())
                {
                    PinkXP::Liquid::drawSurface (g, rf, PinkXP::Liquid::Surface::key,
                                                PinkXP::sel, PinkXP::accent2, rf.getHeight() * .44f);
                    g.setColour (PinkXP::selInk);
                    break;
                }
                g.setColour (PinkXP::sel);
                g.fillRoundedRectangle (rf, 4.5f);
                const auto dome = rf.withHeight (rf.getHeight() * 0.44f);
                juce::ColourGradient dg (juce::Colours::white.withAlpha (0.28f), 0.0f, dome.getY(),
                                         juce::Colours::white.withAlpha (0.04f), 0.0f, dome.getBottom(), false);
                g.setGradientFill (dg);
                g.fillRoundedRectangle (dome, 3.5f);
                g.setColour (juce::Colours::white.withAlpha (0.45f));
                g.fillRect (rf.getX() + 3.0f, rf.getY() + 0.5f, juce::jmax (1.0f, rf.getWidth() - 6.0f), 1.0f);
                g.setColour (PinkXP::selInk);
                break;
            }

            case PinkXP::FrameStyle::machinedChrome:
            {
                juce::ColourGradient grad (PinkXP::sel.interpolatedWith (juce::Colours::white, 0.25f),
                                           0.0f, (float) area.getY(),
                                           PinkXP::sel.darker (0.12f),
                                           0.0f, (float) area.getBottom(), false);
                g.setGradientFill (grad);
                g.fillRect (area.reduced (2, 0));
                g.setColour (PinkXP::selInk);
                break;
            }

            case PinkXP::FrameStyle::neonTube:
            {
                const auto hi = area.reduced (2, 1);
                g.setColour (PinkXP::sel.withAlpha (0.88f));
                g.fillRoundedRectangle (hi.toFloat(), 2.0f);
                g.setColour (PinkXP::sel.interpolatedWith (juce::Colours::white, 0.55f));
                g.fillRect (hi.getX(), hi.getY(), 2, hi.getHeight());
                g.setColour (PinkXP::selInk);
                break;
            }

            case PinkXP::FrameStyle::crtPhosphor:
                g.setColour (PinkXP::sel);
                g.fillRect (area);
                g.setColour (juce::Colours::black.withAlpha (0.08f));
                for (int sy = area.getY() + 1; sy < area.getBottom(); sy += 2)
                    g.fillRect (area.getX(), sy, area.getWidth(), 1);
                g.setColour (PinkXP::selInk);
                break;

            case PinkXP::FrameStyle::pixelBevel:
            default:
                g.setColour (PinkXP::sel);
                g.fillRect (area);
                g.setColour (PinkXP::selInk);
                break;
        }
    }
    else
    {
        g.setColour (isActive ? PinkXP::ink : PinkXP::ink.withAlpha (0.45f));
    }

    const juce::String shown = y2k::tr (text);

    auto textArea = area.reduced(8, 0);
    // Reserve the same slot for actions and checks. A checked action must
    // remain recognisable as selected in every palette, including disabled rows.
    using namespace PinkXP::Millennium;
    const bool hot = isHighlighted && isActive;
    const auto base = PinkXP::Desktop::enabled()
        ? (hot ? PinkXP::Desktop::menuHighlight() : PinkXP::Desktop::menuPaper())
        : hot ? PinkXP::sel : PinkXP::Paper::enabled() ? PinkXP::Paper::paper() : PinkXP::btnFace;
    const float opacity = isActive ? 1.f : .45f;
    const auto fg = PinkXP::readableInkOn (base, 5.f).withMultipliedAlpha (opacity);
    const auto detail = PinkXP::Craft::readableAccentOn (PinkXP::accent2, base, 4.f)
                            .withMultipliedAlpha (opacity);
    const auto slot = textArea.removeFromLeft (14);
    const auto iconArea = slot.withSizeKeepingCentre (12, 12).translated (-2, 0);
    if (isTicked)
        drawGlyph (g, iconArea, Glyph::tick, fg, detail);
    else if (const auto* symbol = dynamic_cast<const MenuGlyph*> (icon))
        drawGlyph (g, iconArea, symbol->symbol, fg, detail, symbol->edge);
    else if (icon != nullptr)
        icon->drawWithin (g, iconArea.toFloat(), juce::RectanglePlacement::centred, opacity);
    if (hasSubMenu)
    {
        auto arrow = textArea.removeFromRight (12);
        drawGlyph (g, arrow.withSizeKeepingCentre (10, 10), Glyph::next, fg, detail);
    }
    if (PinkXP::Millennium::enabled()) g.setColour (fg);
    PinkXP::SymbolGlyphs::drawText (g, shown, textArea, juce::Justification::centredLeft, popupLabelFont (shown));
}

juce::Font PinkXPLookAndFeel::getPopupMenuFont()
{
    return PinkXP::getFont(12.0f, juce::Font::bold);
}

// 全局字体兜底：任何通过 LookAndFeel 请求 Typeface 的控件都优先使用 PinkXP
// 当前激活的自定义字体（Silkscreen）。这能覆盖未显式 setFont 的组件路径，
// 避免"局部生效、整体回退系统字体"的混用风格。Windows / macOS 均受益。
juce::Typeface::Ptr PinkXPLookAndFeel::getTypefaceForFont (const juce::Font& f)
{
    const auto name = f.getTypefaceName();
    const bool isPlaceholder = name.isEmpty()
                            || name == juce::Font::getDefaultSansSerifFontName()
                            || name == juce::Font::getSystemUIFontName()
                            || name == juce::Font::getDefaultSerifFontName()
                            || name == juce::Font::getDefaultMonospacedFontName();
    if (! isPlaceholder)
        return juce::LookAndFeel_V4::getTypefaceForFont (f);

    // 使用已缓存的 Typeface 而非每次调用 loadActiveTypeface()。
    // loadActiveTypeface() 内部会创建 SharedResourcePointer<Direct2DFactories>，
    // 每次调用开销大且在 DWrite 未就绪时可能崩溃。
    if (PinkXP::instanceStyle().typeface != nullptr)
        return PinkXP::instanceStyle().typeface;
    return juce::LookAndFeel_V4::getTypefaceForFont (f);
}

// Popup 菜单条目理想尺寸：
//   drawPopupMenuItem 中 textArea 的左右内边距为：
//     - area.reduced(8, 0) 左右各 8px
//     - textArea.removeFromLeft(14) 再吃掉 14px（tick / icon 占位）
//     - 右侧若 hasSubMenu 还会 removeFromRight(12)
//   所以这里预留 8 + 14 + 8(右侧余量) = 30px 给 padding，并用
//   getPopupMenuFont() 的实际宽度测量文字像素宽，再 +2 作为小量余量。
void PinkXPLookAndFeel::getIdealPopupMenuItemSize(const juce::String& text, bool isSeparator,
                                                  int standardMenuItemHeight,
                                                  int& idealWidth, int& idealHeight)
{
    if (isSeparator)
    {
        idealWidth  = 50;
        idealHeight = (standardMenuItemHeight > 0 ? standardMenuItemHeight : 10) / 10 + 4;
        return;
    }

    // 测量与 drawPopupMenuItem 同一套"按文本选字体 + run 化"
    const auto shown    = y2k::tr (text);
    const auto font     = popupLabelFont (shown);
    const int  textPx   = (int) std::ceil (PinkXP::SymbolGlyphs::getTextWidth (shown, font));
    constexpr int hPad  = 8 + 14 + 12 + 8; // action slot, submenu arrow and margins

    idealWidth  = textPx + hPad + 2;
    idealHeight = (standardMenuItemHeight > 0)
                      ? standardMenuItemHeight
                      : juce::roundToInt (font.getHeight() * 1.3f) + (PinkXP::Millennium::enabled() ? 4 : 0);
}

void PinkXPLookAndFeel::drawPopupMenuSectionHeader (juce::Graphics& g,
                                                    const juce::Rectangle<int>& area,
                                                    const juce::String& sectionName)
{
    const auto shown = y2k::tr (sectionName);
    const auto font  = popupLabelFont (shown, 10.5f);
    const auto bg    = PinkXP::Desktop::enabled() ? PinkXP::Desktop::menuPaper() : PinkXP::btnFace;
    const auto ink   = PinkXP::readableInkOn (bg).withAlpha (0.62f);

    auto r = area.reduced (8, 0);
    g.setColour (ink);
    PinkXP::SymbolGlyphs::drawText (g, shown, r, juce::Justification::centredLeft, font);

    const auto lineCol = PinkXP::skinHairlineOn (bg, 0.22f);
    g.setColour (lineCol);
    g.fillRect (area.getX() + 6, area.getBottom() - 1, juce::jmax (0, area.getWidth() - 12), 1);
}

// ==========================================================
// ComboBox —— Pink XP 像素风
//   · 整体框体沿用 drawRaised（按下时 drawPressed），与按钮/面板风格一致
//   · 右侧 buttonArea 单独画一条像素竖分隔线 + 像素 "▼" 箭头
//   · 字体与 Label 同步，使用 PinkXP::getFont（11.5pt）
// ==========================================================
void PinkXPLookAndFeel::drawComboBox(juce::Graphics& g, int width, int height,
                                     bool isButtonDown,
                                     int buttonX, int buttonY, int buttonW, int buttonH,
                                     juce::ComboBox& box)
{
    juce::ignoreUnused(buttonY, buttonW, buttonH);

    const juce::Rectangle<int> bounds(0, 0, width, height);
    const auto& tokens = PinkXP::getSkinTokens();
    const bool active  = isButtonDown || box.isPopupActive();

    // 1) Use the same cap as other controls, including the two desktop variants.
    if (PinkXP::Desktop::enabled())
        PinkXP::Desktop::drawControl (g, bounds, PinkXP::btnFace, active, box.isMouseOver());
    else if (tokens.frameStyle == PinkXP::FrameStyle::pixelBevel)
    {
        if (active)
            PinkXP::drawPressed(g, bounds, PinkXP::pink100);
        else
            PinkXP::drawRaised(g, bounds, PinkXP::btnFace);
    }
    else
    {
        const auto state = ! box.isEnabled()   ? PinkXP::ControlState::disabled
                         : active              ? PinkXP::ControlState::pressed
                         : box.isMouseOver()   ? PinkXP::ControlState::hover
                                               : PinkXP::ControlState::normal;
        PinkXP::Craft::drawControlChrome (g, bounds, active ? PinkXP::pink100 : PinkXP::btnFace, state);
    }

    // 2) 右侧箭头区分隔线
    if (PinkXP::Millennium::enabled())
    {
        using namespace PinkXP::Millennium;
        const auto base = active ? PinkXP::pink100 : PinkXP::btnFace;
        const auto fg = PinkXP::readableInkOn (base).withMultipliedAlpha (box.isEnabled() ? 1.f : .4f);
        const int left = juce::jlimit (0, width, buttonX);
        if (left > 2) drawDivider (g, {left,4,2,height-8}, base);
        const int side = juce::jmin (PinkXP::ui (10),width-left-3,height-3);
        if (side >= 3)
            drawGlyph (g,bounds.withLeft (left).withSizeKeepingCentre (side,side),
                       box.isPopupActive() ? Glyph::up : Glyph::down,fg,fg);
        return;
    }
    if (buttonX > 2)
    {
        switch (tokens.frameStyle)
        {
            case PinkXP::FrameStyle::pixelBevel:
                g.setColour (PinkXP::shdw);
                g.fillRect (buttonX, 2, 1, height - 4);
                g.setColour (PinkXP::hl);
                g.fillRect (buttonX + 1, 2, 1, height - 4);
                break;

            case PinkXP::FrameStyle::machinedChrome:
                g.setColour (PinkXP::dark.withAlpha (0.55f));
                g.fillRect (buttonX, 2, 1, height - 4);
                g.setColour (juce::Colours::white.withAlpha (0.45f));
                g.fillRect (buttonX + 1, 2, 1, height - 4);
                break;

            case PinkXP::FrameStyle::frostedGlass:
                g.setColour (PinkXP::dark.withAlpha (0.18f));
                g.fillRect (buttonX, 4, 1, juce::jmax (2, height - 8));
                g.setColour (juce::Colours::white.withAlpha (0.32f));
                g.fillRect (buttonX + 1, 4, 1, juce::jmax (2, height - 8));
                break;

            case PinkXP::FrameStyle::neonTube:
                g.setColour (PinkXP::sel.withAlpha (0.60f));
                g.fillRect (buttonX, 3, 1, height - 6);
                break;

            case PinkXP::FrameStyle::crtPhosphor:
                g.setColour (PinkXP::sel.withAlpha (0.65f));
                g.fillRect (buttonX, 2, 1, height - 4);
                break;

            default:
                g.setColour (PinkXP::skinHairlineOn (PinkXP::btnFace, 0.14f));
                g.fillRect (buttonX, 5, 1, juce::jmax (2, height - 10));
                break;
        }
    }

    // 3) 下拉指示箭头：Pixel XP & CRT 走 7x4 像素阶梯三角；其余风格走精致矢量 V 形箭头
    const auto arrowCol = box.findColour (juce::ComboBox::arrowColourId)
                             .withAlpha (box.isEnabled() ? 1.0f : 0.4f);
    g.setColour (arrowCol);

    if (tokens.pixelSnapped)
    {
        const int arrowW = 7;
        const int arrowH = 4;
        const int ax = buttonX + (width - buttonX - arrowW) / 2;
        const int ay = (height - arrowH) / 2 + (isButtonDown ? 1 : 0);
        g.fillRect (ax,     ay,     arrowW,     1);
        g.fillRect (ax + 1, ay + 1, arrowW - 2, 1);
        g.fillRect (ax + 2, ay + 2, arrowW - 4, 1);
        g.fillRect (ax + 3, ay + 3, 1,          1);
    }
    else
    {
        const float cx = (float) buttonX + (float) (width - buttonX) * 0.5f;
        const float cy = (float) height * 0.5f + (isButtonDown ? 0.5f : 0.0f);
        const float hw = 3.5f;
        const float hh = 2.0f;
        juce::Path chev;
        chev.startNewSubPath (cx - hw, cy - hh);
        chev.lineTo (cx, cy + hh);
        chev.lineTo (cx + hw, cy - hh);
        if (tokens.frameStyle == PinkXP::FrameStyle::machinedChrome)
        {
            // 机加工金属蚀刻箭头：先叠 1px 淡镜面微高光，再画锐利箭头
            g.setColour (juce::Colours::white.withAlpha (0.35f));
            g.strokePath (chev, juce::PathStrokeType (1.55f, juce::PathStrokeType::mitered, juce::PathStrokeType::butt),
                          juce::AffineTransform::translation (0.0f, 1.0f));
            g.setColour (arrowCol);
            g.strokePath (chev, juce::PathStrokeType (1.55f, juce::PathStrokeType::mitered, juce::PathStrokeType::butt));
        }
        else if (tokens.frameStyle == PinkXP::FrameStyle::neonTube)
        {
            if (! PinkXP::isGreenScreenBackdrop())
            {
                g.setColour (PinkXP::sel.withAlpha (0.34f));
                g.strokePath (chev, juce::PathStrokeType (3.0f, juce::PathStrokeType::mitered, juce::PathStrokeType::butt));
            }
            g.setColour (arrowCol);
            g.strokePath (chev, juce::PathStrokeType (1.55f, juce::PathStrokeType::mitered, juce::PathStrokeType::butt));
        }
        else
        {
            g.strokePath (chev, juce::PathStrokeType (1.55f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        }
    }
}

juce::Font PinkXPLookAndFeel::getComboBoxFont(juce::ComboBox&)
{
    return PinkXP::getFont(11.5f, juce::Font::bold);
}

void PinkXPLookAndFeel::positionComboBoxText(juce::ComboBox& box, juce::Label& label)
{
    // 让文本留出右侧箭头按钮宽度（与 LookAndFeel_V4 保持一致的布局，但加一点 padding）
    const int arrowButtonW = juce::jmin(20, box.getHeight());
    label.setBounds(4, 1,
                    box.getWidth() - arrowButtonW - 4,
                    box.getHeight() - 2);
    label.setFont(getComboBoxFont(box));
    label.setColour(juce::Label::textColourId,
                    box.findColour(juce::ComboBox::textColourId));
}

juce::PopupMenu::Options PinkXP::withFullScreenMenuArea (juce::PopupMenu::Options options,
                                                          juce::Component& anchor)
{
    // 需要放宽菜单允许区域的三种场景（默认区域 = display->userArea）：
    //   1) stick 驻留态（Windows）：AppBar 把条带从 userArea 挖掉，控件位于
    //      条带内（userArea 之外），默认 clamp 会把菜单整体推到条带上方；
    //   2) macOS 原生全屏：窗口铺满 totalArea（覆盖菜单栏/Dock），但 JUCE 报告的
    //      display->userArea 仍扣除了菜单栏/Dock —— 底部工具栏里的控件正好落在
    //      这段被扣除的区域内，默认 clamp 会把菜单推到控件上方"隔一段距离"；
    //   3) 控件中心本来就在 userArea 之外（贴边的条状窗口等）。
    bool needsOverride = isStickDockActive();

   #if JUCE_MAC
    if (! needsOverride)
        if (auto* top = anchor.getTopLevelComponent())
            if (auto* rw = dynamic_cast<juce::ResizableWindow*> (top))
                needsOverride = rw->isFullScreen();
   #endif

    const auto& allDisplays = juce::Desktop::getInstance().getDisplays();
   #if JUCE_WINDOWS
    auto anchorScreen = options.getDisplayAnchor().isEmpty() ? options.getTargetScreenArea() : options.getDisplayAnchor();
    const auto* owner = options.getTargetComponent() != nullptr ? options.getTargetComponent() : &anchor;
    const auto* display = allDisplays.getDisplayForScreenAnchor (owner, anchorScreen);
   #else
    const auto anchorScreen = anchor.getScreenBounds();
    const auto* display = allDisplays.getDisplayForComponent (&anchor);
   #endif
    if (display == nullptr)
        display = allDisplays.getDisplayForPoint (anchorScreen.getCentre());
    if (display == nullptr)
        return options;

    // 工作区内的控件（例如浮动窗口）不受影响，保持默认锚点与约束。
    if (! needsOverride && display->userArea.contains (anchorScreen.getCentre()))
        return options;

    // 放宽允许区域到整个显示器，让菜单按默认逻辑贴着控件展开（可以盖在
    //   条带 / 全屏底边上）。withParentAreaOverride 是本仓库 JUCE 的扩展
    //   （见 juce_PopupMenu.h），全平台可用。
    Y2K_DIAG ("UIPOPUP", "menu area override applied (stick / fullscreen / off userArea)");
    return options.withParentAreaOverride (
        display->safeAreaInsets.subtractedFrom (display->totalArea));
}

juce::PopupMenu::Options PinkXPLookAndFeel::getOptionsForComboBoxPopupMenu (juce::ComboBox& box,
                                                                            juce::Label& label)
{
    // 诊断埋点（UIPOPUP）：ComboBox::showPopup 已真正执行 —— 说明 mouseDown 里
    //   排入的 callAsync 已经被消息线程取出。配合 ComboPopupProbe 的 mouseDown
    //   时间戳，两条日志的时间差就是"点击 → 弹菜单"的延迟。
    Y2K_DIAG ("UIPOPUP", "combobox showPopup (getOptionsForComboBoxPopupMenu)");

    // 清除 LookAndFeel_V2 默认的 withItemThatMustBeVisible(selectedId)：
    //   当底部工具栏的下拉框（如语言/音源）在全屏、最大化或底边吸附态紧贴 parentArea 底边时，
    //   JUCE 的 computePosAndOffsetToEnsureVisibility 会因下方不足 16px scrollZone 触发回退分支，
    //   算出巨大的负 childYOffset，随后 resizeToBestWindowPos 将原本已完整摆在按钮上方的菜单
    //   从顶部硬砍成 2~3 行并强行出现滚动箭头。保留 withInitiallySelectedItem 高亮当前项，
    //   清零 itemThatMustBeVisible 让所有下拉框回归标准展开（贴底时完整向上展开，零无故滚动）。
    auto opts = juce::LookAndFeel_V4::getOptionsForComboBoxPopupMenu (box, label)
                    .withItemThatMustBeVisible (0);
    return PinkXP::withFullScreenMenuArea (opts, box);
}

// ==========================================================
// 全屏菜单父组件
//   背景：JUCE 的 PopupMenu 默认创建【独立顶层窗口】—— MenuWindow 内部执行
//   setAlwaysOnTop(true) + addToDesktop(windowIsTemporary|windowIgnoresKeyPresses)，
//   与主窗口是两个互不相干的 HWND。伪全屏在任务栏隐藏时让主窗口正好铺满整块
//   显示器，Windows 会把这种"无边框 + 置顶 + 整屏 + 单张 GL 表面"的窗口按全屏
//   窗口处理，独立弹窗会被压在主窗口表面之下（菜单确实创建了，只是看不见）。
//
//   这里把菜单挂到 GL 表面宿主（Editor）下面：菜单成为窗口内容的一部分，
//   由 Editor 的 OpenGL 合成统一绘制，因此永远在主窗口表面之内、不可能被压住。
//   普通窗口模式 / 插件宿主 / 非 Windows 下 getInWindowMenuHost 返回 nullptr，
//   菜单仍是独立顶层窗口，可自由伸出窗口外，行为与改动前完全一致。
// ==========================================================
juce::Component* PinkXPLookAndFeel::getParentComponentForMenuOptions (const juce::PopupMenu::Options& options)
{
    // 诊断埋点（UIPOPUP）：MenuWindow 构造函数正在询问父组件 —— 即菜单窗口
    //   已经进入创建阶段。它与上一条 showPopup 的时间差反映 MenuWindow 创建耗时。
    Y2K_DIAG ("UIPOPUP", "menu window create (getParentComponentForMenuOptions)");

    // 已经有父组件（子菜单、或调用方显式 withParentComponent）时原样保留，
    //   避免改写层级导致子菜单定位 / 关闭逻辑错乱。
    if (auto* existing = options.getParentComponent())
        return existing;

    return PinkXP::getInWindowMenuHost (options.getTargetComponent());
}

void PinkXPLookAndFeel::preparePopupMenuWindow (juce::Component& newWindow)
{
    // 诊断埋点（UIPOPUP）：MenuWindow 构造即将完成（addToDesktop 已执行，原生
    //   HWND 已创建）。与 "menu window create" 的时间差 = 构造主体 + 原生窗口
    //   创建耗时；与首帧 paint 的时间差 = setVisible 上屏 + 首帧调度耗时。
    Y2K_DIAG ("UIPOPUP", "menu window prepared (preparePopupMenuWindow)");

    // Per-editor look-and-feel instances can outlive a skin change.
    if (PinkXP::Liquid::enabled())
        newWindow.setOpaque (false);

   #if JUCE_WINDOWS
    // 强制独立顶层 PopupMenu 窗口走 Software 2D 后端（与主窗/浮窗/弹窗完全一致），
    //   杜绝每次右键弹菜单隐式拉起 Direct2D/D3D11 交换链引发 AMD atidxx64.dll 等偶发崩溃。
    if (newWindow.isOnDesktop())
        if (auto* peer = newWindow.getPeer())
            if (peer->getAvailableRenderingEngines().size() > 1)
                peer->setCurrentRenderingEngine (0);
   #endif

    juce::LookAndFeel_V4::preparePopupMenuWindow (newWindow);
}

std::unique_ptr<juce::DropShadower> PinkXPLookAndFeel::createDropShadowerForComponent (juce::Component& comp)
{
    // 菜单窗口（JUCE 的 MenuWindow，组件名为 "menu"）：跳过系统阴影。
    //   根因（2026-11 日志定位）：每次弹下拉菜单都会新建临时顶层窗口，JUCE 的
    //   updateShadower 会为它创建 DropShadower —— 阴影子窗口 + Direct2D 高斯
    //   阴影渲染实测 80~143ms（首次最慢，Direct2D 工厂初始化），正是
    //   "点击下拉框卡一小下"的主因。主题菜单自带凸起边框，不需要系统阴影。
    if (comp.getName() == "menu")
    {
        Y2K_DIAG ("UIPOPUP", "menu drop shadow skipped (createDropShadowerForComponent)");
        return nullptr;
    }

    // 其它窗口（主窗口等）保留阴影；顺带测量创建耗时（超 30ms 才写日志）。
    {
        Y2K_DIAG_SLOW ("SHADOW", "createDropShadowerForComponent", 30.0);
        return juce::LookAndFeel_V2::createDropShadowerForComponent (comp);
    }
}

// ==========================================================
// 悬停提示（HoverHelp）绘制
//   外观 = 一个迷你 Pink XP 窗口：凸起外框 + 粉色标题条（sel / selInk）+
//   画布底色正文（content / readableInkOn），全部取运行时主题色。
//   getTooltipBounds 与 drawTooltip 共用 measureTip()，保证"量出来的尺寸"
//   与"画出来的换行"完全一致（正文按实测最宽行宽度重新排版）。
// ==========================================================
namespace
{
    struct TipLayout
    {
        juce::String title, body;
        int border = 3;          // drawRaised：2px 外框 + 1px 内高光
        int padX = 0, padY = 0;
        int titleH = 0, titleW = 0, stampW = 0;
        int bodyW = 0, bodyH = 0;
        int width = 0, height = 0;
    };

    // 提示标题 / 正文的基准字体（当前语言字体）。装饰符号（如
    //   "Use=apply ↑↓=sort ✎=rename" 的译文）由 SymbolGlyphs 按 run 换字体：
    //   整串切换会让中文正文在 mac 上整段消失（Silkscreen 无 CJK 字形）。
    juce::Font tipTitleFont (const juce::String&) { return PinkXP::getFont (8.5f, juce::Font::bold); }
    juce::Font tipBodyFont  (const juce::String&) { return PinkXP::getFont (8.0f, juce::Font::plain); }

    juce::AttributedString makeTipBody (const juce::String& body, juce::Colour colour)
    {
        juce::AttributedString as;
        as.setWordWrap (juce::AttributedString::byWord);
        as.setJustification (juce::Justification::topLeft);
        as.setLineSpacing ((float) PinkXP::ui (2));
        PinkXP::SymbolGlyphs::appendRuns (as, body, tipBodyFont (body), colour);
        return as;
    }

    struct CachedTipLayout
    {
        juce::String     tip;
        float            uiSc        = 0.0f;
        juce::uint32     appGen      = 0;
        juce::uint32     fontGen     = 0;
        juce::uint32     langGen     = 0;
        TipLayout        layout;
        juce::TextLayout bodyLayout;
        int              bodyLayoutW = 0;
        juce::uint32     bodyInkArgb = 0;
        bool             bodyReady   = false;
        bool             valid       = false;
    };

    CachedTipLayout& tipLayoutCache()
    {
        thread_local CachedTipLayout sCache;
        return sCache;
    }

    TipLayout measureTip (const juce::String& tip)
    {
        auto& sCache = tipLayoutCache();

        const float        curUiSc = PinkXP::uiScale();
        const juce::uint32 appGen  = PinkXP::getAppearanceGeneration();
        const juce::uint32 fontGen = PinkXP::getFontGeneration();
        const juce::uint32 langGen = y2k::i18n::getGeneration();
        if (sCache.valid && sCache.uiSc == curUiSc && sCache.appGen == appGen
            && sCache.fontGen == fontGen && sCache.langGen == langGen && sCache.tip == tip)
        {
            return sCache.layout;
        }

        TipLayout L;

        const int nl = tip.indexOfChar ('\n');
        if (nl >= 0)
        {
            L.title = tip.substring (0, nl).trim();
            L.body  = tip.substring (nl + 1).trim();
        }
        else
        {
            L.body = tip.trim();
        }

        // 界面语言：标题 / 正文分别查表（正文整段未命中时逐行翻译）
        L.title = y2k::tr (L.title);
        L.body  = y2k::tr (L.body);

        L.padX = PinkXP::ui (7);
        L.padY = PinkXP::ui (5);
        const int maxTextW = PinkXP::ui (300);

        const bool stamped = PinkXP::Millennium::enabled();
        if (stamped)
        {
            L.border = juce::jmax (4, PinkXP::ui (4));
            L.stampW = PinkXP::ui (20);
        }

        if (L.title.isNotEmpty())
        {
            const auto f = tipTitleFont (L.title);
            L.titleH = (int) std::ceil (f.getHeight()) + PinkXP::ui (stamped ? 9 : 5);
            L.titleW = (int) std::ceil (PinkXP::SymbolGlyphs::getTextWidth (L.title, f)) + 2;
        }

        if (L.body.isNotEmpty())
        {
            juce::TextLayout tl;
            tl.createLayout (makeTipBody (L.body, PinkXP::ink), (float) maxTextW);

            float widest = 0.0f;
            for (int i = 0; i < tl.getNumLines(); ++i)
                widest = juce::jmax (widest, tl.getLine (i).getLineBoundsX().getEnd());

            L.bodyW = juce::jmax (1, (int) std::ceil (widest) + 2);
            L.bodyH = (int) std::ceil (tl.getHeight());
        }

        // With a heading the emblem lives in the title strip. A one-line tip
        // carries it beside the text instead, without narrowing its wrap box.
        const int textW = juce::jlimit (PinkXP::ui (40), maxTextW + 2 + L.stampW,
                                       juce::jmax (L.titleW + L.stampW,
                                                   L.bodyW + (L.titleH == 0 ? L.stampW : 0)));
        L.width  = textW + L.padX * 2 + L.border * 2;
        L.height = L.border * 2 + L.titleH
                 + (L.body.isNotEmpty() ? (L.bodyH + L.padY * 2) : 0);

        sCache.tip       = tip;
        sCache.uiSc      = curUiSc;
        sCache.appGen    = appGen;
        sCache.fontGen   = fontGen;
        sCache.langGen   = langGen;
        sCache.layout    = L;
        sCache.bodyReady = false;
        sCache.valid     = true;
        return L;
    }

    const juce::TextLayout& getCachedTipBodyLayout (const TipLayout& L, juce::Colour ink)
    {
        auto& sCache = tipLayoutCache();
        const juce::uint32 inkArgb = ink.getARGB();
        if (! (sCache.valid && sCache.bodyReady
               && sCache.bodyLayoutW == L.bodyW
               && sCache.bodyInkArgb == inkArgb
               && sCache.layout.body == L.body))
        {
            sCache.bodyLayout  = juce::TextLayout();
            sCache.bodyLayout.createLayout (makeTipBody (L.body, ink), (float) L.bodyW);
            sCache.bodyLayoutW = L.bodyW;
            sCache.bodyInkArgb = inkArgb;
            sCache.bodyReady   = true;
        }
        return sCache.bodyLayout;
    }

    juce::Rectangle<int> drawMillenniumTip (juce::Graphics& g, juce::Rectangle<int> bounds, const TipLayout& L)
    {
        using namespace PinkXP;
        const auto skin = getCurrentSkin();
        const auto surface = content.withAlpha (1.f);
        const auto f = bounds.toFloat().reduced (0.85f);
        g.setColour (surface);
        // The shell is hollow. Leave the rounded / cut corners transparent,
        // including on top of a playing visualiser.
        if (hasTrioDisplayRim (skin))
        {
            const auto contour = Millennium::frameOutline (bounds);
            if (contour.isEmpty()) g.fillRect (bounds);
            else g.fillPath (contour);
        }
        else if (skin == SkinId::midnightVCD)
            g.fillRect (bounds);
        else if (skin == SkinId::purikura || skin == SkinId::flipPhone)
            g.fillRoundedRectangle (f, skin == SkinId::purikura ? 7.f : 11.f);
        else
        {
            const auto t = juce::jmin (skin == SkinId::basementRave ? 6.f : 4.f,
                                       f.getWidth() * 0.28f, f.getHeight() * 0.38f);
            const auto d = skin == SkinId::dolphinDeck ? t : 1.f;
            const auto x = f.getX(), y = f.getY(), r = f.getRight(), b = f.getBottom();
            juce::Path shell;
            shell.startNewSubPath (x + t, y);
            shell.lineTo (r - d, y); shell.lineTo (r, y + d);
            shell.lineTo (r, b - t); shell.lineTo (r - t, b);
            shell.lineTo (x + d, b); shell.lineTo (x, b - d);
            shell.lineTo (x, y + t); shell.closeSubPath();
            g.fillPath (shell);
        }
        Millennium::drawFrame (g, bounds, surface, Millennium::Relief::raised);

        auto inner = bounds.reduced (L.border);
        if (inner.isEmpty()) return {};
        const bool heading = L.titleH > 0;
        const auto strip = heading ? inner.removeFromTop (L.titleH) : inner.removeFromLeft (L.stampW);
        const auto fg = heading ? Millennium::titleInk() : readableInkOn (surface);
        if (heading)
            Millennium::drawBand (g, strip, false, L.titleW);
        const int side = juce::jmin (ui (15), strip.getHeight() - 2, strip.getWidth() - 2);
        if (side >= 6)
        {
            const auto mark = strip.withTrimmedLeft (ui (5)).withWidth (side).withSizeKeepingCentre (side, side);
            if (heading && side >= 10 && skin == SkinId::basementRave)
            {
                // The stub already carries a B1 serial. Put just its barcode
                // beside the heading, leaving the perforations unobstructed.
                g.setColour (fg);
                for (const int x : { 0, 2, 5, 6, 9, 12 })
                    g.fillRect (mark.getX() + x * side / 15, mark.getY() + 2,
                                juce::jmax (1, side / 13), side - 4);
            }
            else if (heading && side >= 10 && skin == SkinId::midnightVCD)
            {
                // A chapter strip to the left of the OSD's play indicator.
                g.setColour (fg);
                g.drawRect (mark.reduced (0, 2), 1);
                for (int x = mark.getX() + 2; x < mark.getRight() - 1; x += 3)
                {
                    g.fillRect (x, mark.getY() + 4, 1, 1);
                    g.fillRect (x, mark.getBottom() - 5, 1, 1);
                }
            }
            else
                Millennium::drawMark (g, mark, fg);
        }
        if (heading)
        {
            const auto label = strip.withTrimmedLeft (L.stampW + ui (5)).withTrimmedRight (L.padX)
                                    .withTrimmedBottom (skin == SkinId::purikura ? 2 : 1);
            juce::Graphics::ScopedSaveState state (g);
            if (g.reduceClipRegion (label))
            {
                g.setColour (fg);
                SymbolGlyphs::drawText (g, L.title, label, juce::Justification::centredLeft, tipTitleFont (L.title));
            }
        }
        return inner;
    }
}

juce::Rectangle<int> PinkXPLookAndFeel::getTooltipBounds (const juce::String& tipText,
                                                          juce::Point<int> screenPos,
                                                          juce::Rectangle<int> parentArea)
{
    const auto L = measureTip (tipText);

    // 提示框比宿主区域还大时（如 stick 条带很矮）按宿主区域截断
    const int w = juce::jmin (L.width,  juce::jmax (1, parentArea.getWidth()));
    const int h = juce::jmin (L.height, juce::jmax (1, parentArea.getHeight()));

    // 优先放在光标右下方（避开光标本体）；越界翻到左侧 / 上方
    int x = screenPos.x + PinkXP::ui (14);
    int y = screenPos.y + PinkXP::ui (20);
    if (x + w > parentArea.getRight())
        x = screenPos.x - w - PinkXP::ui (6);
    if (y + h > parentArea.getBottom())
        y = screenPos.y - h - PinkXP::ui (8);

    x = juce::jlimit (parentArea.getX(), juce::jmax (parentArea.getX(), parentArea.getRight()  - w), x);
    y = juce::jlimit (parentArea.getY(), juce::jmax (parentArea.getY(), parentArea.getBottom() - h), y);

    return { x, y, w, h };
}

void PinkXPLookAndFeel::drawTooltip (juce::Graphics& g, const juce::String& text, int width, int height)
{
    const auto L = measureTip (text);
    const juce::Rectangle<int> bounds (0, 0, width, height);

    const auto& tokens = PinkXP::getSkinTokens();
    const bool modernTip = (tokens.frameStyle == PinkXP::FrameStyle::modernStudio
                            || tokens.frameStyle == PinkXP::FrameStyle::chromaNone);

    auto inner = bounds.reduced (modernTip ? 1 : L.border);
    if (L.stampW > 0)
        inner = drawMillenniumTip (g, bounds, L);
    else if (PinkXP::Liquid::enabled())
    {
        // Keep the body solid and blend the antialiased rim with the control underneath.
        PinkXP::Liquid::drawSurface (g, bounds.toFloat(), PinkXP::Liquid::Surface::panel,
                                     PinkXP::content.withAlpha (1.f), PinkXP::accent2, (float) L.border + 3.f);
    }
    else if (modernTip)
    {
        const bool isDark = PinkXP::content.getPerceivedBrightness() < 0.45f;
        g.setColour (PinkXP::content);
        g.fillRect (bounds);
        g.setColour (isDark ? PinkXP::content.interpolatedWith (juce::Colours::white, 0.16f)
                            : PinkXP::content.interpolatedWith (juce::Colours::black, 0.16f));
        g.drawRect (bounds, 1);
        g.setColour (isDark ? PinkXP::content.interpolatedWith (juce::Colours::black, 0.45f)
                            : PinkXP::content.interpolatedWith (juce::Colours::black, 0.24f));
        g.fillRect (bounds.getX() + 1, bounds.getBottom() - 1, juce::jmax (0, bounds.getWidth() - 2), 1);
    }
    else
    {
        PinkXP::drawRaised (g, bounds, PinkXP::content);
        if (tokens.frameStyle == PinkXP::FrameStyle::neonTube && bounds.getWidth() >= 14 && bounds.getHeight() >= 14)
            PinkXP::drawPixelCorners (g, bounds, PinkXP::accent2.interpolatedWith (juce::Colours::white, 0.35f).withAlpha (0.85f), 4, 1);
        else if (tokens.frameStyle == PinkXP::FrameStyle::crtPhosphor && bounds.getWidth() >= 12 && bounds.getHeight() >= 12)
            PinkXP::drawPixelCorners (g, bounds, PinkXP::sel.interpolatedWith (juce::Colours::white, 0.25f), 4, 1);
    }

    if (L.titleH > 0 && L.stampW == 0)
    {
        auto strip = inner.removeFromTop (L.titleH);

        switch (tokens.frameStyle)
        {
            case PinkXP::FrameStyle::machinedChrome:
            {
                juce::ColourGradient grad (PinkXP::sel.interpolatedWith (juce::Colours::white, 0.36f),
                                           0.0f, (float) strip.getY(),
                                           PinkXP::sel.interpolatedWith (juce::Colours::white, 0.08f),
                                           0.0f, (float) strip.getBottom(), false);
                grad.addColour (0.38, PinkXP::sel.interpolatedWith (juce::Colours::white, 0.16f));
                grad.addColour (0.42, PinkXP::sel.interpolatedWith (juce::Colours::black, 0.10f));
                g.setGradientFill (grad);
                g.fillRect (strip);
                g.setColour (PinkXP::sel.interpolatedWith (juce::Colours::white, 0.72f));
                g.fillRect (strip.getX(), strip.getY(), strip.getWidth(), 1);
                g.setColour (PinkXP::dark.withAlpha (0.60f));
                g.fillRect (strip.getX(), strip.getBottom() - 1, strip.getWidth(), 1);
                break;
            }

            case PinkXP::FrameStyle::frostedGlass:
            {
                if (PinkXP::Liquid::enabled())
                {
                    PinkXP::Liquid::drawSurface (g, strip.toFloat(), PinkXP::Liquid::Surface::band,
                                                PinkXP::sel, PinkXP::accent2, 3.f);
                    break;
                }
                juce::ColourGradient grad (PinkXP::sel.interpolatedWith (juce::Colours::white, 0.32f),
                                           0.0f, (float) strip.getY(),
                                           PinkXP::sel.darker (0.06f), 0.0f, (float) strip.getBottom(), false);
                grad.addColour (0.50, PinkXP::sel);
                g.setGradientFill (grad);
                g.fillRect (strip);
                const auto dome = strip.withHeight (juce::jmax (2, strip.getHeight() * 2 / 5)).toFloat();
                juce::ColourGradient dg (juce::Colours::white.withAlpha (0.26f), 0.0f, dome.getY(),
                                         juce::Colours::white.withAlpha (0.04f), 0.0f, dome.getBottom(), false);
                g.setGradientFill (dg);
                g.fillRect (dome);
                g.setColour (juce::Colours::white.withAlpha (0.58f));
                g.fillRect (strip.getX(), strip.getY(), strip.getWidth(), 1);
                break;
            }

            case PinkXP::FrameStyle::neonTube:
            {
                juce::ColourGradient grad (PinkXP::sel, 0.0f, (float) strip.getY(),
                                           PinkXP::interpolateOkLab (PinkXP::sel, PinkXP::accent2, 0.38f),
                                           0.0f, (float) strip.getBottom(), false);
                g.setGradientFill (grad);
                g.fillRect (strip);
                g.setColour (PinkXP::sel.interpolatedWith (juce::Colours::white, 0.52f));
                g.fillRect (strip.getX(), strip.getBottom() - 1, strip.getWidth(), 1);
                break;
            }

            case PinkXP::FrameStyle::crtPhosphor:
                g.setColour (PinkXP::sel);
                g.fillRect (strip);
                g.setColour (juce::Colours::black.withAlpha (0.10f));
                for (int sy = strip.getY() + 1; sy < strip.getBottom(); sy += 2)
                    g.fillRect (strip.getX(), sy, strip.getWidth(), 1);
                g.setColour (PinkXP::sel.interpolatedWith (juce::Colours::white, 0.30f));
                g.fillRect (strip.getX(), strip.getY(), strip.getWidth(), 1);
                g.setColour (PinkXP::sel.darker (0.45f));
                g.fillRect (strip.getX(), strip.getBottom() - 1, strip.getWidth(), 1);
                break;

            case PinkXP::FrameStyle::modernStudio:
            case PinkXP::FrameStyle::chromaNone:
                g.setColour (PinkXP::sel);
                g.fillRect (strip);
                g.setColour (PinkXP::sel.darker (0.20f));
                g.fillRect (strip.getX(), strip.getBottom() - 1, strip.getWidth(), 1);
                break;

            case PinkXP::FrameStyle::pixelBevel:
            default:
                g.setColour (PinkXP::sel);
                g.fillRect (strip);
                g.setColour (PinkXP::dark.withAlpha (0.55f));
                g.fillRect (strip.getX(), strip.getBottom() - 1, strip.getWidth(), 1);
                break;
        }

        g.setColour (PinkXP::selInk);
        PinkXP::SymbolGlyphs::drawText (g, L.title,
                                        strip.reduced (L.padX, 0).withTrimmedBottom (1),
                                        juce::Justification::centredLeft,
                                        tipTitleFont (L.title));
    }

    if (L.body.isNotEmpty())
    {
        const auto bodyArea = inner.reduced (L.padX, L.padY);
        const auto& tl = getCachedTipBodyLayout (L, PinkXP::readableInkOn (PinkXP::content));

        juce::Graphics::ScopedSaveState save (g);
        g.reduceClipRegion (bodyArea);
        tl.draw (g, bodyArea.toFloat().withWidth ((float) L.bodyW));
    }
}

PinkXPLookAndFeel& getPinkXPLookAndFeel()
{
    auto& lnf = PinkXP::instanceStyle().lookAndFeel;
    if (lnf == nullptr) lnf = std::make_unique<PinkXPLookAndFeel>();
    return *lnf;
}
