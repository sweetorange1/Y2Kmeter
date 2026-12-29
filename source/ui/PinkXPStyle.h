#ifndef PBEQ_PINKXP_STYLE_H_INCLUDED
#define PBEQ_PINKXP_STYLE_H_INCLUDED

#include <JuceHeader.h>
#include "source/ui/palette/ThemeSpec.h"

namespace y2kpal { struct GeneratedTheme; }
enum class ModuleType;

// ==========================================================
// Pink XP · 像素复古风（Win95/98 + 粉色主题）
//   1. PinkXP 命名空间：配色常量 + 像素凸起/凹陷/桌面底纹绘制工具
//   2. PinkXPLookAndFeel：统一的 JUCE 控件绘制（按钮/滑条/标签）
//   3. getPinkXPFont / getPinkXPLookAndFeel：全局单例入口
// 用于整个多模块框架中所有模块的视觉统一。
// ==========================================================

namespace PinkXP
{
    // ---- 调色板（运行时可变——由当前主题写入）----
    //   注意：去掉了 const，让 applyTheme() 能覆盖这些变量；
    //   所有模块仍使用 PinkXP::pink300 / pink500 等符号，无需改动。
    // Each processor owns its appearance. Keep hot drawing reads thread-local
    // so a different editor on the GL thread never repaints with our palette.
    std::shared_ptr<juce::UICallbackContext> createInstanceStyle();
    void syncRenderPalette();

    inline thread_local juce::Colour pink50  { 0xffffe9f2 };
    inline thread_local juce::Colour pink100 { 0xffffd6e7 };
    inline thread_local juce::Colour pink200 { 0xffffb6d1 };
    inline thread_local juce::Colour pink300 { 0xffff8fb5 };
    inline thread_local juce::Colour pink400 { 0xffff6fa0 };
    inline thread_local juce::Colour pink500 { 0xffec4d85 };
    inline thread_local juce::Colour pink600 { 0xffc23368 };
    inline thread_local juce::Colour pink700 { 0xff8a2048 };

    // Win95 四色边框（会被主题覆盖）
    inline thread_local juce::Colour hl      { 0xffffffff };   // 高光（左上）
    inline thread_local juce::Colour face    { 0xffffd6e7 };   // 按钮面
    inline thread_local juce::Colour shdw    { 0xffc23368 };   // 阴影（内层）
    inline thread_local juce::Colour dark    { 0xff4a0d2a };   // 最外层深色

    inline thread_local juce::Colour ink     { 0xff2b0815 };   // 正文墨色
    inline thread_local juce::Colour sel     { 0xffec4d85 };   // 选中色（标题栏粉）
    inline thread_local juce::Colour selInk  { 0xffffffff };

    inline thread_local juce::Colour desktop  { 0xffc23368 };  // 桌面主色
    inline thread_local juce::Colour desktop2 { 0xffa12654 };  // 桌面纹理色

    // 模块内容画布底色（跟随主题，深色主题下也保持浅色以保证 ink 文字可读）
    inline thread_local juce::Colour content  { 0xfffff8fc };

    // 按钮/小控件专用底色（深色主题下也保持浅色，保证按钮文字/图标可读）
    inline thread_local juce::Colour btnFace  { 0xffffd6e7 };

    // ---- 调色板重构扩展槽位（S3：向后兼容，原 19 槽位语义不变）----
    inline thread_local juce::Colour accent2     { 0xffec4d85 }; // 次强调色（和谐方式派生）
    inline thread_local juce::Colour chartAnchor { 0xffec4d85 }; // 仪表主色锚点（Role::Chart；Starlight 蓝 / Matcha 绿 / Cyber Lilac 紫）
    inline thread_local juce::Colour chartRamp[8] {             // 图表渐变 8 阶（OKLab 均匀）
        juce::Colour(0xffffe9f2), juce::Colour(0xffffd6e7),
        juce::Colour(0xffffb6d1), juce::Colour(0xffff8fb5),
        juce::Colour(0xffff6fa0), juce::Colour(0xffec4d85),
        juce::Colour(0xffc23368), juce::Colour(0xff8a2048)
    };
    inline thread_local juce::Colour danger { 0xffe0403c };     // 语义状态色（过载）
    inline thread_local juce::Colour warn   { 0xffe0a028 };     // 语义状态色（临界）
    inline thread_local juce::Colour ok     { 0xff3cae58 };     // 语义状态色（安全）

    // ---- 图表渐变采样（调色板重构 A3/S4）----
    //   sampleChartRamp(t)：t∈[0,1] → 在 8 阶 chartRamp 上做 OKLab 空间插值。
    //   替代各模块在 sRGB 空间 interpolatedWith 的手工色阶（中段不发灰）。
    juce::Colour sampleChartRamp (float t);

    //   interpolateOkLab(a, b, t)：任意两色在 OKLab 空间插值。
    //   预设主题的 base→accent 渐变（Spectrogram）沿用此函数，保持数据驱动。
    juce::Colour interpolateOkLab (juce::Colour a, juce::Colour b, float t);
    //   共享高速 sRGB ↔ OKLab 原语（供 PinkXP::interpolateOkLab 与 SkinCraft::interpolateVivid 复用）
    void         colourToOkLabCached (juce::Colour c, float& outL, float& outA, float& outB) noexcept;
    juce::uint8  linearToSrgb8Fast   (float linear) noexcept;

    // ---- 绘制工具 ----
    void drawRaised   (juce::Graphics& g, juce::Rectangle<int> r, juce::Colour fill = face);
    // v2.9.5：仅边框 + 内层高光/阴影（无填充）—— GL 直渲染模块的"透明外壳"
    //   用 face 填充（挖掉 canvas）+ 本函数画边框，保证 canvas 外所有像素
    //   不透明（透明填充会让标题栏/分割线与内容区之间的缝隙透出 FBO 0）。
    void drawRaisedFrame (juce::Graphics& g, juce::Rectangle<int> r);
    void drawSunken   (juce::Graphics& g, juce::Rectangle<int> r, juce::Colour fill);
    void drawPressed  (juce::Graphics& g, juce::Rectangle<int> r, juce::Colour fill = face);
    void drawHardShadow(juce::Graphics& g, juce::Rectangle<int> r, int offset = 4);
    void drawFloatingCard (juce::Graphics&, juce::Rectangle<int>, juce::Colour base, int shadow);
    void drawDialogButton (juce::Graphics&, juce::Rectangle<int>, juce::Colour base,
                           juce::Colour border, int thickness, bool pressed, int shadow = 0);
    void drawDesktop  (juce::Graphics& g, juce::Rectangle<int> r);
    // 始终绘制当前主题/皮肤的正常桌面底纹（忽略绿幕/透明早退，供离屏视频导出保真绘制模块显示区底纹）
    void drawNormalDesktop (juce::Graphics& g, juce::Rectangle<int> r);
    // 调色工作室拖动实时预览期间使用的轻量 GPU 桌面绘制（跳过高耗 CPU 纹理软烘焙与大图重传）
    void drawDesktopLivePreview (juce::Graphics& g, juce::Rectangle<int> r);

    // ==========================================================
    // 桌面纹理共享缓存（P6 · 跨实例 weak-ref cache）
    //   多实例场景下（VST3 宿主加载 N 份插件）drawDesktop 的循环绘制会被放大 N 倍，
    //   尤其 macOS 软光栅下是明显的 UI 线程热点。这里把"指定尺寸 + 当前主题"的
    //   drawDesktop 输出烘焙到一张进程级共享 Image：
    //     · 多个 Editor 的 workspace 同尺寸时直接共用同一张 Image，零重复绘制；
    //     · 实例持有 Image 的值拷贝（JUCE Image 内部是 shared pixel ref-counted）
    //       —— 最后一个持有者析构时像素数据自动释放（weak-ref 行为等价）；
    //     · 主题切换时 applyTheme 内部会调用 invalidateDesktopTextureCache()，
    //       下一帧各实例 paint 会拿到新 key 的全新共享 Image。
    //
    //   widthIfNot0 / heightIfNot0：期望的 Image 尺寸（通常 = workspace bounds 大小）。
    //   返回的 Image 以 (0,0) 为左上原点绘制；调用方贴到目标矩形左上角即可。
    // ==========================================================
    juce::Image getSharedDesktopTexture(int width, int height);
    void        invalidateDesktopTextureCache();

    // 在 area 中央绘制插件 logo（由调用方提供 Image，通常是 Editor 成员缓存，
    // 这样避免 ImageCache / static 跨 DLL 卸载时的悬垂引用）
    void drawLogo     (juce::Graphics& g, juce::Rectangle<int> area,
                       const juce::Image& logo);

    // 绘制一个 Pink XP 风格的标题栏（玫瑰粉横条 + 高光/阴影/下沿深色分割线）
    //   title：文字
    //   fontHeight：字号
    // 返回值：标题栏占据的矩形（已在 bounds 内部 1px 边框内）
    juce::Rectangle<int> drawPinkTitleBar(juce::Graphics& g,
                                          juce::Rectangle<int> bounds,
                                          const juce::String& title,
                                          float fontHeight = 11.0f,
                                          const ModuleType* module = nullptr,
                                          int captionRight = -1);

    // 标题栏下沿分割线的颜色（调用方在 drawPinkTitleBar 之后自己画 1~2px）。
    //   · 默认 = pinkXP 的深色硬线（dark）；
    //   · 霓虹赛博 = 灯管亮色 —— 让标题栏底部的辉光"漏"进内容区，
    //     深色硬线会把光切断，整条抬头看起来就发闷。
    juce::Colour titleBarDividerColour() noexcept;

    // 统一标题栏按钮几何与绘制（主窗口、模块面板及所有弹窗共用同一套主题/皮肤规范）：
    //   · computeTitleBarCloseButtonBounds：在给定标题栏矩形内右对齐、垂直居中放置正方形关闭按钮（默认 ui(18)，右边距 ui(4)）
    //   · drawTitleBarIconButton / drawTitleBarCloseButton：自动适配 6 套视觉皮肤与全部亮/暗主题，
    //     固定使用 SymbolGlyphs::drawIconGlyph 绘制等比例 "x" 字形，消除中英文与各弹窗字号/字形差异。
    //   · TitleBarCloseButton：可直接替代弹窗中的 juce::TextButton closeBtn_，避免误走 TextButton 文本字体路径。
    static constexpr int kDefaultTitleBarCloseSizePx = 18;

    juce::Rectangle<int> computeTitleBarCloseButtonBounds (juce::Rectangle<int> titleBarRect,
                                                           int baseSizePx = kDefaultTitleBarCloseSizePx,
                                                           int rightMarginPx = 4) noexcept;

    void drawTitleBarIconButton (juce::Graphics& g,
                                 juce::Rectangle<int> bounds,
                                 const juce::String& glyph,
                                 bool hovered,
                                 bool pressed,
                                 bool activeLatched,
                                 float fontHeight,
                                 int pixelSkinDx = 0,
                                 int pixelSkinDy = -1);

    void drawTitleBarCloseButton (juce::Graphics& g,
                                  juce::Rectangle<int> bounds,
                                  bool hovered,
                                  bool pressed,
                                  float fontHeight = 0.0f);

    class TitleBarCloseButton : public juce::Button
    {
    public:
        explicit TitleBarCloseButton (const juce::String& name = "Close");
        void paintButton (juce::Graphics& g,
                          bool shouldDrawButtonAsHighlighted,
                          bool shouldDrawButtonAsDown) override;
    };

    // 在 iconArea 中央以 colour 绘制一个文本符号图标（由主题配置）
    // shadowColour 是阴影/bevel 底色，应从标题栏背景衍生以保持一致的凸起效果
    void drawTitleIconText(juce::Graphics& g,
                           juce::Rectangle<int> iconArea,
                           const juce::String& iconText,
                           juce::Colour colour,
                           juce::Colour shadowColour,
                           float fontHeight = 12.0f);

    // Manual clicks update the local preference. Loading a session or a shared
    // setup only changes the active mode, leaving the local preference intact.
    bool followsThemeIcon();
    void setFollowsThemeIcon (bool follow);
    // 0 = palette icon, 1 = per-module artwork, -1 = infer from the restored legacy colours.
    void restoreThemeIconMode (int savedMode, bool localStartup = false);
    void drawSelectedTitleIcon (juce::Graphics&, juce::Rectangle<int>, juce::Colour colour = selInk);

    // ==========================================================
    // Y2K / 像素装饰工具（供各模块图谱内部使用）
    // ==========================================================

    // CRT 扫描线：每 2 像素一条淡色横线，alpha 控制强度
    void drawScanlines(juce::Graphics& g, juce::Rectangle<int> area,
                       juce::Colour colour = pink300, float alpha = 0.10f);

    // 四角像素 L 形装饰（Y2K 典型元素）
    //   armLen: L 形臂长  thickness: 粗细
    void drawPixelCorners(juce::Graphics& g, juce::Rectangle<int> area,
                          juce::Colour colour = pink500,
                          int armLen = 6, int thickness = 2);

    // 外围棋盘格边框（1 像素格，外贴贴边）
    void drawCheckerBorder(juce::Graphics& g, juce::Rectangle<int> area,
                           juce::Colour a = pink400,
                           juce::Colour b = pink100,
                           int cellSize = 2);

    // 随机像素星（伪随机按 phase 选位置，可用于动态闪烁）
    //   count 个 2x2 像素点，分布在 area 内部
    void drawPixelStars(juce::Graphics& g, juce::Rectangle<int> area,
                        int phase, int count = 8,
                        juce::Colour colour = pink200);

    // 虚线像素边框（每段 3px on / 3px off）
    void drawDashedBorder(juce::Graphics& g, juce::Rectangle<int> area,
                          juce::Colour colour = pink400, int dash = 3);

    // 1px 整数矩形边框快速路径：整数物理缩放档（1x/2x/3x/4x）下直接发射 4 条无重叠
    //   fillRect quad（零 EdgeTable、零拐角二次混色），分数缩放档退回 drawRect 保持亚像素拐角完全一致。
    inline void fillRectOutline1Px (juce::Graphics& g, juce::Rectangle<int> r, juce::Colour col)
    {
        const int w = r.getWidth(), h = r.getHeight();
        if (w <= 0 || h <= 0 || col.isTransparent())
            return;

        g.setColour (col);
        const float sc = g.getInternalContext().getPhysicalPixelScaleFactor();
        if (sc <= 0.0f || std::floor (sc) != sc)
        {
            g.drawRect (r, 1);
            return;
        }
        if (w == 1 || h == 1)
        {
            g.fillRect (r);
            return;
        }
        g.fillRect (r.getX(), r.getY(), w, 1);
        g.fillRect (r.getX(), r.getBottom() - 1, w, 1);
        if (h > 2)
        {
            g.fillRect (r.getX(), r.getY() + 1, 1, h - 2);
            g.fillRect (r.getRight() - 1, r.getY() + 1, 1, h - 2);
        }
    }

    // Y2K 竖向量化渐变（把渐变分成 N 个色带，模拟 8bit 显示）
    void drawY2KGradient(juce::Graphics& g, juce::Rectangle<int> area,
                         juce::Colour top, juce::Colour bottom, int bands = 6);

    // ---- 字体 ----
    // 初始化全局 Typeface（由 PluginEditor 在启动时 / 切换界面语言后调用）
    //   同时从 y2k::i18n 读取当前语言的字号缩放（fontScale / minFontHeight）。
    void initCustomTypeface(juce::Typeface::Ptr ptr);

    // 加载当前界面语言对应的字体：
    //   同一字体只创建一次 Typeface（进程内缓存，见 releaseTypefaceCache）。
    //   v3.4：字体同时跟随视觉风格（Skin）——
    //   · 英文 / 无 @font 语言：按风格取内置英文字体（像素复古 Silkscreen /
    //     千禧金属 Exo 2 / 现代简约 Inter / 玻璃 Nunito / 霓虹 Orbitron /
    //     CRT VT323 / 绿幕 Inter）；
    //   · 中文：像素复古、CRT、午夜 VCD、翻盖待机沿用语言包像素字，其余风格正文用
    //     Noto Sans SC（思源黑体）；其它带 @font 的语言始终用语言包字体。
    juce::Typeface::Ptr loadActiveTypeface();

    // 当前已加载的字体是否与"当前风格 + 当前语言"应选的字体不一致
    //   （切换风格后 Editor 据此重新 loadActiveTypeface + 刷新布局）
    bool activeTypefaceStale();

    // 释放 loadActiveTypeface 的缓存（Editor 析构时调用，规避 DLL 卸载期悬垂引用）
    void releaseTypefaceCache();

    // 字体代次：每次 initCustomTypeface +1（供文字位图等缓存做键）
    juce::uint32 getFontGeneration() noexcept;

    // 外观代次：主题 / 皮肤 / 自定义配色任一变化 +1（v3.4.4）。
    //   整组件位图缓存（y2k::ui::setGlSafeImageCache）与其它"画一次复用"的缓存
    //   必须比对它 —— 否则主题变化时只有自己主动重绘的区域会更新，
    //   例如模块抬头只被"内容区刷新"带着重画时颜色会停在上一个主题。
    juce::uint32 getAppearanceGeneration() noexcept;
    // Tracks edits to saved style, palette and icon choices across editors.
    // Font refreshes and backdrop changes do not invalidate a style preview.
    juce::uint32 getStyleEditGeneration() noexcept;

    // 取自定义字体（按激活字体）
    // 注意：为整体可读性，此函数会对高度做 1.5x 放大（坐标轴刻度请用 getAxisFont）
    juce::Font getFont(float height, int styleFlags = juce::Font::plain);
    // Window and module headings. A localised caption falls back as a whole
    // when the display face lacks a glyph. Numeric scales retain getAxisFont.
    juce::Font captionFont (const juce::String& shown, float height);
    // Fixed Latin instrument labels and values, with an already scaled line box.
    juce::Font instrumentFont (float lineHeight);
    // Short translated controls only. Use the same result to measure and draw.
    // The caller's font is retained for other languages and unsupported names.
    juce::Font controlLabelFont (const juce::String& shown, const juce::Font& base);

    // 坐标轴刻度专用字体：不做放大，保持原始 height
    juce::Font getAxisFont(float height, int styleFlags = juce::Font::plain);

    // 便签等自由文本输入专用字体：显式挂接非 PingFang 的 CJK 回退族
    //   （规避 macOS JUCE 8 + CoreText 下 PingFang SC 中文渲染为空白的回归；
    //     同时按 styleFlags 显式锁定对应粗/斜体 Typeface，避免调用方写 .boldened()
    //     触发 JUCE 8 Font::setStyleFlags() 置空 typeface 退化回未锁定字体）。
    juce::Font getNoteFont(float height, int styleFlags = juce::Font::plain);

    // ==========================================================
    // 文本光学排版（跨字体统一）—— 所有"控件内单行文字 / 图标字符"都走这里
    //
    //   背景：JUCE 的 drawText(..., centred) 是按**字体行框**（ascent+descent）
    //   垂直居中的。行框在字形上下留的白并不对称，而每个字体的 ascent/descent
    //   比例、大写高（cap height）、下伸部深度都不一样，于是：
    //     · 同一段文字换字体后在控件里上下漂 0.5~2px（按钮文字"看着偏下"）；
    //     · 单个图标字符（_ * x L）漂得更狠 —— _ 贴下边缘、* 顶到上边缘。
    //   这里统一改成按**字形带**（glyph band）居中：
    //     · 拉丁文本：上沿 = 大写高（小写词也按大写字顶对齐 → 相邻控件基线一致），
    //       下沿 = 下伸墨迹的一半（无下伸部的词补半格，整排文字不会视觉偏下）；
    //     · CJK 文本：上/下沿取方块字的实测墨迹（方块字占满 em 框）；
    //     · 单个图标字符：直接按该字符的墨迹包围盒居中（见 drawIconGlyph）。
    //   度量全部运行时实测（GlyphArrangement，不依赖字体表 / 平台差异），
    //   按 (typeface, 高度) 缓存，绘制路径上零额外塑形开销。
    // ==========================================================
    struct FontOptics
    {
        float lineAscent   = 0.0f;   // JUCE 行框（px）
        float lineDescent  = 0.0f;
        float capHeight    = 0.0f;   // 大写字母墨迹高（px）
        float descenderInk = 0.0f;   // 下伸部墨迹深度（px）
        float latinBandTop = 0.0f, latinBandBottom = 0.0f;   // 相对基线（上负下正）
        float cjkBandTop   = 0.0f, cjkBandBottom   = 0.0f;
        float nudge        = 0.0f;   // 统一修正量（px，正 = 下移）
    };

    // 取某个 Font 的光学度量（进程内缓存；仅消息线程 / GL 渲染线程调用）
    const FontOptics& getFontOptics (const juce::Font& font);

    // 该字体下所有单行文本应额外下移的像素数（正 = 下移）。
    //   按**字体**给出（不按字符串）：同一字体里中英混排共享基线，不会各跳各的。
    float opticalNudge (const juce::Font& font);

    // 高度上限钳制：字体行高超过 maxHeight 时等比缩到 maxHeight。
    //   用于定高控件（按钮 / 标签 / 图标位），避免 VT323 这类高行框字体撑破控件。
    juce::Font fitFontToHeight (juce::Font font, float maxHeight);

    // ==========================================================
    // 符号字形集中管理（界面国际化补充）
    //   中文像素字体（ChillBitmap）对一批装饰符号（✓ ♡ ★ ● × ↑ ↓ ← → ▸ ▾ ▲
    //   ✎ ∞ ⚠ · … 等）存在 cmap 条目：Windows 的 DirectWrite 下这些位图字形
    //   画不出来，且不会回退系统字体，直接绘制就是空白（mac 实测可正常渲染）。
    //   英文 UI 字体（Silkscreen）本身没有这些字形，反而会触发系统字体回退 ——
    //   这正是英文界面下符号正常的原因。
    //
    //   关键约束（mac 回归教训）：
    //     · 英文 UI 字体**没有任何 CJK 字形**。把「中文 + 符号」混排的整串文本
    //       换成 Silkscreen 后，CJK 只能靠系统回退；macOS 的系统回退会挑到
    //       PingFang SC，而 JUCE 8.0.12 + CoreText 下该字体描不出字形（实测
    //       整段空白），于是"我的主题 ▸""← 较早"这类按钮/提示全部消失。
    //     · 因此**混排文本必须拆 run 绘制**：符号片段用英文 UI 字体，其余片段
    //       仍用当前语言字体。纯符号/纯英文文案才允许整串切换。
    //     · 两种字体都带一层显式回退族（cpp 的 uiFallbackFamilies /
    //       symbolFallbackFamilies）：即使某处漏拆 run，CJK 也会落到能渲染的
    //       系统字体，而不是空白。
    //
    //   所有绘制 / 测量点统一通过本类的 getFont() / rebase() / drawText() /
    //   getTextWidth() 取字体，不要在别处自行判断字形。
    // ==========================================================
    class SymbolGlyphs
    {
    public:
        // 文本是否含"当前语言字体画不出来"的装饰符号，
        //   且整串可以安全地换成英文 UI 字体（**不含 CJK**）。
        static bool needsSymbolFont (const juce::String& text);

        // 文本是否**只**由装饰符号组成（不含字母/数字/CJK/空格）。
        //   这类按钮（如关闭 ×）恒用英文 UI 字体 iconFont —— 字形与字号在
        //   中英文界面完全一致（buttonFont 会按 CJK 界面再收紧 10%，导致
        //   "切中文后 × 变小"）。
        static bool isSymbolsOnly (const juce::String& text) noexcept;

        // 按文本内容选字体：纯符号/纯英文且含符号 → 英文 UI 字体；
        //   混排（含 CJK）→ 沿用当前语言字体，符号交给 splitRuns/drawText。
        //   高度换算与 PinkXP::getFont 完全一致（1.5x / uiScale / minFontHeight）。
        static juce::Font getFont (const juce::String& text, float height,
                                   int styleFlags = juce::Font::plain);

        // 已有基础字体（如 getLabelFont 返回值）时按文本内容决定是否换 Typeface；
        //   换字时沿用基础字体的最终高度（含语言包字号换算）。
        static juce::Font rebase (const juce::Font& base, const juce::String& text);

        // 按钮文字专用：CJK 方块字视觉面积大，在全局 @fontScale 之外再收紧一点
        //   （英文界面原样返回，无变化）。按钮绘制与宽度测量必须同用它保持口径一致。
        static juce::Font buttonFont (const juce::String& text, float height,
                                      int styleFlags = juce::Font::plain);

        // 图标字符专用：恒用英文 UI 字体（Silkscreen），不随界面语言切换。
        //   用于标题栏 × 关闭 / - = 弹出停靠 / < > ? 等"纯图标"字符按钮 ——
        //   与表情字符同理：这类符号的字形属于品牌视觉的一部分，
        //   不应因中英文切换而跟着换字体变样。
        static juce::Font iconFont (float height, int styleFlags = juce::Font::plain);

        // 图标按钮的字符绘制：把 glyph 画在 area 的"视觉中心"。
        //   · drawText(..., Justification::centred) 是按字体行框（ascent + descent）
        //     垂直居中的：不同风格的字体 x-height / descent 比例差别很大
        //     （Orbitron / Exo 2 / VT323 / Open Sans ...），同一个 x / _ / * / L
        //     会上下漂 1~3px，表现为"切风格后标题栏按钮字符跑位"。
        //   · 这里改用 GlyphArrangement 取真实墨迹包围盒再对齐中心，任何字体下
        //     都落在按钮的视觉中心。
        //   · 像素复古（SkinId::pinkXP）仍走旧路径（行框居中 + 调用方手调偏移），
        //     保证默认风格逐像素不变；pixelSkinDx / pixelSkinDy 即那组旧偏移。
        static void drawIconGlyph (juce::Graphics& g,
                                   const juce::String& glyph,
                                   juce::Rectangle<int> area,
                                   float fontHeight,
                                   juce::Colour colour,
                                   int pixelSkinDx = 0,
                                   int pixelSkinDy = 0);

        // ∞ 专用：与语言无关的等比符号字体。
        //   中文像素字体里 ∞ 是空白字形，英文 UI 字体（Silkscreen）也没有它，
        //   会落到系统回退字体 —— 不同回退字体的 ∞ 字形大小差异极大
        //   （Apple Symbols 只有约 0.19 字高，Arial Unicode MS 约 0.32 字高）。
        //   这里显式以 Arial Unicode MS 为主字体，保证字形饱满、跨机器一致；
        //   缺失时按 symbolFallbackFamilies() 回退。字号换算与 iconFont 相同
        //   （1.5x + uiScale，不套语言包 fontScale），中英文界面完全一致。
        static juce::Font infinityFont (float height, int styleFlags = juce::Font::plain);

        // 当前界面字体是否为 CJK 像素字体（非英文 Silkscreen）。
        //   CJK 方块字紧贴 em 顶部、descent 很小，垂直居中时视觉偏上；
        //   标题栏等关键位置用它决定是否做 1px 向下微调。
        static bool cjkFontActive();

        // ---- 混排文本 run 化（符号字体 + 语言字体混排）----
        struct Run
        {
            juce::String text;
            bool         symbol = false;   // true = 用英文 UI 字体
        };

        // 按字符类别把文本切成若干 run（CJK/拉丁 与 装饰符号分开）。
        //   英文界面 / 纯 CJK 文本只会得到 1 个 run（零额外开销）。
        static std::vector<Run> splitRuns (const juce::String& text);

        // run 宽度（与 drawText 完全一致；走 GlyphArrangement，含系统回退字形）。
        //   注意：不能用 Font::getStringWidthFloat —— 它按 Silkscreen 的 notdef
        //   宽度测量，会明显小于回退后的真实宽度。
        static float getTextWidth (const juce::String& text, const juce::Font& baseFont);

        // 以 run 为单位绘制单行文本（不会因"放不下"丢字）：
        //   · baseFont 决定普通文字的字体、行高与基线；
        //   · 符号 run 用同高度的英文 UI 字体；
        //   · 支持 left / centred / right + top / centred / bottom。
        //   文本含 \n 时退回整串绘制（多行场景很少且不需要 run 化）。
        static void drawText (juce::Graphics& g,
                              const juce::String& text,
                              juce::Rectangle<int> area,
                              juce::Justification justification,
                              const juce::Font& baseFont);

        // 把文本按 run 追加到 AttributedString（tooltip 多行排版用）。
        static void appendRuns (juce::AttributedString& as,
                                const juce::String& text,
                                const juce::Font& baseFont,
                                juce::Colour colour);

    private:
        static juce::Typeface::Ptr getSymbolTypeface();   // 缓存的英文 UI 字体

        // 给定高度生成"英文 UI 字体 + 系统符号回退"的 Font
        static juce::Font makeSymbolFont (float height);
    };

    // ==========================================================
    // 静态文本位图缓存（v2.9.6 性能）
    //   mac 上 Editor GL（CPE）下 drawText 每帧触发塑形 + 逐 glyph GL 调用，
    //   静态文本（标题/轴标签/标签）应一次性 CPU 光栅化成 Image，此后每帧
    //   仅一次 drawImageAt。shadowColour 非透明时额外叠一层 1px 偏移阴影。
    //   key 含文本/字号/颜色/缩放，主题切换后自然失效；容量有上限保护。
    // ==========================================================
    //   注意：返回 1x 位图。Retina 下会被放大且走 JUCE 变换采样慢路径，
    //   绘制场景请优先用下面的 cachedStaticText / drawCachedText。
    juce::Image cachedStaticTextImage (const juce::String& text,
                                       float fontHeight,
                                       int styleFlags,
                                       juce::Colour colour,
                                       juce::Colour shadowColour = juce::Colours::transparentBlack,
                                       bool axisFont = false);

    // 设备分辨率静态文本位图（mac 性能）：按 g 的物理像素缩放光栅化，
    //   getWidth/getHeight 为逻辑尺寸（与 cachedStaticTextImage 的 Image 尺寸一致），
    //   drawAt 对齐到设备像素后单次 blit；与 drawImageAt 一样按当前填充色 alpha 调制。
    struct StaticText
    {
        juce::Image image;           // 设备分辨率像素
        float scale      = 1.0f;     // 设备像素 / 逻辑像素
        int   width      = 0;        // 逻辑尺寸
        int   height     = 0;
        float textWidth  = 0.0f;     // 文本测量宽度（逻辑）
        float boxHeight  = 0.0f;     // 位图内排版框高度（逻辑，文字在框内垂直居中）
        float lineHeight = 0.0f;     // 字体行高（逻辑）
        float textTop    = 0.0f;     // 位图内文字行顶部偏移（逻辑）
        float originX    = 0.0f;     // 位图内文字左缘 / 排版框顶部偏移（逻辑；
        float boxTop     = 0.0f;     //   含符号回退字形的文本四周留白，防止字形被位图裁掉）

        bool isValid()   const noexcept { return image.isValid(); }
        int  getWidth()  const noexcept { return width; }
        int  getHeight() const noexcept { return height; }
        void drawAt (juce::Graphics& g, float x, float y) const;
    };

    StaticText cachedStaticText (juce::Graphics& g,
                                 const juce::String& text,
                                 float fontHeight,
                                 int styleFlags,
                                 juce::Colour colour,
                                 juce::Colour shadowColour = juce::Colours::transparentBlack,
                                 bool axisFont = false);

    // g.drawText 的静态文本替代：排版与 drawText(text, area, justification, false)
    //   一致（放不下时自动退回 drawText，保持其"整颗丢弃溢出 glyph"的行为）。
    //   text 传原文（内部做 y2k::tr）；字体 = getFont / getAxisFont(fontHeight, styleFlags)。
    //   副作用：g 的当前颜色被设为 colour（与 setColour + drawText 一致）；字体不变。
    void drawCachedText (juce::Graphics& g,
                         const juce::String& text,
                         juce::Rectangle<int> area,
                         juce::Justification justification,
                         float fontHeight,
                         int styleFlags,
                         juce::Colour colour,
                         bool axisFont = false);

    void drawCachedText (juce::Graphics& g,
                         const juce::String& text,
                         juce::Rectangle<float> area,
                         juce::Justification justification,
                         float fontHeight,
                         int styleFlags,
                         juce::Colour colour,
                         bool axisFont = false);

    // 静态文本位图的基准字体（与对应的取字体函数完全一致）
    enum class StaticTextFont
    {
        ui,          // getFont (h, style)
        axis,        // getAxisFont (h, style)
        symbolAuto,  // SymbolGlyphs::getFont (shown, h, style)
        button,      // SymbolGlyphs::buttonFont (shown, h, style)
        icon         // SymbolGlyphs::iconFont (h, style)
    };

    // SymbolGlyphs::drawText(g, shown, area, just, <fontKind 对应字体>) 的静态文本替代：
    //   超出 area 的部分按裁剪处理（不丢 glyph）。
    //   translate = true 时 shown = y2k::tr(text)，否则 shown = text。
    //   shadowColour 非透明时位图内叠 (1,1) 偏移阴影，颜色按原样烘焙，此时以不透明
    //   填充色绘制（不做 alpha 调制）；否则按 colour 的 alpha 调制。
    //   副作用：g 的当前颜色被改写（与 setColour + drawText 一致）；字体不变。
    void drawCachedSymbolText (juce::Graphics& g,
                               const juce::String& text,
                               juce::Rectangle<int> area,
                               juce::Justification justification,
                               float fontHeight,
                               int styleFlags,
                               juce::Colour colour,
                               StaticTextFont fontKind = StaticTextFont::ui,
                               juce::Colour shadowColour = juce::Colours::transparentBlack,
                               bool translate = true);

    // 高频变化数值读数的调用点私有单槽缓存：位图仅保存在调用方实例内，
    //   绝不写入全局 1024 槽 staticTextCache（杜绝冲刷静态标签纹理），数值未变时零锁 O(1) 贴图。
    struct DynamicTextSlot
    {
        StaticText   baked;
        juce::String lastText;
        float        lastFontHeight = 0.0f;
        int          lastStyleFlags = 0;
        juce::uint32 lastRgb        = 0;
        float        lastUiScale    = 0.0f;
        float        lastScale      = 0.0f;
        juce::uint32 lastFontGen    = 0;
        juce::uint32 lastLangGen    = 0;
        bool         lastAxisFont   = false;
        bool         lastTranslate  = false;

        void draw (juce::Graphics& g,
                   const juce::String& text,
                   juce::Rectangle<float> area,
                   juce::Justification justification,
                   float fontHeight,
                   int styleFlags,
                   juce::Colour colour,
                   bool axisFont = false,
                   bool translate = false);

        void draw (juce::Graphics& g,
                   const juce::String& text,
                   juce::Rectangle<int> area,
                   juce::Justification justification,
                   float fontHeight,
                   int styleFlags,
                   juce::Colour colour,
                   bool axisFont = false,
                   bool translate = false)
        {
            draw (g, text, area.toFloat(), justification, fontHeight, styleFlags, colour, axisFont, translate);
        }
    };

    // ==========================================================
    // UI 密度缩放（低分辨率适配）
    //   低分辨率屏幕上，标题栏 / 工具栏 / 模块面板 chrome 的固定像素
    //   尺寸会挤占过多仪表显示区。这里提供全局缩放因子，让所有 chrome
    //   尺寸与正文字号按屏幕逻辑分辨率统一缩放（0.75 ~ 1.3）。
    //   · 仅在 UI 线程读写（所有布局/绘制都发生在 UI 线程）。
    //   · getFont 内部会自动乘上该因子；坐标轴刻度 getAxisFont 不缩放。
    // ==========================================================
    float uiScale() noexcept;                                   // 当前密度缩放因子
    int   ui (int px) noexcept;                                 // round(px * uiScale())，最小 1
    // One title pitch for the app, docked and floating modules, across every material.
    inline constexpr int kMeterTitleHeightPx = 22;
    inline int meterTitleHeight() noexcept { return ui (kMeterTitleHeightPx); }

    void  setUiScale (float s) noexcept;                        // 由 Editor 按显示器分辨率设置

    // 按显示屏逻辑分辨率计算建议缩放。参数由 Editor 的 resolveUiScaleArea() 提供：
    //   · Windows → totalArea（userArea 会被任务栏 / 自己的 AppBar 驻留压缩，
    //     stick 条拉高时会误判矮屏）；
    //   · macOS   → userArea（菜单栏 / Dock 是真实可用空间，且没有 stick/AppBar）。
    float uiScaleForDisplay (const juce::Rectangle<int>& displayArea) noexcept;

    // ==========================================================
    // stick 驻留态（Windows AppBar）
    //   AppBar 会真实压缩系统工作区（userArea），而 JUCE 的 PopupMenu /
    //   ComboBox 下拉用 userArea 做边界约束 —— 不告诉它驻留状态的话，菜单会
    //   被整体推到条带上方、远离鼠标。这里由 Editor 在进入/退出/切换 T/B 时
    //   更新；LnF 依此把弹窗的允许区域放宽到整个显示器，让菜单贴着控件/鼠标
    //   弹出（可以盖在条带上）。macOS 不会进入该状态。
    // ==========================================================
    void setStickDockState (bool active, bool bottom) noexcept;
    bool isStickDockActive() noexcept;
    bool isStickDockBottom() noexcept;

    // ==========================================================
    // 全屏菜单宿主（Windows 专项）
    //   "伪全屏"（双击标题栏 / MV / Only Milkdrop 预设）在任务栏隐藏时会让主窗口
    //   正好铺满整块显示器。此时 Windows 把这类"无边框 + 置顶 + 铺满整屏 + 整个
    //   UI 通过一张 GL 表面呈现"的窗口按全屏窗口处理，JUCE 为 PopupMenu 创建的
    //   独立顶层弹窗虽然确实存在（Alt-Tab 能看到它在后面），却会被压在主窗口
    //   表面之下 —— 表现就是"点了下拉框/右键菜单没反应"。
    //
    //   唯一可靠的做法：把菜单挂进窗口自己的 GL 表面内部（OpenGLContext 的挂载点，
    //   也就是 Editor），让它成为窗口内容的一部分，彻底不依赖系统窗口 Z 序。
    //
    //   返回 nullptr 表示"不启用"，菜单继续走 JUCE 默认的独立顶层窗口，可以自由
    //   伸出窗口外。以下情况一律返回 nullptr，保证普通窗口模式零行为变化：
    //     · 非 Windows（macOS 走原生全屏，弹窗层级本来就是对的）
    //     · 非 Standalone（VST3/AU 顶层窗口归宿主，不能往里塞子组件）
    //     · 主窗口没有铺满整块显示器（任务栏可见 / 普通窗口 / stick 驻留条）
    // ==========================================================
    juce::Component* getInWindowMenuHost (juce::Component* targetComponent);

    // 菜单允许区域修正（bug2）：默认允许区域是 display->userArea，但
    //   · stick 驻留态（Windows）：控件位于 AppBar 条带内（userArea 之外）；
    //   · macOS 原生全屏：窗口铺满 totalArea（盖住菜单栏/Dock），而 userArea 仍扣除了它们；
    //   · 控件中心本来就不在 userArea 内（贴边条状窗口等）。
    //   这些情况下 JUCE 会把菜单 clamp 到 userArea，表现为"菜单跑到离控件很远的地方"。
    //   命中任一条件时把允许区域放宽到整块显示器（扣掉安全区），菜单就会贴着
    //   anchor 展开。ComboBox 下拉与自绘按钮的 PopupMenu 都应经过这里。
    juce::PopupMenu::Options withFullScreenMenuArea (juce::PopupMenu::Options options,
                                                     juce::Component& anchor);

    // 格式化频率读数：<1kHz 显示 "xxx Hz"，>=1kHz 显示 "x.x kHz"
    juce::String formatFreqHz(float hz);

    // 频率 → 音名（十二平均律，A4 = 440 Hz），返回带八度的名字（如 "A4"）。
    //   超出 16 Hz–20 kHz 或非法值返回空串（调用方据此决定是否追加读数）。
    juce::String noteNameForHz(float hz);

    // 前景文字色（可读性兜底）：
    //   主题 ink 相对 fill 的 WCAG 对比度 >= minContrast 时原样返回 ink；
    //   否则在 ink / selInk / 纯黑 / 纯白中挑对比度最高者。
    //   用途：底色取"面"(face)而非画布(content)的绘制（读数气泡、Win95 弹窗、
    //   调色面板行等）。Starlight / Cyber Lilac 的 face 与 ink 同为深色
    //   （对比度 1.48:1 / 1.04:1），不兜底就是"气泡框在、文字看不见"。
    juce::Colour readableInkOn (juce::Colour fill, float minContrast = 4.5f);

    // 鼠标悬停标尺：在仪表区域 canvas 内以 pos 为中心绘制十字线，
    // 并在鼠标右上方绘制读数框（readout 为读数文本）。用于频谱类/
    // 时序类模块的悬停读数，读数只与鼠标位置有关，与音频信号无关。
    void drawHoverRuler(juce::Graphics& g, juce::Rectangle<int> canvas,
                        juce::Point<int> pos, const juce::String& readout);

    // ======================================================
    // 主题系统（运行时可切换）
    // ======================================================
    enum class ThemeId
    {
        bubblegum,    // 🌸 糖果粉
        starlight,    // 🌌 星空深蓝 + 黄星
        cyberLilac,   // 🪩 赛博紫 + 青
        tangerinePop, // 🍊 橘色波普 + 奶油
        aquaPearl,    // 🪞 水蓝珠光
        matchaSoda,   // 🫧 苏打绿 + 粉
        jungle,       // 🌿 丛林深绿
        winXP,        // 🪟 Windows XP 经典配色（Luna 蓝 / 绿草地）
        crimsonNoir,  // 🩸 红黑暗夜（深酒红 + 漆黑）
        voidGrey,     // ⬛ 纯黑灰（OLED 友好的暗色极简）
        paperGrey,    // ⬜ 纯白灰（纸面极简，亮色）
        custom,       // 🎨 用户自定义（通过预览方块调色板生成）
        blackPink     // 🖤💗 黑粉（黑色主基调 + 粉色强调，千禧年 Y2K 风格）
    };

    // 桌面纹理样式
    enum class DesktopPattern
    {
        checker,     // 棋盘格（默认）
        pixelStars,  // 像素小星星
        scanGrid,    // 网格扫描线
        bigDots,     // 大圆点
        bubbles,     // 横条泡泡
        diagStripes, // 斜条纹
        hearts,      // 像素爱心（均匀排列的小桃心）
        zigzag,      // 锯齿波纹
        crossHatch,  // 交叉斜线网
        pixelFlower  // 像素小花（中心+四花瓣）
    };

    // 单一主题定义
    struct Theme
    {
        ThemeId        id;
        juce::String   displayName;   // UI 显示名（含 emoji）
        juce::String   keywordHint;   // 关键词（tooltip 用）

        juce::Colour pink50, pink100, pink200, pink300, pink400, pink500, pink600, pink700;
        juce::Colour hl, face, shdw, dark;
        juce::Colour ink, sel, selInk;
        juce::Colour desktop, desktop2;
        juce::Colour content;         // 模块画布底色（浅色、保持文字可读）
        juce::Colour btnFace;         // 按钮/小控件底色（深色主题下也保持浅色）

        juce::Colour swatch;          // 调色板色票（UI 选择器里显示的色块）

        DesktopPattern desktopPattern;

        // 模块标题栏左侧的文本符号图标（跟随主题变化）
        const char* titleIconText;

        // ---- 调色板重构扩展字段（S3，带默认值，12 个预设无需改动）----
        juce::Colour accent2;                    // 次强调色
        juce::Colour danger, warn, ok;           // 语义状态色
        std::array<juce::Colour, 8> chartRamp;   // 图表渐变（默认透明 → 回退 pink 阶梯）
    };

    // 取所有预设主题（按 ThemeId 顺序排列）
    const std::vector<Theme>& getAllThemes();

    // 取当前激活主题
    ThemeId     getCurrentThemeId();
    const Theme& getCurrentTheme();

    // 切换主题（写入全局调色板变量 + 触发 onThemeChanged 回调）
    void applyTheme(ThemeId id);

    // 根据用户指定的双色生成并应用自定义主题
    //   primary（左）：accent 强调色 → pink50-700（图表色階：频谱/波形/示波器）、sel（标题栏+
    //                 推子轨道）、swatch（Spectrogram 瀑布图主色）、desktop2（纹理）
    //   secondary（右）：base 基色 → desktop/content/btnFace（背景/画布/按钮）、
    //                    hl/face/shdw/dark（Win95 边框）、ink（正文墨色）
    //   v2.10 起内部改走 OKLCH 生成器：双色 fit 成 ThemeSpec → applyThemeFromSpec，
    //   视觉接近旧外观但由护栏保证质量（R20 迁移）。
    void applyCustomTheme(juce::Colour primary, juce::Colour secondary);

    // 获取当前自定义主题的两种颜色（供 ThemeSwatchBar 绘制预览方块）
    juce::Colour getCustomPrimary();
    juce::Colour getCustomSecondary();

    // 当前激活的主题是否为自定义主题
    bool isCustomThemeActive();

    // ==================================================
    // 调色板重构（Palette Redesign）对外 API（S2）
    //   applyTheme / applyCustomTheme 保留；模块仍读 PinkXP::pinkXXX 等符号。
    //   新链路：ThemeSpec → PaletteGenerator → Theme(19+扩展槽位) → 写入 + 通知。
    // ==================================================

    // 由 ThemeSpec 生成并应用完整主题（实时预览/自定义主题共用）
    //   outGen 非空时回传本次生成的 GeneratedTheme，避免调用方重复调用 y2kpal::generate()。
    void applyThemeFromSpec(const y2kpal::ThemeSpec& spec,
                            const juce::String& displayName,
                            y2kpal::GeneratedTheme* outGen = nullptr);

    // 调色工作室交互拖动期间的轻量实时预览状态：
    //   true  → 桌面/工作区走 GPU 直绘预览、静态文本未命中时直接 GPU 字形绘制（不冲爆缓存）、
    //           ToyBox Emoji 图集延后失效，实现 60Hz+ 流畅零掉帧拖动；
    //   false → 恢复完整高精度离线纹理缓存与全量重建（松手终帧提交时执行一次）。
    void setThemeLivePreviewActive (bool active) noexcept;
    bool isThemeLivePreviewActive() noexcept;

    // 窗口边界实时拖拽缩放态（跨线程原子引用计数，0 锁开销）：
    //   · 激活期间：桌面纹理/工作区底纹/SkinCraft 尺寸缓存/模块静态位图缓存走 GPU 轻量直绘，
    //     MilkDrop 保持当前离屏 FBO 尺寸由 GPU 线性拉伸（避免持 MessageManager 锁重建与双渲染），
    //     Waveform/Spectrogram 延迟到松手后重建历史网格，Workspace 延迟到松手后再提交 Undo 基线与落盘；
    //   · 松手或停顿结算后：引用计数归零，立即重建高精度离线缓存并提交一次 Undo/持久化。
    void beginInteractiveWindowResize() noexcept;
    void endInteractiveWindowResize() noexcept;
    bool isInteractiveWindowResizeActive() noexcept;

    // 当前主题对应的 ThemeSpec（SSOT 唯一事实源）：
    //   · 若当前为生成器主题（custom），返回其原始 spec；
    //   · 若当前为官方预设，直接返回该预设的真实 ThemeSpec（叠加任何预设装饰覆盖），
    //     不再做有损双色反推，保证打开控制台 → SAVE → 再次应用 100% 零漂移。
    y2kpal::ThemeSpec getCurrentThemeSpec();

    // ---- 官方预设的装饰覆盖（桌面纹理 / 标题图标，用于兼容旧存档 ui.presetPattern/Icon）----
    struct PresetDecor
    {
        bool            active         = false;
        ThemeId         id             = ThemeId::blackPink;
        y2kpal::Pattern pattern        = y2kpal::Pattern::Checker;
        int             titleIconIndex = -1;   // -1 = 沿用预设自带图标；0..11 = 调色工作室候选图标
    };

    PresetDecor getPresetDecor();
    // 只写状态不提交（启动 / 读工程时在 applyTheme 之前调用；active=false 即清除）
    void setPresetDecor(const PresetDecor& decor);
    void restorePresetDecor (ThemeId id, int pattern, int icon);
    // 对当前主题立即生效并提交：修改纹理 / 标题图标
    void applyPresetDecor(y2kpal::Pattern pattern, int titleIconIndex);
    // 图标文本在调色工作室 12 个候选中的索引；不在候选中返回 -1
    int titleIconIndexOf(const char* iconText);

    // 供 ThemeLibrary 应用"我的主题"（命名主题，随 ui.themeLibrary 持久化）
    void applyUserTheme(const y2kpal::ThemeSpec& spec, const juce::String& name);

    // 当前自定义主题的显示名（供色票条展示）
    juce::String getCustomThemeName();

    // 订阅主题变更事件（例如顶层 Editor 注册一个 repaint 全局刷新）
    // 返回订阅 token，调用 unsubscribeThemeChanged(token) 取消。
    using ThemeChangedCallback = std::function<void()>;
    int  subscribeThemeChanged(ThemeChangedCallback cb);
    void unsubscribeThemeChanged(int token);

    // 不改配色、只把"主题已变更"广播给全部订阅者。
    //   界面语言切换后复用这条链路：各模块订阅回调里本来就会失效静态文字层 /
    //   GL 快照 / 位图缓存并重绘，换字体后需要的正是同一套刷新。
    void notifyThemeSubscribers();

    // ======================================================
    // 视觉风格（Skin）—— 与颜色主题正交
    //   颜色主题决定"用什么颜色"，风格决定"形状与质感"（凸起/凹陷/按下/
    //   标题栏/硬阴影/桌面底纹/滚动条）。所有风格都只读取当前主题的配色槽位，
    //   因此任意主题 × 任意风格都可组合。
    //   · 分派点：drawRaised / drawRaisedFrame / drawSunken / drawPressed /
    //     drawHardShadow / drawDesktop / drawPinkTitleBar / PinkXPLookAndFeel，
    //     以及 GL 直渲染的 GlDirectModuleBase::appendSunkenFrame。
    //   · 外框厚度保持 2px（与旧版一致），调用方的内缩布局不受影响。
    //   · SkinId 按整数持久化（ui.skinId / 插件态 skinId）：只追加不重排。
    // ======================================================
    enum class SkinId
    {
        pinkXP = 0,   // Windows 经典（保留旧 ID 和经典桌面 / 月神桌面两种子款）
        chrome = 1,   // 千禧金属（拉丝金属渐变 + 镜面高光 + 铬质标题栏）
        modern = 2,   // 现代简约（演播室极简：1px 细描边 + 微抬升边 + 4-5px 圆角 + 轻 Mica 桌面）
        glass  = 3,   // 玻璃（窗口内模拟毛玻璃：纵向通透渐变 + 上沿镜面高光 + 半透明细边；全部不透明绘制）
        neon   = 4,   // 霓虹赛博（深色桌面 + 透视网格 + 发光灯管描边 + 彩色辉光阴影）
        crt    = 5,   // CRT 终端（磷光单色描边 + 扫描线 + 暗角；等宽终端字体）
        fluent = 6,   // [已合并至 modern] 保留枚举整数兼容旧存档；skinFromInt(6) / applySkin(6) 均映射至 modern
        greenScreen = 7, // [已迁移至 BackdropMode::greenScreen] 保留枚举整数兼容旧存档；applySkin(7) 切背景模式不改视觉风格
        pixelClassic = 8, // 像素经典（独立风格，无子款）
        blueberryMD = 9,
        midnightVCD = 10,
        dolphinDeck = 11,
        purikura = 12,
        basementRave = 13,
        flipPhone = 14,
        airPop = 15,
        miniDV = 16,
        redline = 17
    };

    inline constexpr bool isMillenniumSkin (SkinId id) noexcept
    {
        return id >= SkinId::blueberryMD && id <= SkinId::redline;
    }

    inline constexpr bool hasTrioDisplayRim (SkinId id) noexcept
    {
        return id == SkinId::airPop || id == SkinId::miniDV || id == SkinId::redline;
    }

    inline constexpr bool usesPixelBevel (SkinId id) noexcept
    {
        return id == SkinId::pinkXP || id == SkinId::pixelClassic;
    }

    struct SkinInfo
    {
        SkinId      id;
        const char* displayName;   // 英文源文案（翻译键）
    };

    // Menu order is independent of persisted IDs. Variant families expand in SkinVariantMenu.
    const std::vector<SkinInfo>& getAllSkins();
    SkinId getCurrentSkin() noexcept;
    // 越界 / 未知值 / 遗留 greenScreen(7) 回退 pinkXP(0)；遗留 fluent(6) 映射至 modern(2)
    SkinId skinFromInt (int raw) noexcept;
    // 切换视觉风格（保持当前 BackdropMode 不变）；传入遗留 SkinId::greenScreen 时转为切换绿幕背景模式
    void applySkin (SkinId id);

    // Two independent chrome preferences. Keep legacy skin IDs, logo and FX selection unchanged.
    // pinkXP: 0 Classic, 1 Luna. chrome: 0 Ice, 1 Mercury. -1 leaves an unrelated family alone.
    int getSkinVariant (SkinId id) noexcept;
    bool isSkinVariantChange() noexcept; // true only during a synchronous, same-skin chrome refresh
    void applySkinVariant (SkinId id, int variant);
    void restoreSkin (SkinId id, int pixelVariant, int metalVariant);
    // Old files with a concrete dual-style skin but no variant always open in its first finish.
    void restoreSavedSkin (int rawSkin, int pixelVariant, int metalVariant);
    // Only the style selector calls this. Opening a session never replaces its saved colours.
    void applyMatchingSkinPalette();

    // 风格辅助：在 fill 上取一条可见的细描边色（不透明；亮底压暗、暗底提亮）。
    //   现代简约风格的 CPU 描边与 GL 画布凹槽共用，保证两条绘制路径一致。
    juce::Colour skinHairlineOn (juce::Colour fill, float amount = 0.20f) noexcept;

    // 风格是否使用"扁平小控件"（圆角按钮 / 胶囊滚动条 / 细分隔线）：
    //   modern / glass / neon。LnF 与 GL 凹槽共用同一判定。
    bool skinUsesFlatControls (SkinId id) noexcept;

    // ======================================================
    // 背景模式（BackdropMode）—— 与视觉风格及所有配色主题 100% 正交
    //   · normal                  : 非绿幕模式（正常不透明桌面与外壳）
    //   · greenScreen             : 绿幕模式（#00FF00 纯绿抠像，完整继承当前视觉风格的仪表工艺与字体）
    //   · transparent             : 透明模式（真透明覆层 + 悬停显露交互，完整继承当前视觉风格）
    //   · transparentClickThrough : 透明穿底模式（与透明模式视觉一致，但 OS 级鼠标点击穿透、不显露外壳，
    //                               仅 Standalone 生效；重启自动降级回 transparent）
    //   悬停显露：进程内单个 20Hz 定时器轮询鼠标所在区域（transparentClickThrough 下停表且恒不显露），
    //   变化时重绘新旧区域并通知订阅者。
    // ======================================================
    enum class BackdropMode
    {
        normal                  = 0,
        greenScreen             = 1,
        transparent             = 2,
        transparentClickThrough = 3
    };

    inline bool isInteractiveOverlay (BackdropMode mode) noexcept
    {
        return mode == BackdropMode::transparent || mode == BackdropMode::greenScreen;
    }

    BackdropMode getBackdropMode() noexcept;
    BackdropMode backdropModeFromInt (int raw) noexcept;
    void         applyBackdropMode (BackdropMode mode);

    // 兼容旧存档：判断旧 skinId 整数是否为遗留绿幕值 (7)
    bool         isLegacyGreenScreenSkinInt (int raw) noexcept;

    // 当前是否处于抠像 / 透明背景模式（greenScreen、transparent 与 transparentClickThrough 均返回 true）
    bool         isChromaKeySkin() noexcept;
    bool         isGreenScreenBackdrop() noexcept;
    // 当前是否处于透明背景渲染管线（transparent、transparentClickThrough 或壁纸模式纯透明曲线叠加均返回 true）
    bool         isTransparentBackdrop() noexcept;
    // 当前是否处于 OS 顶层窗口级透明覆层模式（仅常规 transparent / transparentClickThrough 且非壁纸模式时返回 true）
    bool         isOsWindowTransparentBackdrop() noexcept;
    // 当前是否处于透明穿底模式（仅 transparentClickThrough 返回 true）
    bool         isClickThroughBackdrop() noexcept;

    // 透明 / 绿幕 / 透明穿底模式下用户可勾选保留的界面元素分组开关（默认全 false，与既有全隐藏体验 100% 一致）
    struct BackdropVisibility
    {
        bool appTitleBar     = false; // 窗口外框：顶部标题栏与窗口按钮
        bool bottomToolbar   = false; // 窗口外框：底部工具栏与控件
        bool canvasBackdrop  = false; // 窗口外框：画布底纹与桌面贴画
        bool moduleChrome    = false; // 模块外观：模块标题栏、边框与行内按钮
        bool moduleBackplate = false; // 模块外观：模块内容底板与读数卡片
        bool moduleGuides    = false; // 模块外观：网格线、刻度标签与准星参考线
    };

    BackdropVisibility getBackdropVisibility() noexcept;
    void               setBackdropVisibility (const BackdropVisibility& v);
    void               resetBackdropVisibility();
    bool               hasAnyBackdropVisibilityOverride() noexcept;

    // Windows 动态桌面壁纸模式专属选项（与常规透明/绿幕模式完全独立持久化）
    enum class WallpaperBackdropStyle : int
    {
        themeBackdrop          = 0, // 软件主题底纹（默认：Y2K 主题桌面 + 16:9 像素网格垫板）
        originalCleanOverlay   = 1, // 保留原桌面壁纸 · 纯透明曲线叠加（隐藏模块底板）
        originalWithBackplates = 2  // 保留原桌面壁纸 · 保留模块底板（四周与缝隙透出原桌面壁纸）
    };

    enum class WallpaperRetroFilter : int
    {
        none           = 0, // 无滤镜
        crtScanlines   = 1, // CRT 扫描线
        y2kPixelMosaic = 2, // Y2K 像素点阵
        vhsTapeBleed   = 3, // VHS 磁带色散
        themeDuotone   = 4, // 主题双色调映射
        phosphorMono   = 5  // 荧光绿终端单色
    };

    struct WallpaperOptions
    {
        WallpaperBackdropStyle backdropStyle        = WallpaperBackdropStyle::themeBackdrop;
        WallpaperRetroFilter   retroFilter          = WallpaperRetroFilter::none;
        float                  wallpaperDimming     = 0.25f; // 0.00 ~ 0.85（原壁纸压暗度，防亮色壁纸淹没波形）
        float                  wallpaperSaturation  = 1.00f; // 0.00 ~ 1.50（原壁纸饱和度，0% 为纯黑白原壁纸衬托霓虹曲线）
        float                  filterIntensity      = 0.75f; // 0.10 ~ 1.00（复古滤镜混合强度）
        float                  meterOpacity         = 1.00f; // 0.15 ~ 1.00（壁纸仪表整体透明度）
        bool                   alwaysFillFullScreen = false; // false=跟随原窗口大小 1:1 居中；true=始终全屏铺满
        bool                   showChartGuides      = true;  // 是否保留图表刻度标签与参考网格线
        bool                   autoFadeOnSilence    = false; // 静音时自动淡出仪表（仅露底景/原壁纸，有声音自动亮起）
        bool                   audioReactivePulse   = false; // 音频律动底景微亮呼吸

        bool operator== (const WallpaperOptions& o) const noexcept
        {
            return backdropStyle == o.backdropStyle
                && retroFilter == o.retroFilter
                && std::abs (wallpaperDimming - o.wallpaperDimming) < 1.0e-4f
                && std::abs (wallpaperSaturation - o.wallpaperSaturation) < 1.0e-4f
                && std::abs (filterIntensity - o.filterIntensity) < 1.0e-4f
                && std::abs (meterOpacity - o.meterOpacity) < 1.0e-4f
                && alwaysFillFullScreen == o.alwaysFillFullScreen
                && showChartGuides == o.showChartGuides
                && autoFadeOnSilence == o.autoFadeOnSilence
                && audioReactivePulse == o.audioReactivePulse;
        }
        bool operator!= (const WallpaperOptions& o) const noexcept { return ! (*this == o); }
    };

    WallpaperOptions getWallpaperOptions() noexcept;
    void             setWallpaperOptions (const WallpaperOptions& opts);
    void             resetWallpaperOptions();
    bool             hasNonDefaultWallpaperOptions() noexcept;
    void             setWallpaperRuntimeActive (bool active) noexcept;
    bool             isWallpaperRuntimeActive() noexcept;
    bool             isWallpaperOriginalBackdrop() noexcept;
    bool             isWallpaperCleanOverlay() noexcept;
    using WallpaperOptionsCallback = std::function<void (const WallpaperOptions&)>;
    int              subscribeWallpaperOptionsChanged (WallpaperOptionsCallback cb);
    void             unsubscribeWallpaperOptionsChanged (int token);

    // 统一语义谓词：在透明 / 绿幕 / 透明穿底 / 壁纸叠加模式下结合用户勾选开关与悬停显露判断是否隐藏对应界面元素
    bool shouldHideAppTitleBar (const juce::Component& editor);
    bool shouldHideBottomToolbar (const juce::Component& workspace);
    bool shouldHideModuleChrome (const juce::Component& panel);
    bool shouldHideModuleBackplate() noexcept;
    bool shouldHideModuleGuides() noexcept;
    bool shouldHideCanvasBackdrop() noexcept;

    // 透明模式 / 透明穿底模式的整体透明度（0.15 ~ 1.0，线程安全原子读取，GL 线程零锁访问）
    constexpr float kMinTransparentOpacity = 0.15f;
    float getTransparentOpacity() noexcept;
    void  setTransparentOpacity (float opacity);
    using TransparentOpacityCallback = std::function<void(float opacity)>;
    int   subscribeTransparentOpacityChanged (TransparentOpacityCallback cb);
    void  unsubscribeTransparentOpacityChanged (int token);
    // 背景清屏色：greenScreen -> 0xFF00FF00，transparent -> 0x00000000（normal 回退纯绿）
    juce::Colour chromaKeyBackdropColour() noexcept;
    juce::Colour chromaKeyGreen() noexcept;                    // 恒返回 0xFF00FF00
    // 强度色阶抠像：
    //   · greenScreen：t<=kGate 返回纯绿，过渡段向原色渐变；
    //   · transparent：t<=kGate 返回 alpha=0，过渡段平滑拉升 alpha（零绿边）；
    //   · normal：原样返回 c。
    juce::Colour chromaKeyFade (juce::Colour c, float t) noexcept;
    // 把组件标记为抠像/透明悬停显露区域（ModulePanel / Editor 构造时调用）
    void markChromaRegion (juce::Component& c);
    // 为悬停区域挂接可选的 chrome-only 命中谓词（用于透明模式下仅标题栏/工具栏显露 Editor chrome，
    //   工作区空白缝隙保持 100% 透明与点击穿透；传空函数可清除谓词）
    void markChromaChromeOnlyArea (juce::Component& root,
                                   std::function<bool(juce::Point<int> localPos)> isChromeHit);
    // 临时固定某个 chroma 区域保持显露（用于绿幕/透明模式下的新手引导，保证高亮的底部工具栏按钮清晰可见；退出引导时置 false 恢复自动隐身）
    void setChromaRegionPinned (juce::Component& root, bool pinned);
    // c 所属的区域当前是否处于"悬停显示"状态；非抠像/透明模式恒为 true
    bool isChromaRevealed (const juce::Component& c);
    // 订阅悬停显露区域变化（离开抠像/透明模式时也会以 (prev, nullptr) 通知）
    using ChromaRevealCallback = std::function<void(juce::Component* prev, juce::Component* next)>;
    int  subscribeChromaRevealChanged (ChromaRevealCallback cb);
    void unsubscribeChromaRevealChanged (int token);
    // 释放悬停轮询定时器（Editor 析构时调用，规避 DLL 卸载期静态析构 Timer）
    void releaseChromaHoverTracker();
}

// ==========================================================
// Pink XP LookAndFeel —— 统一所有 JUCE 控件外观
// ==========================================================
class PinkXPLookAndFeel : public juce::LookAndFeel_V4
{
public:
    PinkXPLookAndFeel();

    void drawButtonBackground(juce::Graphics&, juce::Button&,
                              const juce::Colour&, bool, bool) override;
    void drawButtonText(juce::Graphics&, juce::TextButton&, bool, bool) override;
    void drawToggleButton(juce::Graphics&, juce::ToggleButton&,
                          bool shouldDrawButtonAsHighlighted,
                          bool shouldDrawButtonAsDown) override;
    void changeToggleButtonWidthToFitText(juce::ToggleButton&) override;
    juce::Font getTextButtonFont(juce::TextButton&, int buttonHeight) override;
    juce::Font getAlertWindowTitleFont() override;
    juce::Font getAlertWindowMessageFont() override;
    juce::Font getAlertWindowFont() override;
    juce::Font getSliderPopupFont(juce::Slider&) override;
    juce::Font getMenuBarFont(juce::MenuBarComponent&, int itemIndex, const juce::String& itemText) override;
    juce::Font getTabButtonFont(juce::TabBarButton&, float height) override;
    juce::Font getSidePanelTitleFont(juce::SidePanel&) override;

    void drawLinearSlider(juce::Graphics&, int x, int y, int w, int h,
                          float sliderPos, float, float,
                          const juce::Slider::SliderStyle, juce::Slider&) override;

    juce::Font getLabelFont(juce::Label&) override;
    juce::Label* createSliderTextBox(juce::Slider&) override;

    // ---- 界面语言（y2k::i18n）延迟翻译 ----
    //   Label / ComboBox 文本在绘制时翻译（控件内部始终保存英文源文案）；
    //   字体每次绘制现取（getLabelFont），自动跟随当前语言字体。
    void drawLabel (juce::Graphics&, juce::Label&) override;
    void drawComboBoxTextWhenNothingSelected (juce::Graphics&, juce::ComboBox&, juce::Label&) override;
    // 按钮自适应宽度（AlertWindow 按钮等）按译文测量
    int getTextButtonWidthToFitText (juce::TextButton&, int buttonHeight) override;

    int getPopupMenuBorderSize() override;
    int getMenuWindowFlags() override;
    void drawPopupMenuBackground(juce::Graphics& g, int width, int height) override;

    // ---- 滚动条（Viewport / 列表）----
    //   JUCE 默认画的是 V4 的蓝灰滑块，和主题完全不搭；这里改成 XP 像素风：
    //   凹陷轨道 + 主题粉滑块（悬停 / 按下加深），颜色全部取当前主题。
    void drawScrollbar (juce::Graphics&, juce::ScrollBar&, int x, int y, int width, int height,
                        bool isScrollbarVertical, int thumbStartPosition, int thumbSize,
                        bool isMouseOver, bool isMouseDown) override;
    // 两端的箭头按钮（V2 默认会用 ScrollBar 的配色画成蓝灰小方块，同样要跟随主题）
    void drawScrollbarButton (juce::Graphics&, juce::ScrollBar&, int width, int height,
                              int buttonDirection, bool isScrollbarVertical,
                              bool shouldDrawButtonAsHighlighted,
                              bool shouldDrawButtonAsDown) override;
    void drawPopupMenuItem(juce::Graphics&, const juce::Rectangle<int>& area,
                           bool isSeparator, bool isActive, bool isHighlighted,
                           bool isTicked, bool hasSubMenu,
                           const juce::String& text, const juce::String& shortcutKeyText,
                           const juce::Drawable* icon, const juce::Colour* textColour) override;

    void drawPopupMenuSectionHeader(juce::Graphics&, const juce::Rectangle<int>& area,
                                    const juce::String& sectionName) override;
    juce::Font getPopupMenuFont() override;

    // 全局字体兜底：任何通过 LookAndFeel 请求 Typeface 的控件都优先使用
    // PinkXP 当前激活的自定义字体（Silkscreen）。这能覆盖未显式 setFont 的
    // 组件路径，避免"局部生效、整体回退系统字体"。Windows / macOS 均受益。
    juce::Typeface::Ptr getTypefaceForFont (const juce::Font&) override;

    // Popup 菜单条目理想尺寸：按实际文字宽度 + 左右内边距计算，避免
    //   ComboBox 弹出的下拉菜单宽度只等于 ComboBox 本身宽度而把长文本
    //   截断（例如 "Horizontal Bar(T)" / "Horizontal Bar(B)"）。
    //   JUCE 内部会取 max(comboBoxWidth, maxItemIdealWidth)，所以只会把
    //   popup 变宽，不会影响 ComboBox 自身或其他未使用该 item 的菜单。
    void getIdealPopupMenuItemSize(const juce::String& text, bool isSeparator,
                                   int standardMenuItemHeight,
                                   int& idealWidth, int& idealHeight) override;

    // ---- ComboBox（Pink XP 像素风）----
    //   · 灰粉凸起框体 + 右侧"▼"箭头按钮凹陷（被按下时）
    //   · 文字颜色 / 字体与 Label 统一，和主题同色系
    void drawComboBox(juce::Graphics&, int width, int height,
                      bool isButtonDown, int buttonX, int buttonY,
                      int buttonW, int buttonH, juce::ComboBox&) override;
    juce::Font getComboBoxFont(juce::ComboBox&) override;
    void positionComboBoxText(juce::ComboBox&, juce::Label&) override;

    // stick 驻留态：条带内的下拉框位于 AppBar 压缩后的工作区之外，JUCE 会把
    //   弹出菜单整体推到条带上方。这里放宽弹窗的允许区域（到整个显示器），
    //   让菜单按默认逻辑贴着下拉框展开，可以盖在条带上。
    juce::PopupMenu::Options getOptionsForComboBoxPopupMenu (juce::ComboBox&, juce::Label&) override;

    // 全屏（主窗口铺满整块显示器）时把弹出菜单挂进窗口内的 GL 表面，
    //   避免独立顶层弹窗被主窗口表面压住（详见 PinkXP::getInWindowMenuHost）。
    //   JUCE 的 MenuWindow 对【每个】菜单都会调用本方法决定父组件，所以这一个
    //   重写点即可覆盖 ComboBox 下拉、右键"添加模块"菜单以及所有其它 PopupMenu。
    //   其余情况原样返回 options.getParentComponent()，行为与 JUCE 默认完全一致。
    juce::Component* getParentComponentForMenuOptions (const juce::PopupMenu::Options&) override;

    // 诊断打点（UIPOPUP）：MenuWindow 构造末尾被 JUCE 调用（addToDesktop 已执行），
    //   与 getParentComponentForMenuOptions 的时间差 = 构造主体 + 原生窗口创建耗时。
    void preparePopupMenuWindow (juce::Component& newWindow) override;

    // 菜单窗口（JUCE MenuWindow，组件名 "menu"）跳过 DropShadower：
    //   每次弹下拉菜单都会新建临时顶层窗口，JUCE 默认给它挂 Direct2D 高斯阴影
    //   （实测 80~143ms），是"点击下拉框卡一小下"的主因。主题菜单自带凸起边框。
    //   其余窗口（主窗口等）保留基类阴影行为。
    std::unique_ptr<juce::DropShadower> createDropShadowerForComponent (juce::Component&) override;

    // ---- 悬停提示（HoverHelp / Y2KTooltipWindow）----
    //   文案格式 "标题\n正文"：标题画成粉色小标题条，正文自动换行（最宽 ~300px）；
    //   不含 \n 的单行提示只画正文。配色全部取当前主题，切主题自动跟随。
    //   位置：优先鼠标右下方，越界时翻到左侧 / 上方，并夹紧在宿主区域内。
    juce::Rectangle<int> getTooltipBounds (const juce::String& tipText,
                                           juce::Point<int> screenPos,
                                           juce::Rectangle<int> parentArea) override;
    void drawTooltip (juce::Graphics&, const juce::String& text, int width, int height) override;

    // 取消 JUCE 默认在右下角绘制的 3 条灰色缩放斜线（无边框主窗通过四边/四角透明热区直接拖拽缩放）
    void drawCornerResizer (juce::Graphics&, int, int, bool, bool) override {}
};

// 进程级单例 LookAndFeel
PinkXPLookAndFeel& getPinkXPLookAndFeel();

#endif // PBEQ_PINKXP_STYLE_H_INCLUDED
