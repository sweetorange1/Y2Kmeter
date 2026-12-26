// ==========================================================
// source/ui/UpdateDialog.cpp
//   自定义 PinkXP 风格更新提示弹窗实现。
//
//   通过 addToDesktop 创建独立原生小窗口（480×340），
//   setAlwaysOnTop(true) → WS_EX_TOPMOST 确保始终置顶。
//   标题栏与边框跟随当前窗口风格。
//   标题栏支持鼠标拖拽移动窗口位置。
//   两个操作按钮：Download / Remind Me Later。
//   按钮操作后通过 CloseDialog() → removeFromDesktop + 异步自删除。
// ==========================================================

#include "source/ui/PopupChrome.h"
#include "source/ui/DevicePanel.h"
#include "UpdateDialog.h"
#include "PinkXPStyle.h"
#include "SingleMonitorPopupGuard.h"
#include "source/i18n/Localisation.h"
#include "source/network/UpdateChecker.h"
#include "source/Y2KLogging.h"

#include <algorithm>
#include <vector>

namespace y2k {
namespace ui {

namespace {
std::vector<juce::Component::SafePointer<UpdateDialog>>& liveDialogs() {
  static std::vector<juce::Component::SafePointer<UpdateDialog>> list;
  return list;
}
}  // namespace

// ==========================================================
// 构造
// ==========================================================
UpdateDialog::UpdateDialog(const y2k::network::UpdateInfo& info,
                           juce::PropertiesFile* settings,
                           std::function<void()> onClose)
    : info_(info)
    , settings_(settings)
    , onClose_(std::move(onClose)) {
  setOpaque(false);
  setInterceptsMouseClicks(true, true);
  themeSubToken_ = PinkXP::subscribeThemeChanged([this] { repaint(); });
  langSubToken_  = y2k::i18n::subscribe([this] { repaint(); });
}

UpdateDialog::~UpdateDialog() {
  auto& list = liveDialogs();
  list.erase(std::remove_if(list.begin(), list.end(),
                            [this](const juce::Component::SafePointer<UpdateDialog>& sp) {
                              return sp == nullptr || sp.getComponent() == this;
                            }),
             list.end());
  if (langSubToken_ > 0)
    y2k::i18n::unsubscribe(langSubToken_);
  if (themeSubToken_ >= 0)
    PinkXP::unsubscribeThemeChanged(themeSubToken_);
}

// ==========================================================
// paint
//   标题栏、更新说明、操作按钮
// ==========================================================
void UpdateDialog::paint(juce::Graphics& g) {
  const auto dlg = GetDialogBounds();

  popup::drawFrame(g, dlg);
  if (PinkXP::Liquid::enabled())
    PinkXP::Liquid::clipPopupInterior(g, dlg);

  // 2. 面板内部区域（边框内缩 6px）
  auto inner = dlg.reduced(6);
  if (inner.getHeight() < 60) return;

  // 保持原来的标题拖动范围。强制更新标识仍由正文左侧的状态图标显示。
  const auto titleRow = GetTitleBarBounds();
  popup::drawTitle(g, titleRow, y2k::tr("Update Available"));
  inner.removeFromTop(titleRow.getHeight());

  // 4. 内容区域
  auto body = inner.reduced(8, 6);
  if (body.getHeight() < 40) return;

  // 左侧状态图标区
  auto iconCol = body.removeFromLeft(56);
  auto iconBox = juce::Rectangle<int>(iconCol.getX() + 4,
                                       iconCol.getY() + 6, 42, 42);
  if (PinkXP::Millennium::enabled()) {
    const auto mark = info_.force_update ? PinkXP::danger : PinkXP::sel;
    const auto field = PinkXP::content.interpolatedWith (mark, .18f);
    PinkXP::Millennium::drawKey (g, iconBox, field, PinkXP::Millennium::Relief::recessed);
    g.setColour (PinkXP::Craft::readableAccentOn (mark, field, 4.5f));
    g.setFont (PinkXP::getFont (22.0f, juce::Font::bold));
    g.drawText (y2k::tr (info_.force_update ? "!!" : "i"), iconBox, juce::Justification::centred, false);
  } else if (info_.force_update) {
    g.setColour(PinkXP::pink600.withAlpha(0.12f));
    g.fillRect(iconBox);
    g.setColour(PinkXP::pink600.withAlpha(0.45f));
    g.drawRect(iconBox, 1);
    g.setColour(PinkXP::pink600);
    g.setFont(PinkXP::getFont(22.0f, juce::Font::bold));
    g.drawText(y2k::tr ("!!"), iconBox, juce::Justification::centred, false);
  } else {
    g.setColour(PinkXP::pink300.withAlpha(0.20f));
    g.fillRect(iconBox);
    g.setColour(PinkXP::pink500.withAlpha(0.45f));
    g.drawRect(iconBox, 1);
    g.setColour(PinkXP::pink500);
    g.setFont(PinkXP::getFont(22.0f, juce::Font::bold));
    g.drawText(y2k::tr ("i"), iconBox, juce::Justification::centred, false);
  }

  auto textCol = body;

  // 第一行：有新版本提示
  g.setColour(PinkXP::ink);
  g.setFont(PinkXP::getFont(11.0f, juce::Font::bold));
  g.drawText(y2k::tr("A new version of Y2Kmeter is available!"),
             textCol.getX(), textCol.getY(),
             textCol.getWidth(), 18,
             juce::Justification::centredLeft, false);

  // 第二行：当前版本 + 最新版本（→ 在 ChillBitmap 中为空白字形，走 SymbolGlyphs 按 run 绘制）
  auto verRow = textCol.withY(textCol.getY() + 20).withHeight(16);
  g.setColour(PinkXP::ink.withAlpha(0.88f));
  const auto verText = y2k::trf("Current: {0}", JucePlugin_VersionString)
                     + juce::String::fromUTF8("    \xe2\x86\x92    ") + y2k::trf("Latest: {0}", info_.latest_version);
  PinkXP::SymbolGlyphs::drawText(g, verText, verRow, juce::Justification::centredLeft,
                                 PinkXP::getFont(9.0f, juce::Font::plain));

  // 更新日志区域
  if (info_.changelog.isNotEmpty()) {
    auto changeArea = juce::Rectangle<int>(
        textCol.getX(), verRow.getBottom() + 8,
        textCol.getWidth(),
        inner.getBottom() - verRow.getBottom() - 8 - 40);

    if (changeArea.getHeight() > 20) {
      g.setColour(PinkXP::ink);
      g.setFont(PinkXP::getFont(9.0f, juce::Font::bold));
      g.drawText(y2k::tr("What's new:"),
                 changeArea.getX(), changeArea.getY(),
                 changeArea.getWidth(), 16,
                 juce::Justification::centredLeft, false);

      const auto logBox = changeArea.withTrimmedTop(18).withTrimmedBottom(2);
      PinkXP::drawSunken(g, logBox, PinkXP::content);
      const auto textArea = logBox.reduced(8, 6);
      const auto text = y2k::tr(info_.changelog);
      const auto font = PinkXP::getFont(8.5f, juce::Font::plain);
      const auto ink = PinkXP::readableInkOn(PinkXP::content);
      juce::AttributedString notes;
      notes.setWordWrap(juce::AttributedString::byWord);
      notes.setLineSpacing(4.f);
      PinkXP::SymbolGlyphs::appendRuns(notes, text, font, ink);
      juce::TextLayout layout;
      layout.createLayout(notes, (float) textArea.getWidth());
      juce::Graphics::ScopedSaveState clip(g);
      g.reduceClipRegion(textArea);
      if (layout.getHeight() <= textArea.getHeight() && layout.getWidth() <= textArea.getWidth()) {
        layout.draw(g, textArea.toFloat());
      } else {
        // 固定大小的更新窗仍需容纳旧版支持的十二行长日志。
        g.setColour(ink);
        g.setFont(font);
        g.drawFittedText(text, textArea, juce::Justification::topLeft, 12);
      }
    }
  }

  // 5. 按钮行（两个按钮水平居中）
  for (int i = 0; i < kNumBtns; ++i) {
    auto btnRect = GetButtonBounds(i);

    juce::Colour fill = PinkXP::btnFace;
    if (pressedBtn_ == i) {
      fill = PinkXP::pink300;
    } else if (hoveredBtn_ == i) {
      fill = PinkXP::pink200;
    }

    PinkXP::drawRaised(g, btnRect, fill);

    juce::Colour textColour = PinkXP::ink;
    if (i == static_cast<int>(ButtonId::kDownload)) {
      textColour = PinkXP::pink700;
    }

    g.setColour(textColour);
    g.setFont(PinkXP::getFont(9.0f, juce::Font::bold));

    juce::String label;
    switch (static_cast<ButtonId>(i)) {
      case ButtonId::kDownload: label = "Download"; break;
      case ButtonId::kRemind:   label = "Remind Me Later"; break;
    }

    if (i == static_cast<int>(ButtonId::kRemind)) {
      g.setFont(PinkXP::getFont(8.5f, juce::Font::bold));
    }

    g.drawText(y2k::tr(label), btnRect, juce::Justification::centred, false);
  }

  // 6. 四角像素 L 形装饰（Y2K 典型元素，对齐模块窗口风格）
  if (PinkXP::getCurrentSkin() == PinkXP::SkinId::pixelClassic)
    PinkXP::drawPixelCorners(g, dlg, PinkXP::pink400, 6, 2);
}

// ==========================================================
// resized
// ==========================================================
void UpdateDialog::resized() {
  // 弹窗窗口尺寸固定为 kDlgW×kDlgH，创建后不再变化。
}

// ==========================================================
// 鼠标事件
// ==========================================================
void UpdateDialog::mouseDown(const juce::MouseEvent& e) {
  const int hit = HitTestButton(e.getPosition());
  if (hit >= 0) {
    pressedBtn_ = hit;
    repaint();
    return;
  }

  // 标题栏区域：开始拖拽
  if (GetTitleBarBounds().contains(e.getPosition())) {
    is_dragging_ = true;
    drag_offset_ = e.getPosition();
    return;
  }
}

void UpdateDialog::mouseDrag(const juce::MouseEvent& e) {
  if (!is_dragging_) return;

  // 计算窗口新位置：当前屏幕坐标 + 鼠标相对于 drag_offset 的移动量
  const auto delta = e.getPosition() - drag_offset_;
  auto newBounds = getScreenBounds();
  newBounds.translate(delta.x, delta.y);
  setBounds(newBounds);
}

void UpdateDialog::mouseMove(const juce::MouseEvent& e) {
  if (is_dragging_) return;

  const int hit = HitTestButton(e.getPosition());
  if (hit != hoveredBtn_) {
    hoveredBtn_ = hit;
    repaint();
  }
}

void UpdateDialog::mouseUp(const juce::MouseEvent& e) {
  if (is_dragging_) {
    is_dragging_ = false;
    return;
  }

  if (pressedBtn_ >= 0) {
    const int hit = HitTestButton(e.getPosition());
    const int triggered = (hit == pressedBtn_) ? pressedBtn_ : -1;
    pressedBtn_ = -1;
    repaint();

    if (triggered >= 0) {
      ExecuteButton(triggered);
    }
  }
}

// ==========================================================
// 布局计算
// ==========================================================
juce::Rectangle<int> UpdateDialog::GetDialogBounds() const {
  return getLocalBounds();
}

juce::Rectangle<int> UpdateDialog::GetTitleBarBounds() const {
  // 对话框面板内缩 6px 边框后，取顶部 kTitleBarH 高度
  return GetDialogBounds().reduced(6).removeFromTop(kTitleBarH);
}

juce::Rectangle<int> UpdateDialog::GetButtonBounds(int idx) const {
  const auto dlg = GetDialogBounds();
  const int totalBtnW = kBtnW * kNumBtns + kBtnGap * (kNumBtns - 1);
  const int startX = dlg.getX() + (dlg.getWidth() - totalBtnW) / 2;
  const int btnY = dlg.getBottom() - 42;

  return juce::Rectangle<int>(
      startX + idx * (kBtnW + kBtnGap), btnY, kBtnW, kBtnH);
}

int UpdateDialog::HitTestButton(juce::Point<int> pos) const {
  for (int i = 0; i < kNumBtns; ++i) {
    if (GetButtonBounds(i).contains(pos)) {
      return i;
    }
  }
  return -1;
}

void UpdateDialog::ExecuteButton(int idx) {
  Y2K_LOG("[UpdateDialog] ExecuteButton idx=" + juce::String(idx));
  switch (static_cast<ButtonId>(idx)) {
    case ButtonId::kDownload: {
      Y2K_LOG("[UpdateDialog] Download button -> opening URL");
      const auto safeUrl = info_.download_url.trim();
      if (safeUrl.startsWithIgnoreCase("https://"))
        juce::URL(safeUrl).launchInDefaultBrowser();
      else
        juce::URL("https://iisaacbeats.cn").launchInDefaultBrowser();
      break;
    }
    case ButtonId::kRemind: {
      Y2K_LOG("[UpdateDialog] Remind Me Later button -> close only");
      break;
    }
  }

  CloseDialog();
}

// ==========================================================
// CloseDialog：隐藏、回调、从桌面移除并异步自删除
// ==========================================================
void UpdateDialog::CloseDialog() {
  if (closing_)
    return;
  closing_ = true;
  setVisible(false);
  if (onClose_) {
    auto cb = std::move(onClose_);
    onClose_ = nullptr;
    cb();
  }
  juce::Component::SafePointer<UpdateDialog> safeSelf(this);
  juce::MessageManager::callAsync([safeSelf] {
    if (auto* self = safeSelf.getComponent()) {
      self->removeFromDesktop();
      delete self;
    }
  });
}

void UpdateDialog::CloseAll() {
  auto snap = std::move(liveDialogs());
  liveDialogs().clear();
  for (auto& sp : snap) {
    if (auto* dlg = sp.getComponent()) {
      dlg->closing_  = true;
      dlg->settings_ = nullptr;
      dlg->onClose_  = nullptr;
      dlg->setVisible(false);
      if (dlg->isOnDesktop())
        dlg->removeFromDesktop();
      delete dlg;
    }
  }
}

// ==========================================================
// ShowInComponent（静态工厂）
//
//   通过 addToDesktop 创建独立原生小窗口（480×340），
//   居中于当前显示器屏幕中心，setAlwaysOnTop(true) 确保置顶。
// ==========================================================
UpdateDialog* UpdateDialog::ShowInComponent(
    juce::Component* parentComponent,
    const y2k::network::UpdateInfo& info,
    juce::PropertiesFile* settings,
    std::function<void()> onClose) {
  // 需要父组件引用以在 VST3 模式下判断是否有可用 UI 上下文。
  // 但弹窗定位不再依赖父窗口位置，而是居中于显示器屏幕。
  if (parentComponent == nullptr) {
    const int numWindows = juce::TopLevelWindow::getNumTopLevelWindows();
    Y2K_LOG("[UpdateDialog] Searching for parent among " + juce::String(numWindows) + " top-level windows");
    for (int i = 0; i < numWindows; ++i) {
      auto* tw = juce::TopLevelWindow::getTopLevelWindow(i);
      Y2K_LOG("[UpdateDialog]   window[" + juce::String(i) + "]: " + juce::String(tw ? "non-null" : "null")
          + " showing=" + juce::String(tw && tw->isShowing() ? "YES" : "NO"));
      if (tw != nullptr && tw->isShowing()) {
        parentComponent = tw;
        break;
      }
    }
  }

  if (parentComponent == nullptr) {
    Y2K_LOG("[UpdateDialog] No parent window found, returning nullptr");
    return nullptr;
  }

  auto* dlg = new UpdateDialog(info, settings, std::move(onClose));
  liveDialogs().push_back(juce::Component::SafePointer<UpdateDialog>(dlg));

  dlg->addToDesktop(juce::ComponentPeer::windowIsTemporary);
#if JUCE_WINDOWS
  if (auto* peer = dlg->getPeer())
    if (peer->getAvailableRenderingEngines().size() > 1)
      peer->setCurrentRenderingEngine(0);
#endif
  dlg->setAlwaysOnTop(true);
  dlg->toFront(true);

  // 居中于宿主窗口所在的单一显示器工作区（userArea 排除任务栏等系统区域，杜绝跨屏接缝）
  const auto anchorBounds = parentComponent != nullptr ? parentComponent->getScreenBounds()
                                                       : juce::Rectangle<int> {};
  const auto targetMon = y2k::ui::popup_guard::placeTopLevelWindowOnSingleMonitor (
      *dlg, kDlgW, kDlgH, anchorBounds, parentComponent, false, 12);
  dlg->setVisible(true);
  y2k::ui::popup_guard::finalizeTopLevelPopupPlacement (*dlg, targetMon, false, 8);

  return dlg;
}

}  // namespace ui
}  // namespace y2k
