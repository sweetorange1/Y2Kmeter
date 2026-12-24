#pragma once

#include <JuceHeader.h>
#include <array>
#include "source/ui/PinkXPStyle.h"

// ==========================================================
// SkinCraft —— 跨模块视觉风格（Skin）语义令牌 + CPU 工艺原语
//
//   职责划分：
//     · Theme（PinkXP::pink50..700 / face / content / sel / ink …）决定"配色"；
//     · SkinCraft（SkinTokens + Craft::*）决定"形状、材质、光学质感与像素精度"；
//     · 两者 100% 正交：任意 Theme × 任意 Skin 均可无损组合。
//
//   设计铁律：
//     1. 模块外框厚度维持 2px 直角（与既有内缩布局 & GL 挖洞几何严格一致）；
//     2. 像素经典与 Windows 经典（pixelClassic / pinkXP）坚持 1998-2002 硬件像素工艺：
//        0px 圆角、2px 硬斜角、整数 Bresenham 线/圆弧/圆盘、锐利像素 LED、
//        像素点阵网格、硬阴影 —— 零柔焦高斯雾与现代圆胶囊；
//     3. Green Screen（SkinId::greenScreen）零绿幕污染：无凹槽框、无未点亮底格、
//        无网格线、无后处理特效、无柔光晕染；
//     4. 仅 `crt` / `glass` / `neon` 启用画布后处理（hasCanvasFx() == true），
//        `pinkXP` / `chrome` / `modern` / `greenScreen` 严格为 false（零额外 pass）。
// ==========================================================

namespace PinkXP
{
    // ----------------------------------------------------------
    // 语义工艺枚举
    // ----------------------------------------------------------
    enum class FrameStyle
    {
        pixelBevel,       // Pixel XP：Win95/XP 2px 硬斜角 + 1px 内倒角
        machinedChrome,   // Millennium Chrome：1px 深切边 + 1px 镜面内倒角 + 顶部内阴影
        modernStudio,     // Modern Minimal：1px 干净细描边 + 底部微抬升边（吸收原 Fluent 微工艺）
        frostedGlass,     // Frosted Glass：半透明暗边 + 顶/底玻璃折光高光
        neonTube,         // Neon Cyber：深色外沿 + 强调色发光灯管双线框
        crtPhosphor,      // CRT Terminal：单色磷光强调框 + 微弱次级余辉框
        chromaNone        // Green Screen：纯绿抠像，零边框
    };

    enum class CellFinish
    {
        flatPixel,        // Pixel XP：整数像素方块 + 1px 左上高光点缀
        metallicBevel,    // Millennium Chrome：短轴金属拉丝渐变 + 1px 切边
        cleanRounded,     // Modern Minimal：微圆角演播室纯色灯块
        glossyCapsule,    // Frosted Glass：圆角亚克力胶囊 + 顶部 40% 镜面反光
        neonLit,          // Neon Cyber：暗槽底 + 发光外晕 + 高亮灯芯
        phosphorBar       // CRT Terminal：像素对齐磷光灯条 + 细微扫描线纹理
    };

    enum class GridStyle
    {
        dottedPixel,      // Pixel XP：整数像素点阵线（主线 2on/2off，次线 1on/3off）
        solidHairline,    // Chrome / Modern / Glass：细实线
        dashedTech,       // Neon Cyber：科技虚线（主线 6on/3off，次线 3on/4off）
        phosphorCrosshair,// CRT Terminal：示波器磷光标尺线（主线实线 + 次线细虚线）
        none              // Green Screen：不画网格
    };

    enum class DialFinish
    {
        pixelHardware,    // Pixel XP：Bresenham 整数像素弧/指针 + 量化抖动背光 + 像素轴心
        brushedMetal,     // Millennium Chrome：拉丝金属表盘 + 镜面指针
        studioSmooth,     // Modern Minimal：抗锯齿现代矢量表盘 + 精致细刻度环
        glassDome,        // Frosted Glass：表镜高光穹顶 + 晶莹圆润指针
        neonRings,        // Neon Cyber：暗凹表盘 + 双环辉光 + 发光指针
        crtVector         // CRT Terminal：磷光单色矢量弧 + 准星刻度 + 磷光指针
    };

    enum class WellKind
    {
        canvas,           // 主仪表/图谱画布凹槽
        card,             // 设置分组卡片 / 读数卡片
        trough,           // 电平条 / 进度条 / 推子凹槽
        badge,            // 状态标签 / 紧凑徽章
        recessed          // 通用内凹面板
    };

    enum class ControlState
    {
        normal,
        hover,
        pressed,
        active,
        disabled
    };

    // ----------------------------------------------------------
    // SkinTokens —— 各风格的纯数据（POD）工艺参数表
    //   CPU 侧（Craft / LookAndFeel / Drawer / 17 模块）与
    //   GL 侧（GlDirectModuleBase / PluginEditor）共用此单一数据源。
    // ----------------------------------------------------------
    struct SkinTokens
    {
        // ---- 核心身份 ----
        FrameStyle frameStyle         = FrameStyle::pixelBevel;
        bool       isChromaKey        = false;
        bool       pixelSnapped       = true;    // true：pinkXP & crt（GL FBO 用 GL_NEAREST，坐标整数对齐）
        bool       preferLinearGl     = false;   // false：pinkXP & crt；true：modern / chrome / glass / neon
        bool       useFlatControls    = false;
        bool       useTextShadow      = true;

        // ---- 几何圆角（外框保持 2px 直角，此处仅作用于内部控件/卡片/灯块）----
        float      controlRadius      = 0.0f;
        float      cardRadius         = 0.0f;
        float      badgeRadius        = 0.0f;
        float      barCellRadius      = 0.0f;
        float      tabRadius          = 0.0f;
        float      sliderTrackRadius  = 0.0f;
        float      sliderThumbRadius  = 0.0f;

        // ---- 材质 / 光学 ----
        float      borderStrength     = 1.0f;
        float      surfaceSheenAlpha  = 0.0f;
        float      innerShadowAlpha   = 0.0f;
        float      scanlineAlpha      = 0.0f;
        int        scanlinePitch      = 0;
        float      vignetteAlpha      = 0.0f;
        float      glowIntensity      = 0.0f;

        // 仅当风格确实需要画布后处理时返回 true：
        //   glass（顶部镜面高光带）/ neon（内沿辉光）/ crt（扫描线+暗角）→ true；
        //   pinkXP / chrome / modern / greenScreen → 严格 false（零额外 GPU/CPU pass）。
        constexpr bool hasCanvasFx() const noexcept
        {
            return ! isChromaKey
                && (scanlineAlpha > 0.0f
                    || vignetteAlpha > 0.0f
                    || surfaceSheenAlpha > 0.0f
                    || frameStyle == FrameStyle::neonTube);
        }

        // ---- 电平柱 / LED 格 ----
        CellFinish cellFinish         = CellFinish::flatPixel;
        int        defaultCellGapPx   = 1;
        float      unlitCellAlpha     = 0.15f;
        float      cellHighlightAlpha = 0.36f;
        bool       peakCapGlow        = false;
        bool       hardPixelSteps     = true;

        // ---- 曲线 / 轨迹 ----
        float      strokeWidthScale   = 1.0f;
        bool       strokeGlowPass     = false;
        float      strokeGlowWidthMul = 1.0f;
        float      strokeGlowAlpha    = 0.0f;
        float      areaFillAlphaScale = 1.0f;
        bool       antiAliasStrokes   = false;

        // ---- 网格 / 准星 ----
        GridStyle  gridStyle          = GridStyle::dottedPixel;
        float      gridMajorAlpha     = 0.28f;
        float      gridMinorAlpha     = 0.14f;

        // ---- 表盘 / 指针 / HUD ----
        DialFinish dialFinish            = DialFinish::pixelHardware;
        float      dialGlossAlpha        = 0.0f;
        bool       needleShadow          = true;
        bool       needleHardPixelShadow = true;
        bool       needleGlow            = false;
        bool       statusDotCircular     = false;
        bool       statusDotGlow         = false;
        bool       pixelCornerAccents    = true;
    };

    // 读取指定风格（默认当前风格）的不可变令牌表（O(1) 静态查表，无分配）。
    //   · 当处于绿幕 / 透明背景模式（isChromaKeySkin() == true）时，返回该视觉风格对应的
    //     keyed 变体表：100% 继承 frameStyle / cellFinish / dialFinish / 圆角 / statusDotCircular
    //     等全部材质工艺，仅置 isChromaKey = true 并清零 scanline/vignette/sheen（hasCanvasFx()==false）。
    //   · 旧存档值 SkinId::fluent (6) 自动映射至 SkinId::modern (2)；
    //     遗留 SkinId::greenScreen (7) 自动映射至当前视觉风格的 keyed 令牌表。
    const SkinTokens& getSkinTokens (SkinId id = getCurrentSkin()) noexcept;

    // ----------------------------------------------------------
    // Craft —— CPU 侧风格化绘制原语
    //   所有函数自动读取 getSkinTokens() 与当前主题配色槽位。
    // ----------------------------------------------------------
    namespace Craft
    {
        // 容器凹槽 / 卡片 / 进度槽 / 徽章底板（Green Screen 下自动 no-op）
        void drawPanelWell (juce::Graphics& g,
                            juce::Rectangle<int> r,
                            juce::Colour fill,
                            WellKind kind = WellKind::canvas);

        // 通用交互控件外壳（按钮 / 下拉 / 开关 / 小工具按键）
        //   radiusOverride >= 0 时覆盖默认圆角（pinkXP / chrome / neon / crt 等直角风格除外，
        //   仅当风格允许圆角或调用方显式指定时生效；为保 Pixel XP 零圆角，pixelSnapped 风格恒 0px）。
        void drawControlChrome (juce::Graphics& g,
                                juce::Rectangle<int> r,
                                juce::Colour fill,
                                ControlState state = ControlState::normal,
                                float radiusOverride = -1.0f);

        // 设置抽屉 / 工具切换标签页按钮（含激活态标记 + 本地化光学居中文字）
        void drawTabButton (juce::Graphics& g,
                            juce::Rectangle<int> r,
                            bool active,
                            bool hover,
                            const juce::String& text,
                            float fontHeight = 10.5f);

        // 单颗电平 LED 格（Pixel XP：1px 左上像素高光；Green Screen：自动跳过未点亮格）
        //   pulse ∈ [0, 1] 为峰顶/尾格微脉动增量。
        void drawMeterCell (juce::Graphics& g,
                            juce::Rectangle<float> r,
                            juce::Colour col,
                            bool lit,
                            float pulse = 0.0f);

        inline void drawMeterCell (juce::Graphics& g,
                                   juce::Rectangle<int> r,
                                   juce::Colour col,
                                   bool lit,
                                   float pulse = 0.0f)
        {
            drawMeterCell (g, r.toFloat(), col, lit, pulse);
        }

        // 连续电平条 / 置信度条（可选自动绘制凹槽底衬）
        void drawContinuousBar (juce::Graphics& g,
                                juce::Rectangle<float> r,
                                juce::Rectangle<float> fillRect,
                                juce::Colour col,
                                bool vertical,
                                bool drawTrough = true);

        inline void drawContinuousBar (juce::Graphics& g,
                                       juce::Rectangle<int> r,
                                       juce::Rectangle<int> fillRect,
                                       juce::Colour col,
                                       bool vertical,
                                       bool drawTrough = true)
        {
            drawContinuousBar (g, r.toFloat(), fillRect.toFloat(), col, vertical, drawTrough);
        }

        // 读数卡片（自动转发 drawPanelWell(..., WellKind::card)，Green Screen 下 no-op）
        void drawReadoutCard (juce::Graphics& g,
                              juce::Rectangle<int> r,
                              juce::Colour fill);

        // 状态徽章 / 紧凑标签（Pixel XP：0px 锐利像素标签框；Green Screen 下 no-op）
        void drawBadgePill (juce::Graphics& g,
                            juce::Rectangle<int> r,
                            juce::Colour fill,
                            juce::Colour borderCol = {});

        // 状态指示灯（Pixel XP / CRT：锐利方形像素 LED；其余风格：精致圆形 LED）
        void drawStatusLed (juce::Graphics& g,
                            juce::Rectangle<float> bounds,
                            juce::Colour col,
                            bool lit,
                            bool useGlow = true);

        inline void drawStatusLed (juce::Graphics& g,
                                   juce::Rectangle<int> bounds,
                                   juce::Colour col,
                                   bool lit,
                                   bool useGlow = true)
        {
            drawStatusLed (g, bounds.toFloat(), col, lit, useGlow);
        }

        // 坐标网格 / 准星线：
        //   col 为基准色（通常不透明），最终不透明度 = col.alpha × (major ? gridMajorAlpha : gridMinorAlpha)。
        //   Green Screen 下自动 no-op；Pixel XP 自动画整数像素点阵线。
        void drawGridLine (juce::Graphics& g,
                           float x0, float y0,
                           float x1, float y1,
                           bool major,
                           juce::Colour col);

        // 风格化路径描边（Neon / CRT 自动叠加柔光底描边；Pixel XP 锐利无雾）
        void drawStyledStroke (juce::Graphics& g,
                               const juce::Path& path,
                               juce::Colour col,
                               float width = 1.5f,
                               juce::PathStrokeType::JointStyle joint = juce::PathStrokeType::curved,
                               juce::PathStrokeType::EndCapStyle cap = juce::PathStrokeType::rounded);

        // ---- 像素级几何原语（专为 Pixel XP 仪表盘 / 指针 / 刻度环 / 时钟打造）----

        // 整数 Bresenham 像素直线（零亚像素抗锯齿糊边，按行/列合并连续 span）
        void drawPixelLine (juce::Graphics& g,
                            int x0, int y0,
                            int x1, int y1,
                            juce::Colour col,
                            int thickness = 1);

        // 浮点端点像素粗线（坐标四舍五入至整数像素；hardShadow=true 时在 (+1,+1) 先画硬像素阴影）
        void drawPixelThickLine (juce::Graphics& g,
                                 float x0, float y0,
                                 float x1, float y1,
                                 juce::Colour col,
                                 int thickness = 2,
                                 bool hardShadow = false);

        // 整数像素圆弧（零亚像素糊边，逐行扫描环形扇区无重叠混合）：
        //   ★ 角度约定严格与 juce::Path::addCentredArc 一致：
        //     0 rad = 12 点钟方向（正上方，-Y），顺时针递增！
        //     x = cx + radius * std::sin(angle),  y = cy - radius * std::cos(angle)
        //   · stepPx <= 1：连续无缝整数像素圆弧；
        //   · stepPx >  1：按弧长步进 stepPx 像素的锐利像素点/刻度弧。
        void drawPixelArc (juce::Graphics& g,
                           float cx, float cy,
                           float radius,
                           float startAngleRad,
                           float endAngleRad,
                           juce::Colour col,
                           int thickness = 1,
                           int stepPx = 1);

        // 整数光栅化像素圆盘（表针轴心 / 像素指示点；border 非透明时外圈描 1px 像素边）
        void drawPixelDisc (juce::Graphics& g,
                            int cx, int cy,
                            int radius,
                            juce::Colour fill,
                            juce::Colour border = {});

        // 量化 Y2K 色带 + 2x2 Bayer 棋盘格抖动过渡（竖向 colA → colB，复古背光/灯罩用）
        void drawPixelDitherBand (juce::Graphics& g,
                                  juce::Rectangle<int> r,
                                  juce::Colour colA,
                                  juce::Colour colB,
                                  int bands = 3);

        // 画布数据绘制之后的光学质感覆层：
        //   · CRT：2px 扫描线 + 径向暗角
        //   · Glass：顶部 40% 玻璃反光穹顶带
        //   · Neon：微弱强调色内沿辉光
        //   · Pixel XP / Chrome / Modern / Green Screen：严格 no-op
        void drawCanvasFinishOverlay (juce::Graphics& g, juce::Rectangle<int> r);

        // ---- 跨模块统一语义配色原语（浅色 / 高荧光自适应，消除各模块拷贝分叉）----

        // 坐标轴刻度标签 / 悬浮徽章统一配色三元组
        struct AxisBadgeStyle
        {
            juce::Colour fill;
            juce::Colour border;
            juce::Colour text;
        };

        // 统一面板内容底色 / GL 领口底色（与视觉风格及主题明暗极性严格对齐）：
        //   · Pixel XP：PinkXP::btnFace；
        //   · 其余风格：取与 PinkXP::content 同极性的 PinkXP::face（若手动覆盖导致极性分裂则自动回退）；
        //   · Neon / CRT 仅在暗色主题下轻压暗，浅色主题绝不向纯黑压出灰黑底框。
        juce::Colour panelSurfaceColour() noexcept;

        // 按当前视觉风格填充模块内容底板（Chrome 拉丝渐变 / Glass 柔光渐变 / 其余取 panelSurfaceColour()）。
        //   透明背景模式自动跳过；绿幕模式填 chromaKeyGreen。
        void fillPanelSurface (juce::Graphics& g, juce::Rectangle<int> bounds);

        // 依据实际承载面 canvasBg 的明暗与当前 SkinTokens 统一派生刻度/轴标/悬浮徽章配色：
        //   · 浅色画布（含 Neon / CRT 全部 6 种皮肤）：绝不向纯黑压暗 44%~52%，
        //     改为浅色微调底 + 高对比边框 + readableInkOn；
        //   · 深色画布：深邃通透暗底 + 清晰边框 + readableInkOn。
        AxisBadgeStyle axisBadgeColours (juce::Colour canvasBg, float alphaScale = 1.0f) noexcept;

        // 自适应霓虹 / 荧光亮芯：中亮度主色按 maxWhiteMix 向白提亮营造灯丝感；
        //   高明度荧光色（如 Jungle #39FF14 / #FEFC00 / #00FFFF）自动收敛混白比，避免洗白。
        juce::Colour adaptiveNeonCore (juce::Colour base, float maxWhiteMix = 0.45f) noexcept;

        // 确保强调色 / 读数色（如 PinkXP::sel / PinkXP::pink600）在指定底色 surface 上
        //   满足最低 WCAG 对比度（默认 4.5:1；刻度线/边框可传 3.0:1）；
        //   已达标原样返回，不足时沿同色相/可读墨色方向平滑收敛。
        juce::Colour readableAccentOn (juce::Colour accent,
                                       juce::Colour surface,
                                       float minContrast = 4.5f) noexcept;

        // 判定当前主题的次强调色 PinkXP::accent2 是否与主波形色阶（PinkXP::pink500）存在显著双色分离：
        //   · 单色预设（Harmony::Mono：Bubblegum / Jungle / Black Pink / Crimson Noir）及零彩度灰阶
        //     （Void Grey / Paper Grey）严格返回 false，确保 100% 零串色污染；
        //   · 异色和谐（A/C/S/T）或手动覆盖 Role::Accent2 返回 true。
        bool hasDistinctAccent2() noexcept;

        // 返回适配承载面 surface 的高可读次强调色（双色撞色统一原语）：
        //   · 若 hasDistinctAccent2() == false，原样返回 monoFallback（单色预设零行为变化）；
        //   · 若 surface 为浅色奶白底且 accent2 为柔粉彩，优先使用保彩度明度收敛曲线
        //     （避免线性混黑发灰/发土棕），既清透柔和又清晰可辨；深色底走 readableAccentOn。
        juce::Colour secondaryAccentOn (juce::Colour surface,
                                        juce::Colour monoFallback,
                                        float minContrast = 2.6f) noexcept;

        // 双色高净度插值：
        //   · 夹角 |ΔH| <= 120°（近邻/三分色如赛博丁香）：走 OKLCH 极坐标短弧保彩度插值；
        //   · 夹角 |ΔH| >  120°（互补/大跨度双色如抹茶绿×粉、星光蓝×金、橘×冰蓝）：严禁绕色环引入
        //     第三异色（橙/绿/紫），改经清透珠光亮桥接（t<0.5 保色相 a、t>=0.5 保色相 b），
        //     既杜绝直穿灰心发脏，又严格守住纯正双色观感；任一端点近灰（C < 0.025）时退回 OKLab。
        juce::Colour interpolateVivid (juce::Colour a, juce::Colour b, float t) noexcept;

        // 散点图（立体声场 / 示波器 X-Y & 李萨如 / 相位图）统一纯强调色（未开启渐变或频段染色时全点同色）
        juce::Colour scatterSolidColour (float alpha = 1.0f) noexcept;

        // 散点图径向渐变 33 档查表（索引 0 = 中心主强调色 → 索引 32 = 外圈强调色 2）：
        //   · 双色和谐主题（hasDistinctAccent2() == true）：中心纯净主强调色 → interpolateVivid → 外圈 secondaryAccentOn；
        //   · 单色 / 灰阶预设：同色相内核至外环渐变，严守零串色底线。
        static constexpr int kRadialScatterLutSize = 33;
        void buildRadialScatterLut (std::array<juce::Colour, kRadialScatterLutSize>& outLut,
                                    float alpha = 1.0f) noexcept;

        inline juce::Colour sampleRadialScatterLut (const std::array<juce::Colour, kRadialScatterLutSize>& lut,
                                                    float normalizedRadius) noexcept
        {
            const float r = juce::jlimit (0.0f, 1.0f, normalizedRadius);
            const int idx = juce::jlimit (0, kRadialScatterLutSize - 1,
                                          juce::roundToInt (r * (float) (kRadialScatterLutSize - 1)));
            return lut[(size_t) idx];
        }
    }
}
