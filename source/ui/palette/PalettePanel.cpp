// ==========================================================
// PalettePanel.cpp —— 调色面板实现
// ==========================================================
#include "source/ui/palette/PalettePanel.h"
#include "source/ui/palette/PaletteSelection.h"
#include "source/ui/palette/ThemeLibrary.h"
#include "source/ui/PinkXPStyle.h"
#include "source/ui/DevicePanel.h"
#include "source/ui/modules/MillenniumModuleIcons.h"
#include "source/ui/PopupChrome.h"
#include "source/ui/ModuleWorkspace.h"
#include "source/ui/SkinVariantMenu.h"
#include "source/ui/HoverHelp.h"
#include "source/ui/RememberedFolder.h"
#include "source/i18n/Localisation.h"
#include <cstdio>

namespace
{
    // Fit the complete palette under the hue wheel even when the narrow
    // workspace footer only has space for the first four choices.
    juce::Rectangle<int> paletteChoiceBounds (juce::Rectangle<int> wheel, int index)
    {
        return { wheel.getCentreX() - 90 + index * 15, wheel.getBottom() + 4, 15, 20 };
    }

    // ---- hex 工具 ----
    juce::String rgbToHex(juce::Colour c)
    {
        return juce::String::toHexString((int) c.getARGB()).substring(2).toUpperCase();
    }

    juce::String rgb8ToHex(y2kpal::Rgb8 c)
    {
        char buf[8];
        std::snprintf(buf, sizeof(buf), "%02X%02X%02X", c.r, c.g, c.b);
        return juce::String(buf);
    }

    bool parseHex(juce::String s, juce::Colour& out)
    {
        s = s.trimStart().removeCharacters("# ").trim();
        if (s.length() == 6)
        {
            const juce::Colour c = juce::Colour::fromString("ff" + s);
            if (c.isOpaque()) { out = c; return true; }
        }
        return false;
    }

    // hex / 命名输入框统一字体（项目像素字体，UI 主字号口径 15px）
    juce::Font hexFieldFont()
    {
        return PinkXP::getFont(10.0f, juce::Font::bold);
    }

    // 标题图标候选（12 个，与 PinkXPStyle::kTitleIconCandidates 严格同序；UTF-8 转义字节）
    const char* kTitleIcons[y2kpal::kTitleIconCount] = {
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
    const char* kPatternNames[] = { "Checker", "Pixel Stars", "Scan Grid", "Big Dots",
                                    "Bubbles", "Diag Stripes", "Hearts",
                                    "Zigzag", "Cross Hatch", "Flower Dots" };
    const char* kPatternTintNames[y2kpal::kPatternTintCount] = { "Subtle", "Tinted", "Neon", "Dual" };
    const char* kHarmonySymbols[] = { "M", "A", "C", "S", "T" };
    const char* kHarmonyNames[]  = { "Mono", "Analogous", "Complementary", "Split", "Triad" };

    juce::Colour toJuce(y2kpal::Rgb8 c) { return juce::Colour(c.r, c.g, c.b); }

    using GlobalPaletteUndoEntry = PalettePanel::SavedPalette;

    constexpr size_t kMaxGlobalPaletteUndo = 24;
    std::vector<GlobalPaletteUndoEntry> gPaletteUndoStack;
    bool gApplyingPaletteUndo = false;

    GlobalPaletteUndoEntry captureCurrentGlobalPaletteEntry()
    {
        GlobalPaletteUndoEntry e;
        e.matchColours = y2k::ui::skinMenu::matchColours();
        e.wasCustom  = PinkXP::isCustomThemeActive();
        e.themeId    = (int) PinkXP::getCurrentThemeId();
        e.spec       = PinkXP::getCurrentThemeSpec();
        e.customName = e.wasCustom ? PinkXP::getCustomThemeName() : juce::String();
        const auto decor = PinkXP::getPresetDecor();
        e.decorActive  = decor.active;
        e.decorThemeId = (int) decor.id;
        e.decorPattern = decor.pattern;
        e.decorIcon    = decor.titleIconIndex;
        return e;
    }

    bool sameGlobalPaletteEntry (const GlobalPaletteUndoEntry& a, const GlobalPaletteUndoEntry& b)
    {
        if (a.matchColours != b.matchColours || a.wasCustom != b.wasCustom)
            return false;
        if (a.wasCustom)
            return a.customName == b.customName && a.spec.canonicalEquals (b.spec);
        return a.themeId == b.themeId
            && a.decorActive == b.decorActive
            && (! a.decorActive || (a.decorThemeId == b.decorThemeId
                                    && a.decorPattern == b.decorPattern
                                    && a.decorIcon == b.decorIcon));
    }

    void capturePaletteStep (std::vector<GlobalPaletteUndoEntry>& history)
    {
        if (gApplyingPaletteUndo) return;
        const auto cur = captureCurrentGlobalPaletteEntry();
        if (! history.empty() && sameGlobalPaletteEntry (history.back(), cur)) return;
        history.push_back (cur);
        if (history.size() > kMaxGlobalPaletteUndo)
            history.erase (history.begin());
    }

    bool undoPaletteStep (std::vector<GlobalPaletteUndoEntry>& history)
    {
        if (history.empty()) return false;
        const auto prev = history.back();
        history.pop_back();
        PalettePanel::restorePalette (prev, false);
        return true;
    }
}

PalettePanel::SavedPalette PalettePanel::currentPalette()
{
    return captureCurrentGlobalPaletteEntry();
}

bool PalettePanel::samePalette (const SavedPalette& a, const SavedPalette& b)
{
    return sameGlobalPaletteEntry (a, b);
}

std::vector<PalettePanel::SavedPalette>& PalettePanel::editorHistory() noexcept
{
    return editingAppearance_ ? appearanceHistory_ : gPaletteUndoStack;
}

void PalettePanel::useAppearanceHistory (bool enabled)
{
    if (editingAppearance_ == enabled) return;
    editingAppearance_ = enabled;
    appearanceHistory_.clear();
    refreshUndoButtonState();
}

void PalettePanel::capturePreviousPaletteSnapshot()
{
    capturePaletteStep (gPaletteUndoStack);
}

bool PalettePanel::canUndoPreviousPalette() noexcept
{
    return ! gPaletteUndoStack.empty();
}

void PalettePanel::clearPreviousPaletteSnapshotForTest() noexcept
{
    gPaletteUndoStack.clear();
}

bool PalettePanel::undoPreviousPalette()
{
    return undoPaletteStep (gPaletteUndoStack);
}

void PalettePanel::restorePalette (const SavedPalette& prev, bool clearMatchingUndo)
{
    if (clearMatchingUndo && ! gPaletteUndoStack.empty()
        && sameGlobalPaletteEntry (gPaletteUndoStack.back(), prev))
        gPaletteUndoStack.pop_back();
    const juce::ScopedValueSetter<bool> guard (gApplyingPaletteUndo, true);
    y2k::ui::skinMenu::setMatchColours (prev.matchColours);
    if (prev.wasCustom)
    {
        PinkXP::applyThemeFromSpec (prev.spec,
                                    prev.customName.trim().isNotEmpty() ? prev.customName.trim()
                                                                        : juce::String ("Custom"));
    }
    else
    {
        PinkXP::PresetDecor d;
        d.active         = prev.decorActive;
        d.id             = (PinkXP::ThemeId) prev.decorThemeId;
        d.pattern        = prev.decorPattern;
        d.titleIconIndex = prev.decorIcon;
        PinkXP::setPresetDecor (d);
        PinkXP::applyTheme ((PinkXP::ThemeId) prev.themeId);
    }
}

void PalettePanel::ThemeChoice::paintButton (juce::Graphics& g, bool hover, bool down)
{
    auto area = getLocalBounds();
    const auto box = area.removeFromLeft (26).reduced (1);
    y2k::ui::paletteSelection::themeChip (g, box, y2k::ui::skinMenu::themePaletteSelected(),
                                          hover || down || hasKeyboardFocus (false));
    const auto title = y2k::tr ("Theme palette");
    g.setColour (PinkXP::readableInkOn (PinkXP::content));
    area.removeFromLeft (3);
    auto font = PinkXP::SymbolGlyphs::buttonFont (title, 10.f, juce::Font::plain);
    // The phone's all-caps face is wider at 130%. Fit the full name while
    // keeping the spectrum and the row of mode buttons at their native size.
    const auto width = PinkXP::SymbolGlyphs::getTextWidth (title, font);
    if (width * .76f > area.getWidth() && area.getWidth() > 0)
        font.setHeight (font.getHeight() * area.getWidth() / (width * .76f));
    g.setFont (font);
    g.drawFittedText (title, area, juce::Justification::centredLeft, 1, .55f);
}

// ==========================================================
// HueRing
// ==========================================================
HueRing::HueRing()
{
    setInterceptsMouseClicks(true, false);
    setMouseCursor(juce::MouseCursor::PointingHandCursor);
}

void HueRing::rebuildRing(int w, int h, float scale)
{
    const int pw = juce::jmax(2, (int) std::lroundf((float) w * scale));
    const int ph = juce::jmax(2, (int) std::lroundf((float) h * scale));

    // 环颜色 = 该色相在当前明暗/vibe/neon 下的强调色（单一真源 computeAccentRgbForParams，所见即所得）
    const auto bMode = static_cast<y2kpal::Brightness>(brightness_);

    constexpr int kTable = 360;
    std::array<y2kpal::Rgb8, kTable> tab;
    for (int i = 0; i < kTable; ++i)
    {
        const float hueDeg = 360.0f * (float) i / (float) kTable;
        tab[(size_t) i] = y2kpal::computeAccentRgbForParams(hueDeg, bMode, vibe_, neon_);
    }

    // 仅在物理像素尺寸变化时重建图像与几何掩码（消除每次滑条拖动重复 100k 次 sqrt + atan2）
    if (! ringImage_.isValid() || ringImage_.getWidth() != pw || ringImage_.getHeight() != ph
        || maskW_ != pw || maskH_ != ph)
    {
        ringImage_ = juce::Image(juce::Image::ARGB, pw, ph, true, juce::SoftwareImageType());
        maskW_ = pw;
        maskH_ = ph;
        ringMask_.clear();

        const float cx = (float) pw * 0.5f;
        const float cy = (float) ph * 0.5f;
        const float rOuter = (float) juce::jmin(pw, ph) * 0.5f - 4.0f * scale;
        const float rInner = rOuter - 14.0f * scale;
        constexpr float kPi = 3.14159265358979323846f;

        ringMask_.reserve((size_t) (pw * ph / 3));
        for (int y = 0; y < ph; ++y)
        {
            for (int x = 0; x < pw; ++x)
            {
                const float dx = (float) x + 0.5f - cx;
                const float dy = (float) y + 0.5f - cy;
                const float r = std::sqrt(dx * dx + dy * dy);

                // 边界 1px 线性羽化（AA）
                float cov = 1.0f;
                cov = juce::jmin(cov, r - (rInner - 0.5f));
                cov = juce::jmin(cov, (rOuter + 0.5f) - r);
                cov = y2kpal::clamp01(cov);
                if (cov <= 0.0f)
                    continue;

                // 0° 在顶部（12 点）、顺时针——与 mouseDown 的 atan2(dx, -dy) 对齐
                float ang = std::atan2(dx, -dy) * (180.0f / kPi);
                if (ang < 0.0f) ang += 360.0f;
                const int idx = (int) (ang * ((float) kTable / 360.0f)) % kTable;
                const juce::uint8 a = (juce::uint8) juce::jlimit(0, 255,
                    (int) std::lroundf(cov * 255.0f));
                ringMask_.push_back({ (uint16_t) x, (uint16_t) y, (uint16_t) idx, a });
            }
        }
    }

    // 原地回填环像素（BitmapData writeOnly 自动触发 sendDataChangeMessage() 同步刷新 GL 纹理）
    juce::Image::BitmapData bd(ringImage_, juce::Image::BitmapData::writeOnly);
    for (const auto& px : ringMask_)
    {
        const y2kpal::Rgb8& c = tab[(size_t) px.hueIdx];
        auto* row = reinterpret_cast<juce::PixelARGB*> (bd.getLinePointer((int) px.y));
        row[px.x] = juce::PixelARGB(px.alpha, c.r, c.g, c.b);
    }
}

void HueRing::paint(juce::Graphics& g)
{
    const auto area = getLocalBounds();
    const int w = area.getWidth();
    const int h = area.getHeight();
    const int cx = area.getCentreX();
    const int cy = area.getCentreY();
    const int rOuter = juce::jmin(w, h) / 2 - 4;
    const int rInner = rOuter - 14;

    // 物理像素缩放（与 SpectrumModule 一致，上限 4 避免极端 DPI 内存膨胀）
    const float scale = juce::jlimit(1.0f, 4.0f,
        g.getInternalContext().getPhysicalPixelScaleFactor());
    const int pw = juce::jmax(2, (int) std::lroundf((float) w * scale));
    const int ph = juce::jmax(2, (int) std::lroundf((float) h * scale));

    if (ringDirty_ || !ringImage_.isValid()
        || ringImage_.getWidth() != pw || ringImage_.getHeight() != ph)
    {
        rebuildRing(w, h, scale);
        ringDirty_ = false;
    }

    if (pw == w && ph == h)
    {
        g.drawImageAt(ringImage_, area.getX(), area.getY());
    }
    else
    {
        juce::Graphics::ScopedSaveState qs(g);
        g.setImageResamplingQuality(juce::Graphics::lowResamplingQuality);
        g.drawImage(ringImage_, area.toFloat());
    }

    // 环中心：当前 accent 色块 + hue 数字
    g.setColour(PinkXP::dark);
    g.drawEllipse(cx - rOuter, cy - rOuter, rOuter * 2, rOuter * 2, 1.0f);
    g.drawEllipse(cx - rInner, cy - rInner, rInner * 2, rInner * 2, 1.0f);

    const y2kpal::Rgb8 accentNow = y2kpal::computeAccentRgbForParams(
        hue_, static_cast<y2kpal::Brightness>(brightness_), vibe_, neon_);
    const juce::Colour centerCol(accentNow.r, accentNow.g, accentNow.b);
    g.setColour(centerCol);
    g.fillEllipse((float) cx - 10.0f, (float) cy - 10.0f, 20.0f, 20.0f);
    g.setColour(PinkXP::readableInkOn(centerCol));
    g.setFont(PinkXP::getFont(9.0f, juce::Font::bold));
    g.drawText(y2k::tr (juce::String((int) std::lroundf(hue_))), cx - 12, cy - 8, 24, 16,
               juce::Justification::centred, false);

    // 拖点：环上小圆（与环颜色同方向：顶部 0°，顺时针）
    const float rad = (hue_ - 90.0f) * (3.14159265358979323846f / 180.0f);
    const float rr = (float) (rInner + rOuter) / 2.0f;
    const int px = cx + (int) std::lroundf(rr * std::cos(rad));
    const int py = cy + (int) std::lroundf(rr * std::sin(rad));
    if (PinkXP::Millennium::enabled())
        return PinkXP::Millennium::drawGrip (g, {px - 5, py - 5, 11, 11}, PinkXP::btnFace, false, dragging_);
    y2k::ui::paletteSelection::mark (g, {px-6, py-6, 13, 13}, centerCol);
}

void HueRing::mouseDown(const juce::MouseEvent& e)
{
    dragging_ = true;
    if (onHueDragStart) onHueDragStart();
    const auto c = getLocalBounds().getCentre();
    const float dy = (float) (e.getPosition().y - c.y);
    const float dx = (float) (e.getPosition().x - c.x);
    hue_ = y2kpal::wrapHue(std::atan2(dx, -dy) * (180.0f / 3.14159265358979323846f));
    repaint();
    if (onHueChanged) onHueChanged(hue_);
}

void HueRing::mouseDrag(const juce::MouseEvent& e)
{
    const auto c = getLocalBounds().getCentre();
    const float dy = (float) (e.getPosition().y - c.y);
    const float dx = (float) (e.getPosition().x - c.x);
    hue_ = y2kpal::wrapHue(std::atan2(dx, -dy) * (180.0f / 3.14159265358979323846f));
    const uint32 nowMs = juce::Time::getMillisecondCounter();
    if ((nowMs - lastDragRepaintMs_) >= 16u)
    {
        lastDragRepaintMs_ = nowMs;
        repaint();
    }
    if (onHueChanged) onHueChanged(hue_);
}

void HueRing::mouseUp(const juce::MouseEvent&)
{
    if (!dragging_)
        return;
    dragging_ = false;
    if (onHueDragEnd) onHueDragEnd();
}

// ==========================================================
// MiniPreviewCard
// ==========================================================
void MiniPreviewCard::paint(juce::Graphics& g)
{
    // 用面板的 lastGen_（拖动中实时）绘制；gen_ 为空时回退 PinkXP 全局。
    const bool live = (gen_ != nullptr);
    const bool device = PinkXP::Millennium::enabled();
    using Preview = y2kpal::GeneratedTheme;
    const auto L = [&](y2kpal::Rgb8 Preview::* field, juce::Colour fallback)
    {
        if (!live) return fallback;
        const auto c = gen_->*field;
        return juce::Colour(c.r, c.g, c.b);
    };

    const auto a = getLocalBounds();
    PinkXP::drawSunken(g, a, L(&Preview::face, PinkXP::face));
    auto in = a.reduced(3);

    // 迷你标题栏
    auto bar = in.removeFromTop(18);
    g.setColour(L(&Preview::accent, PinkXP::sel));
    g.fillRect(bar);
    if (device && bar.getWidth() >= 100)
    {
        const auto slot = bar.reduced (2).withWidth (14);
        const auto ink = L(&Preview::selInk, PinkXP::selInk);
        if (PinkXP::followsThemeIcon())
            PinkXP::Millennium::drawModuleMark (g, slot, ModuleType::loudness, ink, L(&Preview::accent, PinkXP::sel));
        else
            PinkXP::drawSelectedTitleIcon (g, slot, ink);
    }
    g.setColour(L(&Preview::selInk, PinkXP::selInk));
    g.setFont(PinkXP::getFont(8.0f, juce::Font::bold));
    g.drawText(y2k::tr("MODULE 01"), bar, juce::Justification::centred, false);

    auto body = in.reduced(4, 2);
    const juce::Colour colAcc  = L(&Preview::accent, PinkXP::sel);
    const juce::Colour colAcc2 = L(&Preview::accent2, PinkXP::accent2);

    // 按钮 + A2 次强调色标（切换 Harmony 或改 Role::Accent2 时 0ms 所见即所得）
    {
        auto topRow = body.removeFromTop(14);
        auto btn = topRow.removeFromLeft(34);
        PinkXP::drawRaised(g, btn, L(&Preview::btnFace, PinkXP::btnFace));
        g.setColour(L(&Preview::ink, PinkXP::ink));
        g.setFont(PinkXP::getFont(8.0f, juce::Font::bold));
        g.drawText(y2k::tr("OK"), btn, juce::Justification::centred, false);

        // 右侧双色徽章：A1 (accent) + A2 (accent2) 并排色块，直观对照和谐撞色
        auto chipArea = topRow.removeFromRight(36).reduced(0, 1);
        const auto a1Chip = chipArea.removeFromLeft(16);
        chipArea.removeFromLeft(2);
        const auto a2Chip = chipArea;
        if (device)
        {
            PinkXP::Millennium::drawSwatch (g, a1Chip, colAcc, false, false);
            PinkXP::Millennium::drawSwatch (g, a2Chip, colAcc2, false, false);
        }
        else
        {
            g.setColour(colAcc);
            g.fillRect(a1Chip);
            g.setColour(L(&Preview::shdw, PinkXP::shdw));
            g.drawRect(a1Chip, 1);
            g.setColour(colAcc2);
            g.fillRect(a2Chip);
            g.setColour(L(&Preview::shdw, PinkXP::shdw));
            g.drawRect(a2Chip, 1);
        }
    }

    auto fader = body.removeFromTop(14);
    g.setColour(L(&Preview::face, PinkXP::face));
    g.fillRect(fader);
    g.setColour(L(&Preview::shdw, PinkXP::shdw));
    g.fillRect(fader.getX(), fader.getBottom() - 1, fader.getWidth(), 1);
    const int trackW = fader.getWidth() * 2 / 3;
    const int trackX = fader.getX() + (fader.getWidth() - trackW) / 2;
    g.setColour(colAcc);
    g.fillRect(trackX, fader.getY() + 2, trackW, 3);
    // 推子右侧 accent2 峰值指示段 + 浮标
    g.setColour(colAcc2);
    g.fillRect(trackX + trackW - 14, fader.getY() + 2, 14, 3);
    g.fillRect(trackX + trackW + 3, fader.getY() + 1, 3, 5);

    body.removeFromTop(5);

    // 频谱渐变（chartRamp 8 段竖条 + 顶部 accent2 峰值保持帽与参考线，还原真实仪表双色层次）
    auto ramp = body.removeFromTop(24);
    const int n = 8;
    const int w = ramp.getWidth() / n;
    for (int i = 0; i < n; ++i)
    {
        const int h = (ramp.getHeight() - 4) * (i + 2) / (n + 2);
        const int bx = ramp.getX() + i * w;
        const int by = ramp.getBottom() - h;
        const auto barColour = live ? toJuce(gen_->chartRamp[i]) : PinkXP::chartRamp[i];
        if (device)
            PinkXP::Millennium::drawCell (g, {bx, by, w - 1, h}, barColour, true);
        else
        {
            g.setColour(barColour);
            g.fillRect(bx, by, w - 1, h);
        }

        // 每柱上方 2px accent2 浮空峰值帽（Mono 时同色自然高光，非 Mono 时鲜明双色撞色）
        g.setColour(colAcc2);
        g.fillRect(bx, juce::jmax(ramp.getY(), by - 3), w - 1, 2);
    }

    // 文字行（"Aa 123 · Y2K" 含 · 装饰符号：SymbolGlyphs 按 run 选字体）
    body.removeFromTop(4);
    g.setColour(L(&Preview::ink, PinkXP::ink));
    PinkXP::SymbolGlyphs::drawText (g, y2k::tr (juce::String::fromUTF8("Aa 123 \xC2\xB7 Y2K")),
                                    body, juce::Justification::centredLeft,
                                    PinkXP::getFont(8.0f, juce::Font::bold));
}

// ==========================================================
// SvHuePicker
// ==========================================================
SvHuePicker::SvHuePicker()
{
    setSize(190, 216);
    setCurrentColour(juce::Colours::hotpink);
}

void SvHuePicker::setCurrentColour(juce::Colour c)
{
    current_ = c;
    hue_ = c.getHue();            // JUCE getHue 返回 [0,1]（不是度数）
    sat_ = c.getSaturation();
    val_ = c.getBrightness();
    repaint();
}

void SvHuePicker::setColourToEdit(juce::Colour c) { setCurrentColour(c); }

void SvHuePicker::paint(juce::Graphics& g)
{
    PinkXP::drawSunken(g, getLocalBounds(), PinkXP::btnFace);
    auto in = getLocalBounds().reduced(3);

    // SV 方块：像素风 12x12 大格（X=S, Y=V）
    svRect_ = in.removeFromTop(150).reduced(2);
    g.setColour(PinkXP::dark);
    g.drawRect(svRect_, 1);
    const int cells = 12;
    const int cw = svRect_.getWidth() / cells;
    const int ch = svRect_.getHeight() / cells;
    for (int y = 0; y < cells; ++y)
    {
        for (int x = 0; x < cells; ++x)
        {
            const float s = (float) x / (float) (cells - 1);
            const float v = 1.0f - (float) y / (float) (cells - 1);
            // hue_ 是 [0,1]（JUCE getHue 体系），直接用于 fromHSV
            g.setColour(juce::Colour::fromHSV(hue_, s, v, 1.0f));
            g.fillRect(svRect_.getX() + x * cw, svRect_.getY() + y * ch,
                       cw + 1, ch + 1);
        }
    }
    // 选点标记
    const int mx = svRect_.getX() + (int) std::lroundf(sat_ * (svRect_.getWidth() - 1));
    const int my = svRect_.getY() + (int) std::lroundf((1.0f - val_) * (svRect_.getHeight() - 1));
    y2k::ui::paletteSelection::point (g, svRect_, mx, my, current_);

    // 色相条
    in.removeFromTop(4);
    hueRect_ = in.removeFromTop(16).reduced(2);
    y2k::ui::paletteSelection::hueStrip (g, hueRect_, hue_);

    // 当前色 + OK
    in.removeFromTop(8);
    auto row = in.removeFromTop(22);
    y2k::ui::paletteSelection::sample (g, row.removeFromLeft (30), current_, false);
    okRect_ = row.removeFromRight(44).reduced(0, 2);
    PinkXP::drawRaised(g, okRect_, PinkXP::btnFace);
    g.setColour(PinkXP::ink);
    g.setFont(PinkXP::getFont(10.0f, juce::Font::bold));
    g.drawText(y2k::tr("OK"), okRect_, juce::Justification::centred, false);
}

void SvHuePicker::resized() { repaint(); }

void SvHuePicker::updateFromMouse(juce::Point<int> p)
{
    if (dragZone_ == DragZone::sv)
    {
        sat_ = (float) (p.x - svRect_.getX()) / (float) juce::jmax(1, svRect_.getWidth());
        val_ = 1.0f - (float) (p.y - svRect_.getY()) / (float) juce::jmax(1, svRect_.getHeight());
        sat_ = y2kpal::clamp01(sat_);
        val_ = y2kpal::clamp01(val_);
        commitColour();
    }
    else if (dragZone_ == DragZone::hue)
    {
        hue_ = (float) (p.x - hueRect_.getX()) / (float) juce::jmax(1, hueRect_.getWidth());
        hue_ = y2kpal::clamp01(hue_);
        commitColour();
    }
}

void SvHuePicker::commitColour()
{
    // hue_ 全程 [0,1]（JUCE getHue/fromHSV 统一体系），无需换算
    current_ = juce::Colour::fromHSV(hue_, sat_, val_, 1.0f);
    repaint();
    if (onColourChanged) onColourChanged(current_);
}

void SvHuePicker::mouseDown(const juce::MouseEvent& e)
{
    const auto p = e.getPosition();
    if (svRect_.contains(p))
    {
        dragZone_ = DragZone::sv;
        dragging_ = true;
        if (onDragStart) onDragStart();
        updateFromMouse(p);
    }
    else if (hueRect_.contains(p))
    {
        dragZone_ = DragZone::hue;
        dragging_ = true;
        if (onDragStart) onDragStart();
        updateFromMouse(p);
    }
    else if (okRect_.contains(p))
    {
        dragZone_ = DragZone::none;
        dragging_ = false;
        if (onAccepted) onAccepted(current_);
    }
    else
    {
        dragZone_ = DragZone::none;
        dragging_ = false;
    }
}

void SvHuePicker::mouseDrag(const juce::MouseEvent& e)
{
    if (! dragging_ || dragZone_ == DragZone::none)
        return;
    updateFromMouse(e.getPosition());
}

void SvHuePicker::mouseUp(const juce::MouseEvent&)
{
    if (!dragging_)
        return;
    dragging_ = false;
    dragZone_ = DragZone::none;
    if (onDragEnd) onDragEnd(current_);
}

// ==========================================================
// RoleRow
// ==========================================================
RoleRow::RoleRow()
{
    nameLabel_.setFont(PinkXP::getFont(10.0f, juce::Font::bold));
    addAndMakeVisible(nameLabel_);

    // 色块按钮：按钮底色 = 该角色颜色，中心画 "▶" 提示可点击取色
    swatchBtn_.setButtonText(juce::String::fromUTF8("\xE2\x96\xB6"));
    swatchBtn_.onClick = [this] { if (onPick_) onPick_(role_); };
    addAndMakeVisible(swatchBtn_);

    // 输入框字体：项目像素字体。
    //   注意 TextEditor 的坑：setFont() 只作用于**之后新增**的文本，
    //   已存在的文本保留自己那份 font（内部 TextStorage 按字存 font/colour）。
    //   因此每次写入文本后都必须 applyFontToAllText() 重新排版，否则存量的
    //   glyph 索引会和新字体对不上 —— 表现就是字形错乱（数字变空白、字母变
    //   带音标的怪字符）。这也解释了为什么 Label（走 Graphics::drawText，
    //   不经过 TextStorage）用同一字体永远正常。
    const auto hexFont = PinkXP::getNoteFont(10.5f, juce::Font::bold);
    hexEditor_.setFont(hexFont);
    hexEditor_.applyFontToAllText(hexFont, true);
    hexEditor_.setInputRestrictions(7, "0123456789abcdefABCDEF# ");
    // PinkXP 样式（浅底 + 深边）；文字黑白由 applyRowColours 按主题明暗决定
    applyRowColours(false);
    hexEditor_.onTextChange = [this]
    {
        if (updating_ || !onManualSet_) return;
        juce::Colour c;
        if (parseHex(hexEditor_.getText(), c))
            onManualSet_(role_, { c.getRed(), c.getGreen(), c.getBlue() });
    };
    addAndMakeVisible(hexEditor_);

    // Auto 开关：TextButton + toggle 态（按下=自动，弹起=手动锁定）。
    //   之前用 ToggleButton，其勾选框/文字绘制在深浅两种主题下都无法稳定
    //   可见（V4 的 drawTickBox/drawToggleButton 颜色链难以覆盖）；
    //   换成 TextButton 后完全走项目统一的按钮样式（btnFace/pink100 底 +
    //   ink 文字），与面板其他按钮观感一致且绝对可见。
    autoToggle_.setButtonText("Auto");
    autoToggle_.setClickingTogglesState(true);
    autoToggle_.setTooltip("Auto: colour follows the palette recipe. Click off to lock a manual colour.");
    autoToggle_.onClick = [this]
    {
        if (updating_) return;
        if (autoToggle_.getToggleState())
        {
            if (onAutoReset_) onAutoReset_(role_);
        }
        else if (onManualSet_)
        {
            onManualSet_(role_, lastShown_);
        }
    };
    addAndMakeVisible(autoToggle_);

    swatchBtn_.setTooltip("Pick colour with eyedropper-style picker");
}

void RoleRow::setup(int role,
                    std::function<void(int, y2kpal::Rgb8)> onManualSet,
                    std::function<void(int)> onAutoReset,
                    std::function<void(int)> onPick)
{
    role_ = role;
    onManualSet_ = std::move(onManualSet);
    onAutoReset_ = std::move(onAutoReset);
    onPick_ = std::move(onPick);
}

void RoleRow::applyRowColours(bool darkMode)
{
    const juce::uint32 contentArgb = PinkXP::content.getARGB();
    const juce::uint32 faceArgb    = PinkXP::face.getARGB();
    const juce::uint32 shdwArgb    = PinkXP::shdw.getARGB();
    const juce::uint32 selArgb     = PinkXP::sel.getARGB();
    const bool fgChanged = (! coloursApplied_ || darkMode != lastDarkMode_);

    if (! fgChanged
        && contentArgb == lastContentArgb_
        && faceArgb    == lastFaceArgb_
        && shdwArgb    == lastShdwArgb_
        && selArgb     == lastSelArgb_)
    {
        return;
    }

    // 文字色只跟主题明暗走：Light → 纯黑，Dark → 纯白。
    //   不按底色算亮度（content 由生成器推导，refresh/applyTheme 时序一错就反），
    //   也不用主题 ink（用户可能把 Surface 调得和 ink 很接近 → 撞色）。
    const juce::Colour fg = darkMode ? juce::Colours::white : juce::Colours::black;

    hexEditor_.setColour(juce::TextEditor::backgroundColourId, PinkXP::content);
    hexEditor_.setColour(juce::TextEditor::textColourId, fg);
    hexEditor_.setColour(juce::CaretComponent::caretColourId, fg);
    hexEditor_.setColour(juce::TextEditor::outlineColourId, PinkXP::shdw);
    hexEditor_.setColour(juce::TextEditor::focusedOutlineColourId, PinkXP::sel);
    hexEditor_.setColour(juce::TextEditor::highlightColourId, PinkXP::sel);
    hexEditor_.setColour(juce::TextEditor::highlightedTextColourId, fg);

    // 仅在明暗极性变化或首次初始化时重刷存量文本颜色（TextStorage 逐字符重排开销较大）。
    if (fgChanged)
        hexEditor_.applyColourToAllText(fg, true);

    // 行底色是 face（不是 content）：face 与 ink 撞色的主题（Starlight / Cyber Lilac）
    //   下名字会看不见，这里与气泡共用同一套可读性兜底。
    //   hex 输入框仍按明暗走黑/白（它的底色是 content）。
    nameLabel_.setColour(juce::Label::textColourId, PinkXP::readableInkOn(PinkXP::face));

    coloursApplied_  = true;
    lastDarkMode_    = darkMode;
    lastContentArgb_ = contentArgb;
    lastFaceArgb_    = faceArgb;
    lastShdwArgb_    = shdwArgb;
    lastSelArgb_     = selArgb;
}

void RoleRow::paint(juce::Graphics& g)
{
    g.setColour(PinkXP::face);
    g.fillRect(getLocalBounds());
    if (PinkXP::Millennium::enabled())
        PinkXP::Millennium::drawDivider (g, {0, getHeight() - 1, getWidth(), 1}, PinkXP::face);
    else
    {
        g.setColour(PinkXP::shdw);
        g.fillRect(0, getHeight() - 1, getWidth(), 1);
    }

    // 当前颜色展示块（hex 与 Auto 之间）
    if (!swatchViewRect_.isEmpty())
    {
        if (PinkXP::Millennium::enabled())
            return PinkXP::Millennium::drawSwatch (g, swatchViewRect_, toJuce(displayColour_), false, false);
        g.setColour(juce::Colour(displayColour_.r, displayColour_.g, displayColour_.b));
        g.fillRect(swatchViewRect_);
        g.setColour(PinkXP::dark);
        g.drawRect(swatchViewRect_, 1);
    }
}

void RoleRow::resized()
{
    auto a = getLocalBounds().reduced(4, 3);
    nameLabel_.setBounds(a.removeFromLeft(94));
    swatchBtn_.setBounds(a.removeFromLeft(26).reduced(1));
    a.removeFromLeft(6);
    // 输入框取满行内高度（20px）：原来再 reduced(0,2) 只剩 16px，
    //   15px 字体加上 TextEditor 内部边距会被挤得偏下/被裁。
    hexEditor_.setBounds(a.removeFromLeft(82));
    a.removeFromLeft(8);
    swatchViewRect_ = a.removeFromLeft(16).reduced(0, 2);   // 当前色展示块
    a.removeFromLeft(10);
    autoToggle_.setBounds(a.removeFromLeft(52).reduced(0, 2));
}

void RoleRow::refresh(const y2kpal::ThemeSpec& spec, const y2kpal::GeneratedTheme& gen)
{
    updating_ = true;

    nameLabel_.setText(y2kpal::roleName((y2kpal::Role) role_), juce::dontSendNotification);
    if ((y2kpal::Role) role_ == y2kpal::Role::Chart)
        nameLabel_.setTooltip(y2k::tr("Main meter / spectrum / waveform colour (Auto follows Accent)"));

    const auto& ov = spec.overrides[(size_t) role_];
    y2kpal::Rgb8 shown = ov.set ? ov.rgb
                                : [&]() -> y2kpal::Rgb8 {
        switch ((y2kpal::Role) role_)
        {
            case y2kpal::Role::Accent:     return gen.accent;
            case y2kpal::Role::Accent2:    return gen.accent2;
            case y2kpal::Role::Background: return gen.desktop;
            case y2kpal::Role::Surface:    return gen.content;
            case y2kpal::Role::Control:    return gen.btnFace;
            case y2kpal::Role::Text:       return gen.ink;
            case y2kpal::Role::OnAccent:   return gen.selInk;
            case y2kpal::Role::Chart:      return gen.chartAnchor;
            default:                       return gen.accent;
        }
    }();

    swatchBtn_.setColour(juce::TextButton::buttonColourId, toJuce(shown));

    // 先同步输入框配色再写文本，确保新写入的字符直接继承最新 fg（无需重复全量刷色）
    applyRowColours(spec.brightness == y2kpal::Brightness::Dark);

    // 只在内容不同时才改写文本：refresh 会被主题回调反复触发，
    //   无条件 setText 会覆盖用户正在输入的十六进制值。
    const juce::String hexText = rgb8ToHex(shown);
    const bool textChanged = ! hexEditor_.getText().equalsIgnoreCase(hexText);
    if (textChanged)
        hexEditor_.setText(hexText, juce::dontSendNotification);

    // 仅在文本变化或字体代次变化时按项目字体重排 TextStorage，避免拖动时每帧无谓重塑形。
    const juce::uint32 curFontGen = PinkXP::getFontGeneration();
    if (textChanged || lastAppliedFontGen_ != curFontGen)
    {
        hexEditor_.applyFontToAllText(hexFieldFont(), true);
        lastAppliedFontGen_ = curFontGen;
    }

    autoToggle_.setToggleState(!ov.set, juce::dontSendNotification);

    lastShown_    = shown;
    displayColour_ = shown;

    updating_ = false;
    repaint();
}

// ==========================================================
// MyThemesList
// ==========================================================
MyThemesList::MyThemesList()
{
    setMouseCursor(juce::MouseCursor::PointingHandCursor);
    setInterceptsMouseClicks(true, false);
}

void MyThemesList::refreshLayout()
{
    const auto& lib = PinkXP::ThemeLibrary::instance();
    const int rows = lib.size();
    rowSwatchCache_.clear();
    rowSwatchCache_.reserve((size_t) rows);
    for (int i = 0; i < rows; ++i)
    {
        const y2kpal::GeneratedTheme gen = y2kpal::generate(lib.themes()[(size_t) i].spec);
        rowSwatchCache_.push_back({ gen.accent, gen.desktop });
    }
    setSize(juce::jmax(getWidth(), 100), juce::jmax(1, rows) * rowHeight);
    repaint();
}

juce::Rectangle<int> MyThemesList::rowBounds(int index) const
{
    return { 0, index * rowHeight, getWidth(), rowHeight - 2 };
}

int MyThemesList::hitTestRow(juce::Point<int> p) const
{
    const int idx = p.y / rowHeight;
    if (p.y < 0 || idx >= PinkXP::ThemeLibrary::instance().size())
        return -1;
    return idx;
}

void MyThemesList::paint(juce::Graphics& g)
{
    g.setColour(PinkXP::content);
    g.fillAll();

    const auto& lib = PinkXP::ThemeLibrary::instance();
    const bool device = PinkXP::Millennium::enabled();

    for (int i = 0; i < lib.size(); ++i)
    {
        auto r = rowBounds(i);
        if (r.getBottom() < 0 || r.getY() > getHeight()) continue;

        const auto rowBase = device && hoverRow_ == i ? PinkXP::face.interpolatedWith (PinkXP::sel, .18f)
                                                     : PinkXP::face;
        g.setColour(rowBase);
        g.fillRect(r);

        const auto& t = lib.themes()[(size_t) i];
        y2kpal::Rgb8 swAccent, swDesktop;
        if (i < (int) rowSwatchCache_.size())
        {
            swAccent  = rowSwatchCache_[(size_t) i].accent;
            swDesktop = rowSwatchCache_[(size_t) i].desktop;
        }
        else
        {
            const y2kpal::GeneratedTheme gen = y2kpal::generate(t.spec);
            swAccent  = gen.accent;
            swDesktop = gen.desktop;
        }

        // 色票（对角双色：accent + desktop）
        auto sw = r.removeFromLeft(18).reduced(2, 2);
        g.setColour(toJuce(swAccent));
        g.fillRect(sw);
        juce::Path tri;
        tri.startNewSubPath((float) sw.getX(), (float) sw.getY());
        tri.lineTo((float) sw.getRight(), (float) sw.getY());
        tri.lineTo((float) sw.getX(), (float) sw.getBottom());
        tri.closeSubPath();
        g.setColour(toJuce(swDesktop));
        g.fillPath(tri);
        g.setColour(PinkXP::dark);
        g.drawRect(sw, 1);

        // 右侧按钮区（Apply ↑ ↓ ✎ ×）：先切出按钮区，避免非设备皮肤长名称撞入按钮
        auto btnArea = r.removeFromRight(148);
        const auto nameArea = r.withTrimmedLeft(4).withTrimmedRight(4);

        // 名字（行底色是 face：Starlight / Cyber Lilac 下 ink 与 face 撞色，需兜底）
        //   按当前视觉主题特殊字体绘制（如圆体/窄体/科技体/像素体/拉丁装饰体）；
        //   若处于英文等非 CJK 界面且用户自拟了中日韩名称，则安全回退系统 CJK 字体避免方块乱码。
        const auto shownName = y2k::tr (t.name);
        bool hasCjkCodepoint = false;
        for (auto it = shownName.getCharPointer(); ! it.isEmpty();)
        {
            const auto cp = it.getAndAdvance();
            if (cp >= 0x2E80 && cp <= 0xD7AF) { hasCjkCodepoint = true; break; }
        }
        const auto langCode = y2k::i18n::getCurrentLanguageCode();
        const bool uiIsCjk = langCode.startsWith ("zh") || langCode.startsWith ("ja") || langCode.startsWith ("ko");
        auto nameFont = (! uiIsCjk && hasCjkCodepoint)
                            ? PinkXP::getNoteFont (12.0f, juce::Font::bold)
                            : PinkXP::SymbolGlyphs::buttonFont (shownName, 10.0f, juce::Font::bold);
        nameFont = PinkXP::fitFontToHeight (nameFont, (float) juce::jmax (10, nameArea.getHeight() - 2));
        const float nameW = PinkXP::SymbolGlyphs::getTextWidth (shownName, nameFont);
        if (nameW > (float) nameArea.getWidth() && nameArea.getWidth() > 0 && nameW > 1.0f)
            nameFont.setHeight (juce::jmax (7.5f, nameFont.getHeight() * (float) nameArea.getWidth() / nameW));
        g.setColour(PinkXP::readableInkOn(rowBase));
        PinkXP::SymbolGlyphs::drawText (g, shownName, nameArea, juce::Justification::centredLeft, nameFont);

        auto applyR  = btnArea.removeFromLeft(36).reduced(1, 2);
        auto upR     = btnArea.removeFromLeft(22).reduced(1, 2);
        auto dnR     = btnArea.removeFromLeft(22).reduced(1, 2);
        auto rnR     = btnArea.removeFromLeft(22).reduced(1, 2);
        auto delR    = btnArea.removeFromLeft(22).reduced(1, 2);

        PinkXP::drawRaised(g, applyR, PinkXP::btnFace);
        PinkXP::drawRaised(g, upR,    PinkXP::btnFace);
        PinkXP::drawRaised(g, dnR,    PinkXP::btnFace);
        PinkXP::drawRaised(g, rnR,    PinkXP::btnFace);
        PinkXP::drawRaised(g, delR,   PinkXP::btnFace);

        // "Use ↑ ↓ ✎ ×"：Use 走 buttonFont 严格跟随当前视觉主题字体（含特殊中英文字体），
        //   四个图标走 SymbolGlyphs 固定图标字形。
        const auto ink = device ? PinkXP::readableInkOn (PinkXP::btnFace) : PinkXP::ink;
        g.setColour(ink);
        const auto useText = y2k::tr("Use");
        auto useFont = PinkXP::fitFontToHeight (
            PinkXP::SymbolGlyphs::buttonFont (useText, 9.5f, juce::Font::bold),
            (float) juce::jmax (8, applyR.getHeight() - 2));
        const float useW = PinkXP::SymbolGlyphs::getTextWidth (useText, useFont);
        if (useW > (float) (applyR.getWidth() - 4) && applyR.getWidth() > 6 && useW > 1.0f)
            useFont.setHeight (juce::jmax (7.0f, useFont.getHeight() * (float) (applyR.getWidth() - 4) / useW));
        PinkXP::SymbolGlyphs::drawText (g, useText, applyR, juce::Justification::centred, useFont);
        if (device)
        {
            using PinkXP::Millennium::Glyph;
            const auto accent = y2k::ui::devicePanel::detail (PinkXP::btnFace);
            y2k::ui::devicePanel::glyph (g, upR, Glyph::up, ink, accent, 11);
            y2k::ui::devicePanel::glyph (g, dnR, Glyph::down, ink, accent, 11);
            y2k::ui::devicePanel::glyph (g, delR, Glyph::close, ink, accent, 11);
            const int x = rnR.getCentreX(), y = rnR.getCentreY();
            g.setColour (ink);
            for (int p = -3; p <= 3; ++p) g.fillRect (x + p - 1, y - p - 1, 3, 3);
            g.fillRect (x - 5, y + 4, 2, 2);
            g.setColour (accent);
            g.fillRect (x + 2, y - 5, 3, 3);
            continue;
        }
        const auto drawIcon = [&] (const char* utf8, juce::Rectangle<int> r)
        {
            const auto text = juce::String::fromUTF8 (utf8);
            PinkXP::SymbolGlyphs::drawText (g, text, r, juce::Justification::centred,
                                            PinkXP::SymbolGlyphs::getFont (text, 8.0f, juce::Font::bold));
        };
        drawIcon ("\xE2\x86\x91", upR);   // ↑
        drawIcon ("\xE2\x86\x93", dnR);   // ↓
        drawIcon ("\xE2\x9C\x8E", rnR);   // ✎
        drawIcon ("\xC3\x97",     delR);  // ×
    }
}

void MyThemesList::mouseMove(const juce::MouseEvent& e)
{
    const int idx = hitTestRow(e.getPosition());
    if (idx != hoverRow_) { hoverRow_ = idx; repaint(); }
}

void MyThemesList::mouseExit(const juce::MouseEvent&)
{
    if (hoverRow_ != -1) { hoverRow_ = -1; repaint(); }
}

void MyThemesList::mouseDown(const juce::MouseEvent& e)
{
    const int idx = hitTestRow(e.getPosition());
    if (idx < 0) return;

    const int w = getWidth();
    const int x = e.getPosition().x;
    const int r = rowBounds(idx).getRight();

    if      (x >= r - 46)  { if (onDelete)   onDelete(idx); }
    else if (x >= r - 68)  { if (onRename)   onRename(idx); }
    else if (x >= r - 90)  { if (onMoveDown) onMoveDown(idx); }
    else if (x >= r - 112) { if (onMoveUp)   onMoveUp(idx); }
    else                   { if (onApply)    onApply(idx); }
}

// ==========================================================
// PalettePanel
// ==========================================================

// 全局点击外部关闭监听器
class PalettePanel::DismissListener : public juce::MouseListener
{
public:
    explicit DismissListener(PalettePanel& ownerRef) : owner_(ownerRef) {}

    void mouseDown(const juce::MouseEvent& e) override
    {
        // 桌面纹理 / 纹理配色下拉菜单展开期间，点击菜单项会落在面板矩形之外，先放行不误关调色工作台
        if (owner_.patternCombo_.isPopupActive() || owner_.patternTintCombo_.isPopupActive())
            return;

        const auto* host = owner_.floatingViewport_ != nullptr
            ? static_cast<const juce::Component*> (owner_.floatingViewport_.get()) : &owner_;
        if (e.eventComponent == host || (e.eventComponent != nullptr && host->isParentOf (e.eventComponent)))
            return;
        if (! host->getScreenBounds().contains (e.getScreenPosition()))
            owner_.dismiss();
    }

private:
    PalettePanel& owner_;
};

PalettePanel::PalettePanel()
    : dismissListener_(std::make_unique<DismissListener>(*this))
{
    // 注意：不在此处 setSize —— resized() 会访问下方创建的控件，
    //   尺寸设置在构造末尾（所有成员创建完成后）统一进行。
    // 面板自身 paint() 用 drawRaised + inner 填满整个矩形，始终标为不透明，
    // 消除内嵌态每次重绘连带重画背后桌面 / 工作区 / 被遮挡模块的过绘开销。
    setOpaque(true);
    setVisible(false);
    setWantsKeyboardFocus(true);
    setInterceptsMouseClicks(true, true);

    // ---- 色相环 ----
    hueRing_ = std::make_unique<HueRing>();
    // 色相环拖动：执行等角全局色相旋转 ΔH（所有已锁定彩色角色与主色相一起旋转，
    //   100% 保留双色/三色撞色夹角且绝不把预设拍成单色）；首帧 0ms 响应 + ~60Hz 轻量实时预览，松手提交终帧。
    hueRing_->onHueDragStart = [this]
    {
        hueDragging_   = true;
        hueAnchorSpec_ = spec_;
        beginLiveDrag();
    };
    hueRing_->onHueChanged = [this](float h)
    {
        spec_ = y2kpal::rotateSpecHue(hueDragging_ ? hueAnchorSpec_ : spec_, h);
        // 若当前在纯灰阶主题（如 Void Grey / Paper Grey）下主动转动色环，同步滑条唤醒后的彩度
        if (std::fabs(spec_.vibe - (float) vibeSlider_.getValue()) > 1e-3f)
            vibeSlider_.setValue(spec_.vibe, juce::dontSendNotification);
        if (hueDragging_)
        {
            scheduleLiveApply();
        }
        else
        {
            toneAnchorSpec_ = spec_;
            specChanged();
        }
    };
    hueRing_->onHueDragEnd = [this]
    {
        toneAnchorSpec_ = spec_;
        endLiveDrag(true);
    };
    addAndMakeVisible(*hueRing_);
    themeChoice_.setComponentID ("palette-theme");
    themeChoice_.setMouseCursor (juce::MouseCursor::PointingHandCursor);
    themeChoice_.onClick = [this]
    {
        namespace menu = y2k::ui::skinMenu;
        if (compareHeld_ || namePromptVisible_ || pickingRole_ >= 0 || menu::themePaletteSelected()) return;
        capturePaletteStep (editorHistory());
        bool saved = true;
        menu::applyChoice (menu::matchColoursItem, &saved);
    };
    addAndMakeVisible (themeChoice_);

    // ---- 明暗两段（R5；Auto 已删除）----
    modeDarkBtn_.setButtonText("Dark");
    modeLightBtn_.setButtonText("Light");
    for (auto* b : { &modeDarkBtn_, &modeLightBtn_ })
    {
        b->setClickingTogglesState(true);
        b->setRadioGroupId(101);
        addAndMakeVisible(*b);
    }
    // 切明暗时清除结构明暗锁（Background/Surface/Control/Text/OnAccent），
    // 并保留显式撞色角色（Accent/Accent2/Chart）各自色相按目标明暗重映射合理 (L, C)
    auto applyModeChange = [this](y2kpal::Brightness b)
    {
        spec_           = y2kpal::switchSpecBrightness(spec_, b);
        hueAnchorSpec_  = spec_;
        toneAnchorSpec_ = spec_;
        specChanged();
    };
    modeDarkBtn_.onClick  = [this, applyModeChange] { if (modeDarkBtn_.getToggleState())  applyModeChange (y2kpal::Brightness::Dark);  };
    modeLightBtn_.onClick = [this, applyModeChange] { if (modeLightBtn_.getToggleState()) applyModeChange (y2kpal::Brightness::Light); };

    // ---- 氛围 / 荧光度 / 背景染色滑条 ----
    vibeLabel_.setText("Vibe", juce::dontSendNotification);
    neonLabel_.setText("Neon", juce::dontSendNotification);
    tintLabel_.setText("Tint", juce::dontSendNotification);
    for (auto* l : { &vibeLabel_, &neonLabel_, &tintLabel_, &modeLabel_, &harmonyLabel_,
                     &patternLabel_, &patternTintLabel_, &iconLabel_ })
    {
        l->setFont(PinkXP::getFont(10.0f, juce::Font::bold));
        l->getProperties().set ("y2k.controlLabelFont", true);
        addAndMakeVisible(*l);
    }
    modeLabel_.setText("Mode", juce::dontSendNotification);
    harmonyLabel_.setText("Harmony", juce::dontSendNotification);
    patternLabel_.setText("Desktop", juce::dontSendNotification);
    patternTintLabel_.setText("Tone", juce::dontSendNotification);
    iconLabel_.setText("Icon", juce::dontSendNotification);

    // 滑条拖动 / 连续滚轮：绝不解除显式覆盖锁，统一走保色相重映射 applyToneSlidersToSpec，
    // 让双色/多色主题在保持各自色相的前提下丝滑跟随 Vibe/Neon/Tint 变化；
    // 拖动走首帧 0ms + ~60Hz 轻量实时预览，松手提交终帧；滚轮高频变更合流提交。
    auto commitOrQueueSlider = [this]
    {
        if (sliderDragging_)
        {
            scheduleLiveApply();
            return;
        }
        const uint32 nowMs = juce::Time::getMillisecondCounter();
        if ((nowMs - lastLiveApplyMs_) < kLiveApplyIntervalMs)
        {
            liveApplyPending_ = true;
        }
        else
        {
            liveApplyPending_ = false;
            lastLiveApplyMs_  = nowMs;
            specChanged();
        }
    };
    auto applyToneSliders = [this, commitOrQueueSlider]
    {
        spec_ = y2kpal::applyToneSlidersToSpec(toneAnchorSpec_,
                                               (float) vibeSlider_.getValue(),
                                               (float) neonSlider_.getValue(),
                                               (float) tintSlider_.getValue());
        commitOrQueueSlider();
    };

    vibeSlider_.setRange(0.0, 2.0, 0.0);
    vibeSlider_.setSliderStyle(juce::Slider::LinearHorizontal);
    vibeSlider_.setTextBoxStyle(juce::Slider::NoTextBox, false, 0, 0);
    vibeSlider_.setTooltip("Chroma & saturation (0 = pure greyscale, 2 = maximum vividness)");
    vibeSlider_.onDragStart = [this] { sliderDragging_ = true; beginLiveDrag(); };
    vibeSlider_.onValueChange = applyToneSliders;
    vibeSlider_.onDragEnd = [this] { endLiveDrag(true); };
    addAndMakeVisible(vibeSlider_);

    neonSlider_.setRange(0.0, 1.0, 0.0);
    neonSlider_.setSliderStyle(juce::Slider::LinearHorizontal);
    neonSlider_.setTextBoxStyle(juce::Slider::NoTextBox, false, 0, 0);
    neonSlider_.setTooltip("Fluorescence / Neon punch: pushes colours toward sRGB gamut peak & deepens dark void");
    neonSlider_.onDragStart = [this] { sliderDragging_ = true; beginLiveDrag(); };
    neonSlider_.onValueChange = applyToneSliders;
    neonSlider_.onDragEnd = [this] { endLiveDrag(true); };
    addAndMakeVisible(neonSlider_);

    tintSlider_.setRange(0.0, 2.0, 0.0);
    tintSlider_.setSliderStyle(juce::Slider::LinearHorizontal);
    tintSlider_.setTextBoxStyle(juce::Slider::NoTextBox, false, 0, 0);
    tintSlider_.setTooltip("Background hue tint (0 = neutral black/white, 2 = full colour tint)");
    tintSlider_.onDragStart = [this] { sliderDragging_ = true; beginLiveDrag(); };
    tintSlider_.onValueChange = applyToneSliders;
    tintSlider_.onDragEnd = [this] { endLiveDrag(true); };
    addAndMakeVisible(tintSlider_);

    // ---- 和谐方式 ----
    for (int i = 0; i < 5; ++i)
    {
        harmonyBtns_[i].setButtonText(kHarmonySymbols[i]);
        harmonyBtns_[i].setTooltip(kHarmonyNames[i]);
        harmonyBtns_[i].setClickingTogglesState(true);
        harmonyBtns_[i].setRadioGroupId(102);
        harmonyBtns_[i].onClick = [this, i]
        {
            if (harmonyBtns_[i].getToggleState())
            {
                spec_ = y2kpal::applyHarmonyToSpec(spec_, (y2kpal::Harmony) i);
                hueRing_->setHue(spec_.hue);
                hueAnchorSpec_  = spec_;
                toneAnchorSpec_ = spec_;
                specChanged();
            }
        };
        addAndMakeVisible(harmonyBtns_[i]);
    }

    // ---- 桌面纹理 ----
    for (int i = 0; i < (int) (sizeof(kPatternNames) / sizeof(kPatternNames[0])); ++i)
        patternCombo_.addItem(kPatternNames[i], i + 1);
    patternCombo_.onChange = [this]
    {
        spec_.pattern           = (y2kpal::Pattern) (patternCombo_.getSelectedId() - 1);
        hueAnchorSpec_.pattern  = spec_.pattern;
        toneAnchorSpec_.pattern = spec_.pattern;
        specChanged();
    };
    addAndMakeVisible(patternCombo_);

    // ---- 纹理染色模式（Subtle / Tinted / Neon / Contrast）----
    for (int i = 0; i < y2kpal::kPatternTintCount; ++i)
        patternTintCombo_.addItem(kPatternTintNames[i], i + 1);
    patternTintCombo_.setTooltip("Desktop pattern colour style: Subtle / Tinted / Neon glow / Contrast Accent 2");
    patternTintCombo_.onChange = [this]
    {
        spec_.patternTint = (y2kpal::PatternTint) juce::jlimit(0, y2kpal::kPatternTintCount - 1,
                                                               patternTintCombo_.getSelectedId() - 1);
        hueAnchorSpec_.patternTint  = spec_.patternTint;
        toneAnchorSpec_.patternTint = spec_.patternTint;
        specChanged();
    };
    addAndMakeVisible(patternTintCombo_);

    // ---- 标题图标（12 个候选，覆盖全部官方预设图标）----
    followThemeIcon_.setButtonText ("Follow Theme");
    followThemeIcon_.setTooltip (y2k::help::make ("Follow Theme",
        "Use a different icon for each module. Turn off to restore the selected palette icon."));
    followThemeIcon_.onClick = [this]
    {
        PinkXP::setFollowsThemeIcon (followThemeIcon_.getToggleState());
        previewCard_.repaint();
    };
    addAndMakeVisible (followThemeIcon_);
    for (int i = 0; i < y2kpal::kTitleIconCount; ++i)
    {
        iconBtns_[i].setButtonText(juce::String::fromUTF8(kTitleIcons[i]));
        iconBtns_[i].setClickingTogglesState(true);
        iconBtns_[i].setRadioGroupId(103);
        iconBtns_[i].onClick = [this, i]
        {
            if (iconBtns_[i].getToggleState())
            {
                PinkXP::setFollowsThemeIcon (false);
                spec_.titleIcon           = (uint8_t) i;
                hueAnchorSpec_.titleIcon  = spec_.titleIcon;
                toneAnchorSpec_.titleIcon = spec_.titleIcon;
                specChanged();
            }
        };
        addAndMakeVisible(iconBtns_[i]);
    }
    refreshIconMode();

    // ---- 底部动作按钮 ----
    // 不带 emoji：🎲 在 Silkscreen 像素字体下无字形且超出按钮高度
    randomBtn_.setButtonText("Random");
    randomBtn_.setTooltip("Random recipe from the curated library");
    randomBtn_.onClick = [this] { randomize(); };
    addAndMakeVisible(randomBtn_);

    compareBtn_.setButtonText("A/B");
    compareBtn_.setTooltip("Hold to see the theme from before opening the panel");
    compareBtn_.addListener(this);   // Button::Listener（按下/松开）
    addAndMakeVisible(compareBtn_);

    revertBtn_.setButtonText("Revert");
    revertBtn_.setTooltip("Back to the theme when the panel was opened");
    revertBtn_.onClick = [this] { revertToSnapshot(); };
    addAndMakeVisible(revertBtn_);

    saveBtn_.setButtonText("SAVE");
    saveBtn_.setTooltip("Apply current palette and save it to My Colors");
    saveBtn_.onClick = [this] { saveCurrentAsUserTheme(); };
    addAndMakeVisible(saveBtn_);

    undoPaletteBtn_.setButtonText("Undo Palette");
    undoPaletteBtn_.setTooltip(y2k::help::make("Undo Palette",
        "Restore the previous colour palette before your last swatch, library, or Random change."));
    undoPaletteBtn_.onClick = [this]
    {
        if (undoPaletteStep (editorHistory()))
        {
            syncFromGlobalThemeIfExternal();
            showToast("Restored previous palette");
        }
    };
    refreshUndoButtonState();
    addAndMakeVisible(undoPaletteBtn_);

    // 标题栏 × 已改为 paint 自绘（复刻 ModulePanel 样式），不再使用 TextButton。

    // ---- 预览卡 / 徽章 / 提示 ----
    previewCard_.setGen(&lastGen_);   // 预览卡直接读面板生成结果（拖动中实时）
    addAndMakeVisible(previewCard_);
    badgeLabel_.setFont(PinkXP::getFont(11.0f, juce::Font::bold));
    badgeLabel_.setJustificationType(juce::Justification::centred);
    addAndMakeVisible(badgeLabel_);
    noteLabel_.setFont(PinkXP::getFont(8.0f, juce::Font::bold));
    noteLabel_.setColour(juce::Label::textColourId, PinkXP::ink);
    addAndMakeVisible(noteLabel_);

    // ---- 高级折叠（P3）----
    advancedToggle_.setButtonText(juce::String::fromUTF8("Advanced \xE2\x96\xB8"));   // Advanced ▸
    advancedToggle_.onClick = [this]
    {
        advancedOpen_ = !advancedOpen_;
        advancedToggle_.setButtonText(juce::String::fromUTF8(
            advancedOpen_ ? "Advanced \xE2\x96\xBE" : "Advanced \xE2\x96\xB8"));
        // 展开 Advanced 时补刷折叠期间跳过的语义角色行
        if (advancedOpen_ && roleRowsDirty_)
            refreshRoleRows();
        // 折叠 Advanced 时若取色器还开着，一并收起（避免浮在折叠区上方）
        if (!advancedOpen_ && pickingRole_ >= 0)
        {
            pickingRole_ = -1;
            resized();
        }
        updatePanelHeight (advancedOpen_ ? roleRows_[(int) y2kpal::Role::Accent].get() : nullptr);
    };
    addAndMakeVisible(advancedToggle_);

    for (int i = 0; i < y2kpal::kRoleCount; ++i)
    {
        auto row = std::make_unique<RoleRow>();
        row->setup(i,
            [this](int role, y2kpal::Rgb8 c)
            {
                spec_.overrides[(size_t) role].set = true;
                spec_.overrides[(size_t) role].rgb = c;
                hueAnchorSpec_  = spec_;
                toneAnchorSpec_ = spec_;
                specChanged();
            },
            [this](int role)
            {
                spec_.overrides[(size_t) role].set = false;
                hueAnchorSpec_  = spec_;
                toneAnchorSpec_ = spec_;
                specChanged();
                // 若取色器正开着该角色：同步到回归后的自动色，避免停留在旧色
                if (pickingRole_ == role)
                    svPicker_.setCurrentColour(toJuce(roleColourFor(role)));
            },
            [this](int role)
            {
                pickingRole_ = role;
                // 以当前角色色作为取色器起点
                const y2kpal::Rgb8 cur = roleColourFor(role);
                juce::Colour start = toJuce(cur);
                if (start.getSaturation() < 0.05f)
                {
                    // 无色角色（Surface/Control/Text 的灰白黑）：getHue()=0 会让
                    //   取色器显示纯红。用当前主题 accent 的色相作为取色起点，
                    //   保持亮度不变——打开时更贴近"当前颜色"的观感。
                    const juce::Colour accent(lastGen_.accent.r,
                                              lastGen_.accent.g,
                                              lastGen_.accent.b);
                    start = juce::Colour::fromHSV(accent.getHue(),
                                                  start.getSaturation(),
                                                  start.getBrightness(), 1.0f);
                }
                svPicker_.setColourToEdit(start);
                pickerReturnPosition_ = floatingViewport_ != nullptr ? floatingViewport_->getViewPosition()
                                                                      : juce::Point<int>();
                updatePanelHeight();
                if (floatingViewport_ != nullptr)
                    floatingViewport_->setViewPosition (0, 0);
                // 显式 resized：取色器显隐在 resized 里处理，而 updatePanelHeight
                //   在高度未变时不会触发 resized → 取色器可能不显示。
                resized();
            });
        roleRows_[(size_t) i] = std::move(row);
        addChildComponent(*roleRows_[(size_t) i]);
    }

    // ---- 轻量取色器（R9）----
    //   点击与拖动全程走首帧 0ms + ~60Hz 轻量实时预览（与色环/滑条统一），
    //   主界面实时跟随取色变化，松手时退出预览并提交终帧高精度缓存。
    svPicker_.onDragStart = [this]
    {
        beginLiveDrag();
    };
    svPicker_.onColourChanged = [this](juce::Colour c)
    {
        if (pickingRole_ < 0 || pickingRole_ >= y2kpal::kRoleCount)
            return;
        spec_.overrides[(size_t) pickingRole_].set = true;
        spec_.overrides[(size_t) pickingRole_].rgb = { c.getRed(), c.getGreen(), c.getBlue() };
        hueAnchorSpec_  = spec_;
        toneAnchorSpec_ = spec_;
        scheduleLiveApply();
    };
    svPicker_.onDragEnd = [this](juce::Colour)
    {
        hueAnchorSpec_  = spec_;
        toneAnchorSpec_ = spec_;
        endLiveDrag(true);
    };
    svPicker_.onAccepted = [this](juce::Colour c)
    {
        if (pickingRole_ >= 0 && pickingRole_ < y2kpal::kRoleCount)
        {
            spec_.overrides[(size_t) pickingRole_].set = true;
            spec_.overrides[(size_t) pickingRole_].rgb = { c.getRed(), c.getGreen(), c.getBlue() };
            hueAnchorSpec_  = spec_;
            toneAnchorSpec_ = spec_;
            if (liveDragActive_)
                endLiveDrag(true);
            else
                specChanged();
        }
        pickingRole_ = -1;
        resized();
        if (floatingViewport_ != nullptr)
            floatingViewport_->setViewPosition (pickerReturnPosition_);
    };
    addChildComponent(svPicker_);

    // ---- 我的颜色区（P4）----
    myThemesToggle_.setButtonText(juce::String::fromUTF8("My Colors \xE2\x96\xB8"));
    myThemesToggle_.onClick = [this]
    {
        myThemesOpen_ = !myThemesOpen_;
        myThemesToggle_.setButtonText(juce::String::fromUTF8(
            myThemesOpen_ ? "My Colors \xE2\x96\xBE" : "My Colors \xE2\x96\xB8"));
        updatePanelHeight (myThemesOpen_ ? myThemesViewport_.get() : nullptr);
    };
    addAndMakeVisible(myThemesToggle_);

    myThemesViewport_ = std::make_unique<juce::Viewport>("myThemesView");
    myThemesViewport_->setViewedComponent(&myThemesList_, false);
    myThemesViewport_->setScrollBarsShown(true, false, true, false);
    addChildComponent(*myThemesViewport_);

    myThemesHint_.setFont(PinkXP::getFont(8.0f, juce::Font::bold));
    myThemesHint_.getProperties().set ("y2k.controlLabelFont", true);
    myThemesHint_.setColour(juce::Label::textColourId, PinkXP::ink);
    myThemesHint_.setText(juce::String::fromUTF8(
                              "Use=apply   \xE2\x86\x91\xE2\x86\x93=sort   \xE2\x9C\x8E=rename   \xC3\x97=delete"),
                          juce::dontSendNotification);
    addChildComponent(myThemesHint_);

    myThemesList_.onApply = [this](int i)
    {
        auto& lib = PinkXP::ThemeLibrary::instance();
        if (i < 0 || i >= lib.size()) return;
        capturePaletteStep (editorHistory());
        const auto item = lib.themes()[(size_t) i];
        y2k::ui::skinMenu::setMatchColours (false);
        spec_ = item.spec;
        activeCustomName_ = item.name.trim().isNotEmpty() ? item.name.trim() : juce::String("Custom");
        loadSpecIntoUi(spec_);
        // 先切换全局 PinkXP 配色再刷新徽章与提示字颜色，避免浅→深切换时取到旧浅底色
        {
            const juce::ScopedValueSetter<bool> guard(suppressThemeSubRefresh_, true);
            PinkXP::applyUserTheme(spec_, item.name);
        }
        refreshUndoButtonState();
        patternCombo_.lookAndFeelChanged();
        patternTintCombo_.lookAndFeelChanged();
        regenerateAndRefresh();
        repaint();
    };
    myThemesList_.onRename = [this](int i)
    {
        auto& lib = PinkXP::ThemeLibrary::instance();
        if (i < 0 || i >= lib.size()) return;
        const juce::String oldName = lib.themes()[(size_t) i].name;
        promptForName(oldName,
                      [this, &lib, i, oldName](const juce::String& newName)
        {
            lib.renameTheme(i, newName);
            if (PinkXP::isCustomThemeActive() && PinkXP::getCustomThemeName() == oldName)
            {
                activeCustomName_ = newName;
                const juce::ScopedValueSetter<bool> guard(suppressThemeSubRefresh_, true);
                PinkXP::applyUserTheme(spec_, newName);
            }
        });
    };
    myThemesList_.onDelete = [this](int i)
    {
        PinkXP::ThemeLibrary::instance().removeTheme(i);
    };
    myThemesList_.onMoveUp = [this](int i)
    {
        PinkXP::ThemeLibrary::instance().moveTheme(i, i - 1);
    };
    myThemesList_.onMoveDown = [this](int i)
    {
        PinkXP::ThemeLibrary::instance().moveTheme(i, i + 1);
    };

    copyCodeBtn_.setButtonText("Copy");
    copyCodeBtn_.setTooltip("Copy share code of current palette");
    copyCodeBtn_.onClick = [this] { copyShareCode(); };
    addChildComponent(copyCodeBtn_);

    pasteCodeBtn_.setButtonText("Paste");
    pasteCodeBtn_.setTooltip("Paste share code and apply");
    pasteCodeBtn_.onClick = [this] { pasteShareCode(); };
    addChildComponent(pasteCodeBtn_);

    exportBtn_.setButtonText("Export");
    exportBtn_.onClick = [this] { exportCurrentToFile(); };
    addChildComponent(exportBtn_);

    importBtn_.setButtonText("Import");
    importBtn_.onClick = [this] { importFromFile(); };
    addChildComponent(importBtn_);

    workshopBtn_.setButtonText("Workshop");
    workshopBtn_.setTooltip(y2k::help::make("Workshop",
        "Share or browse color palettes in the Workshop"));
    workshopBtn_.onClick = [this]
    {
        if (onOpenWorkshopPalette)
            onOpenWorkshopPalette();
    };
    addChildComponent(workshopBtn_);

    // ---- 内嵌命名输入栏（CJK+Latin 安全系统字体 + 极简 LnF，英文皮肤下输入/显示中文名也不乱码）----
    nameEditor_.setLookAndFeel(&nameEditorLnf_);
    const auto nameFont = PinkXP::getNoteFont(12.5f);
    nameEditor_.setFont(nameFont);
    nameEditor_.setInputRestrictions(32, {});
    nameEditor_.setTextToShowWhenEmpty(y2k::tr("theme name"), juce::Colours::grey);
    // 配色规则与 hex 输入框一致：底色 Surface，文字按主题明暗黑/白
    //   （refreshRoleRows() 会在每次 spec/主题变更时再同步一次）
    {
        const juce::Colour fg = (spec_.brightness == y2kpal::Brightness::Dark)
                                  ? juce::Colours::white
                                  : juce::Colours::black;
        nameEditor_.setColour(juce::TextEditor::backgroundColourId, PinkXP::content);
        nameEditor_.setColour(juce::TextEditor::textColourId, fg);
        nameEditor_.setColour(juce::TextEditor::outlineColourId, PinkXP::shdw);
        nameEditor_.setColour(juce::TextEditor::focusedOutlineColourId, PinkXP::sel);
        nameEditor_.setColour(juce::CaretComponent::caretColourId, fg);
    }
    nameEditor_.applyFontToAllText(nameFont, true);
    nameEditor_.onReturnKey = [this] { closeNamePrompt(true); };
    addChildComponent(nameEditor_);

    nameOkBtn_.setButtonText("OK");
    nameOkBtn_.onClick = [this] { closeNamePrompt(true); };
    addChildComponent(nameOkBtn_);

    nameCancelBtn_.setButtonText("Cancel");
    nameCancelBtn_.onClick = [this] { closeNamePrompt(false); };
    addChildComponent(nameCancelBtn_);

    // ---- 面板内轻提示 toast（替代 JUCE 默认 AlertWindow 弹窗）----
    toastLabel_.setFont(PinkXP::getFont(9.0f, juce::Font::bold));
    toastLabel_.setColour(juce::Label::textColourId, PinkXP::ink);
    toastLabel_.setColour(juce::Label::backgroundColourId, PinkXP::btnFace);
    toastLabel_.setColour(juce::Label::outlineColourId, PinkXP::shdw);
    toastLabel_.setJustificationType(juce::Justification::centred);
    addChildComponent(toastLabel_);

    // ---- 主题库订阅 ----
    libToken_ = PinkXP::ThemeLibrary::instance().subscribe([this]
    {
        myThemesList_.refreshLayout();
        myThemesList_.repaint();
    });

    // ---- 外部主题变更订阅（主题库套用 / 还原 / 对比等不经过本面板的路径）----
    //   仅在面板可见且非本面板自触发刷新时执行，避免面板隐藏或拖动提交时双倍刷新。
    themeSubToken_ = PinkXP::subscribeThemeChanged([this]
    {
        refreshUndoButtonState();
        if (! visible_ || suppressThemeSubRefresh_)
            return;
        layoutUndoButton();
        if (PinkXP::isSkinVariantChange())
        {
            refreshIconMode();
            repaint();
            return;
        }
        syncFromGlobalThemeIfExternal();
        refreshRoleRows();
        refreshBadge();
        patternCombo_.lookAndFeelChanged();
        patternTintCombo_.lookAndFeelChanged();
        repaint();
    });

    // 定时器按需启停：show() 启动 startTimer(16)，dismiss() 停止，面板关闭期间零后台轮询。

    // 所有成员创建完成后统一设置初始尺寸（触发首次 resized 布局）
    setSize(660, 312);
}

PalettePanel::~PalettePanel()
{
    stopTimer();
    activeFileChooser_.reset();
    compareBtn_.removeListener(this);
    setFloating(false, nullptr);
    nameEditor_.setLookAndFeel(nullptr);
    if (liveDragActive_)
    {
        liveDragActive_ = false;
        PinkXP::setThemeLivePreviewActive(false);
    }

    detachDismissListener();

    if (themeSubToken_ >= 0)
        PinkXP::unsubscribeThemeChanged(themeSubToken_);

    PinkXP::ThemeLibrary::instance().unsubscribe(libToken_);
}

// ==================================================
// 实时预览（首帧 0ms 响应 + 16ms/60Hz 轻量合流）
// ==================================================
void PalettePanel::beginLiveDrag()
{
    liveDragActive_ = true;
    y2k::ui::setGlSafeImageCache(*this, false);
    PinkXP::setThemeLivePreviewActive(true);
}

void PalettePanel::scheduleLiveApply()
{
    if (compareHeld_)
        return;

    const uint32 nowMs = juce::Time::getMillisecondCounter();
    if ((nowMs - lastLiveApplyMs_) >= kLiveApplyIntervalMs)
        flushLiveApply();
    else
        liveApplyPending_ = true;
}

void PalettePanel::flushLiveApply()
{
    if (compareHeld_)
        return;

    liveApplyPending_ = false;
    lastLiveApplyMs_  = juce::Time::getMillisecondCounter();

    {
        const juce::ScopedValueSetter<bool> guard(suppressThemeSubRefresh_, true);
        PinkXP::applyThemeFromSpec(spec_,
                                   activeCustomName_.isNotEmpty() ? activeCustomName_ : juce::String("Custom"),
                                   &lastGen_);
    }

    if (advancedOpen_)
        refreshRoleRows();
    else
        roleRowsDirty_ = true;
    if (namePromptVisible_)
        syncNameEditorColours();

    refreshBadge();
    if (! liveDragActive_)
    {
        patternCombo_.lookAndFeelChanged();
        patternTintCombo_.lookAndFeelChanged();
    }
    previewCard_.repaint();
    if (! hueDragging_)
        hueRing_->setContext(spec_.vibe, spec_.neon, (int) spec_.brightness);
    hueRing_->repaint();
    if (! liveDragActive_)
        repaint();
}

void PalettePanel::endLiveDrag(bool commitFinal)
{
    const bool wasActive = liveDragActive_;
    liveDragActive_   = false;
    hueDragging_      = false;
    sliderDragging_   = false;
    liveApplyPending_ = false;

    if (wasActive)
        PinkXP::setThemeLivePreviewActive(false);

    if (commitFinal && ! compareHeld_)
        specChanged();

    if (visible_ && ! floating_)
        y2k::ui::setGlSafeImageCache(*this, true);
}

void PalettePanel::timerCallback()
{
    // 悬浮态跟随主窗口：主窗口一旦移动/缩放，独立窗口会与软件脱节，
    //   直接关闭面板（用户下次点击会按新位置重新计算展开方向）。
    if (floating_)
    {
        auto* main = floatingMainWindow_.getComponent();
        const bool inTestMode = juce::SystemStats::getEnvironmentVariable("Y2KM_TEST_MODE", {}).isNotEmpty();
        if (main == nullptr || main->getScreenBounds() != floatingMainWindowBounds_
            || (! inTestMode && ! juce::Process::isForegroundProcess()))
        {
            dismiss();
            return;
        }
    }

    // 拖动色环 / 滑条 / 高级取色器期间以 ~60Hz（15ms 阈值配 16ms Timer，零跳拍）
    // 实时合流提交至工作区，既保证主界面跟手实时变化，又避免 1000Hz 鼠标事件打爆 UI 线程。
    const uint32 nowMs = juce::Time::getMillisecondCounter();
    if (liveApplyPending_ && !compareHeld_ && (nowMs - lastLiveApplyMs_) >= kLiveApplyIntervalMs)
    {
        if (liveDragActive_)
            flushLiveApply();
        else
        {
            liveApplyPending_ = false;
            specChanged();
        }
    }

    if (toastLabel_.isVisible() && nowMs > toastUntil_)
        toastLabel_.setVisible(false);
}

void PalettePanel::applyCurrentSpec()      { applySpecImmediately(); }

void PalettePanel::applySpecImmediately()
{
    if (compareHeld_) return;
    lastLiveApplyMs_ = juce::Time::getMillisecondCounter();
    const juce::ScopedValueSetter<bool> guard(suppressThemeSubRefresh_, true);
    PinkXP::applyThemeFromSpec(spec_,
                               activeCustomName_.isNotEmpty() ? activeCustomName_ : juce::String("Custom"),
                               &lastGen_);
}

void PalettePanel::specChanged()
{
    if (compareHeld_)
        return;

    // Manual commits retain this palette when changing visual style. Loading
    // a desk, holding Compare or just opening the editor preserves the preference.
    if (visible_ && !liveDragActive_ && y2k::ui::skinMenu::matchColours())
        y2k::ui::skinMenu::setMatchColours (false);

    // 单次 generate + 单次提交 + 单次面板 UI 刷新（消除旧路径双重 generate 与双重 refreshRoleRows）
    lastLiveApplyMs_ = juce::Time::getMillisecondCounter();
    {
        const juce::ScopedValueSetter<bool> guard(suppressThemeSubRefresh_, true);
        PinkXP::applyThemeFromSpec(spec_,
                                   activeCustomName_.isNotEmpty() ? activeCustomName_ : juce::String("Custom"),
                                   &lastGen_);
    }

    if (advancedOpen_)
        refreshRoleRows();
    else
        roleRowsDirty_ = true;
    if (namePromptVisible_)
        syncNameEditorColours();

    refreshBadge();
    if (! liveDragActive_)
    {
        patternCombo_.lookAndFeelChanged();
        patternTintCombo_.lookAndFeelChanged();
    }
    previewCard_.repaint();
    if (! hueDragging_)
        hueRing_->setContext(spec_.vibe, spec_.neon, (int) spec_.brightness);
    hueRing_->repaint();
    if (! liveDragActive_)
        repaint();
}

void PalettePanel::regenerateAndRefresh()
{
    lastGen_ = y2kpal::generate(spec_);
    refreshRoleRows();
    refreshBadge();
    previewCard_.repaint();
    hueRing_->setContext(spec_.vibe, spec_.neon, (int) spec_.brightness);
    hueRing_->repaint();
}

void PalettePanel::syncNameEditorColours()
{
    const juce::Colour fg = PinkXP::readableInkOn(PinkXP::content);

    nameEditor_.setColour(juce::TextEditor::backgroundColourId, PinkXP::content);
    nameEditor_.setColour(juce::TextEditor::textColourId, fg);
    nameEditor_.setColour(juce::CaretComponent::caretColourId, fg);
    nameEditor_.setColour(juce::TextEditor::outlineColourId, PinkXP::shdw);
    nameEditor_.setColour(juce::TextEditor::focusedOutlineColourId, PinkXP::sel);

    // 同 hex 输入框：颜色/字体是逐字符存的，必须显式刷到存量文本
    const auto nameFont = PinkXP::getNoteFont(12.5f);
    nameEditor_.setFont(nameFont);
    nameEditor_.applyColourToAllText(fg, true);
    nameEditor_.applyFontToAllText(nameFont, true);
    nameEditor_.setTextToShowWhenEmpty(y2k::tr("theme name"), fg.withAlpha(0.45f));
}

void PalettePanel::refreshRoleRows()
{
    // 高级区折叠时跳过 8 个不可见 RoleRow 的 TextEditor 刷新，展开时补刷一次
    if (advancedOpen_)
    {
        for (int i = 0; i < y2kpal::kRoleCount; ++i)
            if (roleRows_[(size_t) i] != nullptr)
                roleRows_[(size_t) i]->refresh(spec_, lastGen_);
        roleRowsDirty_ = false;
    }
    else
    {
        roleRowsDirty_ = true;
    }

    if (namePromptVisible_)
        syncNameEditorColours();
}

void PalettePanel::refreshBadge()
{
    themeChoice_.setButtonText (y2k::tr ("Theme palette"));
    themeChoice_.setToggleState (y2k::ui::skinMenu::themePaletteSelected(), juce::dontSendNotification);
    const auto iconInk = PinkXP::readableInkOn (PinkXP::content);
    followThemeIcon_.setColour (juce::ToggleButton::textColourId, iconInk);
    followThemeIcon_.setColour (juce::ToggleButton::tickColourId, iconInk);
    followThemeIcon_.setColour (juce::ToggleButton::tickDisabledColourId, iconInk.withAlpha (.68f));
    const bool clean = lastGen_.notes.empty();
    const bool darkBg = PinkXP::content.getPerceivedBrightness() < 0.48f;
    // ✓ / ⚠ 用转义字节 + fromUTF8（项目已验证的像素字体渲染路径）
    badgeLabel_.setText(juce::String::fromUTF8(clean ? "\xE2\x9C\x93 QUALITY"
                                                     : "\xE2\x9A\xA0 AUTO-FIXED"),
                        juce::dontSendNotification);
    badgeLabel_.setColour(juce::Label::textColourId,
                          clean ? (darkBg ? juce::Colour(0xff4ee46a) : juce::Colour(0xff2e7d32))
                                : (darkBg ? juce::Colour(0xffffb74d) : juce::Colour(0xffb26a00)));
    noteLabel_.setColour(juce::Label::textColourId, PinkXP::readableInkOn(PinkXP::content));
    myThemesHint_.setColour(juce::Label::textColourId, PinkXP::readableInkOn(PinkXP::content));
    toastLabel_.setColour(juce::Label::textColourId, PinkXP::readableInkOn(PinkXP::btnFace));
    toastLabel_.setColour(juce::Label::backgroundColourId, PinkXP::btnFace);
    toastLabel_.setColour(juce::Label::outlineColourId, PinkXP::shdw);

    juce::String tip = clean ? juce::String("All contrast guardrails pass (WCAG >= 4.5:1)")
                             : juce::String("Some values were auto-adjusted:");
    tip = y2k::tr(tip);
    for (const auto& n : lastGen_.notes)
        tip += "\n- " + y2k::tr(juce::String::fromUTF8(n.c_str(), (int) n.size()));
    badgeLabel_.setTooltip(tip);

    noteLabel_.setText(lastGen_.notes.empty()
                          ? juce::String()
                          : juce::String::fromUTF8(lastGen_.notes.front().c_str(),
                                                   (int) lastGen_.notes.front().size()),
                       juce::dontSendNotification);
}

void PalettePanel::refreshUndoButtonState()
{
    undoPaletteBtn_.setEnabled (! editorHistory().empty());
}

void PalettePanel::syncFromGlobalThemeIfExternal()
{
    spec_ = PinkXP::getCurrentThemeSpec();
    activeCustomName_ = (PinkXP::isCustomThemeActive() && PinkXP::getCustomThemeName().trim().isNotEmpty())
                            ? PinkXP::getCustomThemeName().trim()
                            : juce::String("Custom");
    loadSpecIntoUi(spec_);
    regenerateAndRefresh();
    refreshUndoButtonState();
    repaint();
}

// ==================================================
// 随机（新版高荧光 / 亚文化精选库）
// ==================================================
void PalettePanel::randomize()
{
    capturePaletteStep (editorHistory());
    activeCustomName_ = "Custom";

    const auto& recipes = y2kpal::getCuratedRecipes();
    const auto& r = recipes[(size_t) (std::rand() % (int) recipes.size())];

    if (!spec_.lockHue)        spec_.hue = r.hue;
    if (!spec_.lockBrightness) spec_.brightness = r.brightness;
    if (!spec_.lockVibe)       spec_.vibe = r.vibe;
    if (!spec_.lockBgTint)     spec_.bgTint = r.bgTint;
    if (!spec_.lockNeon)       spec_.neon = r.neon;
    if (!spec_.lockHarmony)    spec_.harmony = r.harmony;
    spec_.patternTint = r.patternTint;

    // 清除旧手动覆盖，确保从带覆盖的预设（如 Starlight / Cyber Lilac）点随机能完整生效
    for (auto& ov : spec_.overrides)
        ov.set = false;

    loadSpecIntoUi(spec_);
    specChanged();
    refreshUndoButtonState();
}

// ==================================================
// A/B 对比（R4）
// ==================================================
void PalettePanel::buttonStateChanged(juce::Button* b)
{
    if (b == &compareBtn_)
    {
        if (compareBtn_.isDown()) enterCompare();
        else                      exitCompare();
    }
}

void PalettePanel::enterCompare()
{
    if (compareHeld_) return;
    beforeCompare_ = currentPalette();
    compareHeld_ = true;
    const juce::ScopedValueSetter<bool> guard(suppressThemeSubRefresh_, true);
    // A temporary comparison must not write a different user preference.
    auto shown = snapshot_;
    shown.matchColours = beforeCompare_.matchColours;
    restorePalette (shown, false);
}

void PalettePanel::exitCompare()
{
    if (!compareHeld_) return;
    compareHeld_ = false;
    const juce::ScopedValueSetter<bool> guard(suppressThemeSubRefresh_, true);
    restorePalette (beforeCompare_, false);
}

// ==================================================
// 还原（R3）
// ==================================================
void PalettePanel::revertToSnapshot()
{
    {
        const juce::ScopedValueSetter<bool> guard(suppressThemeSubRefresh_, true);
        restorePalette (snapshot_, false);
    }

    activeCustomName_ = (snapshot_.wasCustom && snapshot_.customName.isNotEmpty())
                            ? snapshot_.customName
                            : juce::String("Custom");
    spec_ = snapshot_.spec;
    loadSpecIntoUi(spec_);
    regenerateAndRefresh();
}

// ==================================================
// 保存/分享/导入导出（R11/R12）
// ==================================================
void PalettePanel::showToast(const juce::String& msgSource)
{
    // toast 文案可能是模板拼接结果：在这里统一翻译，宽度按译文测量
    const juce::String msg = y2k::tr(msgSource);
    toastLabel_.setText(msg, juce::dontSendNotification);
    toastLabel_.setVisible(true);
    toastLabel_.toFront(false);
    toastUntil_ = juce::Time::getMillisecondCounter() + 2000;

    // 按文本宽度调整 toast 尺寸
    const int w = juce::jmin(getWidth() - 60,
        PinkXP::getFont(9.0f, juce::Font::bold).getStringWidth(y2k::tr (msg)) + 28);
    toastLabel_.setSize(w, 22);
    toastLabel_.setTopLeftPosition((getWidth() - w) / 2,
                                   getHeight() - 60);
}

y2kpal::Rgb8 PalettePanel::roleColourFor(int role) const
{
    const auto& ov = spec_.overrides[(size_t) role];
    if (ov.set)
        return ov.rgb;
    switch ((y2kpal::Role) role)
    {
        case y2kpal::Role::Accent:     return lastGen_.accent;
        case y2kpal::Role::Accent2:    return lastGen_.accent2;
        case y2kpal::Role::Background: return lastGen_.desktop;
        case y2kpal::Role::Surface:    return lastGen_.content;
        case y2kpal::Role::Control:    return lastGen_.btnFace;
        case y2kpal::Role::Text:       return lastGen_.ink;
        case y2kpal::Role::OnAccent:   return lastGen_.selInk;
        case y2kpal::Role::Chart:      return lastGen_.chartAnchor;
        default:                       return lastGen_.accent;
    }
}

// 自动生成一个未被占用的"My Palette N"名字
juce::String PalettePanel::nextAutoThemeName()
{
    auto& lib = PinkXP::ThemeLibrary::instance();
    for (int i = 1; i <= 999; ++i)
    {
        const juce::String name = "My Palette " + juce::String(i);
        if (lib.indexOfName(name) < 0)
            return name;
    }
    return "My Palette " + juce::Time::getCurrentTime().formatted("%H%M%S");
}

void PalettePanel::saveCurrentAsUserTheme()
{
    auto& lib = PinkXP::ThemeLibrary::instance();
    const juce::String name = nextAutoThemeName();
    const y2kpal::ThemeSpec savedSpec = spec_.quantized();

    if (lib.saveTheme(name, savedSpec))
    {
        // 应用为命名主题（SSOT 量化保存，逐像素零漂移）。
        spec_             = savedSpec;
        hueAnchorSpec_    = savedSpec;
        toneAnchorSpec_   = savedSpec;
        activeCustomName_ = name;
        {
            const juce::ScopedValueSetter<bool> guard(suppressThemeSubRefresh_, true);
            PinkXP::applyUserTheme(savedSpec, name);
        }
        myThemesList_.refreshLayout();
        myThemesList_.repaint();
        showToast(y2k::trf("Saved: {0}", name));
    }
    else
    {
        showToast(y2k::trf("Library full (max {0}). Delete a theme first.",
                           PinkXP::ThemeLibrary::kMaxUserThemes));
    }
}

void PalettePanel::promptForName(const juce::String& initial,
                                 std::function<void(const juce::String&)> onOk)
{
    namePromptOnOk_ = std::move(onOk);
    nameEditor_.setText(initial);
    namePromptVisible_ = true;
    syncNameEditorColours();
    nameEditor_.setVisible(true);
    nameOkBtn_.setVisible(true);
    nameCancelBtn_.setVisible(true);
    nameEditor_.toFront(true);
    nameOkBtn_.toFront(false);
    nameCancelBtn_.toFront(false);
    nameEditor_.grabKeyboardFocus();
    resized();
    if (floatingViewport_ != nullptr)
        floatingViewport_->setViewPosition (getWidth(), getHeight());
}

void PalettePanel::closeNamePrompt(bool commit)
{
    if (!namePromptVisible_)
        return;

    if (commit && namePromptOnOk_)
    {
        const juce::String name = nameEditor_.getText().trim();
        if (name.isNotEmpty())
            namePromptOnOk_(name);
    }

    namePromptOnOk_ = nullptr;
    namePromptVisible_ = false;
    nameEditor_.setVisible(false);
    nameOkBtn_.setVisible(false);
    nameCancelBtn_.setVisible(false);
}

void PalettePanel::copyShareCode()
{
    const juce::String code = PinkXP::ThemeLibrary::specToShareCode(spec_);
    juce::SystemClipboard::copyTextToClipboard(code);
    showToast(y2k::trf("Code copied: {0}", code.substring(0, 12) + "..."));
}

void PalettePanel::pasteShareCode()
{
    const juce::String code = juce::SystemClipboard::getTextFromClipboard();
    y2kpal::ThemeSpec spec;
    if (!PinkXP::ThemeLibrary::shareCodeToSpec(code, spec))
    {
        showToast("Clipboard has no valid palette code");
        return;
    }

    auto& lib = PinkXP::ThemeLibrary::instance();
    const juce::String name = nextAutoThemeName();
    if (!lib.saveTheme(name, spec))
    {
        showToast(y2k::trf("Library full (max {0}). Delete a theme first.",
                           PinkXP::ThemeLibrary::kMaxUserThemes));
        return;
    }

    // 应用为当前预览（要放弃可 Revert；先提交全局色再刷徽章/提示字）
    capturePaletteStep (editorHistory());
    y2k::ui::skinMenu::setMatchColours (false);
    spec_             = spec;
    activeCustomName_ = name;
    loadSpecIntoUi(spec_);
    {
        const juce::ScopedValueSetter<bool> guard(suppressThemeSubRefresh_, true);
        PinkXP::applyUserTheme(spec_, name);
    }
    refreshUndoButtonState();
    patternCombo_.lookAndFeelChanged();
    patternTintCombo_.lookAndFeelChanged();
    regenerateAndRefresh();
    myThemesList_.refreshLayout();
    myThemesList_.repaint();
}

void PalettePanel::exportCurrentToFile()
{
    // 插件模式下 JUCE_MODAL_LOOPS_PERMITTED=0，必须用 launchAsync（与工具栏
    //   Save/Load 预设一致的异步非模态写法）
    const auto fallbackDir = juce::File::getSpecialLocation(juce::File::userDocumentsDirectory);
    const auto startDir    = PinkXP::RememberedFolder::get("palette", fallbackDir);
    activeFileChooser_ = std::make_unique<juce::FileChooser>(
        y2k::tr("Export palette..."),
        startDir.getChildFile("my-palette.y2kpalette"),
        "*.y2kpalette");

    const auto flags = juce::FileBrowserComponent::saveMode
                     | juce::FileBrowserComponent::canSelectFiles
                     | juce::FileBrowserComponent::warnAboutOverwriting;

    juce::Component::SafePointer<PalettePanel> safe(this);
    activeFileChooser_->launchAsync(flags, [safe](const juce::FileChooser& fc)
    {
        if (safe == nullptr) return;
        juce::File f = fc.getResult();
        safe->activeFileChooser_.reset();
        if (f == juce::File{}) return;                    // 用户取消
        if (f.getFileExtension().isEmpty())
            f = f.withFileExtension("y2kpalette");

        PinkXP::RememberedFolder::set("palette", f);

        juce::XmlElement root("Y2KPALETTE");
        root.setAttribute("name", PinkXP::getCustomThemeName());
        root.setAttribute("spec", juce::String(safe->spec_.shareCode()));
        f.replaceWithText(root.toString());
    });
}

void PalettePanel::importFromFile()
{
    const auto fallbackDir = juce::File::getSpecialLocation(juce::File::userDocumentsDirectory);
    const auto startDir    = PinkXP::RememberedFolder::get("palette", fallbackDir);
    activeFileChooser_ = std::make_unique<juce::FileChooser>(
        y2k::tr("Import palette..."),
        startDir,
        "*.y2kpalette");

    const auto flags = juce::FileBrowserComponent::openMode
                     | juce::FileBrowserComponent::canSelectFiles;

    juce::Component::SafePointer<PalettePanel> safe(this);
    activeFileChooser_->launchAsync(flags, [safe](const juce::FileChooser& fc)
    {
        if (safe == nullptr) return;
        const juce::File result = fc.getResult();
        safe->activeFileChooser_.reset();
        if (result == juce::File{} || !result.existsAsFile()) return;

        PinkXP::RememberedFolder::set("palette", result);

        juce::String name;
        y2kpal::ThemeSpec spec;
        if (!PinkXP::ThemeLibrary::instance().importFromFile(result, name, spec))
        {
            safe->showToast("Not a valid .y2kpalette file");
            return;
        }

        capturePaletteStep (safe->editorHistory());
        y2k::ui::skinMenu::setMatchColours (false);
        safe->activeCustomName_ = name.trim().isNotEmpty() ? name.trim() : juce::String("Custom");
        safe->spec_ = spec;
        safe->loadSpecIntoUi(spec);
        safe->applyCurrentSpec();
        safe->regenerateAndRefresh();
        safe->refreshUndoButtonState();
    });
}

// ==================================================
// show / dismiss（R2/R3）
// ==================================================
void PalettePanel::show()
{
    // 快照当前主题（还原点）
    snapshot_ = currentPalette();
    activeCustomName_    = (snapshot_.wasCustom && snapshot_.customName.trim().isNotEmpty())
                               ? snapshot_.customName.trim()
                               : juce::String("Custom");

    // 编辑起点 = 当前主题的真实 ThemeSpec（SSOT 零反推、零漂移）
    spec_ = PinkXP::getCurrentThemeSpec();

    pickingRole_      = -1;
    compareHeld_      = false;
    hueDragging_      = false;
    sliderDragging_   = false;
    liveDragActive_   = false;
    liveApplyPending_ = false;
    roleRowsDirty_    = true;
    svPicker_.setVisible(false);

    loadSpecIntoUi(spec_);
    regenerateAndRefresh();
    refreshUndoButtonState();
    updatePanelHeight();
    layoutUndoButton();

    visible_ = true;
    setVisible(true);
    if (floatingViewport_ != nullptr)
        floatingViewport_->setVisible (true);
    y2k::ui::setGlSafeImageCache(*this, ! floating_);
    toFront(false);
    grabKeyboardFocus();
    startTimer(16);

    // 延迟挂载外部关闭监听（与旧 CustomThemePicker 同样的防误触处理）
    juce::Component::SafePointer<PalettePanel> safe(this);
    juce::MessageManager::callAsync([safe]()
    {
        if (safe != nullptr && safe->visible_)
            safe->attachDismissListener();
    });
}

void PalettePanel::dismiss()
{
    // R3：关闭面板默认保留当前效果（spec 已实时应用），退出拖动预览并提交终帧高精度缓存
    stopTimer();
    if (liveDragActive_)
    {
        endLiveDrag(true);
    }
    else if (liveApplyPending_)
    {
        liveApplyPending_ = false;
        specChanged();
    }
    hueDragging_    = false;
    sliderDragging_ = false;
    visible_        = false;
    detachDismissListener();

    // 悬浮态关闭：先销毁独立桌面窗口并归位到原父组件，再隐藏
    if (floating_)
        setFloating (false);

    setVisible(false);
    y2k::ui::setGlSafeImageCache(*this, false);
    pickingRole_ = -1;
    svPicker_.setVisible(false);
    if (onClosed) onClosed();
}

// ==================================================
// 悬浮（独立桌面窗口）
// ==================================================
juce::Rectangle<int> PalettePanel::floatingBoundsFor (juce::Rectangle<int> anchor, juce::Rectangle<int> workArea) const
{
    const auto work = y2k::ui::popup_guard::clampRectToSingleMonitorWorkArea (workArea, workArea, 4);
    if (work.isEmpty())
        return {};
    const int above = juce::jlimit (work.getY(), work.getBottom(), anchor.getY() - 6);
    const int below = juce::jlimit (work.getY(), work.getBottom(), anchor.getBottom() + 2);
    const int roomUp = above - work.getY();
    const int roomDown = work.getBottom() - below;
    const int bar = PinkXP::ui (12);
    const int needH = getHeight() + (getWidth() > work.getWidth() ? bar : 0);
    const bool up = roomUp >= needH || roomUp >= roomDown;
    const int h = juce::jmin (needH, up ? roomUp : roomDown);
    const int w = getWidth() + (h < needH ? bar : 0);
    return y2k::ui::popup_guard::clampRectToSingleMonitorWorkArea (
        { anchor.getX(), up ? above - h : below, w, h }, workArea, 4);
}

void PalettePanel::setFloating (bool shouldFloat, juce::Component* mainWindow, juce::Rectangle<int> bounds,
                                const y2k::ui::popup_guard::ResolvedSingleMonitor* monitor)
{
    if (shouldFloat)
    {
        floatingMainWindow_ = mainWindow;

        auto place = [&]
        {
            auto& host = *floatingViewport_;
            if (monitor != nullptr)
                y2k::ui::popup_guard::pinWindowToSingleMonitor (host, *monitor);
            host.setBounds (bounds);
            if (! host.isOnDesktop())
            {
                host.addToDesktop (juce::ComponentPeer::windowIsTemporary);
               #if JUCE_WINDOWS
                if (auto* peer = host.getPeer(); peer != nullptr && peer->getAvailableRenderingEngines().size() > 1)
                    peer->setCurrentRenderingEngine (0);
               #endif
            }
            if (host.getBounds() != bounds)
                host.setBounds (bounds);
            if (monitor != nullptr)
                y2k::ui::popup_guard::finalizeTopLevelPopupPlacement (host, *monitor, true, 4);
        };

        if (floating_)
        {
            if (! bounds.isEmpty())
                place();
            return;
        }

        const bool wasDismissAttached = dismissAttached_;
        detachDismissListener();

        const bool wasVisible = isVisible();

        // 1) 记下原父组件（关闭悬浮时归位）
        floatingParent_ = getParentComponent();

        // 2) 钉住像素风 LookAndFeel：addToDesktop 会把组件从父链摘下，
        //    之后 getLookAndFeel() 会回退到 Desktop 默认 LnF（系统默认外观）。
        setLookAndFeel (&getLookAndFeel());
        floatingLookAndFeelPinned_ = true;

        // 3) 记住主窗口当前屏幕矩形：之后它一旦移动/缩放就关闭面板
        floatingMainWindowBounds_ = (mainWindow != nullptr ? mainWindow->getScreenBounds()
                                                           : juce::Rectangle<int>{});

        floating_ = true;
        y2k::ui::setGlSafeImageCache (*this, false);

        // Keep the full palette layout intact. Only the desktop host shrinks
        // when the compact display cannot accommodate all expanded sections.
        if (bounds.isEmpty())
            bounds = getScreenBounds();
        floatingViewport_ = std::make_unique<juce::Viewport> ("paletteViewport");
        floatingViewport_->setOpaque (true);
        floatingViewport_->setLookAndFeel (&getLookAndFeel());
        floatingViewport_->setScrollBarThickness (PinkXP::ui (12));
        floatingViewport_->setScrollOnDragMode (juce::Viewport::ScrollOnDragMode::never);
        floatingViewport_->setAlwaysOnTop (true);
        floatingViewport_->setViewedComponent (this, false);
        place();
        floatingViewport_->setVisible (wasVisible);

        // 已展开状态下由内嵌切至悬浮（如展开 Advanced/My Themes 撑高面板）：重新挂上外部点击关闭监听
        if (wasDismissAttached && visible_)
        {
            juce::Component::SafePointer<PalettePanel> safe (this);
            juce::MessageManager::callAsync ([safe]()
            {
                if (safe != nullptr && safe->visible_)
                    safe->attachDismissListener();
            });
        }

        return;
    }

    if (! floating_)
    {
        floatingMainWindow_ = nullptr;
        return;
    }

    const bool wasDismissAttached = dismissAttached_;
    detachDismissListener();

    const bool wasVisible = isVisible();

    floating_ = false;
    floatingViewport_->setViewedComponent (nullptr, false);
    floatingViewport_->removeFromDesktop();
    floatingViewport_->setLookAndFeel (nullptr);
    floatingViewport_.reset();
    if (visible_ && ! liveDragActive_)
        y2k::ui::setGlSafeImageCache (*this, true);

    if (floatingLookAndFeelPinned_)
    {
        setLookAndFeel (nullptr);
        floatingLookAndFeelPinned_ = false;
    }

    if (auto* parent = floatingParent_.getComponent())
    {
        parent->addChildComponent (this);
        if (wasVisible)
            setVisible (true);
    }

    floatingParent_ = nullptr;
    floatingMainWindow_ = nullptr;
    floatingMainWindowBounds_ = {};

    // 已展开状态下由悬浮回落至内嵌（如收起 Advanced/My Themes）：重新挂回主窗口外部点击关闭监听
    if (wasDismissAttached && visible_)
    {
        juce::Component::SafePointer<PalettePanel> safe (this);
        juce::MessageManager::callAsync ([safe]()
        {
            if (safe != nullptr && safe->visible_)
                safe->attachDismissListener();
        });
    }
}

bool PalettePanel::keyPressed(const juce::KeyPress& key)
{
    if (key == juce::KeyPress::escapeKey)
    {
        if (namePromptVisible_)   // 命名栏打开时 Esc 只取消命名，不关面板
        {
            closeNamePrompt(false);
            return true;
        }
        dismiss();
        return true;
    }
    return false;
}

void PalettePanel::attachDismissListener()
{
    detachDismissListener();

    if (floating_)
    {
        // 悬浮态：本组件已是独立顶层窗口，主窗口的鼠标事件不会传到这里，
        //   改挂 Desktop 全局监听（覆盖本进程所有窗口，点击面板内的事件由
        //   DismissListener 的"屏幕矩形包含"判断过滤掉）。
        juce::Desktop::getInstance().addGlobalMouseListener (dismissListener_.get());
        dismissOnDesktop_ = true;
        dismissAttached_  = true;
        return;
    }

    if (auto* top = getTopLevelComponent())
    {
        top->addMouseListener (dismissListener_.get(),
                               /*wantsEventsForAllNestedChildComponents=*/true);
        dismissTargetComponent_ = top;
        dismissOnDesktop_       = false;
        dismissAttached_        = true;
    }
}

void PalettePanel::detachDismissListener()
{
    if (! dismissAttached_)
        return;

    if (dismissOnDesktop_)
    {
        juce::Desktop::getInstance().removeGlobalMouseListener (dismissListener_.get());
    }
    else if (auto* top = dismissTargetComponent_.getComponent())
    {
        top->removeMouseListener (dismissListener_.get());
    }

    dismissAttached_        = false;
    dismissOnDesktop_       = false;
    dismissTargetComponent_ = nullptr;
}

// ==================================================
// UI 回写（undo/redo/随机/载入主题后同步控件状态）
// ==================================================
void PalettePanel::refreshIconMode()
{
    const bool follow = PinkXP::followsThemeIcon();
    followThemeIcon_.setToggleState (follow, juce::dontSendNotification);
    for (auto& icon : iconBtns_)
    {
        icon.setEnabled (! follow);
        icon.setAlpha (follow ? .48f : 1.f);
    }
}

void PalettePanel::loadSpecIntoUi(const y2kpal::ThemeSpec& s)
{
    spec_           = s;
    hueAnchorSpec_  = s;
    toneAnchorSpec_ = s;

    hueRing_->setHue(s.hue);
    hueRing_->setContext(s.vibe, s.neon, (int) s.brightness);

    modeDarkBtn_.setToggleState(s.brightness == y2kpal::Brightness::Dark, juce::dontSendNotification);
    modeLightBtn_.setToggleState(s.brightness == y2kpal::Brightness::Light, juce::dontSendNotification);

    vibeSlider_.setValue(s.vibe, juce::dontSendNotification);
    neonSlider_.setValue(s.neon, juce::dontSendNotification);
    tintSlider_.setValue(s.bgTint, juce::dontSendNotification);

    for (int i = 0; i < 5; ++i)
        harmonyBtns_[i].setToggleState(s.harmony == (y2kpal::Harmony) i, juce::dontSendNotification);

    patternCombo_.setSelectedId((int) s.pattern + 1, juce::dontSendNotification);
    patternTintCombo_.setSelectedId((int) s.patternTint + 1, juce::dontSendNotification);

    for (int i = 0; i < y2kpal::kTitleIconCount; ++i)
        iconBtns_[i].setToggleState(s.titleIcon == (uint8_t) i, juce::dontSendNotification);

    refreshIconMode();
    refreshRoleRows();
}

void PalettePanel::updatePanelHeight (const juce::Component* reveal)
{
    int h = 306;                                    // 标题栏 + 主体区(238) + 按钮行
    if (advancedOpen_) h += 238;                    // 8 个语义角色行（含仪表主色）
    if (myThemesOpen_) h += 148;
    h += 6;

    if (getHeight() != h)
        setSize(getWidth(), h);

    juce::Component::SafePointer<PalettePanel> safe (this);
    if (onHeightChanged)
        onHeightChanged();
    // The newly opened section can be above another expanded section.
    // Let the viewport clamp to the bottom only when there is enough space.
    if (safe != nullptr && reveal != nullptr && floatingViewport_ != nullptr
        && floatingViewport_->getViewHeight() < getHeight())
        floatingViewport_->setViewPosition (0, juce::jmax (0, reveal->getY() - 12));
}

// ==================================================
// 绘制与布局
// ==================================================
void PalettePanel::paint(juce::Graphics& g)
{
    // 凸起外框（上/左亮、下/右暗）：工作室应像模块一样"浮"在画布上。
    //   之前误用 drawSunken（上/左暗、下/右亮），面板视觉上向下凹陷。
    PinkXP::drawRaised(g, getLocalBounds(), PinkXP::btnFace);
    auto inner = getLocalBounds().reduced(3);
    g.setColour(PinkXP::content);
    g.fillRect(inner);

    const auto& palettes = PinkXP::getAllThemes();
    for (int i = 0; i < (int) palettes.size(); ++i)
    {
        const auto& choice = palettes[(size_t) i];
        const auto slot = paletteChoiceBounds (hueRing_->getBounds(), i);
        const auto swatch = slot.reduced (1);
        const bool selected = y2k::ui::skinMenu::fixedPaletteSelected (choice.id);
        if (PinkXP::Millennium::enabled())
        {
            PinkXP::Millennium::drawSwatch (g, swatch, choice.swatch, selected, false);
            continue;
        }
        g.setColour (choice.swatch);
        g.fillRect (swatch);
        g.setColour (PinkXP::readableInkOn (choice.swatch));
        g.drawRect (swatch);
        if (selected)
            y2k::ui::paletteSelection::mark (g, swatch.reduced (1), choice.swatch);
    }

    // 命名输入栏可见时：输入框四周画 PinkXP 凹陷边框（贴合项目像素风）
    if (namePromptVisible_ && nameEditor_.isVisible())
        PinkXP::drawSunken(g, nameEditor_.getBounds().expanded(3), PinkXP::btnFace);

    // 标题栏：与模块抬头同一套 PinkXP 标题栏绘制（玫瑰粉底 + 顶部高光 +
    //   底部暗线 + 左侧主题图标 + 带阴影标题）。高度与 ModulePanel 一致（ui(22)）。
    auto bar = inner.removeFromTop(PinkXP::ui(22));
    // Keep the band ornament clear of the Undo button even when it is translucent.
    if (PinkXP::Millennium::enabled())
        y2k::ui::popup::drawTitle (g, bar, y2k::tr("PALETTE STUDIO"), 12.0f, undoPaletteBtn_.getX());
    else
        PinkXP::drawPinkTitleBar(g, bar, y2k::tr("PALETTE STUDIO"), 12.0f);

    // 标题栏下沿分割线（与 ModulePanel 一致：在标题栏底边外再补 1px）
    g.setColour(PinkXP::titleBarDividerColour());
    g.fillRect(bar.getX(), bar.getBottom(), bar.getWidth(), 1);

    // 右上角 × 关闭按钮：统一走 PinkXP::drawTitleBarCloseButton（对齐主窗口与 ModulePanel）
    PinkXP::drawTitleBarCloseButton (g, getCloseButtonBounds(), closeHovered_, closePressed_);
}

// 标题栏 × 按钮几何：完全对齐 ModulePanel 的公式
//   （s = ui(16)，x = 右缘 - 4 - s；y 在标题栏内垂直居中）
juce::Rectangle<int> PalettePanel::getCloseButtonBounds() const
{
    const auto bar = getLocalBounds().reduced(3).removeFromTop(PinkXP::ui(22));
    const int s = PinkXP::ui(16);
    const int y = bar.getY() + (bar.getHeight() - s) / 2;
    return { bar.getRight() - 4 - s, y, s, s };
}

void PalettePanel::mouseDown (const juce::MouseEvent& e)
{
    if (getCloseButtonBounds().contains (e.getPosition()))
    {
        closePressed_ = true;
        repaint (getCloseButtonBounds());
        return;
    }
    if (!e.mods.isLeftButtonDown() || compareHeld_ || namePromptVisible_ || pickingRole_ >= 0) return;
    const auto& palettes = PinkXP::getAllThemes();
    for (int i = 0; i < (int) palettes.size(); ++i)
    {
        if (!paletteChoiceBounds (hueRing_->getBounds(), i).contains (e.getPosition())) continue;
        const auto id = palettes[(size_t) i].id;
        if (! y2k::ui::skinMenu::matchColours() && id == PinkXP::getCurrentThemeId()) return;
        capturePaletteStep (editorHistory());
        y2k::ui::skinMenu::setMatchColours (false);
        PinkXP::applyTheme (id);
        return;
    }
}

void PalettePanel::mouseUp (const juce::MouseEvent& e)
{
    if (! closePressed_)
        return;

    closePressed_ = false;
    repaint (getCloseButtonBounds());

    if (getCloseButtonBounds().contains (e.getPosition()))
        dismiss();
}

void PalettePanel::mouseMove (const juce::MouseEvent& e)
{
    const auto& choices = PinkXP::getAllThemes();
    const bool overPalette = !choices.empty() && paletteChoiceBounds (hueRing_->getBounds(), 0)
        .withWidth (15 * (int) choices.size()).contains (e.getPosition());
    setMouseCursor (overPalette ? juce::MouseCursor::PointingHandCursor : juce::MouseCursor::NormalCursor);
    const bool hovered = getCloseButtonBounds().contains (e.getPosition());
    if (hovered != closeHovered_)
    {
        closeHovered_ = hovered;
        repaint (getCloseButtonBounds());
    }
}

void PalettePanel::mouseExit (const juce::MouseEvent&)
{
    setMouseCursor (juce::MouseCursor::NormalCursor);
    if (closeHovered_ || closePressed_)
    {
        closeHovered_ = false;
        closePressed_ = false;
        repaint (getCloseButtonBounds());
    }
}

void PalettePanel::lookAndFeelChanged()
{
    layoutUndoButton();
}

void PalettePanel::layoutUndoButton()
{
    // 与 PinkXPLookAndFeel::drawButtonText 共用译文、按钮字体和行高限制。
    // 切换语言或异步加载字体时，面板本身的宽高可能都没有变化。
    // 以关闭按钮的中线为准，上下各多留一像素，容纳紧凑模式下按下时的字脚。
    const auto row = getCloseButtonBounds().expanded (0, 1);
    const auto shown = y2k::tr (undoPaletteBtn_.getButtonText());
    constexpr float nominal = 12.0f;
    const auto probe = PinkXP::SymbolGlyphs::buttonFont (shown, nominal, juce::Font::bold);
    const float h = (float) row.getHeight();
    const auto font = probe.getHeight() > h
        ? PinkXP::SymbolGlyphs::buttonFont (shown, nominal * h / probe.getHeight(), juce::Font::bold)
        : probe;
    const int textW = (int) std::ceil (PinkXP::SymbolGlyphs::getTextWidth (shown, font));
    // 为两侧斜边、圆角和按下时的 1px 位移留白。左半栏留给工作室标题。
    const int right = row.getX() - PinkXP::ui (6);
    const int desired = juce::jmax (PinkXP::ui (78), textW + juce::jmax (16, PinkXP::ui (20)));
    const int width = juce::jmin (desired, juce::jmax (0, right - getWidth() / 2));
    undoPaletteBtn_.setBounds (right - width, row.getY(), width, row.getHeight());
}

void PalettePanel::resized()
{
    auto area = getLocalBounds().reduced(4, 4);

    layoutUndoButton();
    refreshUndoButtonState();
    area.removeFromTop(PinkXP::ui(22));

    // ---- 主体区 ----
    auto main = area.removeFromTop(238);
    {
        // 左列
        auto left = main.removeFromLeft(194);
        modeLabel_.setBounds(left.getX() + 12, left.getY() + 4, 60, 16);
        themeChoice_.setBounds (left.getX() + 78, left.getY() + 3, 112, 18);
        modeDarkBtn_.setBounds(left.getX() + 12, left.getY() + 22, 60, 20);
        modeLightBtn_.setBounds(left.getX() + 78, left.getY() + 22, 60, 20);

        hueRing_->setBounds(left.getX() + 18, left.getY() + 52, 158, 158);
    }

    // 中列
    auto mid = main.removeFromLeft(228);
    {
        vibeLabel_.setBounds(mid.getX() + 2, mid.getY() + 8, 52, 16);
        vibeSlider_.setBounds(mid.getX() + 56, mid.getY() + 6, 162, 20);

        neonLabel_.setBounds(mid.getX() + 2, mid.getY() + 34, 52, 16);
        neonSlider_.setBounds(mid.getX() + 56, mid.getY() + 32, 162, 20);

        tintLabel_.setBounds(mid.getX() + 2, mid.getY() + 60, 52, 16);
        tintSlider_.setBounds(mid.getX() + 56, mid.getY() + 58, 162, 20);

        harmonyLabel_.setBounds(mid.getX() + 2, mid.getY() + 86, 66, 16);
        for (int i = 0; i < 5; ++i)
            harmonyBtns_[i].setBounds(mid.getX() + 2 + i * 34, mid.getY() + 104, 30, 20);

        patternLabel_.setBounds(mid.getX() + 2, mid.getY() + 132, 54, 16);
        patternCombo_.setBounds(mid.getX() + 58, mid.getY() + 130, 160, 20);

        patternTintLabel_.setBounds(mid.getX() + 2, mid.getY() + 158, 54, 16);
        patternTintCombo_.setBounds(mid.getX() + 58, mid.getY() + 156, 160, 20);

        iconLabel_.setBounds (mid.getX() + 2, mid.getY() + 178, 72, 16);
        followThemeIcon_.setBounds (mid.getX() + 78, mid.getY() + 177, 140, 18);
        for (int i = 0; i < y2kpal::kTitleIconCount; ++i)
            iconBtns_[i].setBounds (mid.getX() + 2 + (i % 6) * 36, mid.getY() + 196 + (i / 6) * 21, 34, 19);
    }

    // 右列：预览卡 + 徽章
    auto right = main;
    {
        previewCard_.setBounds(right.getX() + 8, right.getY() + 6, right.getWidth() - 18, 168);
        badgeLabel_.setBounds(right.getX() + 8, right.getY() + 180, right.getWidth() - 18, 18);
        noteLabel_.setBounds(right.getX() + 8, right.getY() + 202, right.getWidth() - 18, 28);
    }

    // ---- 按钮行 ----
    auto btnRow = area.removeFromTop(30);
    {
        int x = btnRow.getX() + 8;
        auto place = [&](juce::Component& c, int w)
        {
            c.setBounds(x, btnRow.getY() + 3, w, 24);
            x += w + 4;
        };
        place(advancedToggle_, 80);
        place(randomBtn_, 76);
        place(compareBtn_, 40);
        place(revertBtn_, 66);
        place(saveBtn_, 66);
        myThemesToggle_.setBounds(x, btnRow.getY() + 3, 114, 24);
    }

    // ---- 高级区（P3，折叠：8 个原子语义角色，前 3 行突出展示 Accent / Accent 2 / Meter Base）----
    if (advancedOpen_)
    {
        static constexpr int kDisplayOrder[y2kpal::kRoleCount] = {
            (int) y2kpal::Role::Accent,
            (int) y2kpal::Role::Accent2,
            (int) y2kpal::Role::Chart,
            (int) y2kpal::Role::Background,
            (int) y2kpal::Role::Surface,
            (int) y2kpal::Role::Control,
            (int) y2kpal::Role::Text,
            (int) y2kpal::Role::OnAccent
        };
        auto adv = area.removeFromTop(238);
        for (int row = 0; row < y2kpal::kRoleCount; ++row)
        {
            const int roleIdx = kDisplayOrder[row];
            roleRows_[(size_t) roleIdx]->setVisible(true);
            roleRows_[(size_t) roleIdx]->setBounds(adv.getX() + 6, adv.getY() + 12 + row * 27,
                                                   adv.getWidth() - 12, 26);
        }
    }
    else
    {
        for (int i = 0; i < y2kpal::kRoleCount; ++i)
            roleRows_[(size_t) i]->setVisible(false);
    }

    // ---- 我的主题区（P4，折叠）----
    myThemesViewport_->setVisible(myThemesOpen_);
    copyCodeBtn_.setVisible(myThemesOpen_);
    pasteCodeBtn_.setVisible(myThemesOpen_);
    exportBtn_.setVisible(myThemesOpen_);
    importBtn_.setVisible(myThemesOpen_);
    const bool showWorkshop = myThemesOpen_ && (onOpenWorkshopPalette != nullptr);
    workshopBtn_.setVisible(showWorkshop);
    myThemesHint_.setVisible(myThemesOpen_);

    if (myThemesOpen_)
    {
        auto my = area.removeFromTop(148);
        myThemesViewport_->setBounds(my.getX() + 6, my.getY() + 18, my.getWidth() - 12, 100);
        myThemesList_.setBounds(0, 0, my.getWidth() - 12 - 12, 0);
        myThemesList_.refreshLayout();

        int x = my.getX() + 6;
        auto place = [&](juce::Component& c, int w)
        {
            c.setBounds(x, my.getY() + 122, w, 20);
            x += w + 4;
        };
        place(copyCodeBtn_, 54);
        place(pasteCodeBtn_, 54);
        place(exportBtn_, 58);
        place(importBtn_, 58);
        if (showWorkshop)
            place(workshopBtn_, 74);
        myThemesHint_.setBounds(x, my.getY() + 124, juce::jmax(0, my.getRight() - x - 6), 16);
    }

    // ---- 取色器（覆盖在面板左上角，避开右侧预览卡，R9）----
    svPicker_.setVisible(pickingRole_ >= 0);
    if (pickingRole_ >= 0)
    {
        svPicker_.setTopLeftPosition(8, 32);
        svPicker_.toFront(false);
    }

    // ---- 内嵌命名输入栏（覆盖在底部按钮行上方）----
    if (namePromptVisible_)
    {
        auto row = getLocalBounds().removeFromBottom(32).reduced(10, 5);
        nameOkBtn_.setBounds(row.removeFromRight(60));
        nameCancelBtn_.setBounds(row.removeFromRight(64));
        nameEditor_.setBounds(row.removeFromRight(220));
    }
}
