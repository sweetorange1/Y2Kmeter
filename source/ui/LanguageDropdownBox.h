#pragma once

#include <JuceHeader.h>

#include "source/i18n/Localisation.h"
#include "source/ui/HoverHelp.h"
#include "source/ui/PinkXPStyle.h"

#include <functional>

namespace y2k::ui
{

// ==========================================================
// LanguageDropdownBox —— 全软件统一语言选择下拉框
//   复用于底部工具栏、首次登录新手引导（场景选择弹窗 + 聚光灯气泡）及 OBS 引导弹窗：
//   · 完全走原生 juce::ComboBox 弹窗生命周期（menuActive / hidePopup / 键盘与失焦收起
//     100% 由 JUCE 与 PinkXPLookAndFeel 管理，绝不卡死在按下态）。
//   · 展示各语言原生自称（English / 简体中文 / 繁體中文 / 日本語 / 한국어 / Русский /
//     Español / Português），配合 PinkXPStyle 跨语种字体回退链在任意语言下均可清晰识别。
// ==========================================================
class LanguageDropdownBox final : public juce::ComboBox
{
public:
    LanguageDropdownBox()
    {
        setLookAndFeel (&getPinkXPLookAndFeel());
        setJustificationType (juce::Justification::centredLeft);
        setScrollWheelEnabled (false);
        setWantsKeyboardFocus (false);
        applyThemeColours();
        syncFromCurrentLanguage();

        themeSubToken_ = PinkXP::subscribeThemeChanged ([safe = juce::Component::SafePointer<LanguageDropdownBox> (this)]()
        {
            if (auto* self = safe.getComponent())
                self->applyThemeColours();
        });
        langSubToken_ = y2k::i18n::subscribe ([safe = juce::Component::SafePointer<LanguageDropdownBox> (this)]()
        {
            if (auto* self = safe.getComponent())
                self->syncFromCurrentLanguage();
        });

        onChange = [this]()
        {
            if (syncing_)
                return;
            const int idx = getSelectedId() - 1;
            const int n   = y2k::i18n::getNumLanguages();
            if (idx < 0 || idx >= n)
                return;

            const auto targetCode = y2k::i18n::getLanguage (idx).code;
            juce::Component::SafePointer<LanguageDropdownBox> safe (this);
            y2k::i18n::setLanguage (targetCode);
            if (safe == nullptr)
                return;
            syncFromCurrentLanguage();
            if (auto cb = onLanguageSelected)
                cb (targetCode);
        };
    }

    ~LanguageDropdownBox() override
    {
        if (themeSubToken_ >= 0)
        {
            PinkXP::unsubscribeThemeChanged (themeSubToken_);
            themeSubToken_ = -1;
        }
        if (langSubToken_ >= 0)
        {
            y2k::i18n::unsubscribe (langSubToken_);
            langSubToken_ = -1;
        }
        hidePopup();
        setLookAndFeel (nullptr);
    }

    void applyThemeColours()
    {
        const auto fg = PinkXP::readableInkOn (PinkXP::btnFace);
        setColour (juce::ComboBox::textColourId,       fg);
        setColour (juce::ComboBox::arrowColourId,      fg);
        setColour (juce::ComboBox::backgroundColourId, PinkXP::btnFace);
        setColour (juce::ComboBox::outlineColourId,    PinkXP::dark);
        if (! PinkXP::isThemeLivePreviewActive())
            sendLookAndFeelChange();
        repaint();
    }

    std::function<void (const juce::String&)> onLanguageSelected;

    void syncFromCurrentLanguage()
    {
        syncing_ = true;
        const int n        = y2k::i18n::getNumLanguages();
        const auto curCode = y2k::i18n::getCurrentLanguageCode();

        // 仅在语言清单有变化时重建条目，避免打断正在显示的列表或造成多余重绘
        bool needRebuild = (getNumItems() != n);
        if (! needRebuild)
        {
            for (int i = 0; i < n; ++i)
            {
                if (getItemText (i) != y2k::i18n::getLanguage (i).nativeName
                    || getItemId (i) != (i + 1))
                {
                    needRebuild = true;
                    break;
                }
            }
        }

        int curId = 1;
        if (needRebuild)
            clear (juce::dontSendNotification);

        for (int i = 0; i < n; ++i)
        {
            const auto& info = y2k::i18n::getLanguage (i);
            if (needRebuild)
                addItem (info.nativeName, i + 1);
            if (info.code == curCode)
                curId = i + 1;
        }
        if (n > 0)
            setSelectedId (curId, juce::dontSendNotification);

        setTooltip (y2k::help::make ("Language",
            "Switch the interface language. Takes effect immediately - no restart needed."));
        syncing_ = false;
        repaint();
    }

private:
    bool syncing_       = false;
    int  themeSubToken_ = -1;
    int  langSubToken_  = -1;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (LanguageDropdownBox)
};

} // namespace y2k::ui
