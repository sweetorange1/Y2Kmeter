#include "source/ui/LiquidGlass.h"
#include "source/ui/toys/ToyKit.h"
#include "source/i18n/Localisation.h"
#include "source/Y2KLogging.h"
#include <initializer_list>

#if JUCE_WINDOWS
 #include <cwchar>
 #include <vector>
 #include <wrl/client.h>
 #include <dwrite.h>
 #include <d2d1.h>
 #include <wincodec.h>
 #pragma comment(lib, "windowscodecs.lib")
#endif

// ==========================================================
// ToyEmoji —— emoji 白名单表 + 烘焙 + 探测 + 分级降级（§5）
//   烘焙成图集，运行时只画图。
//   Windows：JUCE 的 SoftwareImageType 走 LowLevelGraphicsSoftwareRenderer，
//   只渲染单色轮廓，彩色 COLR emoji 会退化成空白 —— 因此用 DirectWrite +
//   D2D1.1(WARP 软件设备) + ENABLE_COLOR_FONT 自行渲染彩色 emoji（§5.4）。
//   macOS/Linux：沿用 JUCE 软件渲染 + 覆盖率/双色差分探测。
// ==========================================================

namespace
{
    constexpr float kEmojiPaletteTint = 0.05f;

    struct EmojiSpec
    {
        const char16_t* utf16;   // UTF-16 码元（u"..." 字面量，编码固定，无歧义）
        int             tier;    // 1 / 2 / 3
        EmojiId         fallback; // 失败时的 Tier-1 备选
    };

    // 顺序必须与 EmojiId 枚举严格一致。
    const EmojiSpec kSpecs[(int) EmojiId::Count] =
    {
        // 通用池
        { u"\u2764\uFE0F", 1, EmojiId::Sparkles },  // ❤️
        { u"\U0001F496",          1, EmojiId::Sparkles },  // 💖
        { u"\u2B50",              1, EmojiId::Sparkles },  // ⭐
        { u"\U0001F31F",          1, EmojiId::Sparkles },  // 🌟
        { u"\u2728",              1, EmojiId::Star },      // ✨
        { u"\U0001F3B5",          1, EmojiId::Sparkles },  // 🎵
        { u"\U0001F3B6",          1, EmojiId::Sparkles },  // 🎶
        { u"\U0001F60E",          1, EmojiId::Sparkles },  // 😎
        { u"\U0001F60D",          1, EmojiId::Sparkles },  // 😍
        { u"\U0001F4AB",          1, EmojiId::Sparkles },  // 💫
        { u"\U0001F525",          1, EmojiId::Sparkles },  // 🔥
        { u"\U0001F389",          1, EmojiId::Sparkles },  // 🎉
        { u"\U0001F48E",          1, EmojiId::Sparkles },  // 💎
        // Tier-2 加成
        { u"\U0001F973",          2, EmojiId::HeartEyes }, // 🥳
        // 主题池
        { u"\U0001F98B",          1, EmojiId::Sparkles },  // 🦋
        { u"\u26A1",              1, EmojiId::Sparkles },  // ⚡
        { u"\U0001F352",          1, EmojiId::Sparkles },  // 🍒
        { u"\U0001F4FC",          1, EmojiId::Sparkles },  // 📼
        { u"\U0001F4BF",          1, EmojiId::Sparkles },  // 💿
        { u"\U0001F5A4",          1, EmojiId::Sparkles },  // 🖤
        { u"\U0001F353",          1, EmojiId::Sparkles },  // 🍓
        { u"\U0001F380",          1, EmojiId::Sparkles },  // 🎀
        { u"\U0001F36D",          1, EmojiId::Sparkles },  // 🍭
        { u"\U0001F36C",          1, EmojiId::Sparkles },  // 🍬
        { u"\U0001F338",          1, EmojiId::Sparkles },  // 🌸
        { u"\U0001F319",          1, EmojiId::Sparkles },  // 🌙
        { u"\U0001F30D",          1, EmojiId::Sparkles },  // 🌍
        { u"\u2604\uFE0F",  1, EmojiId::Sparkles },  // ☄️
        { u"\U0001F320",          1, EmojiId::Sparkles },  // 🌠
        { u"\U0001F47D",          1, EmojiId::Sparkles },  // 👽
        { u"\U0001F52E",          1, EmojiId::Sparkles },  // 🔮
        { u"\U0001F3A7",          1, EmojiId::Sparkles },  // 🎧
        { u"\U0001F579\uFE0F", 1, EmojiId::Sparkles }, // 🕹️
        { u"\U0001F47E",          1, EmojiId::Sparkles },  // 👾
        { u"\U0001F34A",          1, EmojiId::Sparkles },  // 🍊
        { u"\u2600\uFE0F",  1, EmojiId::Sparkles },  // ☀️
        { u"\U0001F366",          1, EmojiId::Sparkles },  // 🍦
        { u"\U0001F379",          1, EmojiId::Sparkles },  // 🍹
        { u"\U0001F3D6\uFE0F", 1, EmojiId::Sparkles }, // 🏖️
        { u"\U0001F41A",          1, EmojiId::Sparkles },  // 🐚
        { u"\U0001F4A7",          1, EmojiId::Sparkles },  // 💧
        { u"\U0001F41F",          1, EmojiId::Sparkles },  // 🐟
        { u"\U0001F30A",          1, EmojiId::Sparkles },  // 🌊
        { u"\U0001F42C",          1, EmojiId::Sparkles },  // 🐬
        { u"\U0001F980",          1, EmojiId::Sparkles },  // 🦀
        { u"\U0001F964",          1, EmojiId::Sparkles },  // 🥤
        { u"\U0001F343",          1, EmojiId::Sparkles },  // 🍃
        { u"\U0001F34F",          1, EmojiId::Sparkles },  // 🍏
        { u"\U0001F375",          1, EmojiId::Sparkles },  // 🍵
        { u"\U0001F33F",          1, EmojiId::Sparkles },  // 🌿
        { u"\U0001F340",          1, EmojiId::Sparkles },  // 🍀
        { u"\U0001F438",          1, EmojiId::Sparkles },  // 🐸
        { u"\U0001F344",          1, EmojiId::Sparkles },  // 🍄
        { u"\U0001F334",          1, EmojiId::Sparkles },  // 🌴
        { u"\U0001F98E",          1, EmojiId::Sparkles },  // 🦎
        { u"\U0001F4BE",          1, EmojiId::Sparkles },  // 💾
        { u"\U0001F5B1\uFE0F", 1, EmojiId::Sparkles }, // 🖱️
        { u"\u231B",              1, EmojiId::Sparkles },  // ⌛
        { u"\U0001F4C1",          1, EmojiId::Sparkles },  // 📁
        { u"\U0001F5A5\uFE0F", 1, EmojiId::Sparkles }, // 🖥️
        { u"\U0001F4BB",          1, EmojiId::Sparkles },  // 💻
        { u"\U0001F480",          1, EmojiId::Sparkles },  // 💀
        { u"\U0001F987",          1, EmojiId::Sparkles },  // 🦇
        { u"\U0001F339",          1, EmojiId::Sparkles },  // 🌹
        { u"\U0001F940",          1, EmojiId::Sparkles },  // 🥀
        { u"\U0001F577\uFE0F", 1, EmojiId::Sparkles }, // 🕷️
        { u"\u2B1B",              1, EmojiId::Sparkles },  // ⬛
        { u"\u2B1C",              1, EmojiId::Sparkles },  // ⬜
        { u"\U0001F532",          1, EmojiId::Sparkles },  // 🔲
        { u"\U0001F533",          1, EmojiId::Sparkles },  // 🔳
        { u"\u2795",              1, EmojiId::Sparkles },  // ➕
        { u"\u2714\uFE0F",  1, EmojiId::Sparkles },  // ✔️
        // 模块玩法
        { u"\U0001F4A5",          1, EmojiId::Sparkles },  // 💥
        { u"\U0001F3B0",          1, EmojiId::Sparkles },  // 🎰
        { u"\U0001F4B0",          1, EmojiId::Sparkles },  // 💰
        { u"\U0001F5DC\uFE0F", 2, EmojiId::Boom },   // 🗜️
        { u"\U0001F4E1",          1, EmojiId::Dizzy },     // 📡
        { u"\U0001F534",          1, EmojiId::Sparkles },  // 🔴
        { u"\u26BD",              1, EmojiId::Sparkles },  // ⚽
        { u"\U0001F37F",          1, EmojiId::Sparkles },  // 🍿
        { u"\U0001F4F8",          2, EmojiId::CameraOld }, // 📸
        { u"\U0001F4F7",          1, EmojiId::Sparkles },  // 📷
        { u"\U0001F3B8",          1, EmojiId::Sparkles },  // 🎸
        { u"\U0001F64C",          1, EmojiId::Sparkles },  // 🙌
        { u"\U0001F44B",          1, EmojiId::Sparkles },  // 👋
        { u"\U0001F4FA",          1, EmojiId::Sparkles },  // 📺
        { u"\U0001F6A9",          1, EmojiId::Sparkles },  // 🚩
        { u"\U0001F30B",          1, EmojiId::Sparkles },  // 🌋
        { u"\u26A0\uFE0F",  1, EmojiId::Sparkles },  // ⚠️
        { u"\u274C",              1, EmojiId::Sparkles },  // ❌
        { u"\U0001F4CE",          1, EmojiId::Sparkles },  // 📎
        // Tier-3 加成
        { u"\U0001FA99",          3, EmojiId::Sparkles },  // 🪙
        { u"\U0001FA90",          3, EmojiId::Sparkles },  // 🪐
        { u"\U0001FAE7",          3, EmojiId::Sparkles },  // 🫧
        { u"\U0001FAA9",          3, EmojiId::Sparkles },  // 🪩
        { u"\U0001F9CA",          3, EmojiId::Sparkles },  // 🧊
        { u"\U0001FA78",          3, EmojiId::Sparkles },  // 🩸
    };

    static_assert ((int) EmojiId::Count <= y2ktoy::EmojiAtlasLayout::kMaxEmojiSlots,
                   "y2ktoy::EmojiAtlasLayout::kMaxEmojiSlots must cover EmojiId::Count");

    void imageToPremulRgba (const juce::Image& img, std::vector<uint8_t>& out)
    {
        const int w = img.getWidth();
        const int h = img.getHeight();
        out.resize ((size_t) w * (size_t) h * 4u);
        const juce::Image::BitmapData bd (img, juce::Image::BitmapData::readOnly);
        if (bd.pixelFormat == juce::Image::ARGB && bd.pixelStride == (int) sizeof (juce::PixelARGB))
        {
            for (int y = 0; y < h; ++y)
            {
                const auto* sRow = reinterpret_cast<const juce::PixelARGB*> (bd.getLinePointer (y));
                uint8_t* dst = out.data() + (size_t) y * (size_t) w * 4u;
                for (int x = 0; x < w; ++x)
                {
                    const auto& pixel = sRow[x];
                    dst[x * 4 + 0] = pixel.getRed();
                    dst[x * 4 + 1] = pixel.getGreen();
                    dst[x * 4 + 2] = pixel.getBlue();
                    dst[x * 4 + 3] = pixel.getAlpha();
                }
            }
            return;
        }
        for (int y = 0; y < h; ++y)
        {
            uint8_t* dst = out.data() + (size_t) y * (size_t) w * 4u;
            for (int x = 0; x < w; ++x)
            {
                const juce::Colour c = bd.getPixelColour (x, y);
                const uint32_t a = (uint32_t) c.getAlpha();
                dst[x * 4 + 0] = (uint8_t) (((uint32_t) c.getRed()   * a + 127u) / 255u);
                dst[x * 4 + 1] = (uint8_t) (((uint32_t) c.getGreen() * a + 127u) / 255u);
                dst[x * 4 + 2] = (uint8_t) (((uint32_t) c.getBlue()  * a + 127u) / 255u);
                dst[x * 4 + 3] = (uint8_t) a;
            }
        }
    }

    std::vector<EmojiId> priorityPoolForTheme (PinkXP::ThemeId id)
    {
        using T = PinkXP::ThemeId;
        std::vector<EmojiId> ids;
        auto push = [&] (std::initializer_list<EmojiId> list)
        {
            for (EmojiId e : list)
                ids.push_back (e);
        };

        if (PinkXP::getCurrentSkin() == PinkXP::SkinId::pinkXP)
            push ({ EmojiId::Paperclip, EmojiId::Floppy, EmojiId::Folder, EmojiId::Hourglass, EmojiId::Desktop });
        if (const auto* set = millenniumToyObjects (PinkXP::getCurrentSkin()))
            ids.insert (ids.end(), set->begin(), set->end());
        switch (id)
        {
            case T::blackPink:
                push ({ EmojiId::Heart, EmojiId::SparklingHeart, EmojiId::Star,
                        EmojiId::Butterfly, EmojiId::Bolt, EmojiId::Cherry,
                        EmojiId::Vhs, EmojiId::Sparkles, EmojiId::Cd, EmojiId::BlackHeart });
                break;
            case T::bubblegum:
                push ({ EmojiId::SparklingHeart, EmojiId::Strawberry, EmojiId::Ribbon,
                        EmojiId::Lollipop, EmojiId::Candy, EmojiId::Blossom, EmojiId::Star });
                break;
            case T::starlight:
                push ({ EmojiId::Star, EmojiId::Moon, EmojiId::Earth, EmojiId::Sparkles,
                        EmojiId::Dizzy, EmojiId::Comet, EmojiId::ShootingStar });
                break;
            case T::cyberLilac:
                push ({ EmojiId::Alien, EmojiId::Bolt, EmojiId::Cd, EmojiId::CrystalBall,
                        EmojiId::Headphone, EmojiId::Joystick, EmojiId::SpaceInvader });
                break;
            case T::tangerinePop:
                push ({ EmojiId::Orange, EmojiId::Sun, EmojiId::IceCream,
                        EmojiId::Sunglasses, EmojiId::Cocktail, EmojiId::Umbrella });
                break;
            case T::aquaPearl:
                push ({ EmojiId::Shell, EmojiId::Drop, EmojiId::Fish, EmojiId::OceanWave,
                        EmojiId::Dolphin, EmojiId::Crab });
                break;
            case T::matchaSoda:
                push ({ EmojiId::CupWithStraw, EmojiId::Leaf, EmojiId::GreenApple,
                        EmojiId::Tea, EmojiId::Herb, EmojiId::Clover });
                break;
            case T::jungle:
                push ({ EmojiId::Leaf, EmojiId::Frog, EmojiId::Butterfly,
                        EmojiId::Mushroom, EmojiId::PalmTree, EmojiId::Lizard });
                break;
            case T::winXP:
                push ({ EmojiId::Floppy, EmojiId::Cd, EmojiId::Mouse, EmojiId::Hourglass,
                        EmojiId::Folder, EmojiId::Desktop, EmojiId::Laptop });
                break;
            case T::crimsonNoir:
                push ({ EmojiId::Skull, EmojiId::Bat, EmojiId::Rose,
                        EmojiId::WiltedRose, EmojiId::Spider, EmojiId::BlackHeart });
                break;
            case T::voidGrey:
            case T::paperGrey:
                push ({ EmojiId::BlackSquare, EmojiId::WhiteSquare, EmojiId::ButtonSquare,
                        EmojiId::FrameSquare, EmojiId::Plus, EmojiId::Check });
                break;
            default:
                push ({ EmojiId::Heart, EmojiId::SparklingHeart, EmojiId::Star, EmojiId::GlowStar,
                        EmojiId::Sparkles, EmojiId::Note, EmojiId::Notes, EmojiId::Sunglasses,
                        EmojiId::HeartEyes, EmojiId::Dizzy, EmojiId::Fire, EmojiId::PartyPopper, EmojiId::Gem });
                break;
        }

        // Always prioritize active ToyRole emojis + PartyPopper (confetti rain) + Tier-1 fallbacks
        for (int r = 0; r < (int) ToyRole::Count; ++r)
            ids.push_back (toyRoleEmoji ((ToyRole) r));
        push ({ EmojiId::PartyPopper, EmojiId::Sparkles, EmojiId::Star });
        return ids;
    }

    // 检测图像是否有内容（非透明像素占比 ≥ 阈值）。
    bool imageHasContent (const juce::Image& img, float minCoverage)
    {
        if (! img.isValid()) return false;
        const int w = img.getWidth(), h = img.getHeight();
        if (w <= 0 || h <= 0) return false;

        const juce::Image::BitmapData bd (img, juce::Image::BitmapData::readOnly);
        int opaque = 0;
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x)
                if (bd.getPixelColour (x, y).getAlpha() > 8)
                    ++opaque;

        return (float) opaque / (float) (w * h) >= minCoverage;
    }

    // 检测图像是否"彩色"（≥3 种显著颜色）。豆腐块 / 单色退化只有 1~2 种颜色。
    bool imageIsColorful (const juce::Image& img)
    {
        if (! img.isValid()) return false;
        const int w = img.getWidth(), h = img.getHeight();
        const juce::Image::BitmapData bd (img, juce::Image::BitmapData::readOnly);

        juce::uint32 colours[16] = {};
        int n = 0;
        for (int y = 0; y < h; y += 2)
        {
            for (int x = 0; x < w; x += 2)
            {
                const juce::Colour c = bd.getPixelColour (x, y);
                if (c.getAlpha() < 32) continue;
                const juce::uint32 key = (c.getRed() >> 5) | ((c.getGreen() >> 5) << 3) | ((c.getBlue() >> 5) << 6);
                bool seen = false;
                for (int i = 0; i < n; ++i)
                    if (colours[i] == key) { seen = true; break; }
                if (! seen && n < 16)
                    colours[n++] = key;
                if (n >= 3) return true;
            }
        }
        return false;
    }

#if JUCE_WINDOWS
    static void logToyEmoji (const juce::String& msg)
    {
        const juce::String s = "[ToyEmoji] " + msg;
        OutputDebugStringW (s.toWideCharPointer());
        juce::Logger::writeToLog (s);
    }
#endif
}

// ==========================================================
// EmojiAtlas::WinEmojiRenderer —— 3 档位复用 D2D1/WIC 软渲染器
//   每个线程独享自己的 COM 工厂 + 3 套常驻 (TextFormat, WICBitmap,
//   WicBitmapRenderTarget, White/Black Brush) —— 291 次烘焙仅创建 3 个 RT！
//   析构时严格先释放全部 ComPtr，再按需调用 CoUninitialize()。
// ==========================================================
struct EmojiAtlas::WinEmojiRenderer
{
#if JUCE_WINDOWS
    struct SizeSlot
    {
        int px = 0;
        Microsoft::WRL::ComPtr<IDWriteTextFormat>    format;
        Microsoft::WRL::ComPtr<IWICBitmap>           wicBitmap;
        Microsoft::WRL::ComPtr<ID2D1RenderTarget>    rt;
        Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> whiteBrush;
        Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> blackBrush;
        bool ready = false;

        void reset() noexcept
        {
            blackBrush.Reset();
            whiteBrush.Reset();
            rt.Reset();
            wicBitmap.Reset();
            format.Reset();
            px = 0;
            ready = false;
        }
    };

    Microsoft::WRL::ComPtr<IDWriteFactory>     dw;
    Microsoft::WRL::ComPtr<ID2D1Factory>       d2d;
    Microsoft::WRL::ComPtr<IWICImagingFactory> wic;
    SizeSlot slots[(int) EmojiAtlas::Size::Count];
    bool ok = false;
    bool comShouldUninit = false;

    explicit WinEmojiRenderer (bool initComForThread)
    {
        if (initComForThread)
        {
            const HRESULT comHr = CoInitializeEx (nullptr, COINIT_MULTITHREADED);
            comShouldUninit = (comHr == S_OK || comHr == S_FALSE);
            if (FAILED (comHr) && comHr != RPC_E_CHANGED_MODE)
            {
                logToyEmoji ("CoInitializeEx failed hr=" + juce::String::toHexString ((int) comHr));
                return;
            }
        }

        HRESULT hr = DWriteCreateFactory (DWRITE_FACTORY_TYPE_SHARED,
                                          __uuidof (IDWriteFactory),
                                          reinterpret_cast<IUnknown**> (dw.GetAddressOf()));
        if (FAILED (hr) || ! dw) { logToyEmoji ("DWrite factory failed hr=" + juce::String::toHexString ((int) hr)); return; }

        hr = D2D1CreateFactory (D2D1_FACTORY_TYPE_SINGLE_THREADED,
                                __uuidof (ID2D1Factory), nullptr,
                                reinterpret_cast<void**> (d2d.GetAddressOf()));
        if (FAILED (hr) || ! d2d) { logToyEmoji ("D2D1 factory failed hr=" + juce::String::toHexString ((int) hr)); return; }

        hr = CoCreateInstance (CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                               __uuidof (IWICImagingFactory),
                               reinterpret_cast<void**> (wic.GetAddressOf()));
        if (FAILED (hr) || ! wic) { logToyEmoji ("WIC factory failed hr=" + juce::String::toHexString ((int) hr)); return; }

        ok = true;
        logToyEmoji (initComForThread ? "worker renderer ready (3x reusable WIC targets)"
                                      : "on-demand renderer ready (3x reusable WIC targets)");
    }

    ~WinEmojiRenderer()
    {
        for (auto& s : slots)
            s.reset();
        wic.Reset();
        d2d.Reset();
        dw.Reset();
        if (comShouldUninit)
            CoUninitialize();
    }

    bool ensureSlot (int sizeIndex, int px)
    {
        if (! ok || sizeIndex < 0 || sizeIndex >= (int) EmojiAtlas::Size::Count || px <= 0)
            return false;

        auto& slot = slots[sizeIndex];
        if (slot.ready && slot.px == px)
            return true;

        slot.reset();

        HRESULT hr = dw->CreateTextFormat (L"Segoe UI Emoji", nullptr,
                                           DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STYLE_NORMAL,
                                           DWRITE_FONT_STRETCH_NORMAL, (float) (px * 0.82f), L"en-US",
                                           slot.format.GetAddressOf());
        if (FAILED (hr) || ! slot.format) { slot.reset(); return false; }

        slot.format->SetTextAlignment (DWRITE_TEXT_ALIGNMENT_CENTER);
        slot.format->SetParagraphAlignment (DWRITE_PARAGRAPH_ALIGNMENT_CENTER);

        hr = wic->CreateBitmap ((UINT) px, (UINT) px, GUID_WICPixelFormat32bppPBGRA,
                                WICBitmapCacheOnDemand, slot.wicBitmap.GetAddressOf());
        if (FAILED (hr) || ! slot.wicBitmap) { slot.reset(); return false; }

        const auto rtp = D2D1::RenderTargetProperties (
            D2D1_RENDER_TARGET_TYPE_SOFTWARE,
            D2D1::PixelFormat (DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED),
            96.0f, 96.0f);

        hr = d2d->CreateWicBitmapRenderTarget (slot.wicBitmap.Get(), rtp, slot.rt.GetAddressOf());
        if (FAILED (hr) || ! slot.rt) { slot.reset(); return false; }

        hr = slot.rt->CreateSolidColorBrush (D2D1::ColorF (D2D1::ColorF::White), slot.whiteBrush.GetAddressOf());
        if (FAILED (hr) || ! slot.whiteBrush) { slot.reset(); return false; }

        hr = slot.rt->CreateSolidColorBrush (D2D1::ColorF (D2D1::ColorF::Black), slot.blackBrush.GetAddressOf());
        if (FAILED (hr) || ! slot.blackBrush) { slot.reset(); return false; }

        slot.px = px;
        slot.ready = true;
        return true;
    }

    juce::Image render (const WCHAR* utf16, int numChars, int sizeIndex, int px,
                        bool enableColorFont, bool useBlackBrush)
    {
        if (! ensureSlot (sizeIndex, px))
            return {};

        auto& slot = slots[sizeIndex];
        const UINT32 len = (UINT32) juce::jmax (0, numChars);

        Microsoft::WRL::ComPtr<IDWriteTextLayout> layout;
        HRESULT hr = dw->CreateTextLayout (utf16, len, slot.format.Get(), (float) px, (float) px,
                                           layout.GetAddressOf());
        if (FAILED (hr) || ! layout)
            return {};

        slot.rt->BeginDraw();
        slot.rt->Clear (D2D1::ColorF (0.0f, 0.0f, 0.0f, 0.0f));
        slot.rt->DrawTextLayout (D2D1::Point2F (0.0f, 0.0f), layout.Get(),
                                 useBlackBrush ? slot.blackBrush.Get() : slot.whiteBrush.Get(),
                                 enableColorFont ? D2D1_DRAW_TEXT_OPTIONS_ENABLE_COLOR_FONT
                                                 : D2D1_DRAW_TEXT_OPTIONS_NONE);
        hr = slot.rt->EndDraw();
        if (FAILED (hr))
        {
            if (hr == (HRESULT) D2DERR_RECREATE_TARGET)
                slot.reset();
            return {};
        }

        Microsoft::WRL::ComPtr<IWICBitmapLock> lock;
        hr = slot.wicBitmap->Lock (nullptr, WICBitmapLockRead, lock.GetAddressOf());
        if (FAILED (hr) || ! lock)
            return {};

        UINT stride = 0, bufSize = 0;
        BYTE* buf = nullptr;
        hr = lock->GetStride (&stride);
        if (FAILED (hr) || stride < (UINT) px * 4u)
            return {};
        hr = lock->GetDataPointer (&bufSize, &buf);
        if (FAILED (hr) || buf == nullptr || bufSize < (UINT) px * stride)
            return {};

        juce::Image img (juce::Image::ARGB, px, px, true, juce::SoftwareImageType());
        {
            const juce::Image::BitmapData bd (img, juce::Image::BitmapData::writeOnly);

            for (int y = 0; y < px; ++y)
            {
                const BYTE* src = buf + (size_t) y * stride;
                for (int x = 0; x < px; ++x)
                {
                    const int a = src[x * 4 + 3];
                    int r = src[x * 4 + 2];
                    int g = src[x * 4 + 1];
                    int b = src[x * 4 + 0];
                    if (a > 0 && a < 255)
                    {
                        r = juce::jmin (255, (r * 255) / a);
                        g = juce::jmin (255, (g * 255) / a);
                        b = juce::jmin (255, (b * 255) / a);
                    }
                    bd.setPixelColour (x, y, juce::Colour::fromRGBA (
                        (juce::uint8) r, (juce::uint8) g, (juce::uint8) b, (juce::uint8) a));
                }
            }
        }
        return img;
    }
#else
    explicit WinEmojiRenderer (bool) {}
#endif
};

// ==========================================================
// EmojiAtlas::PrebakeWorker —— Windows 低优先级后台预烘焙线程
//   零消息线程占用：先烘当前主题池（3 档位），再烘全量槽位，
//   切主题时由 invalidateThemed() 唤醒并按新 epoch 重跑。
// ==========================================================
class EmojiAtlas::PrebakeWorker final : public juce::Thread
{
public:
    explicit PrebakeWorker (EmojiAtlas& owner)
        : juce::Thread ("Y2K EmojiAtlas Prebake")
       #if JUCE_WINDOWS
        , owner_ (owner)
       #endif
    {
       #if ! JUCE_WINDOWS
        juce::ignoreUnused (owner);
       #endif
    }

    void run() override
    {
       #if JUCE_WINDOWS
        // 避开首帧窗体创建 / GL 初始化峰值（可随时被退出或切主题打断）
        if (wait (150) && threadShouldExit())
            return;
        if (threadShouldExit())
            return;

        // 线程栈上持有 COM 渲染器：确保退出 run() 前先释放全部 ComPtr 再 CoUninitialize()
        WinEmojiRenderer renderer (/*initComForThread=*/ true);
        if (! renderer.ok)
            return;

        uint32_t lastCompletedEpoch = 0;
        const int total = (int) EmojiId::Count * (int) EmojiAtlas::Size::Count;

        while (! threadShouldExit())
        {
            ThemeBakeParams params;
            std::vector<int> priorityOrder;
            {
                const juce::ScopedLock sl (owner_.workConfigLock_);
                params        = owner_.pendingParams_;
                priorityOrder = owner_.pendingPriorityOrder_;
            }

            if (params.epoch == lastCompletedEpoch)
            {
                wait (-1);
                continue;
            }

            const double t0 = juce::Time::getMillisecondCounterHiRes();
            bool aborted = false;

            auto bakeEntry = [&] (int id, int sz) -> bool
            {
                if (threadShouldExit()
                    || owner_.themeEpoch_.load (std::memory_order_acquire) != params.epoch)
                    return false;

                owner_.bakeBaseSlot ((EmojiId) id, (Size) sz, &renderer,
                                     /*allowJuceFallback=*/ false,
                                     /*publishBaseToGl=*/ false);

                if (threadShouldExit()
                    || owner_.themeEpoch_.load (std::memory_order_acquire) != params.epoch)
                    return false;

                if (owner_.baseState_[id][sz].load (std::memory_order_acquire) == 2)
                    owner_.bakeThemedSlot ((EmojiId) id, (Size) sz, params);
                return true;
            };

            // 1) 优先当前主题池 + ToyRole + PartyPopper（~16 个 × 3 尺寸）
            for (int flat : priorityOrder)
            {
                if (! bakeEntry (flat / (int) Size::Count, flat % (int) Size::Count))
                {
                    aborted = true;
                    break;
                }
            }

            // 2) 全量剩余条目
            if (! aborted)
            {
                for (int flat = 0; flat < total; ++flat)
                {
                    if (! bakeEntry (flat / (int) Size::Count, flat % (int) Size::Count))
                    {
                        aborted = true;
                        break;
                    }
                }
            }

            if (! aborted && ! threadShouldExit()
                && owner_.themeEpoch_.load (std::memory_order_acquire) == params.epoch)
            {
                const double ms = juce::Time::getMillisecondCounterHiRes() - t0;
                owner_.prebakeMs_.store (ms, std::memory_order_release);
                owner_.prebakeDone_.store (true, std::memory_order_release);
                lastCompletedEpoch = params.epoch;
                TOYPERF_LOG ("atlas worker prebake done: " + juce::String (total)
                             + " entries in " + juce::String (ms, 1) + "ms");
            }
        }
       #endif
    }

private:
   #if JUCE_WINDOWS
    EmojiAtlas& owner_;
   #endif
};

juce::String emojiUtf8 (EmojiId id)
{
    const int i = (int) id;
    if (i < 0 || i >= (int) EmojiId::Count)
        return {};
    return juce::String (juce::CharPointer_UTF16 (
        reinterpret_cast<const juce::CharPointer_UTF16::CharType*> (kSpecs[i].utf16)));
}

bool emojiIsTier3 (EmojiId id)
{
    const int i = (int) id;
    return i >= 0 && i < (int) EmojiId::Count && kSpecs[i].tier == 3;
}

EmojiId emojiFallback (EmojiId id)
{
    const int i = (int) id;
    if (i < 0 || i >= (int) EmojiId::Count)
        return EmojiId::Sparkles;
    return kSpecs[i].fallback;
}

// ==========================================================
// drawEmoji —— 唯一 emoji 绘制入口（FIX-1 / B-01）
// ==========================================================
void drawEmoji (juce::Graphics& g, const juce::Image& img,
                juce::Point<float> pos, float drawSize, float angle, float alpha, float scaleY)
{
    if (! img.isValid() || drawSize <= 0.0f)
        return;

    const auto t = y2ktoy::emojiTransform (pos.x, pos.y, drawSize, angle, (float) img.getWidth(), scaleY);
    const juce::AffineTransform xform (t.a, t.b, t.e, t.c, t.d, t.f);

    g.setOpacity (alpha);
    g.drawImageTransformed (img, xform, false);
    g.setOpacity (1.0f);
}

// ==========================================================
// EmojiAtlas
// ==========================================================
EmojiAtlas::EmojiAtlas()
{
    Y2K_LOG ("[toy] EmojiAtlas ctor begin");
    // 显式指定系统 emoji 字体（F18：绝不依赖字体回退）。
#if JUCE_WINDOWS
    emojiFamily = "Segoe UI Emoji";
#elif JUCE_MAC
    emojiFamily = "Apple Color Emoji";
#else
    emojiFamily = "Noto Color Emoji";
#endif

    // 优先排队当前主题池 + ToyRole，保证首秒点击即命中已烘焙槽位
    rebuildPriorityOrder();

    const uint32_t initEpoch = themeEpoch_.load (std::memory_order_acquire);
    {
        const juce::ScopedLock sl (workConfigLock_);
        pendingParams_        = captureCurrentThemeParams (initEpoch);
        pendingPriorityOrder_ = priorityOrder_;
    }

#if JUCE_WINDOWS
    // Windows：使用低优先级后台线程 + 3 套复用 D2D/WIC 软目标预烘焙，零消息线程抢帧
    Y2K_LOG ("[toy] EmojiAtlas starting background prebake worker");
    worker_ = std::make_unique<PrebakeWorker> (*this);
    worker_->startThread (juce::Thread::Priority::low);
#else
    // macOS / Linux：消息线程分帧预烘焙（CoreText / FreeType 需留在消息线程）
    Y2K_LOG ("[toy] EmojiAtlas startTimer begin");
    startTimerHz (30);
#endif
    Y2K_LOG ("[toy] EmojiAtlas ctor done");
}

EmojiAtlas::~EmojiAtlas()
{
    stopTimer();
    release();
}

EmojiAtlas::ThemeBakeParams EmojiAtlas::captureCurrentThemeParams (uint32_t epoch) const
{
    ThemeBakeParams p;
    p.liquid          = PinkXP::Liquid::enabled();
    p.skin            = PinkXP::getCurrentSkin();
    p.caustic         = PinkXP::accent2;
    p.midC            = p.liquid ? PinkXP::chartAnchor : PinkXP::sel;
    p.stroke          = PinkXP::ink;
    p.strokeRadius    = juce::jmax (1, juce::roundToInt (PinkXP::uiScale()));
    p.epoch           = epoch;
    return p;
}

EmojiAtlas::WinEmojiRenderer* EmojiAtlas::getOrCreateOnDemandWinRenderer()
{
   #if JUCE_WINDOWS
    if (onDemandWinRenderer_ == nullptr)
        onDemandWinRenderer_ = std::make_unique<WinEmojiRenderer> (/*initComForThread=*/ false);
    return onDemandWinRenderer_.get();
   #else
    return nullptr;
   #endif
}

void EmojiAtlas::rebuildPriorityOrder()
{
    priorityOrder_.clear();
    bool seen[(int) EmojiId::Count] {};
    const auto pool = priorityPoolForTheme (PinkXP::getCurrentTheme().id);
    for (EmojiId id : pool)
    {
        const int ei = (int) id;
        if (ei < 0 || ei >= (int) EmojiId::Count || seen[ei])
            continue;
        seen[ei] = true;
        for (int s = 0; s < (int) Size::Count; ++s)
            priorityOrder_.push_back (ei * (int) Size::Count + s);
    }
    priorityBaseCursor_   = 0;
    priorityThemedCursor_ = 0;
}

void EmojiAtlas::release()
{
    stopTimer();

    if (worker_ != nullptr)
    {
        worker_->signalThreadShouldExit();
        worker_->notify();
        worker_->stopThread (3000);
        worker_.reset();
    }

    onDemandWinRenderer_.reset();

    {
        const juce::ScopedLock sl (bakeLock_);
        for (int e = 0; e < (int) EmojiId::Count; ++e)
            for (int s = 0; s < (int) Size::Count; ++s)
            {
                entries_[e][s] = Entry{};
                themed_[e][s]  = ThemedEntry{};
                baseState_[e][s].store (0, std::memory_order_relaxed);
                themedReadyEpoch_[e][s].store (0, std::memory_order_relaxed);
            }
    }
    {
        const juce::ScopedLock sl (rotLock_);
        rotCache_.clear();
    }
    {
        const juce::ScopedLock sl (glAtlasLock_);
        for (int e = 0; e < (int) EmojiId::Count; ++e)
            for (int s = 0; s < (int) Size::Count; ++s)
            {
                glSlotHasThemed_[e][s] = false;
                glSlotDirty_[e][s] = false;
            }
        glAnySlotDirty_.store (false, std::memory_order_release);
    }
    partyGlowSprite_ = juce::Image();
    prebakeDone_.store (false, std::memory_order_release);
    prebakeMs_.store (0.0, std::memory_order_release);
    prebakeCursor_ = 0;
    themedCursor_  = 0;
    priorityBaseCursor_   = 0;
    priorityThemedCursor_ = 0;
    prebakeStartDelay_ = 0.0;
}

int EmojiAtlas::logicalSize (Size s)
{
    switch (s)
    {
        case Size::S: return 18;
        case Size::M: return 24;
        case Size::L: return 34;
        default:      return 24;
    }
}

int EmojiAtlas::drawSize (Size s) const
{
    return juce::jmax (8, juce::roundToInt (logicalSize (s) * PinkXP::uiScale()));
}

bool EmojiAtlas::has (EmojiId id) const noexcept
{
    const int i = (int) id;
    if (i < 0 || i >= (int) EmojiId::Count)
        return false;
    return baseState_[i][(int) Size::M].load (std::memory_order_acquire) == 2;
}

bool EmojiAtlas::isBaked (EmojiId id, Size size) const noexcept
{
    const int i = (int) id;
    const int s = (int) size;
    if (i < 0 || i >= (int) EmojiId::Count || s < 0 || s >= (int) Size::Count)
        return false;
    return baseState_[i][s].load (std::memory_order_acquire) != 0;
}

void EmojiAtlas::bakeOne (EmojiId id, Size size)
{
    bakeBaseSlot (id, size, getOrCreateOnDemandWinRenderer(),
                  /*allowJuceFallback=*/ true, /*publishBaseToGl=*/ true);
}

void EmojiAtlas::bakeBaseSlot (EmojiId id, Size size, WinEmojiRenderer* winRenderer,
                               bool allowJuceFallback, bool publishBaseToGl)
{
    const int i = (int) id;
    const int s = (int) size;
    if (i < 0 || i >= (int) EmojiId::Count || s < 0 || s >= (int) Size::Count)
        return;

    if (baseState_[i][s].load (std::memory_order_acquire) != 0)
        return;

    const int logical = logicalSize (size);
    const int px = logical * 2 + 2;

    bool ok = false;
    juce::Image bakedImg;

#if JUCE_WINDOWS
    const char16_t* u16src = kSpecs[i].utf16;
    int u16len = 0;
    while (u16src[u16len]) ++u16len;

    if (winRenderer != nullptr && winRenderer->ok)
    {
        // 首选：D2D COLR 彩色渲染（复用 3 档位 WIC 目标，无每字形 RT 分配）
        juce::Image color = winRenderer->render ((const WCHAR*) u16src, u16len, s, px,
                                                 /*enableColorFont=*/ true, /*useBlackBrush=*/ false);
        if (imageHasContent (color, 0.015f) && imageIsColorful (color))
        {
            ok       = true;
            bakedImg = std::move (color);
        }
        else if (imageHasContent (color, 0.015f))
        {
            // 纯单色符号（⬛/⬜/➕/✔️ 等）：用同一 D2D/WIC 目标以单色白/黑双色差分探测，
            // 完全不碰 JUCE Graphics，后台线程 100% 安全且保持 voidGrey/paperGrey 视觉一致。
            juce::Image monoW = winRenderer->render ((const WCHAR*) u16src, u16len, s, px,
                                                     /*enableColorFont=*/ false, /*useBlackBrush=*/ false);
            juce::Image monoB = winRenderer->render ((const WCHAR*) u16src, u16len, s, px,
                                                     /*enableColorFont=*/ false, /*useBlackBrush=*/ true);
            if (probe (monoW, monoB, 0.12f))
            {
                ok       = true;
                bakedImg = std::move (monoW);
            }
        }
    }
    else if (allowJuceFallback)
    {
        auto renderGlyph = [&](juce::Colour colour)
        {
            juce::Image img (juce::Image::ARGB, px, px, true, juce::SoftwareImageType());
            juce::Graphics g (img);
            g.setFont (juce::FontOptions (emojiFamily, (float) (px * 0.82f), juce::Font::plain));
            g.setColour (colour);
            g.drawText (y2k::tr (juce::String (juce::CharPointer_UTF16 (
                            reinterpret_cast<const juce::CharPointer_UTF16::CharType*> (u16src)))),
                        juce::Rectangle<int> (0, 0, px, px),
                        juce::Justification::centred, false);
            return img;
        };

        juce::Image white = renderGlyph (juce::Colours::white);
        juce::Image black = renderGlyph (juce::Colours::black);
        ok = probe (white, black, 0.12f);
        if (ok)
            bakedImg = std::move (white);
    }
#else
    juce::ignoreUnused (winRenderer, allowJuceFallback);
    auto renderGlyph = [&](juce::Colour colour)
    {
        juce::Image img (juce::Image::ARGB, px, px, true, juce::SoftwareImageType());
        juce::Graphics g (img);
        g.setFont (juce::FontOptions (emojiFamily, (float) (px * 0.82f), juce::Font::plain));
        g.setColour (colour);
        g.drawText (y2k::tr (emojiUtf8 (id)), juce::Rectangle<int> (0, 0, px, px),
                    juce::Justification::centred, false);
        return img;
    };

    juce::Image white = renderGlyph (juce::Colours::white);

#if JUCE_MAC
    ok = imageHasContent (white, 0.025f);
#else
    juce::Image black = renderGlyph (juce::Colours::black);
    ok = probe (white, black, 0.12f);
#endif
    if (ok)
        bakedImg = std::move (white);
#endif

    juce::Image publishedImg;
    {
        const juce::ScopedLock sl (bakeLock_);
        Entry& entry = entries_[i][s];
        if (entry.baked)
            return;
        entry.baked = true;
        entry.ok    = ok;
        if (ok)
        {
            entry.img    = std::move (bakedImg);
            publishedImg = entry.img;
        }
        else
        {
            entry.img = juce::Image();
        }
        baseState_[i][s].store (ok ? 2 : 1, std::memory_order_release);
    }

    if (ok && publishBaseToGl)
        markGlSlotDirty (i, s, false, 0u);
}

void EmojiAtlas::markGlSlotDirty (int emojiIndex, int sizeIndex, bool isThemed, uint32_t expectedEpoch)
{
    if (! y2ktoy::EmojiAtlasLayout::isValidSlot (emojiIndex, sizeIndex))
        return;

    const juce::ScopedLock sl (glAtlasLock_);
    if (isThemed && expectedEpoch != 0
        && themeEpoch_.load (std::memory_order_acquire) != expectedEpoch)
        return;
    if (! isThemed && glSlotHasThemed_[emojiIndex][sizeIndex])
        return;

    glSlotHasThemed_[emojiIndex][sizeIndex] = isThemed;
    glSlotDirty_[emojiIndex][sizeIndex]     = true;
    glAnySlotDirty_.store (true, std::memory_order_release);
}

bool EmojiAtlas::ensureBakedForGl (EmojiId id, Size size)
{
    const int i = (int) id;
    const int s = (int) size;
    if (i < 0 || i >= (int) EmojiId::Count || s < 0 || s >= (int) Size::Count)
        return false;

    const uint32_t curEpoch = themeEpoch_.load (std::memory_order_acquire);

    // 99.99% 热路径：全无锁原子读取（零锁、零分配）
    const uint8_t st = baseState_[i][s].load (std::memory_order_acquire);
    if (st == 2 && themedReadyEpoch_[i][s].load (std::memory_order_acquire) == curEpoch)
        return true;

    auto ensureSingle = [&] (EmojiId targetId) -> bool
    {
        const int ti = (int) targetId;
        if (ti < 0 || ti >= (int) EmojiId::Count)
            return false;

        if (baseState_[ti][s].load (std::memory_order_acquire) == 0)
        {
            bakeBaseSlot (targetId, size, getOrCreateOnDemandWinRenderer(),
                          /*allowJuceFallback=*/ true, /*publishBaseToGl=*/ false);
        }

        if (baseState_[ti][s].load (std::memory_order_acquire) != 2)
            return false;

        if (themedReadyEpoch_[ti][s].load (std::memory_order_acquire) != curEpoch)
        {
            const auto params = captureCurrentThemeParams (curEpoch);
            bakeThemedSlot (targetId, size, params);
        }
        return true;
    };

    if (ensureSingle (id))
        return true;

    const EmojiId fb = emojiFallback (id);
    if (fb != id)
        return ensureSingle (fb);
    return false;
}

bool EmojiAtlas::resolveGlSlot (EmojiId id, Size size, y2ktoy::AtlasSlot& outSlot) const noexcept
{
    outSlot = {};
    const int i = (int) id;
    const int s = (int) size;
    if (i < 0 || i >= (int) EmojiId::Count || s < 0 || s >= (int) Size::Count)
        return false;

    if (baseState_[i][s].load (std::memory_order_acquire) == 2)
    {
        outSlot = y2ktoy::EmojiAtlasLayout::slotFor (i, s);
        return outSlot.valid;
    }

    const EmojiId fb = emojiFallback (id);
    const int fi = (int) fb;
    if (fb != id && fi >= 0 && fi < (int) EmojiId::Count
        && baseState_[fi][s].load (std::memory_order_acquire) == 2)
    {
        outSlot = y2ktoy::EmojiAtlasLayout::slotFor (fi, s);
        return outSlot.valid;
    }
    return false;
}

void EmojiAtlas::requestFullGlAtlasReupload()
{
    const juce::ScopedLock sl (glAtlasLock_);
    bool any = false;
    for (int e = 0; e < (int) EmojiId::Count; ++e)
    {
        for (int s = 0; s < (int) Size::Count; ++s)
        {
            const bool ready = (baseState_[e][s].load (std::memory_order_acquire) == 2);
            glSlotDirty_[e][s] = ready;
            any = any || ready;
        }
    }
    glAnySlotDirty_.store (any, std::memory_order_release);
}

void EmojiAtlas::drainGlAtlasUploads (std::vector<GlAtlasUpload>& out, uint32_t& outGen)
{
    outGen = glAtlasGen_.load (std::memory_order_acquire);
    out.clear();
    if (! glAnySlotDirty_.load (std::memory_order_acquire))
        return;

    struct PendingSlot
    {
        int         e = 0;
        int         s = 0;
        juce::Image img;
    };
    PendingSlot dirtyList[(int) EmojiId::Count * (int) Size::Count];
    int dirtyCount = 0;

    {
        const juce::ScopedLock sl (glAtlasLock_);
        outGen = glAtlasGen_.load (std::memory_order_acquire);
        for (int e = 0; e < (int) EmojiId::Count; ++e)
        {
            for (int s = 0; s < (int) Size::Count; ++s)
            {
                if (! glSlotDirty_[e][s])
                    continue;
                glSlotDirty_[e][s] = false;
                dirtyList[dirtyCount++] = { e, s, {} };
            }
        }
        glAnySlotDirty_.store (false, std::memory_order_release);
    }

    if (dirtyCount <= 0)
        return;

    const uint32_t curEpoch = themeEpoch_.load (std::memory_order_acquire);
    {
        const juce::ScopedLock sl (bakeLock_);
        for (int k = 0; k < dirtyCount; ++k)
        {
            const int e = dirtyList[k].e;
            const int s = dirtyList[k].s;
            const ThemedEntry& t = themed_[e][s];
            if (t.ok && t.epoch == curEpoch && t.img.isValid())
                dirtyList[k].img = t.img;
            else if (entries_[e][s].ok && entries_[e][s].img.isValid())
                dirtyList[k].img = entries_[e][s].img;
        }
    }

    out.reserve ((size_t) dirtyCount);
    for (int k = 0; k < dirtyCount; ++k)
    {
        const auto& item = dirtyList[k];
        if (! item.img.isValid())
            continue;
        const int expectedSz = y2ktoy::EmojiAtlasLayout::imageSizeForTier (item.s);
        if (item.img.getWidth() != expectedSz || item.img.getHeight() != expectedSz)
            continue;

        GlAtlasUpload up;
        up.emojiIndex = item.e;
        up.sizeIndex  = item.s;
        up.width      = expectedSz;
        up.height     = expectedSz;
        imageToPremulRgba (item.img, up.premulRgba);
        out.push_back (std::move (up));
    }
}

const juce::Image& EmojiAtlas::partyGlowSprite()
{
    if (! partyGlowSprite_.isValid())
    {
        constexpr int kSz = 32;
        partyGlowSprite_ = juce::Image (juce::Image::ARGB, kSz, kSz, true, juce::SoftwareImageType());
        const juce::Image::BitmapData bd (partyGlowSprite_, juce::Image::BitmapData::writeOnly);
        const float c = (float) kSz * 0.5f;
        for (int y = 0; y < kSz; ++y)
        {
            for (int x = 0; x < kSz; ++x)
            {
                const float dx = ((float) x + 0.5f - c) / c;
                const float dy = ((float) y + 0.5f - c) / c;
                const float d  = std::sqrt (dx * dx + dy * dy);
                float a = 0.0f;
                if (d < 1.0f)
                {
                    const float t = juce::jlimit (0.0f, 1.0f, (d - 0.86f) / 0.14f);
                    const float smooth = t * t * (3.0f - 2.0f * t);
                    a = 1.0f - smooth;
                }
                bd.setPixelColour (x, y, juce::Colours::white.withAlpha (a));
            }
        }
    }
    return partyGlowSprite_;
}

bool EmojiAtlas::probe (const juce::Image& white, const juce::Image& black, float coverageThreshold)
{
    if (! white.isValid() || ! black.isValid())
        return false;

    const int w = white.getWidth();
    const int h = white.getHeight();
    if (w <= 0 || h <= 0)
        return false;

    const juce::Image::BitmapData wd (white, juce::Image::BitmapData::readOnly);
    const juce::Image::BitmapData bd (black, juce::Image::BitmapData::readOnly);

    int opaque = 0;
    int total  = 0;
    int diffPx = 0;

    for (int y = 0; y < h; ++y)
    {
        for (int x = 0; x < w; ++x)
        {
            const juce::Colour wc = wd.getPixelColour (x, y);
            const juce::Colour bc = bd.getPixelColour (x, y);
            const bool wo = wc.getAlpha() > 8;
            const bool bo = bc.getAlpha() > 8;
            if (wo || bo)
            {
                ++total;
                if (wo) ++opaque;
                // 双色差分：白/黑渲染结果差异小 → 单色回退
                const int dr = std::abs ((int) wc.getRed()   - (int) bc.getRed());
                const int dg = std::abs ((int) wc.getGreen() - (int) bc.getGreen());
                const int db = std::abs ((int) wc.getBlue()  - (int) bc.getBlue());
                if (dr + dg + db > 48)
                    ++diffPx;
            }
        }
    }

    if (total <= 0)
        return false;

    // ① 覆盖率 ≥ 12%
    const float coverage = (float) opaque / (float) (w * h);
    if (coverage < coverageThreshold)
        return false;

    // ② 双色差分：至少 5% 的像素在白色与黑色渲染下有颜色差异
    const float diffRatio = (float) diffPx / (float) total;
    if (diffRatio < 0.05f)
        return false;

    return true;
}

juce::Image EmojiAtlas::image (EmojiId id, Size size)
{
    const int i = (int) id;
    const int s = (int) size;
    if (i < 0 || i >= (int) EmojiId::Count || s < 0 || s >= (int) Size::Count)
        return {};

    const juce::ScopedLock sl (bakeLock_);
    const Entry& entry = entries_[i][s];
    if (entry.ok)
        return entry.img;

    // 探测失败 → 最多回退一层（避免 Star ↔ Sparkles 互指死循环）
    const EmojiId fb = emojiFallback (id);
    const int fi = (int) fb;
    if (fb != id && fi >= 0 && fi < (int) EmojiId::Count && entries_[fi][s].ok)
        return entries_[fi][s].img;

    return {};
}

juce::Image EmojiAtlas::themedImage (EmojiId id, Size size)
{
    const int i = (int) id;
    const int s = (int) size;
    if (i < 0 || i >= (int) EmojiId::Count || s < 0 || s >= (int) Size::Count)
        return image (id, size);

    const uint32_t curEpoch = themeEpoch_.load (std::memory_order_acquire);
    {
        const juce::ScopedLock sl (bakeLock_);
        const ThemedEntry& t = themed_[i][s];
        if (t.ok && t.epoch == curEpoch)
            return t.img;
    }

    // 主题版本未就绪 → 回退原图
    return image (id, size);
}

void EmojiAtlas::invalidateThemed()
{
    const uint32_t newEpoch = themeEpoch_.fetch_add (1, std::memory_order_acq_rel) + 1;
    prebakeDone_.store (false, std::memory_order_release);

    {
        const juce::ScopedLock sl (bakeLock_);
        for (int e = 0; e < (int) EmojiId::Count; ++e)
            for (int s = 0; s < (int) Size::Count; ++s)
            {
                themed_[e][s] = ThemedEntry{};
                themedReadyEpoch_[e][s].store (0, std::memory_order_relaxed);
            }
    }
    themedCursor_ = 0;

    {
        const juce::ScopedLock sl (glAtlasLock_);
        for (int e = 0; e < (int) EmojiId::Count; ++e)
            for (int s = 0; s < (int) Size::Count; ++s)
                glSlotHasThemed_[e][s] = false;
    }

    // 旋转分桶缓存也随之失效（主题色变了）
    {
        const juce::ScopedLock sl (rotLock_);
        rotCache_.clear();
    }

    rebuildPriorityOrder();

    {
        const juce::ScopedLock sl (workConfigLock_);
        pendingParams_        = captureCurrentThemeParams (newEpoch);
        pendingPriorityOrder_ = priorityOrder_;
    }

#if JUCE_WINDOWS
    if (worker_ != nullptr)
    {
        if (! worker_->isThreadRunning())
            worker_->startThread (juce::Thread::Priority::low);
        worker_->notify();
    }
#else
    if (! isTimerRunning())
        startTimerHz (30);
#endif
}

int EmojiAtlas::bucketOf (float angleRad)
{
    const float step = 6.2831853f / (float) kRotBuckets;
    int bucket = (int) std::llround (angleRad / step) % kRotBuckets;
    if (bucket < 0)
        bucket += kRotBuckets;
    return bucket;
}

static size_t rotKey (int id, int size, float angleRad, bool fit, int scaleBucket)
{
    return ((size_t) scaleBucket << 20)
         | ((size_t) id << 8)
         | (fit ? (size_t) 0x40 : (size_t) 0)
         | ((size_t) size << 4)
         | (size_t) EmojiAtlas::bucketOf (angleRad);
}

juce::Image EmojiAtlas::rotatedCached (EmojiId id, Size size, float angleRad)
{
    const int i = (int) id;
    if (i < 0 || i >= (int) EmojiId::Count)
        return {};

    // paint 路径：只做无锁快查（值拷贝，引用计数，零烘焙、零风险）
    const int scaleBucket = juce::jlimit (50, 400, juce::roundToInt (physicalScale_ * 100.0f));
    const size_t key = rotKey (i, (int) size, angleRad, fitDrawSize_, scaleBucket);
    const juce::ScopedLock sl (rotLock_);
    auto it = rotCache_.find (key);
    if (it != rotCache_.end())
        return it->second;
    return {};
}

bool EmojiAtlas::ensureRotated (EmojiId id, Size size, float angleRad)
{
    const int i = (int) id;
    if (i < 0 || i >= (int) EmojiId::Count)
        return true;   // 无效 id：无需重试

    const bool fit = fitDrawSize_;
    const int scaleBucket = juce::jlimit (50, 400, juce::roundToInt (physicalScale_ * 100.0f));
    const size_t key = rotKey (i, (int) size, angleRad, fit, scaleBucket);
    {
        const juce::ScopedLock sl (rotLock_);
        if (rotCache_.find (key) != rotCache_.end())
            return true;
    }

    // 性能优化 P11：烘焙节流（每 16ms 窗口最多 6 张），
    //   消除主题切换/粒子风暴时一帧内多张烘焙的 frameMs 尖峰（日志实测 2~4ms）。
    {
        static double lastWindow = 0.0;
        static int    bakedInWindow = 0;
        const double nowMs = juce::Time::getMillisecondCounterHiRes();
        if (nowMs - lastWindow > 16.0)
        {
            lastWindow = nowMs;
            bakedInWindow = 0;
        }
        if (bakedInWindow >= 6)   // Win 性能优化：2 → 6（fit 模式单张 <0.1ms，一次点击要补 ~20 张）
            return false;
        ++bakedInWindow;
    }

    // 原图尚未烘焙完成（预烘焙 timer 未走到该条目）→ 本轮跳过，
    //   绝不在这里触发 bakeOne（D2D 工厂是 SINGLE_THREADED，只能由消息线程 timer 独占使用）
    if (! isBaked (id, size))
        return false;

    // step 阶段烘焙（不嵌套在 paint 回调里）：以主题版（或原图）为源
    const juce::Image& src = themedImage (id, size);
    if (! src.isValid() || src.getWidth() <= 0)
        return true;

    // 自写最邻近采样旋转（固定 w×w 次循环，不依赖 JUCE 软件渲染的 transform 路径，
    //   从机制上杜绝渲染层死循环；24~48px 小图每次烘焙 ~百微秒级）
    const juce::Image srcCopy = src;   // BitmapData 需要非 const Image&
    const int w = srcCopy.getWidth();
    const int outW = fit ? juce::jmax (8, juce::roundToInt ((float) drawSize (size) * physicalScale_)) : w;
    juce::Image rotated (juce::Image::ARGB, outW, outW, true, juce::SoftwareImageType());
    {
        const juce::Image::BitmapData sbd (const_cast<juce::Image&> (srcCopy), 0, 0, w, w,
                                           juce::Image::BitmapData::readOnly);
        juce::Image::BitmapData dbd (rotated, 0, 0, outW, outW, juce::Image::BitmapData::writeOnly);

        const float step = 6.2831853f / (float) kRotBuckets;
        const int bucket = (int) (key & 0xF);
        const float h = (float) w * 0.5f;
        const float ang = (float) bucket * step;
        const float cs = std::cos (ang);
        const float sn = std::sin (ang);

        if (! fit)
        {
            for (int y = 0; y < w; ++y)
            {
                auto* row = reinterpret_cast<juce::PixelARGB*> (dbd.getLinePointer (y));
                for (int x = 0; x < w; ++x)
                {
                    const float dx = (float) x - h;
                    const float dy = (float) y - h;
                    const int sx = juce::jlimit (0, w - 1, juce::roundToInt (dx * cs + dy * sn + h));
                    const int sy = juce::jlimit (0, w - 1, juce::roundToInt (-dx * sn + dy * cs + h));
                    const auto* srcRow = reinterpret_cast<const juce::PixelARGB*> (sbd.getLinePointer (sy));
                    row[x] = srcRow[sx];
                }
            }
        }
        else
        {
            // 直接烘焙成屏幕尺寸：每个目标像素 2×2 子采样（预乘空间平均）= 等价于原先
            //   "2x 图 + GPU 线性缩小"的抗锯齿效果，且 paint 时无需任何缩放。
            const float k = (float) w / (float) outW;
            const float oh = (float) outW * 0.5f;
            for (int y = 0; y < outW; ++y)
            {
                auto* row = reinterpret_cast<juce::PixelARGB*> (dbd.getLinePointer (y));
                for (int x = 0; x < outW; ++x)
                {
                    int sa = 0, sr = 0, sg = 0, sb = 0;
                    for (int sj = 0; sj < 2; ++sj)
                    {
                        for (int si = 0; si < 2; ++si)
                        {
                            const float dx = ((float) x + ((float) si + 0.5f) * 0.5f - oh) * k;
                            const float dy = ((float) y + ((float) sj + 0.5f) * 0.5f - oh) * k;
                            const int sx = juce::jlimit (0, w - 1, (int) std::floor (dx * cs + dy * sn + h));
                            const int sy = juce::jlimit (0, w - 1, (int) std::floor (-dx * sn + dy * cs + h));
                                const auto* srcRow = reinterpret_cast<const juce::PixelARGB*> (sbd.getLinePointer (sy));
                                const auto& p = srcRow[sx];
                            sa += p.getAlpha(); sr += p.getRed(); sg += p.getGreen(); sb += p.getBlue();
                        }
                    }
                    row[x] = juce::PixelARGB ((juce::uint8) (sa / 4), (juce::uint8) (sr / 4),
                                             (juce::uint8) (sg / 4), (juce::uint8) (sb / 4));
                }
            }
        }
    }

    // 容量保护：超过上限整体清空（避免极端主题组合下内存失控）
    const juce::ScopedLock sl (rotLock_);
    if (rotCache_.size() >= 4096)
        rotCache_.clear();
    rotCache_.emplace (key, std::move (rotated));
    return true;
}
void EmojiAtlas::timerCallback()
{
#if JUCE_WINDOWS
    stopTimer();
    return;
#else
    // 启动约 1 秒后再开始，避开初始化抢帧（B-05）；30Hz 下每 tick 约 1/30 秒
    prebakeStartDelay_ += 1.0 / 30.0;
    if (prebakeStartDelay_ < 1.0)
        return;

    const int total = (int) EmojiId::Count * (int) Size::Count;
    const uint32_t curEpoch = themeEpoch_.load (std::memory_order_acquire);
    int budget = 3;

    // 0) 优先烘焙当前主题池（原图 → 主题版）
    while (budget > 0 && priorityBaseCursor_ < priorityOrder_.size())
    {
        const int flat = priorityOrder_[priorityBaseCursor_++];
        const int id   = flat / (int) Size::Count;
        const int sz   = flat % (int) Size::Count;
        if (baseState_[id][sz].load (std::memory_order_acquire) == 0)
        {
            bakeOne ((EmojiId) id, (Size) sz);
            --budget;
        }
    }
    while (budget > 0 && priorityThemedCursor_ < priorityOrder_.size())
    {
        const int flat = priorityOrder_[priorityThemedCursor_++];
        const int id   = flat / (int) Size::Count;
        const int sz   = flat % (int) Size::Count;
        if (baseState_[id][sz].load (std::memory_order_acquire) == 2
            && themedReadyEpoch_[id][sz].load (std::memory_order_acquire) != curEpoch)
        {
            bakeThemedOne ((EmojiId) id, (Size) sz);
            --budget;
        }
    }

    // 1) 全量原图预烘焙
    while (budget > 0 && prebakeCursor_ < total)
    {
        const int id = prebakeCursor_ / (int) Size::Count;
        const int sz = prebakeCursor_ % (int) Size::Count;
        ++prebakeCursor_;
        if (baseState_[id][sz].load (std::memory_order_acquire) == 0)
        {
            bakeOne ((EmojiId) id, (Size) sz);
            --budget;
        }
    }

    // 2) 全量主题版本（仅对已烘焙成功的条目）
    while (budget > 0 && themedCursor_ < total)
    {
        const int id = themedCursor_ / (int) Size::Count;
        const int sz = themedCursor_ % (int) Size::Count;
        ++themedCursor_;
        if (baseState_[id][sz].load (std::memory_order_acquire) == 2
            && themedReadyEpoch_[id][sz].load (std::memory_order_acquire) != curEpoch)
        {
            bakeThemedOne ((EmojiId) id, (Size) sz);
            --budget;
        }
    }

    if (priorityBaseCursor_ >= priorityOrder_.size()
        && priorityThemedCursor_ >= priorityOrder_.size()
        && prebakeCursor_ >= total
        && themedCursor_ >= total)
    {
        stopTimer();
        prebakeDone_.store (true, std::memory_order_release);
        static bool logged = false;
        if (! logged)
        {
            logged = true;
            TOYPERF_LOG (juce::String ("atlas prebake done: ") + juce::String (total) + " entries");
        }
    }
#endif
}

// The same lightly tinted glyph and existing ornament feed the CPU and GL atlas paths.
void EmojiAtlas::bakeThemedOne (EmojiId id, Size size)
{
    const uint32_t ep = themeEpoch_.load (std::memory_order_acquire);
    bakeThemedSlot (id, size, captureCurrentThemeParams (ep));
}

namespace
{
    // One signature object per set. Keep the other five emoji legible and
    // leave semantic roles (warning, check, flame) entirely alone. The
    // atlas worker reads only its captured palette, never the live UI.
    juce::Image deviceObjectImage (PinkXP::SkinId skin, EmojiId id, int side, juce::Colour accent)
    {
        using S = PinkXP::SkinId;
        using E = EmojiId;
        using Grid = std::array<const char*, 16>;
        static constexpr Grid md {{
            "................", "..############..", ".#wwwwwwwwwwwx#.", ".#waaaaaaaaxxX#.",
            ".#waa#####axxX#.", ".#wa#wwwww#aaX#.", ".#w#wxxxxww#aX#.", ".#w#wx##xww#aX#.",
            ".#w#ww##xxw#aX#.", ".#w#wwxxxww#aX#.", ".#wa#wwwxx#aaX#.", ".#waa#####aaaX#.",
            ".#w##########X#.", ".#X#wwwwww#xx#..", ".############...", "................"
        }};
        static constexpr Grid tape {{
            "................", "................", ".##############.", ".#xxxxxxxxxxxx#.",
            ".#X##########X#.", ".##www#XX#www##.", ".##w#w#XX#w#w##.", ".##www#XX#www##.",
            ".#X##########X#.", ".#XXXXXXXXXXXX#.", ".#wwwwwwwwwwww#.", ".#aaaaawwwwwww#.",
            ".#XX#X#XX#X#XX#.", ".##############.", "................", "................"
        }};
        static constexpr Grid dolphin {{
            "................", ".....####.......", "......#wa#......", ".....##waa###...",
            "...##wwwwwaaa#..", "..#wwaaaaa#waa#.", ".#waaxxxxxxw###.", ".#wxx##wwwww#...",
            ".#ax#..#####....", ".#ax#...#x#.....", "..#x#....#......", "..##............",
            ".#wa###.........", ".#x##aa#........", ".##..###........", "................"
        }};
        static constexpr Grid camera {{
            "................", ".....######.....", "..###wwwwww###..", ".#wwwwwwwwwwww#.",
            ".#waaa####a##w#.", ".#waa#wwww#aaX#.", ".#wa#wX##xw#aX#.", ".#wa#w#w#xx#aX#.",
            ".#wa#x###xx#aX#.", ".#waa#xxxx#aaX#.", ".#wwww####wwww#.", ".#XXXXXaaXXXXX#.",
            "..###wwwwww###..", "....#waaaaw#....", "....########....", "................"
        }};
        static constexpr Grid mirror {{
            ".......##.......", ".......##....w..", ".....######.www.", "...##wa#wwx##w..",
            "..#ww#a#ww#xa#..", "..#XX######xx#..", ".#x#ww#xx#wa#X#.", ".#w#ww#XX#aa#X#.",
            ".##############.", ".#x#xx#ww#XX#w#.", ".#X#aX#ww#xx#a#.", "..#xx######Xa#..",
            "..#XX#x#ww#Xx#..", "...##XX#axX##...", ".....######.....", "................"
        }};
        static constexpr Grid phone {{
            "..........##....", "....######x#....", "...#wwwwwww#....", "...#w#####x#....",
            "...#w#aaawx#....", "...#w#aXawx#....", "...#w#####x#....", "....#xwwxx#.....",
            "....######x#....", "....#xxaaxx#....", "....#wXwXwX#....", "....#XXXXXX#....",
            "....#wXwXwX#....", "....#XxXxXX#....", ".....######.....", "................"
        }};
        static constexpr Grid soda {{
            "..........####..", ".........#aww#..", "........#aw##...", ".....####a#####.",
            "....#wwwwwwwww#.", "....###########.", "....#awwaaxaa#..", "....#awaawaax#..",
            "....#awaaaxax#..", "....#awaawaax#..", ".....#waaaax#...", ".....#wawaxx#...",
            ".....#aaaaax#...", ".....#XXXXXX#...", "......######....", "................"
        }};
        static constexpr Grid camcorder {{
            "................", "....#######.....", "...#wxxxxx#.....", ".############...",
            ".#wwwwwwwwwX#.##", ".#X#######x###w#", ".#X#wwwww#xX#ax#", ".#X#waaww#xX#ax#",
            ".#X#waaww#xX#ax#", ".#X#wwwww#x###x#", ".#X#######xX#.##", ".#XaaXXXXXXX#...",
            "..##########....", "................", "................", "................"
        }};
        static constexpr Grid chequer {{
            "................", "..######........", ".#ww##ww####....", ".#ww##ww##ww###.",
            ".#XXww##ww##XX#.", ".#XXww##ww##XX#.", ".#ww##ww##ww###.", ".#ww##ww##ww##..",
            ".#aa####ww##w#..", ".#ax#...######..", ".#ax#...........", ".#ax#...........",
            ".#ax#...........", ".#ax#...........", "..##............", "................"
        }};
        const Grid* grid = nullptr;
        if      (skin == S::blueberryMD  && id == E::Cd)        grid = &md;
        else if (skin == S::midnightVCD  && id == E::Vhs)       grid = &tape;
        else if (skin == S::dolphinDeck  && id == E::Dolphin)   grid = &dolphin;
        else if (skin == S::purikura     && id == E::Camera)    grid = &camera;
        else if (skin == S::basementRave && id == E::DiscoBall) grid = &mirror;
        else if (skin == S::flipPhone    && id == E::Satellite) grid = &phone;
        else if (skin == S::airPop       && id == E::CupWithStraw) grid = &soda;
        else if (skin == S::miniDV       && id == E::CameraOld) grid = &camcorder;
        else if (skin == S::redline      && id == E::Flag)      grid = &chequer;
        else return {};

        const auto black = juce::Colour (0xff161724);
        const auto white = juce::Colour (0xfffffdf6);
        const auto shade = black.interpolatedWith (accent, .38f);
        const auto metal = white.interpolatedWith (shade, .48f);
        const auto colour = accent.interpolatedWith (white, .14f);
        juce::Image img (juce::Image::ARGB, side, side, true, juce::SoftwareImageType());
        juce::Graphics g (img);
        const auto px = [side] (int value) { return (value * side + 8) / 16; };
        for (int y = 0; y < 16; ++y)
            for (int x = 0; x < 16; ++x)
            {
                const char c = (*grid)[y][x];
                if (c == '.') continue;
                g.setColour (c == '#' ? black : c == 'w' ? white : c == 'X' ? shade : c == 'x' ? metal : colour);
                g.fillRect (px (x), px (y), px (x + 1) - px (x), px (y + 1) - px (y));
            }
        return img;
    }

    // Integer-grid miniature icons, baked once on the atlas worker. The real
    // 1px stepped silhouettes and highlights survive the 18px tier on CPU/GL.
    juce::Image desktopObjectImage (EmojiId id, int side, juce::Colour accent)
    {
        if (id != EmojiId::Paperclip && id != EmojiId::Floppy && id != EmojiId::Folder
            && id != EmojiId::Hourglass && id != EmojiId::Desktop)
            return {};
        juce::Image img (juce::Image::ARGB, side, side, true, juce::SoftwareImageType());
        juce::Graphics g (img);
        const auto px = [side] (int v) { return (side * v + 8) / 16; };
        const auto rect = [&] (int x, int y, int w, int h, juce::Colour c)
        {
            g.setColour (c);
            g.fillRect (px (x), px (y), px (x + w) - px (x), px (y + h) - px (y));
        };
        const juce::Colour ink (0xff151a29), silver (0xffc3ccda), grey (0xff657181);
        const juce::Colour gold (0xffefac28), yellow (0xffffe887), white (0xffffffff);
        const auto blue = juce::Colour (0xff2251bc).interpolatedWith (accent, kEmojiPaletteTint);
        if (id == EmojiId::Paperclip)
        {
            // Folded corner, text and a bent metal clip.
            rect (2, 1, 9, 14, ink); rect (11, 4, 3, 11, ink);
            rect (3, 2, 7, 12, white); rect (10, 5, 3, 9, white);
            rect (11, 2, 1, 2, ink); rect (12, 3, 1, 1, ink);
            rect (10, 2, 1, 2, silver); rect (11, 3, 1, 1, silver);
            rect (10, 5, 3, 1, silver); rect (12, 6, 1, 8, silver);
            rect (4, 8, 7, 1, blue); rect (4, 10, 7, 1, grey); rect (4, 12, 4, 1, grey);
            rect (4, 1, 1, 5, grey); rect (5, 5, 2, 1, grey);
            rect (6, 3, 1, 2, grey); rect (5, 1, 1, 4, silver);
        }
        else if (id == EmojiId::Floppy)
        {
            rect (1, 1, 12, 14, ink); rect (13, 2, 1, 13, ink); rect (14, 3, 1, 12, ink);
            rect (2, 2, 11, 12, blue); rect (13, 3, 1, 11, blue);
            rect (2, 2, 1, 11, juce::Colour (0xff729aff));
            rect (4, 2, 8, 5, ink); rect (5, 2, 7, 4, silver); rect (9, 2, 2, 3, ink);
            rect (4, 8, 8, 6, white); rect (4, 8, 8, 1, juce::Colour (0xffdc4157));
            rect (5, 10, 6, 1, silver); rect (5, 12, 4, 1, silver); rect (13, 12, 1, 1, ink);
        }
        else if (id == EmojiId::Folder)
        {
            rect (1, 2, 6, 2, ink); rect (1, 4, 13, 10, ink);
            rect (2, 3, 4, 2, yellow); rect (2, 5, 11, 8, gold);
            rect (3, 5, 9, 3, white); rect (2, 7, 13, 6, ink);
            rect (3, 8, 11, 5, yellow); rect (3, 8, 11, 1, white);
            rect (3, 12, 11, 1, gold); rect (13, 9, 1, 3, gold);
            rect (4, 10, 4, 1, juce::Colour (0xfffff8c5));
        }
        else if (id == EmojiId::Hourglass)
        {
            for (int i = 0; i < 2; ++i)
            {
                rect (2, i == 0 ? 1 : 13, 12, 2, ink);
                rect (3, i == 0 ? 2 : 13, 10, 1, grey);
            }
            for (int y = 3; y <= 12; ++y)
            {
                const int inset = juce::jlimit (0, 3, juce::jmin (y - 4, 11 - y));
                rect (3 + inset, y, 10 - 2 * inset, 1, ink);
                rect (4 + inset, y, 8 - 2 * inset, 1, white);
            }
            rect (5, 5, 6, 1, gold); rect (6, 6, 4, 1, gold);
            rect (7, 7, 1, 4, gold); rect (6, 11, 4, 1, gold); rect (5, 12, 6, 1, gold);
        }
        else
        {
            rect (1, 1, 14, 11, ink); rect (2, 2, 12, 9, silver);
            rect (2, 2, 12, 1, white); rect (2, 3, 1, 8, white);
            rect (3, 3, 10, 7, ink); rect (4, 4, 8, 5, blue);
            rect (4, 4, 8, 1, juce::Colour (0xff73d2f5));
            rect (5, 5, 1, 1, white); rect (11, 10, 2, 1, juce::Colour (0xff018947));
            rect (5, 12, 6, 2, ink); rect (3, 13, 10, 2, ink);
            rect (6, 12, 4, 1, grey); rect (4, 13, 8, 1, silver);
        }
        return img;
    }
}

void EmojiAtlas::bakeThemedSlot (EmojiId id, Size size, const ThemeBakeParams& params)
{
    const int i = (int) id;
    const int s = (int) size;
    if (i < 0 || i >= (int) EmojiId::Count || s < 0 || s >= (int) Size::Count)
        return;

    if (themedReadyEpoch_[i][s].load (std::memory_order_acquire) == params.epoch)
        return;
    if (baseState_[i][s].load (std::memory_order_acquire) != 2)
        return;

    if (params.skin == PinkXP::SkinId::pinkXP || PinkXP::isMillenniumSkin (params.skin))
    {
        const int side = logicalSize (size) * 2 + 2;
        auto item = params.skin == PinkXP::SkinId::pinkXP
                  ? desktopObjectImage (id, side, params.midC)
                  : deviceObjectImage (params.skin, id, side, params.midC);
        if (item.isValid())
        {
            {
                const juce::ScopedLock sl (bakeLock_);
                if (themeEpoch_.load (std::memory_order_acquire) != params.epoch) return;
                themed_[i][s] = { std::move (item), params.epoch, true, true };
                themedReadyEpoch_[i][s].store (params.epoch, std::memory_order_release);
            }
            markGlSlotDirty (i, s, true, params.epoch);
            return;
        }
    }

    juce::Image src;
    {
        const juce::ScopedLock sl (bakeLock_);
        if (! entries_[i][s].ok || ! entries_[i][s].img.isValid())
            return;
        src = entries_[i][s].img;
    }

    const auto tint = [accent = params.midC] (juce::PixelARGB pixel)
    {
        // The atlas pixels are premultiplied. Give both colours the same alpha
        // so translucent glyph edges keep their original coverage and colour.
        constexpr auto weight = static_cast<juce::uint32> (256.0f * kEmojiPaletteTint + 0.5f);
        pixel.tween (accent.withAlpha (pixel.getAlpha()).getPixelARGB(), weight);
        return pixel;
    };

    const int w = src.getWidth(), h = src.getHeight();
    if (w <= 0 || h <= 0)
        return;

    juce::Image out (juce::Image::ARGB, w, h, true, juce::SoftwareImageType());
    {
        const juce::Image::BitmapData sd (src, juce::Image::BitmapData::readOnly);
        const juce::Image::BitmapData od (out, juce::Image::BitmapData::writeOnly);
        if (sd.pixelFormat == juce::Image::ARGB && sd.pixelStride == (int) sizeof (juce::PixelARGB)
            && od.pixelFormat == juce::Image::ARGB && od.pixelStride == (int) sizeof (juce::PixelARGB))
        {
            for (int y = 0; y < h; ++y)
            {
                const auto* sRow = reinterpret_cast<const juce::PixelARGB*> (sd.getLinePointer (y));
                auto*       dRow = reinterpret_cast<juce::PixelARGB*> (od.getLinePointer (y));
                for (int x = 0; x < w; ++x)
                {
                    if (sRow[x].getAlpha() == 0)
                        continue;
                    dRow[x] = tint (sRow[x]);
                }
            }
        }
        else
        {
            for (int y = 0; y < h; ++y)
            {
                for (int x = 0; x < w; ++x)
                {
                    const juce::Colour c = sd.getPixelColour (x, y);
                    if (c.getAlpha() == 0)
                        continue;
                    auto pixel = tint (c.getPixelARGB());
                    pixel.unpremultiply();
                    od.setPixelColour (x, y, juce::Colour (pixel));
                }
            }
        }
    }

    // 贴纸描边：可分离 1D 水平 + 垂直滑动窗口 Chebyshev (alpha > 128) 膨胀（与 2D 邻域 100% 比特级等价，快 ~15x）
    // Bake into the existing slot on the atlas worker. CPU rotation and the GL
    // sprite batch share the same lens, aspect ratio and hit area. No UI state here.
    if (params.liquid)
    {
        juce::Image lens (juce::Image::ARGB, w, h, true, juce::SoftwareImageType());
        {
            juce::Graphics g (lens);
            const float d = (float) juce::jmin (w, h);
            const float r = d * .46f;
            const float cx = .5f * (float) w, cy = .5f * (float) h;
            const auto orb = juce::Rectangle<float> (r * 2.f, r * 2.f).withCentre ({ cx, cy });
            const auto ice = params.caustic.interpolatedWith (juce::Colours::white, .66f);
            const auto deep = params.midC.interpolatedWith (juce::Colours::black, .59f);
            juce::ColourGradient water (ice.withAlpha (.18f), cx - r * .27f, cy - r * .24f,
                                        deep.withAlpha (.70f), cx + r, cy, true);
            water.addColour (.53, params.midC.withAlpha (.22f));
            water.addColour (.78, params.caustic.withAlpha (.54f));
            g.setGradientFill (water);
            g.fillEllipse (orb);
            g.drawImage (out, orb.reduced (d * .091f), juce::RectanglePlacement::centred);
            juce::ColourGradient rim (juce::Colours::white, cx - r * .7f, cy - r * .7f,
                                      ice, cx + r * .7f, cy + r * .7f, false);
            rim.addColour (.27, ice.withAlpha (.55f));
            rim.addColour (.51, deep.withAlpha (.85f));
            rim.addColour (.81, params.midC.withAlpha (.87f));
            g.setGradientFill (rim);
            g.drawEllipse (orb, juce::jmax (1.f, d * .047f));
            juce::Path glints;
            glints.addCentredArc (cx, cy, r * .82f, r * .82f, 0.f, -1.23f, -.18f, true);
            glints.addCentredArc (cx, cy, r * .86f, r * .86f, 0.f, 2.14f, 3.05f, true);
            g.setColour (juce::Colours::white.withAlpha (.86f));
            g.strokePath (glints, juce::PathStrokeType (juce::jmax (.85f, d * .055f),
                          juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        }
        {
            const juce::ScopedLock sl (bakeLock_);
            if (themeEpoch_.load (std::memory_order_acquire) != params.epoch) return;
            auto& t = themed_[i][s];
            t.epoch = params.epoch;
            t.baked = true;
            t.ok = true;
            t.img = std::move (lens);
            themedReadyEpoch_[i][s].store (params.epoch, std::memory_order_release);
        }
        markGlSlotDirty (i, s, true, params.epoch);
        return;
    }

    const int rad = juce::jmax (1, params.strokeRadius);
    const juce::Colour strokeCol = params.stroke.withAlpha ((juce::uint8) 220);
    const juce::PixelARGB strokePx = strokeCol.getPixelARGB();

    juce::Image strokeLayer (juce::Image::ARGB, w, h, true, juce::SoftwareImageType());
    {
        const juce::Image::BitmapData sd (out, juce::Image::BitmapData::readOnly);
        const juce::Image::BitmapData od (strokeLayer, juce::Image::BitmapData::writeOnly);

        std::vector<uint8_t> horizMask ((size_t) w * (size_t) h, 0u);
        for (int y = 0; y < h; ++y)
        {
            const auto* sRow = reinterpret_cast<const juce::PixelARGB*> (sd.getLinePointer (y));
            uint8_t*    mRow = horizMask.data() + (size_t) y * (size_t) w;
            int cnt = 0;
            const int initRight = juce::jmin (w - 1, rad);
            for (int nx = 0; nx <= initRight; ++nx)
                if (sRow[nx].getAlpha() > 128)
                    ++cnt;

            for (int x = 0; x < w; ++x)
            {
                mRow[x] = (cnt > 0) ? 1u : 0u;
                const int dropX = x - rad;
                if (dropX >= 0 && sRow[dropX].getAlpha() > 128)
                    --cnt;
                const int addX = x + rad + 1;
                if (addX < w && sRow[addX].getAlpha() > 128)
                    ++cnt;
            }
        }

        std::vector<int> colCnt ((size_t) w, 0);
        const int initBottom = juce::jmin (h - 1, rad);
        for (int ny = 0; ny <= initBottom; ++ny)
        {
            const uint8_t* mRow = horizMask.data() + (size_t) ny * (size_t) w;
            for (int x = 0; x < w; ++x)
                colCnt[(size_t) x] += (int) mRow[x];
        }

        for (int y = 0; y < h; ++y)
        {
            const auto* sRow = reinterpret_cast<const juce::PixelARGB*> (sd.getLinePointer (y));
            auto*       dRow = reinterpret_cast<juce::PixelARGB*> (od.getLinePointer (y));
            for (int x = 0; x < w; ++x)
            {
                if (sRow[x].getAlpha() > 128)
                    dRow[x] = sRow[x];
                else if (colCnt[(size_t) x] > 0)
                    dRow[x] = strokePx;
            }

            const int dropY = y - rad;
            if (dropY >= 0)
            {
                const uint8_t* mDrop = horizMask.data() + (size_t) dropY * (size_t) w;
                for (int x = 0; x < w; ++x)
                    colCnt[(size_t) x] -= (int) mDrop[x];
            }
            const int addY = y + rad + 1;
            if (addY < h)
            {
                const uint8_t* mAdd = horizMask.data() + (size_t) addY * (size_t) w;
                for (int x = 0; x < w; ++x)
                    colCnt[(size_t) x] += (int) mAdd[x];
            }
        }
    }

    if (themeEpoch_.load (std::memory_order_acquire) != params.epoch)
        return;

    {
        const juce::ScopedLock sl (bakeLock_);
        if (themeEpoch_.load (std::memory_order_acquire) != params.epoch)
            return;
        ThemedEntry& t = themed_[i][s];
        t.epoch = params.epoch;
        t.baked = true;
        t.ok    = true;
        t.img   = std::move (strokeLayer);
        themedReadyEpoch_[i][s].store (params.epoch, std::memory_order_release);
    }

    markGlSlotDirty (i, s, /*isThemed=*/ true, params.epoch);
}
