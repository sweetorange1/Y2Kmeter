#include "source/ui/modules/VirtuPetModule.h"
#include "source/i18n/Localisation.h"
#include "source/ui/PinkXPStyle.h"
#include "source/ui/SkinCraft.h"
#include "source/ui/HoverHelp.h"
#include "source/ui/WinWicImageLoader.h"

#include <cmath>
#include <random>

namespace
{
// v1.8.3：从任一 VirtuPet 面板查取父 workspace 的布局锁定态（与 ModulePanel.cpp 内
//   同名 helper 作用相同，但位于不同翻译单元，互不影响）。
bool isPanelLayoutLocked (const juce::Component& panel) noexcept
{
    if (auto* ws = dynamic_cast<const ModuleWorkspace*> (panel.getParentComponent()))
        return ws->isLayoutLocked();
    return false;
}

// 键控模式（绿幕 / 透明）下 Craft::drawPanelWell / drawBadgePill 会为普通仪表画布早退；
//   VirtuPet 悬停 HUD、对话气泡与确认弹窗属于显式交互 chrome，需按当前 SkinId（tokens.frameStyle）
//   忠实呈现对应视觉风格工艺（Pixel XP 0px 硬斜角 vs Modern 圆角微胶囊 vs Chrome/Glass/Neon/CRT）。
void drawKeyedPetCard (juce::Graphics& g,
                       juce::Rectangle<int> rect,
                       juce::Colour fill,
                       const PinkXP::SkinTokens& tokens)
{
    if (rect.isEmpty())
        return;

    juce::Graphics::ScopedSaveState ss (g);
    const bool isDark = PinkXP::face.getPerceivedBrightness() < 0.45f;

    switch (tokens.frameStyle)
    {
        case PinkXP::FrameStyle::pixelBevel:
            g.setColour (fill);
            g.fillRect (rect);
            g.setColour (PinkXP::shdw.withAlpha (isDark ? 0.62f : 0.48f));
            g.drawRect (rect, 1);
            if (rect.getWidth() >= 4 && rect.getHeight() >= 4)
            {
                g.setColour (PinkXP::hl.withAlpha (isDark ? 0.16f : 0.65f));
                g.fillRect (rect.getX() + 1, rect.getY() + 1, rect.getWidth() - 2, 1);
                g.fillRect (rect.getX() + 1, rect.getY() + 1, 1, rect.getHeight() - 2);
            }
            break;

        case PinkXP::FrameStyle::machinedChrome:
        {
            // 4-stop 拉丝金属面板折痕渐变 + 1px 暗 milled 边 + 1px 顶/左镜面铬沿
            juce::ColourGradient grad (fill.interpolatedWith (juce::Colours::white, isDark ? 0.14f : 0.24f),
                                       0.0f, (float) rect.getY(),
                                       fill.interpolatedWith (juce::Colours::black, isDark ? 0.12f : 0.08f),
                                       0.0f, (float) rect.getBottom(), false);
            grad.addColour (0.38, fill.interpolatedWith (juce::Colours::white, isDark ? 0.05f : 0.10f));
            grad.addColour (0.42, fill.interpolatedWith (juce::Colours::black, isDark ? 0.05f : 0.03f));
            g.setGradientFill (grad);
            g.fillRect (rect);
            g.setColour (PinkXP::dark.withAlpha (isDark ? 0.88f : 0.75f));
            g.drawRect (rect, 1);
            if (rect.getWidth() >= 4 && rect.getHeight() >= 4)
            {
                g.setColour (PinkXP::hl.interpolatedWith (juce::Colours::white, 0.48f)
                                       .withAlpha (isDark ? 0.28f : 0.72f));
                g.fillRect (rect.getX() + 1, rect.getY() + 1, rect.getWidth() - 2, 1);
                g.fillRect (rect.getX() + 1, rect.getY() + 1, 1, rect.getHeight() - 2);
            }
            break;
        }

        case PinkXP::FrameStyle::frostedGlass:
        {
            // Frosted Glass：6px 圆角晶透亚克力 + 顶部 40% 玻璃穹顶反光 + 1px 亮白顶沿
            const auto rf = rect.toFloat();
            const float rad = juce::jmin (tokens.cardRadius, juce::jmin (rf.getWidth(), rf.getHeight()) * 0.45f);
            g.setColour (fill);
            g.fillRoundedRectangle (rf, rad);
            if (rf.getHeight() >= 10.0f)
            {
                auto sheen = rf.reduced (1.5f);
                sheen.setHeight (sheen.getHeight() * 0.40f);
                juce::ColourGradient dome (juce::Colours::white.withAlpha (isDark ? 0.16f : 0.34f),
                                           0.0f, sheen.getY(),
                                           juce::Colours::white.withAlpha (0.02f),
                                           0.0f, sheen.getBottom(), false);
                g.setGradientFill (dome);
                g.fillRoundedRectangle (sheen, juce::jmax (1.0f, rad - 1.5f));
            }
            g.setColour (PinkXP::dark.withAlpha (isDark ? 0.40f : 0.32f));
            g.drawRoundedRectangle (rf.reduced (0.5f), rad, 1.0f);
            if (rect.getWidth() >= 10 && rect.getHeight() >= 8)
            {
                const int inset = juce::jmax (3, (int) std::round (rad * 0.60f));
                g.setColour (juce::Colours::white.withAlpha (isDark ? 0.30f : 0.72f));
                g.fillRect (rect.getX() + inset, rect.getY() + 1, juce::jmax (1, rect.getWidth() - inset * 2), 1);
            }
            break;
        }

        case PinkXP::FrameStyle::neonTube:
        {
            // Neon Cyber：2px 科技微角暗烟熏 HUD 面板 + 双通道发光霓虹管边 + 四角发光角标
            const auto rf = rect.toFloat();
            const float rad = juce::jmin (2.0f, juce::jmin (rf.getWidth(), rf.getHeight()) * 0.25f);
            g.setColour (fill);
            g.fillRoundedRectangle (rf, rad);
            g.setColour (PinkXP::sel.withAlpha (0.32f));
            g.drawRoundedRectangle (rf.reduced (0.5f), rad, 2.0f);
            g.setColour (PinkXP::sel.interpolatedWith (juce::Colours::white, 0.32f).withAlpha (0.88f));
            g.drawRoundedRectangle (rf.reduced (1.0f), juce::jmax (0.5f, rad - 0.5f), 1.0f);
            PinkXP::drawPixelCorners (g, rect.reduced (1),
                                      PinkXP::sel.interpolatedWith (juce::Colours::white, 0.52f), 4, 1);
            break;
        }

        case PinkXP::FrameStyle::crtPhosphor:
            // CRT Terminal：0px 锐利荧光终端卡片 + 1px 荧光边 + 微荧光内细线
            g.setColour (fill);
            g.fillRect (rect);
            g.setColour (PinkXP::sel.withAlpha (0.82f));
            g.drawRect (rect, 1);
            if (rect.getWidth() >= 6 && rect.getHeight() >= 6)
            {
                g.setColour (PinkXP::sel.withAlpha (0.20f));
                g.drawRect (rect.reduced (1), 1);
            }
            break;

        case PinkXP::FrameStyle::modernStudio:
        default:
        {
            const auto rf = rect.toFloat();
            const float rad = juce::jmin (tokens.cardRadius, juce::jmin (rf.getWidth(), rf.getHeight()) * 0.45f);
            g.setColour (fill);
            g.fillRoundedRectangle (rf, rad);
            g.setColour (PinkXP::skinHairlineOn (PinkXP::face, 0.20f));
            g.drawRoundedRectangle (rf.reduced (0.5f), rad, 1.0f);
            break;
        }
    }
}

void drawKeyedPetBadge (juce::Graphics& g,
                        juce::Rectangle<int> rect,
                        juce::Colour fill,
                        const PinkXP::SkinTokens& tokens)
{
    if (rect.isEmpty())
        return;

    juce::Graphics::ScopedSaveState ss (g);
    switch (tokens.frameStyle)
    {
        case PinkXP::FrameStyle::pixelBevel:
            g.setColour (fill);
            g.fillRect (rect);
            g.setColour (PinkXP::hl);
            g.fillRect (rect.getX(), rect.getY(), rect.getWidth(), 1);
            g.fillRect (rect.getX(), rect.getY(), 1, rect.getHeight());
            g.setColour (PinkXP::dark);
            g.fillRect (rect.getX(), rect.getBottom() - 1, rect.getWidth(), 1);
            g.fillRect (rect.getRight() - 1, rect.getY(), 1, rect.getHeight());
            break;

        case PinkXP::FrameStyle::machinedChrome:
        {
            // 拉丝铝 HNG/HP 迷你铭牌（4-stop 折痕渐变 + 1px 暗边 + 顶/左镜面铬光）
            const bool isDark = fill.getPerceivedBrightness() < 0.45f;
            juce::ColourGradient grad (fill.interpolatedWith (juce::Colours::white, isDark ? 0.18f : 0.28f),
                                       0.0f, (float) rect.getY(),
                                       fill.darker (0.14f),
                                       0.0f, (float) rect.getBottom(), false);
            grad.addColour (0.38, fill.interpolatedWith (juce::Colours::white, 0.08f));
            grad.addColour (0.42, fill);
            g.setGradientFill (grad);
            g.fillRect (rect);
            g.setColour (PinkXP::dark);
            g.drawRect (rect, 1);
            if (rect.getWidth() >= 4 && rect.getHeight() >= 4)
            {
                g.setColour (PinkXP::hl.interpolatedWith (juce::Colours::white, 0.50f)
                                       .withAlpha (isDark ? 0.36f : 0.78f));
                g.fillRect (rect.getX() + 1, rect.getY() + 1, rect.getWidth() - 2, 1);
                g.fillRect (rect.getX() + 1, rect.getY() + 1, 1, rect.getHeight() - 2);
            }
            break;
        }

        case PinkXP::FrameStyle::neonTube:
        {
            const auto rf = rect.toFloat();
            const float rad = juce::jmin (2.0f, rf.getHeight() * 0.30f);
            g.setColour (fill.interpolatedWith (juce::Colours::black, 0.22f));
            g.fillRoundedRectangle (rf, rad);
            g.setColour (PinkXP::sel.withAlpha (0.34f));
            g.drawRoundedRectangle (rf.reduced (0.5f), rad, 1.8f);
            g.setColour (PinkXP::sel.interpolatedWith (juce::Colours::white, 0.30f).withAlpha (0.86f));
            g.drawRoundedRectangle (rf.reduced (0.75f), juce::jmax (0.5f, rad - 0.5f), 0.9f);
            break;
        }

        case PinkXP::FrameStyle::crtPhosphor:
            g.setColour (fill);
            g.fillRect (rect);
            g.setColour (PinkXP::sel.withAlpha (0.84f));
            g.drawRect (rect, 1);
            break;

        case PinkXP::FrameStyle::frostedGlass:
        {
            const auto rf = rect.toFloat();
            const float rad = juce::jmin (tokens.badgeRadius, rf.getHeight() * 0.5f);
            g.setColour (fill);
            g.fillRoundedRectangle (rf, rad);
            if (rf.getHeight() >= 8.0f)
            {
                auto sheen = rf.reduced (1.0f);
                sheen.setHeight (sheen.getHeight() * 0.44f);
                g.setColour (juce::Colours::white.withAlpha (0.28f));
                g.fillRoundedRectangle (sheen, juce::jmax (1.0f, rad - 1.0f));
            }
            g.setColour (PinkXP::dark.withAlpha (0.34f));
            g.drawRoundedRectangle (rf.reduced (0.5f), rad, 1.0f);
            break;
        }

        case PinkXP::FrameStyle::modernStudio:
        default:
        {
            const auto rf = rect.toFloat();
            const float rad = juce::jmin (tokens.badgeRadius, rf.getHeight() * 0.5f);
            g.setColour (fill);
            g.fillRoundedRectangle (rf, rad);
            g.setColour (PinkXP::skinHairlineOn (fill, 0.22f));
            g.drawRoundedRectangle (rf.reduced (0.5f), rad, 1.0f);
            break;
        }
    }
}

void drawKeyedPetTrough (juce::Graphics& g,
                         juce::Rectangle<int> rect,
                         juce::Colour fill,
                         const PinkXP::SkinTokens& tokens,
                         bool isDarkFace)
{
    if (rect.isEmpty())
        return;

    juce::Graphics::ScopedSaveState ss (g);
    switch (tokens.frameStyle)
    {
        case PinkXP::FrameStyle::pixelBevel:
            g.setColour (fill);
            g.fillRect (rect);
            g.setColour (PinkXP::dark);
            g.fillRect (rect.getX(), rect.getY(), rect.getWidth(), 1);
            g.fillRect (rect.getX(), rect.getY(), 1, rect.getHeight());
            g.setColour (PinkXP::hl.withAlpha (0.75f));
            g.fillRect (rect.getX() + 1, rect.getBottom() - 1, rect.getWidth() - 1, 1);
            g.fillRect (rect.getRight() - 1, rect.getY() + 1, 1, rect.getHeight() - 1);
            break;

        case PinkXP::FrameStyle::machinedChrome:
            // CNC 机加工凹槽（1px 暗边 + 2px 顶内阴影 + 1px 底部微铬反光沿）
            g.setColour (fill);
            g.fillRect (rect);
            g.setColour (PinkXP::dark);
            g.drawRect (rect, 1);
            if (rect.getWidth() >= 4 && rect.getHeight() >= 5)
            {
                g.setColour (juce::Colours::black.withAlpha (0.34f));
                g.fillRect (rect.getX() + 1, rect.getY() + 1, rect.getWidth() - 2, 1);
                if (rect.getHeight() >= 7)
                {
                    g.setColour (juce::Colours::black.withAlpha (0.14f));
                    g.fillRect (rect.getX() + 1, rect.getY() + 2, rect.getWidth() - 2, 1);
                }
                g.setColour (PinkXP::hl.interpolatedWith (juce::Colours::white, 0.45f).withAlpha (0.45f));
                g.fillRect (rect.getX() + 1, rect.getBottom() - 2, rect.getWidth() - 2, 1);
            }
            break;

        case PinkXP::FrameStyle::neonTube:
        {
            const auto rf = rect.toFloat();
            const float rad = juce::jmin (2.0f, rf.getHeight() * 0.30f);
            g.setColour (fill);
            g.fillRoundedRectangle (rf, rad);
            g.setColour (PinkXP::sel.withAlpha (0.30f));
            g.drawRoundedRectangle (rf.reduced (0.5f), rad, 1.8f);
            g.setColour (PinkXP::sel.withAlpha (0.82f));
            g.drawRoundedRectangle (rf.reduced (0.75f), juce::jmax (0.5f, rad - 0.5f), 0.9f);
            break;
        }

        case PinkXP::FrameStyle::crtPhosphor:
            g.setColour (fill);
            g.fillRect (rect);
            g.setColour (PinkXP::sel.withAlpha (0.78f));
            g.drawRect (rect, 1);
            break;

        case PinkXP::FrameStyle::frostedGlass:
        {
            const auto rf = rect.toFloat();
            const float rad = juce::jmin (4.5f, rf.getHeight() * 0.5f);
            g.setColour (fill);
            g.fillRoundedRectangle (rf, rad);
            g.setColour (PinkXP::dark.withAlpha (0.36f));
            g.drawRoundedRectangle (rf.reduced (0.5f), rad, 1.0f);
            if (rect.getWidth() >= 8 && rect.getHeight() >= 6)
            {
                g.setColour (juce::Colours::white.withAlpha (isDarkFace ? 0.20f : 0.45f));
                g.fillRect (rect.getX() + 3, rect.getBottom() - 2, rect.getWidth() - 6, 1);
            }
            break;
        }

        case PinkXP::FrameStyle::modernStudio:
        default:
        {
            const auto rf = rect.toFloat();
            const float rad = juce::jmin (tokens.barCellRadius + 2.0f, rf.getHeight() * 0.5f);
            g.setColour (fill);
            g.fillRoundedRectangle (rf, rad);
            g.setColour (PinkXP::skinHairlineOn (fill, isDarkFace ? 0.20f : 0.22f));
            g.drawRoundedRectangle (rf.reduced (0.5f), rad, 1.0f);
            break;
        }
    }
}

static juce::File getVirtuPetUserDataBaseDir()
{
    auto appDataRoot = juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory);
#if JUCE_MAC
    const auto macSupport = appDataRoot.getChildFile ("Application Support").getChildFile ("Y2Kmeter");
    if (macSupport.isDirectory() || ! appDataRoot.getChildFile ("Y2Kmeter").isDirectory())
        return macSupport;
#endif
    return appDataRoot.getChildFile ("Y2Kmeter");
}

static juce::File probeVirtuPetSubdirAtRoot (const juce::File& base, const char* subdirName)
{
    if (! base.exists())
        return {};

    const juce::File candidates[] = {
        base.getChildFile ("assets").getChildFile ("VirtuPet").getChildFile (subdirName),
        base.getChildFile ("VirtuPet").getChildFile (subdirName),
        base.getChildFile ("Contents").getChildFile ("Resources").getChildFile ("assets").getChildFile ("VirtuPet").getChildFile (subdirName),
        base.getChildFile ("Contents").getChildFile ("Resources").getChildFile ("VirtuPet").getChildFile (subdirName)
    };

    for (const auto& c : candidates)
        if (c.isDirectory())
            return c;

    return {};
}

static juce::File probeVirtuPetZipAtRoot (const juce::File& base)
{
    if (! base.exists())
        return {};

    const juce::File candidates[] = {
        base.getChildFile ("assets").getChildFile ("virtupet_assets.zip"),
        base.getChildFile ("virtupet_assets.zip"),
        base.getChildFile ("Contents").getChildFile ("Resources").getChildFile ("assets").getChildFile ("virtupet_assets.zip"),
        base.getChildFile ("Contents").getChildFile ("Resources").getChildFile ("virtupet_assets.zip")
    };

    for (const auto& c : candidates)
        if (c.existsAsFile())
            return c;

    return {};
}

static juce::File findVirtuPetSubdirDirect (const char* subdirName)
{
    auto walkUp = [subdirName] (juce::File dir) -> juce::File
    {
        for (int i = 0; i < 10 && dir.exists(); ++i)
        {
            if (auto found = probeVirtuPetSubdirAtRoot (dir, subdirName); found.isDirectory())
                return found;
            const auto parent = dir.getParentDirectory();
            if (parent == dir)
                break;
            dir = parent;
        }
        return {};
    };

    if (auto f = walkUp (juce::File::getCurrentWorkingDirectory()); f.isDirectory())
        return f;

    const auto exeFile = juce::File::getSpecialLocation (juce::File::currentExecutableFile);
    if (auto f = walkUp (exeFile.isDirectory() ? exeFile : exeFile.getParentDirectory()); f.isDirectory())
        return f;

    const auto appFile = juce::File::getSpecialLocation (juce::File::currentApplicationFile);
    if (auto f = walkUp (appFile.isDirectory() ? appFile : appFile.getParentDirectory()); f.isDirectory())
        return f;

    const auto userAppData = juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory);
#if JUCE_MAC
    if (auto f = probeVirtuPetSubdirAtRoot (userAppData.getChildFile ("Application Support").getChildFile ("Y2Kmeter"), subdirName); f.isDirectory())
        return f;
#endif
    if (auto f = probeVirtuPetSubdirAtRoot (userAppData.getChildFile ("Y2Kmeter"), subdirName); f.isDirectory())
        return f;

#if JUCE_WINDOWS
    const auto progFiles = juce::File::getSpecialLocation (juce::File::globalApplicationsDirectory)
                               .getChildFile ("iisaacbeats.cn")
                               .getChildFile ("Y2Kmeter");
    if (auto f = probeVirtuPetSubdirAtRoot (progFiles, subdirName); f.isDirectory())
        return f;
#elif JUCE_MAC
    if (auto f = probeVirtuPetSubdirAtRoot (juce::File ("/Applications/Y2Kmeter.app"), subdirName); f.isDirectory())
        return f;
    if (auto f = probeVirtuPetSubdirAtRoot (juce::File ("/Library/Application Support/Y2Kmeter"), subdirName); f.isDirectory())
        return f;
#endif

    return {};
}

static void tryExtractVirtuPetAssetsZipOnce()
{
    static juce::CriticalSection sExtractLock;
    static bool sAttempted = false;
    const juce::ScopedLock sl (sExtractLock);
    if (sAttempted)
        return;
    sAttempted = true;

    auto walkUpZip = [] (juce::File dir) -> juce::File
    {
        for (int i = 0; i < 10 && dir.exists(); ++i)
        {
            if (auto z = probeVirtuPetZipAtRoot (dir); z.existsAsFile())
                return z;
            const auto parent = dir.getParentDirectory();
            if (parent == dir)
                break;
            dir = parent;
        }
        return {};
    };

    juce::File zipFile = walkUpZip (juce::File::getCurrentWorkingDirectory());
    if (! zipFile.existsAsFile())
    {
        const auto exeFile = juce::File::getSpecialLocation (juce::File::currentExecutableFile);
        zipFile = walkUpZip (exeFile.isDirectory() ? exeFile : exeFile.getParentDirectory());
    }
    if (! zipFile.existsAsFile())
    {
        const auto appFile = juce::File::getSpecialLocation (juce::File::currentApplicationFile);
        zipFile = walkUpZip (appFile.isDirectory() ? appFile : appFile.getParentDirectory());
    }
    if (! zipFile.existsAsFile())
        zipFile = probeVirtuPetZipAtRoot (getVirtuPetUserDataBaseDir());
#if JUCE_WINDOWS
    if (! zipFile.existsAsFile())
    {
        const auto progFiles = juce::File::getSpecialLocation (juce::File::globalApplicationsDirectory)
                                   .getChildFile ("iisaacbeats.cn")
                                   .getChildFile ("Y2Kmeter");
        zipFile = probeVirtuPetZipAtRoot (progFiles);
    }
#elif JUCE_MAC
    if (! zipFile.existsAsFile())
        zipFile = probeVirtuPetZipAtRoot (juce::File ("/Applications/Y2Kmeter.app"));
#endif

    if (! zipFile.existsAsFile())
        return;

    juce::ZipFile zip (zipFile);
    if (zip.getNumEntries() <= 0)
        return;

    bool hasVirtuPetTopFolder = false;
    for (int i = 0; i < juce::jmin (8, zip.getNumEntries()); ++i)
    {
        if (const auto* entry = zip.getEntry (i))
        {
            const auto fn = entry->filename.replaceCharacter ('\\', '/');
            if (fn.startsWithIgnoreCase ("VirtuPet/"))
            {
                hasVirtuPetTopFolder = true;
                break;
            }
        }
    }

    const auto y2kUserDir = getVirtuPetUserDataBaseDir();
    const auto extractDest = hasVirtuPetTopFolder ? y2kUserDir : y2kUserDir.getChildFile ("VirtuPet");
    extractDest.createDirectory();
    (void) zip.uncompressTo (extractDest, true);
}

static juce::File findVirtuPetSubdir (const char* subdirName)
{
    if (auto f = findVirtuPetSubdirDirect (subdirName); f.isDirectory())
        return f;

    tryExtractVirtuPetAssetsZipOnce();
    return findVirtuPetSubdirDirect (subdirName);
}

juce::File findVirtuPetAssetsRoot()
{
    return findVirtuPetSubdir ("role_cut_by_xlsx_40x40");
}

juce::File findVirtuPetMirrorAssetsRoot()
{
    return findVirtuPetSubdir ("role_cut_by_xlsx_40x40_fan");
}

juce::File findVirtuPetRolePngDir()
{
    return findVirtuPetSubdir ("role");
}

juce::File findVirtuPetEggAssetsDir()
{
    return findVirtuPetSubdir ("egg_38x38");
}

bool loadRandomEggFrames (juce::Array<juce::Image>& outEggFrames, int& outStyleId)
{
    outEggFrames.clearQuick();
    outStyleId = 1;

    const auto eggDir = findVirtuPetEggAssetsDir();
    if (! eggDir.isDirectory())
        return false;

    constexpr int styleCount = 8;
    constexpr int frameCount = 4;
    juce::Array<int> styleOrder;
    for (int i = 1; i <= styleCount; ++i)
        styleOrder.add (i);

    for (int i = styleOrder.size() - 1; i > 0; --i)
    {
        const int j = juce::Random::getSystemRandom().nextInt (i + 1);
        styleOrder.swap (i, j);
    }

    for (const int styleId : styleOrder)
    {
        juce::Array<juce::Image> candidateFrames;
        bool validStyle = true;

        for (int frame = 1; frame <= frameCount; ++frame)
        {
            const int seq = (styleId - 1) * frameCount + (frame - 1);
            const auto fileName = juce::String::formatted ("egg_%03d_%d_%d.png", seq, styleId, frame);
            const auto image = y2k::winwic::decodeFileSafe (eggDir.getChildFile (fileName));
            if (image.isNull())
            {
                validStyle = false;
                break;
            }

            candidateFrames.add (image);
        }

        if (validStyle && candidateFrames.size() >= frameCount)
        {
            outEggFrames = candidateFrames;
            outStyleId = styleId;
            return true;
        }
    }

    return false;
}

bool loadRoleFramesFromDirectory (const juce::File& roleDir,
                                  const juce::File& mirrorRootDir,
                                  std::array<juce::Array<juce::Image>, 33>& animFrames,
                                  std::array<juce::Array<juce::Image>, 33>& animFramesRight,
                                  juce::Array<int>& availableAnimIds)
{
    if (! roleDir.isDirectory())
        return false;

    for (auto& arr : animFrames)
        arr.clearQuick();
    for (auto& arr : animFramesRight)
        arr.clearQuick();
    availableAnimIds.clearQuick();

    auto appendFramesFromDir = [] (const juce::File& dir,
                                   bool forceRight,
                                   std::array<juce::Array<juce::Image>, 33>& outLeft,
                                   std::array<juce::Array<juce::Image>, 33>& outRight)
    {
        if (! dir.isDirectory())
            return;

        juce::Array<juce::File> pngFiles;
        dir.findChildFiles (pngFiles, juce::File::findFiles, false, "*.png");
        juce::File::NaturalFileComparator naturalSorter (false);
        pngFiles.sort (naturalSorter);

        auto isRightDirToken = [] (const juce::String& tok) noexcept
        {
            const auto t = tok.toLowerCase();
            return t == "r" || t == "right" || t == "mirror"
                || t == "mirrored" || t == "flip" || t == "flipped";
        };

        for (const auto& pf : pngFiles)
        {
            auto src = y2k::winwic::decodeFileSafe (pf);
            if (src.isNull())
                continue;

            const auto stem = pf.getFileNameWithoutExtension();
            juce::StringArray tokens;
            tokens.addTokens (stem, "_", "");
            if (tokens.size() < 4)
                continue;

            bool isRightVariant = forceRight;
            if (! forceRight)
            {
                for (const auto& tok : tokens)
                {
                    if (isRightDirToken (tok))
                    {
                        isRightVariant = true;
                        break;
                    }
                }
            }

            int effectiveTokenCount = tokens.size();
            if (effectiveTokenCount >= 5 && isRightDirToken (tokens[effectiveTokenCount - 1]))
                --effectiveTokenCount;

            const int animId = tokens[effectiveTokenCount - 2].getIntValue();
            if (animId < 1 || animId > 33)
                continue;

            if (isRightVariant)
                outRight[(size_t) (animId - 1)].add (src);
            else
                outLeft[(size_t) (animId - 1)].add (src);
        }
    };

    appendFramesFromDir (roleDir, false, animFrames, animFramesRight);

    if (mirrorRootDir.isDirectory())
    {
        const auto mirrorRoleDir = mirrorRootDir.getChildFile (roleDir.getFileName());
        appendFramesFromDir (mirrorRoleDir, true, animFrames, animFramesRight);
    }

    for (int i = 0; i < 33; ++i)
        if (animFrames[(size_t) i].size() > 0 || animFramesRight[(size_t) i].size() > 0)
            availableAnimIds.addIfNotAlreadyThere (i + 1);

    return ! availableAnimIds.isEmpty();
}

    thread_local bool sDeferInitialVirtuPetRoleLoad = false;

    void drawMiniPixelHeart (juce::Graphics& g, int hx, int hy, juce::Colour heartCol)
    {
        g.setColour (heartCol);
        g.fillRect (hx + 1, hy,     1, 1);
        g.fillRect (hx + 3, hy,     1, 1);
        g.fillRect (hx,     hy + 1, 5, 1);
        g.fillRect (hx,     hy + 2, 5, 1);
        g.fillRect (hx + 1, hy + 3, 3, 1);
        g.fillRect (hx + 2, hy + 4, 1, 1);
    }

    // Lv.9 满级徽章内的 5x4 像素小皇冠
    void drawMiniPixelCrown (juce::Graphics& g, int cx, int cy, juce::Colour crownCol)
    {
        g.setColour (crownCol);
        g.fillRect (cx,     cy,     1, 3);
        g.fillRect (cx + 2, cy,     1, 3);
        g.fillRect (cx + 4, cy,     1, 3);
        g.fillRect (cx,     cy + 2, 5, 2);
        g.setColour (juce::Colour (0xffff4d94));
        g.fillRect (cx + 2, cy + 2, 1, 1);
    }

    // 窄尺寸 (<96px) 15x15 紧凑投喂按钮内的 9x9 像素树果图标
    void drawCompactBerryIcon (juce::Graphics& g, int cx, int cy)
    {
        const int lx = cx - 4;
        const int ty = cy - 4;

        // 深色像素描边
        g.setColour (juce::Colour (0xff2b1628));
        g.fillRect (lx + 3, ty,     3, 2);
        g.fillRect (lx + 2, ty + 2, 5, 1);
        g.fillRect (lx + 1, ty + 3, 7, 4);
        g.fillRect (lx + 2, ty + 7, 5, 1);
        g.fillRect (lx + 3, ty + 8, 3, 1);

        // 翠绿叶蒂
        g.setColour (juce::Colour (0xff4ce07a));
        g.fillRect (lx + 3, ty + 1, 3, 1);
        g.fillRect (lx + 4, ty,     1, 1);

        // 莓果主体与阴影
        g.setColour (juce::Colour (0xffff3868));
        g.fillRect (lx + 2, ty + 3, 5, 4);
        g.fillRect (lx + 3, ty + 7, 3, 1);
        g.setColour (juce::Colour (0xffff6da8));
        g.fillRect (lx + 2, ty + 3, 3, 2);

        // 高光与果籽点
        g.setColour (juce::Colours::white);
        g.fillRect (lx + 3, ty + 3, 1, 1);
        g.setColour (juce::Colour (0xffffefc2));
        g.fillRect (lx + 5, ty + 5, 1, 1);
    }
} // namespace

VirtuPetModule::ScopedDeferInitialRoleLoad::ScopedDeferInitialRoleLoad() noexcept
    : prev (sDeferInitialVirtuPetRoleLoad)
{
    sDeferInitialVirtuPetRoleLoad = true;
}

VirtuPetModule::ScopedDeferInitialRoleLoad::~ScopedDeferInitialRoleLoad() noexcept
{
    sDeferInitialVirtuPetRoleLoad = prev;
}

VirtuPetModule::VirtuPetModule (bool deferInitialRoleLoad)
    : ModulePanel (ModuleType::virtuPet)
{
    setDefaultSize (128, 128);
    setMinSize (minW, minH);

    // Toybox：整块排除（点击语义已被占用，§6.1）
    getProperties().set ("toy.optOut", true);

    // ---- 拖影 / focus 残留 修复（最终版）----
    //
    // 本模块 paint() 有大量非完整覆盖的区域（playArea 空白、focus rect 外的
    // 非聚焦帧、精灵透明通道）—— 必须声明为 non-opaque，让 JUCE 在每次
    // dirty repaint 时安排父组件（ModuleWorkspace）先重绘相同区域的底色（
    // content.withAlpha(0.70f) 透出桌面），再把本组件 paint 叠上来。
    //
    // 但 JUCE 的 repaint(localRect) 对 non-opaque 子组件并不会自动追质到根，
    // 当父组件也 non-opaque（ModuleWorkspace 本身就是）时，旧像素仍会留在
    // 缓冲中。解决方式：所有从本类发起的重绘均通过 repaintSelfAndParent()
    // 统一送出，其内部同时 getParentComponent()->repaint(parentRect) + repaint(rect)，
    // 来确保底色真的被重新绘制。
    //
    // 注：这会覆盖 ModulePanel 构造器默认的 setOpaque(true)。
    setOpaque (false);

    currentPatrolAction = PatrolAction::lookLeftSlow;
    patrolActionTicksRemaining = 0;
    patrolCooldownTicksRemaining = patrolCycleTicks;
    patrolLockedAnimId = 0;
    patrolFaceLeft = true;
    patrolActionMoveDir = 0.0f;
    patrolActionSpeedPxPerTick = 0.0f;

    showSpeechBubble = false;
    jumpFightActive = false;

    if (! deferInitialRoleLoad && ! sDeferInitialVirtuPetRoleLoad)
        loadRandomRoleAnimations();

    currentVisualHz = getTargetVisualHzForMode (motionMode);
    currentTickDtSec = 1.0f / (float) juce::jmax (1, currentVisualHz);
    startTimerHz (currentVisualHz);
}

VirtuPetModule::~VirtuPetModule()
{
    stopTimer();
}

void VirtuPetModule::setFocusVisual (bool shouldFocus)

{
    if (focused == shouldFocus)
        return;

    focused = shouldFocus;
    if (! focused)
    {
        deleteBtnHovered = false;
        deleteBtnPressed = false;
        feedBtnHovered = false;
        feedBtnPressed = false;
        dismissConfirmOverlay();
        if (dragMode == DragMode::none)
            setMouseCursor (juce::MouseCursor::NormalCursor);
    }
    else if (motionMode == MotionMode::egg && eggTapCount == 0 && ! eggHintShownOnHover_)
    {
        eggHintShownOnHover_ = true;
        if (interactiveBubbleTicks <= 0)
            triggerEggHatchHintBubble();
    }

    repaintSelfAndParent();
}

void VirtuPetModule::paint (juce::Graphics& g)

{
    const auto& tokens = PinkXP::getSkinTokens();
    const bool hideChromaChrome = PinkXP::isChromaKeySkin() && ! PinkXP::isChromaRevealed (*this);
    auto bounds = getLocalBounds();

    if (! hideChromaChrome)
    {
        auto hud = getHudBounds();
        auto barRow = hud.removeFromTop (juce::jmin (16, hud.getHeight()));
        if (focused)
        {
            // 聚焦态右侧保留 [×] 删除按钮空间、左侧避开聚焦边框，避免与 HP 条重叠
            barRow.removeFromLeft (2);
            barRow.removeFromRight (deleteButtonSize + 4);
        }

        const int halfHudW = barRow.getWidth() / 2;
        auto hungerBounds = barRow.withWidth (halfHudW).reduced (2, 2);
        auto healthBounds = barRow.withTrimmedLeft (halfHudW).reduced (2, 2);

        drawPixelBar (g, hungerBounds, hunger / 100.0f, juce::Colour (0xfff39c3d), "HNG");
        drawPixelBar (g, healthBounds, health / 100.0f, juce::Colour (0xff5bd48a), "HP");
    }

    bounds.removeFromTop (juce::jmin (hudHeight, bounds.getHeight()));

    const auto frame = getCurrentFrame();
    if (frame.isNull())
    {
        g.setColour (PinkXP::ink.withAlpha (0.7f));
        g.setFont (PinkXP::getFont (10.0f, juce::Font::bold));
        g.drawText (y2k::tr ("VirtuPet"), bounds.removeFromTop (18), juce::Justification::centred, false);

        g.setColour (PinkXP::ink.withAlpha (0.55f));
        g.setFont (PinkXP::getFont (9.0f));
        g.drawFittedText (y2k::tr ("assets/VirtuPet not found"), bounds.reduced (4), juce::Justification::centred, 2);
    }
    else
    {
        const int spriteScale = getPetSpriteScale();
        const auto sz = getScaledFrameSize (frame);
        const float stageFloorYf = getStageFloorYForHeight (sz.y);
        const int stageBottomY = (int) std::round (stageFloorYf) + sz.y;

        // 反馈修复（外网 #2）：绘制坐标与脏区计算（getPetVisualBoundsFor）统一
        // 使用 floor 取整，避免 round/floor 混用在动画帧切换时产生 1px 脏区错位，
        // 旧帧边缘未被清干净而残留成细黑线。
        const int wobbleDx = (eggWobbleTicks > 0) ? (((eggWobbleTicks / 2) % 2 == 0) ? -2 : 2) : 0;
        const int wobbleDy = (eggWobbleTicks > 6) ? -2 : 0;
        const int x = (int) std::floor (petPos.x) + wobbleDx;
        const int y = (int) std::floor (petPos.y) + wobbleDy;

        // 高框 (>= 180px) 居中舞台地平线与脚底像素落影，消除顶部大片空白悬空感
        if (getHeight() >= 180 && ! hideChromaChrome && ! PinkXP::isGreenScreenBackdrop())
        {
            const int lineLeft  = 10;
            const int lineRight = juce::jmax (lineLeft, getWidth() - 10);
            g.setColour (PinkXP::ink.withAlpha (0.16f));
            for (int gx = lineLeft; gx < lineRight; gx += 7)
                g.fillRect (gx, stageBottomY, juce::jmin (4, lineRight - gx), 1);

            if (motionMode != MotionMode::carried)
            {
                const int shadowW = juce::jmax (16, (sz.x * 56) / 100);
                const int shadowX = x + sz.x / 2 - shadowW / 2;
                g.setColour (juce::Colours::black.withAlpha (0.20f));
                g.fillRect (shadowX + 2, stageBottomY - 1, juce::jmax (4, shadowW - 4), 2);
                g.fillRect (shadowX,     stageBottomY,     shadowW, 1);
            }
        }

        const bool shouldMirrorPatrol = (motionMode == MotionMode::patrol)
                                     && patrolMirrorX
                                     && ! hasRightVariantFrames (currentAnimId);
        const bool shouldMirrorEating = (motionMode == MotionMode::eating)
                                     && eatingMirrorX
                                     && ! hasRightVariantFrames (currentAnimId);
        const bool shouldMirrorFeed   = (feedPhase == FeedPhase::chasing || feedPhase == FeedPhase::munching)
                                     && feedMirrorX
                                     && ! hasRightVariantFrames (currentAnimId);
        {
            juce::Graphics::ScopedSaveState spriteSs (g);
            g.setOpacity (1.0f);
            g.setImageResamplingQuality (juce::Graphics::lowResamplingQuality);

            if (shouldMirrorPatrol || shouldMirrorEating || shouldMirrorFeed)
            {
                const auto t = juce::AffineTransform::scale (-(float) spriteScale, (float) spriteScale)
                                   .translated ((float) (x + sz.x), (float) y);
                g.drawImageTransformed (frame, t, false);
            }
            else if (spriteScale <= 1)
            {
                g.drawImageAt (frame, x, y);
            }
            else
            {
                g.drawImage (frame, x, y, sz.x, sz.y, 0, 0, frame.getWidth(), frame.getHeight());
            }
        }

        // ---- 绘制掉落的 Y2K 像素零食 ----
        const auto favKind = getFavoriteSnackKind();
        for (const auto& snack : activeSnacks)
        {
            const int bobY = snack.landed ? (((snack.idleTick / 6) % 2 == 0) ? 0 : -1) : 0;
            const int sx = (int) std::floor (snack.x - 6.0f);
            const int sy = (int) std::floor (snack.y) + bobY;
            if (! PinkXP::isGreenScreenBackdrop())
            {
                const int floorShadowY = juce::jmin (getHeight() - 3, stageBottomY - 2);
                g.setColour (juce::Colours::black.withAlpha (snack.landed ? 0.24f : 0.14f));
                g.fillRect (sx + 2, juce::jmin (floorShadowY, sy + 12), 8, 2);
            }
            drawPixelSnack (g, snack.kind, sx, sy);

            // 最爱零食微闪金星提示
            if (snack.kind == favKind && ((snack.idleTick / 5) % 2 == 0))
            {
                g.setColour (juce::Colour (0xffffdf4d));
                g.fillRect (sx + 11, sy - 1, 1, 3);
                g.fillRect (sx + 10, sy,     3, 1);
            }
        }

        // ---- 绘制爱心 / 星星 / 饼干碎像素粒子 ----
        for (const auto& part : activeParticles)
            drawFeedParticle (g, part);

        const bool hasInteractiveSpeech = (interactiveBubbleTicks > 0
                                           && interactiveBubbleText.isNotEmpty()
                                           && motionMode != MotionMode::carried);
        const bool hasIdleSpeech = (! hasInteractiveSpeech
                                    && motionMode == MotionMode::patrol
                                    && showSpeechBubble
                                    && currentSpeechText.isNotEmpty());
        if (hasInteractiveSpeech || hasIdleSpeech)
        {
            const juce::String shownSpeech = hasInteractiveSpeech ? interactiveBubbleText
                                                                  : y2k::tr (currentSpeechText);
            const auto bubbleFont = PinkXP::getFont (8.5f, juce::Font::plain);
            const int bubblePaddingX = 6;
            const int bubblePaddingY = 3;
            const int bubbleMinW = 36;
            const int bubbleMaxW = juce::jmax (bubbleMinW, getWidth() - 6);
            const int maxTextW = juce::jmax (16, bubbleMaxW - bubblePaddingX * 2);
            const int singleLineW = juce::jmax (16, (int) std::ceil (PinkXP::SymbolGlyphs::getTextWidth (shownSpeech, bubbleFont)) + 2);
            const int textW = juce::jlimit (16, maxTextW, singleLineW);

            const auto bubbleFill = PinkXP::isGreenScreenBackdrop() ? PinkXP::content : PinkXP::content.withAlpha (0.95f);
            const auto bubbleInk  = PinkXP::readableInkOn (bubbleFill);

            juce::AttributedString bubbleText;
            bubbleText.setJustification (juce::Justification::centred);
            bubbleText.setWordWrap (juce::AttributedString::WordWrap::byWord);
            PinkXP::SymbolGlyphs::appendRuns (bubbleText, shownSpeech, bubbleFont, bubbleInk);

            juce::TextLayout textLayout;
            textLayout.createLayout (bubbleText, (float) textW);

            const int textH = juce::jmax ((int) std::ceil (bubbleFont.getHeight()), (int) std::ceil (textLayout.getHeight()));
            const int bubbleW = juce::jlimit (bubbleMinW, bubbleMaxW, textW + bubblePaddingX * 2);
            const int bubbleH = juce::jmax (14, textH + bubblePaddingY * 2);

            auto bubble = juce::Rectangle<int> ((int) x + sz.x / 2 - bubbleW / 2,
                                                (int) y - bubbleH - 4,
                                                bubbleW,
                                                bubbleH);

            bubble = bubble.withX (juce::jlimit (0, juce::jmax (0, getWidth() - bubble.getWidth()), bubble.getX()));
            bubble = bubble.withY (juce::jlimit (0, juce::jmax (0, getHeight() - bubble.getHeight()), bubble.getY()));

            const int tailX = juce::jlimit (bubble.getX() + 5,
                                            juce::jmax (bubble.getX() + 5, bubble.getRight() - 6),
                                            x + sz.x / 2);
            const bool drawTail = (bubble.getBottom() + 3 <= y) && (bubble.getWidth() >= 18);

            if (tokens.frameStyle == PinkXP::FrameStyle::pixelBevel)
            {
                // Pixel XP：0px 复古像素漫画对话框（2px 硬像素框 + 阶梯像素尾，零圆角）
                if (! PinkXP::isGreenScreenBackdrop())
                {
                    g.setColour (PinkXP::dark.withAlpha (0.28f));
                    g.fillRect (bubble.translated (2, 2));
                }

                g.setColour (bubbleFill);
                g.fillRect (bubble);

                // 2px 硬边框
                g.setColour (PinkXP::dark);
                g.fillRect (bubble.getX(), bubble.getY(), bubble.getWidth(), 2);
                g.fillRect (bubble.getX(), bubble.getBottom() - 2, bubble.getWidth(), 2);
                g.fillRect (bubble.getX(), bubble.getY(), 2, bubble.getHeight());
                g.fillRect (bubble.getRight() - 2, bubble.getY(), 2, bubble.getHeight());

                // 内层 1px 复古高光
                if (bubble.getWidth() >= 8 && bubble.getHeight() >= 8)
                {
                    g.setColour (PinkXP::hl.withAlpha (0.80f));
                    g.fillRect (bubble.getX() + 2, bubble.getY() + 2, bubble.getWidth() - 4, 1);
                    g.fillRect (bubble.getX() + 2, bubble.getY() + 2, 1, bubble.getHeight() - 4);
                }

                // 阶梯像素对话尾
                if (drawTail)
                {
                    const int ty = bubble.getBottom() - 2;
                    g.setColour (bubbleFill);
                    g.fillRect (tailX - 2, ty,     4, 2);
                    g.fillRect (tailX - 1, ty + 2, 3, 1);
                    g.fillRect (tailX,     ty + 3, 2, 1);

                    g.setColour (PinkXP::dark);
                    g.fillRect (tailX - 3, ty,     1, 2);
                    g.fillRect (tailX + 2, ty,     1, 2);
                    g.fillRect (tailX - 2, ty + 2, 1, 1);
                    g.fillRect (tailX + 2, ty + 2, 1, 1);
                    g.fillRect (tailX - 1, ty + 3, 1, 1);
                    g.fillRect (tailX + 2, ty + 3, 1, 1);
                    g.fillRect (tailX,     ty + 4, 2, 1);
                }
            }
            else if (tokens.frameStyle == PinkXP::FrameStyle::crtPhosphor)
            {
                // CRT Terminal：0px 复古荧光终端对话框 + 轻扫描线 + 阶梯像素尾
                g.setColour (bubbleFill);
                g.fillRect (bubble);
                if (! PinkXP::isGreenScreenBackdrop())
                {
                    g.setColour (juce::Colours::black.withAlpha (0.10f));
                    for (int py = bubble.getY() + 2; py < bubble.getBottom() - 1; py += 2)
                        g.fillRect (bubble.getX() + 1, py, bubble.getWidth() - 2, 1);
                }
                g.setColour (PinkXP::sel);
                g.drawRect (bubble, 1);
                if (drawTail)
                {
                    const int ty = bubble.getBottom() - 1;
                    g.setColour (bubbleFill);
                    g.fillRect (tailX - 2, ty,     4, 1);
                    g.fillRect (tailX - 1, ty + 1, 3, 1);
                    g.fillRect (tailX,     ty + 2, 2, 1);
                    g.setColour (PinkXP::sel);
                    g.fillRect (tailX - 3, ty,     1, 1);
                    g.fillRect (tailX + 2, ty,     1, 1);
                    g.fillRect (tailX - 2, ty + 1, 1, 1);
                    g.fillRect (tailX + 2, ty + 1, 1, 1);
                    g.fillRect (tailX - 1, ty + 2, 1, 1);
                    g.fillRect (tailX + 1, ty + 2, 1, 1);
                    g.fillRect (tailX,     ty + 3, 2, 1);
                }
            }
            else if (tokens.frameStyle == PinkXP::FrameStyle::neonTube)
            {
                // Neon Cyber：深色烟熏赛博 HUD 对话盒（双通道霓虹边 + 发光四角支架 + 霓虹对话尾）
                const auto neonBubbleFill = (bubbleFill.getPerceivedBrightness() < 0.45f)
                                              ? bubbleFill.interpolatedWith (juce::Colours::black, 0.22f)
                                              : bubbleFill;
                if (tokens.isChromaKey)
                    drawKeyedPetCard (g, bubble, neonBubbleFill, tokens);
                else
                    PinkXP::Craft::drawPanelWell (g, bubble, neonBubbleFill, PinkXP::WellKind::card);
                PinkXP::drawPixelCorners (g, bubble,
                                          PinkXP::sel.interpolatedWith (juce::Colours::white, 0.55f), 4, 1);
                if (drawTail)
                {
                    juce::Path tail;
                    tail.startNewSubPath ((float) (tailX - 3), (float) (bubble.getBottom() - 1));
                    tail.lineTo          ((float) (tailX + 3), (float) (bubble.getBottom() - 1));
                    tail.lineTo          ((float) tailX,       (float) (bubble.getBottom() + 3));
                    tail.closeSubPath();
                    g.setColour (neonBubbleFill);
                    g.fillPath (tail);
                    g.setColour (PinkXP::sel.interpolatedWith (juce::Colours::white, 0.35f).withAlpha (0.92f));
                    g.drawLine ((float) (tailX - 3), (float) (bubble.getBottom() - 1),
                                (float) tailX,       (float) (bubble.getBottom() + 3), 1.0f);
                    g.drawLine ((float) (tailX + 3), (float) (bubble.getBottom() - 1),
                                (float) tailX,       (float) (bubble.getBottom() + 3), 1.0f);
                }
            }
            else if (tokens.frameStyle == PinkXP::FrameStyle::machinedChrome)
            {
                // Millennium Chrome：金属斜角复古未来风对话盒（微投影 + 4-stop 拉丝金属底 + 亮铬斜角沿 + 金属对话尾）
                if (! PinkXP::isGreenScreenBackdrop())
                {
                    g.setColour (juce::Colours::black.withAlpha (0.18f));
                    g.fillRect (bubble.translated (1, 2));
                }

                if (tokens.isChromaKey)
                    drawKeyedPetCard (g, bubble, bubbleFill, tokens);
                else
                    PinkXP::Craft::drawPanelWell (g, bubble, bubbleFill, PinkXP::WellKind::card);

                // 顶部 1px 亮铬高光条 + 底部 1px 金属微刻线
                if (bubble.getWidth() >= 6 && bubble.getHeight() >= 6)
                {
                    const bool isDarkBubble = bubbleFill.getPerceivedBrightness() < 0.45f;
                    g.setColour (PinkXP::hl.interpolatedWith (juce::Colours::white, 0.52f)
                                           .withAlpha (isDarkBubble ? 0.34f : 0.78f));
                    g.fillRect (bubble.getX() + 1, bubble.getY() + 1, bubble.getWidth() - 2, 1);
                    g.setColour (PinkXP::sel.withAlpha (0.75f));
                    g.fillRect (bubble.getX() + 1, bubble.getY() + 1, 3, 1);
                    g.fillRect (bubble.getRight() - 4, bubble.getY() + 1, 3, 1);
                }

                if (drawTail)
                {
                    juce::Path tail;
                    tail.startNewSubPath ((float) (tailX - 3), (float) (bubble.getBottom() - 1));
                    tail.lineTo          ((float) (tailX + 3), (float) (bubble.getBottom() - 1));
                    tail.lineTo          ((float) tailX,       (float) (bubble.getBottom() + 3));
                    tail.closeSubPath();
                    g.setColour (bubbleFill);
                    g.fillPath (tail);
                    g.setColour (PinkXP::hl.interpolatedWith (juce::Colours::white, 0.50f).withAlpha (0.65f));
                    g.drawLine ((float) (tailX - 2), (float) (bubble.getBottom() - 1),
                                (float) tailX,       (float) (bubble.getBottom() + 2), 1.0f);
                    g.setColour (PinkXP::dark.withAlpha (0.82f));
                    g.drawLine ((float) (tailX - 3), (float) (bubble.getBottom() - 1),
                                (float) tailX,       (float) (bubble.getBottom() + 3), 1.0f);
                    g.drawLine ((float) (tailX + 3), (float) (bubble.getBottom() - 1),
                                (float) tailX,       (float) (bubble.getBottom() + 3), 1.0f);
                }
            }
            else
            {
                // Modern / Frosted Glass：遵循 tokens.cardRadius 的干净圆角气泡
                const auto rf   = bubble.toFloat();
                const float rad = juce::jmin (tokens.cardRadius, rf.getHeight() * 0.45f);
                const auto borderCol = (tokens.frameStyle == PinkXP::FrameStyle::frostedGlass)
                                           ? PinkXP::dark.withAlpha (0.34f)
                                           : PinkXP::skinHairlineOn (bubbleFill, 0.24f);

                if (! PinkXP::isGreenScreenBackdrop())
                {
                    // 极克制的演播室微浮影（仅非绿幕，避免抠像杂边）
                    g.setColour (juce::Colours::black.withAlpha (0.09f));
                    g.fillRoundedRectangle (rf.translated (0.0f, 1.5f).expanded (0.5f), rad + 0.5f);
                }

                g.setColour (bubbleFill);
                g.fillRoundedRectangle (rf, rad);

                if (tokens.frameStyle == PinkXP::FrameStyle::frostedGlass && rf.getHeight() >= 10.0f)
                {
                    auto sheen = rf.reduced (1.5f);
                    sheen.setHeight (sheen.getHeight() * 0.42f);
                    juce::ColourGradient dome (juce::Colours::white.withAlpha (0.34f), 0.0f, sheen.getY(),
                                               juce::Colours::white.withAlpha (0.04f), 0.0f, sheen.getBottom(), false);
                    g.setGradientFill (dome);
                    g.fillRoundedRectangle (sheen, juce::jmax (1.0f, rad - 1.5f));
                    if (bubble.getWidth() >= 10)
                    {
                        g.setColour (juce::Colours::white.withAlpha (0.72f));
                        g.fillRect (bubble.getX() + 3, bubble.getY() + 1, bubble.getWidth() - 6, 1);
                    }
                }

                g.setColour (borderCol);
                g.drawRoundedRectangle (rf.reduced (0.5f), rad, 1.0f);

                if (drawTail)
                {
                    juce::Path tail;
                    tail.startNewSubPath ((float) (tailX - 3), rf.getBottom() - 1.5f);
                    tail.lineTo          ((float) (tailX + 3), rf.getBottom() - 1.5f);
                    tail.lineTo          ((float) tailX,       rf.getBottom() + 3.0f);
                    tail.closeSubPath();
                    g.setColour (bubbleFill);
                    g.fillPath (tail);
                    g.setColour (borderCol);
                    g.drawLine ((float) (tailX - 3), rf.getBottom() - 0.5f,
                                (float) tailX,       rf.getBottom() + 3.0f, 1.0f);
                    g.drawLine ((float) (tailX + 3), rf.getBottom() - 0.5f,
                                (float) tailX,       rf.getBottom() + 3.0f, 1.0f);
                }
            }

            textLayout.draw (g, bubble.reduced (bubblePaddingX, bubblePaddingY).toFloat());
        }

    }


    if (focused && ! hideChromaChrome)
    {
        auto focusBounds = getFocusBounds();
        switch (tokens.frameStyle)
        {
            case PinkXP::FrameStyle::pixelBevel:
                g.setColour (PinkXP::pink300.withAlpha (0.95f));
                g.drawRect (focusBounds, 1);
                PinkXP::drawPixelCorners (g, focusBounds, PinkXP::sel, 6, 2);
                break;

            case PinkXP::FrameStyle::machinedChrome:
                // CNC 金属瞄准聚焦框（暗 milled 外框 + 镜面内框 + 四角 4px 主题精密角标）
                g.setColour (PinkXP::dark.withAlpha (0.88f));
                g.drawRect (focusBounds, 1);
                g.setColour (PinkXP::hl.interpolatedWith (juce::Colours::white, 0.50f).withAlpha (0.72f));
                g.drawRect (focusBounds.reduced (1), 1);
                PinkXP::drawPixelCorners (g, focusBounds, PinkXP::sel, 5, 1);
                break;

            case PinkXP::FrameStyle::frostedGlass:
            {
                const auto ff = focusBounds.toFloat();
                const float rad = juce::jmin (tokens.cardRadius, 6.0f);
                g.setColour (PinkXP::sel.withAlpha (0.30f));
                g.drawRoundedRectangle (ff.expanded (0.5f), rad + 0.5f, 2.0f);
                g.setColour (PinkXP::sel.withAlpha (0.85f));
                g.drawRoundedRectangle (ff.reduced (0.5f), rad, 1.5f);
                g.setColour (juce::Colours::white.withAlpha (0.62f));
                g.drawRoundedRectangle (ff.reduced (1.5f), juce::jmax (1.0f, rad - 1.0f), 1.0f);
                break;
            }

            case PinkXP::FrameStyle::neonTube:
                g.setColour (PinkXP::sel.withAlpha (0.34f));
                g.drawRect (focusBounds, 2);
                g.setColour (PinkXP::sel.interpolatedWith (juce::Colours::white, 0.48f));
                g.drawRect (focusBounds.reduced (1), 1);
                PinkXP::drawPixelCorners (g, focusBounds,
                                          PinkXP::sel.interpolatedWith (juce::Colours::white, 0.65f), 6, 1);
                break;

            case PinkXP::FrameStyle::crtPhosphor:
                g.setColour (PinkXP::sel.withAlpha (0.88f));
                g.drawRect (focusBounds, 1);
                PinkXP::drawPixelCorners (g, focusBounds, PinkXP::sel, 5, 1);
                break;

            case PinkXP::FrameStyle::modernStudio:
            default:
                g.setColour (PinkXP::sel.withAlpha (0.85f));
                g.drawRoundedRectangle (focusBounds.toFloat().reduced (0.5f),
                                        juce::jmin (tokens.cardRadius, 5.0f), 1.25f);
                break;
        }

        auto del = getDeleteButtonBounds();
        const bool smoothDel = (! tokens.pixelSnapped && tokens.controlRadius > 0.5f);
        const bool craftDel  = (tokens.frameStyle == PinkXP::FrameStyle::machinedChrome
                                || tokens.frameStyle == PinkXP::FrameStyle::frostedGlass
                                || tokens.frameStyle == PinkXP::FrameStyle::neonTube
                                || tokens.frameStyle == PinkXP::FrameStyle::crtPhosphor);
        const auto delState = deleteBtnPressed ? PinkXP::ControlState::pressed
                            : deleteBtnHovered ? PinkXP::ControlState::hover
                                               : PinkXP::ControlState::normal;
        const auto delFill  = (tokens.frameStyle == PinkXP::FrameStyle::crtPhosphor && (deleteBtnPressed || deleteBtnHovered))
                                ? PinkXP::sel
                            : ((tokens.frameStyle == PinkXP::FrameStyle::frostedGlass
                                || tokens.frameStyle == PinkXP::FrameStyle::neonTube) && deleteBtnPressed)
                                ? PinkXP::sel
                            : deleteBtnPressed ? PinkXP::pink100
                            : (deleteBtnHovered && ! smoothDel && ! craftDel) ? PinkXP::pink200
                                                                              : PinkXP::btnFace;
        PinkXP::Craft::drawControlChrome (g, del, delFill, delState);

        auto txt = del;
        if (deleteBtnPressed) txt.translate (1, 1);
        PinkXP::SymbolGlyphs::drawIconGlyph (g, "x", txt, 11.0f,
                                             PinkXP::readableInkOn (delFill), -1, -1);

        // 聚焦态左侧 [FEED / 投喂] 迷你像素按钮（窄框 <96px 下自动切换为 15x15 树果图标按钮）
        auto feedRc = getFeedButtonBounds();
        if (! feedRc.isEmpty())
        {
            const auto feedState = feedBtnPressed ? PinkXP::ControlState::pressed
                                 : feedBtnHovered ? PinkXP::ControlState::hover
                                                  : PinkXP::ControlState::normal;
            const auto feedFill  = (tokens.frameStyle == PinkXP::FrameStyle::crtPhosphor && (feedBtnPressed || feedBtnHovered))
                                    ? PinkXP::sel
                                 : feedBtnPressed ? PinkXP::pink100
                                 : (feedBtnHovered && ! smoothDel && ! craftDel) ? PinkXP::pink200
                                                                                 : PinkXP::btnFace;
            PinkXP::Craft::drawControlChrome (g, feedRc, feedFill, feedState);

            if (feedRc.getWidth() <= 20)
            {
                auto berryBox = feedRc;
                if (feedBtnPressed) berryBox.translate (1, 1);
                drawCompactBerryIcon (g, berryBox.getCentreX(), berryBox.getCentreY());
            }
            else
            {
                auto innerFeed = feedRc.reduced (3, 1);
                if (feedBtnPressed) innerFeed.translate (1, 1);

                const int hx = innerFeed.getX() + 1;
                const int hy = innerFeed.getCentreY() - 2;
                const auto heartCol = (feedFill == PinkXP::sel)
                                        ? PinkXP::readableInkOn (feedFill)
                                        : juce::Colour (0xffff4d94);
                drawMiniPixelHeart (g, hx, hy, heartCol);

                auto labelRc = innerFeed.withTrimmedLeft (7);
                const auto feedFont = PinkXP::fitFontToHeight (PinkXP::getFont (8.0f, juce::Font::bold),
                                                               (float) juce::jmax (1, labelRc.getHeight()));
                g.setColour (PinkXP::readableInkOn (feedFill));
                PinkXP::SymbolGlyphs::drawText (g, y2k::tr ("FEED"), labelRc,
                                                juce::Justification::centred, feedFont);
            }
        }

        // 好感等级徽章 [Lv.1 ♥ .. Lv.9 👑]
        auto intimacyRc = getIntimacyBadgeBounds();
        if (! intimacyRc.isEmpty())
        {
            const int lv = getIntimacyLevel();
            const bool isDarkFace = PinkXP::face.getPerceivedBrightness() < 0.45f;
            const auto badgeFill = (tokens.frameStyle == PinkXP::FrameStyle::modernStudio)
                                       ? (isDarkFace ? PinkXP::face.interpolatedWith (juce::Colours::white, 0.10f)
                                                     : PinkXP::content)
                                       : PinkXP::btnFace;
            if (tokens.isChromaKey)
                drawKeyedPetBadge (g, intimacyRc, badgeFill, tokens);
            else
                PinkXP::Craft::drawBadgePill (g, intimacyRc, badgeFill);

            auto innerLv = intimacyRc.reduced (3, 1);
            const auto lvInk = PinkXP::readableInkOn (badgeFill);
            const int hx = innerLv.getRight() - 6;
            const int hy = innerLv.getCentreY() - 2;
            if (lv >= 9)
            {
                drawMiniPixelCrown (g, hx, hy, juce::Colour (0xffffcf33));
            }
            else
            {
                const auto heartCol = (badgeFill == PinkXP::sel) ? lvInk
                                    : (lv >= 7)                  ? juce::Colour (0xffffb830)
                                    : (lv >= 5)                  ? juce::Colour (0xffff2e88)
                                                                 : juce::Colour (0xffff4d94);
                drawMiniPixelHeart (g, hx, hy, heartCol);
            }

            auto lvTextRc = innerLv.withTrimmedRight (8);
            const auto lvFont = PinkXP::fitFontToHeight (PinkXP::getFont (7.8f, juce::Font::bold),
                                                         (float) juce::jmax (1, lvTextRc.getHeight()));
            g.setColour (lvInk);
            PinkXP::SymbolGlyphs::drawText (g, "Lv." + juce::String (lv),
                                            lvTextRc, juce::Justification::centred, lvFont);
        }

        // 聚焦时显示宠物名字（自动避开 [FEED]、[Lv.X ♥] 与 [×]）
        if (roleName.isNotEmpty())
        {
            juce::Rectangle<int> nameArea;
            auto just = juce::Justification::centred;

            if (! intimacyRc.isEmpty() && intimacyRc.getY() >= 34)
            {
                const int nameLeft  = focusBounds.getX() + 4;
                const int nameRight = intimacyRc.getX() - 4;
                if (nameRight - nameLeft >= 24)
                {
                    nameArea = { nameLeft, intimacyRc.getY(), nameRight - nameLeft, intimacyRc.getHeight() };
                    just = juce::Justification::centredLeft;
                }
            }
            else
            {
                const int nameLeft = ! feedRc.isEmpty() ? (feedRc.getRight() + 4)
                                                        : (focusBounds.getX() + 4);
                const int nameRight = ! intimacyRc.isEmpty() ? (intimacyRc.getX() - 4)
                                                             : (del.getX() - 3);
                if (nameRight - nameLeft >= 24)
                    nameArea = { nameLeft, 19, nameRight - nameLeft, 15 };
            }

            if (! nameArea.isEmpty())
            {
                g.setColour (PinkXP::readableInkOn (PinkXP::content));
                g.setFont (PinkXP::getFont (9.0f, juce::Font::bold));
                g.drawFittedText (y2k::tr (roleName), nameArea, just, 1);
            }
        }
    }

    // 删除确认对话框已迁移到 VirtuPetConfirmOverlay（workspace 层级渲染，
    // 不受模块边界裁剪），见 showConfirmOverlay()。
}

void VirtuPetModule::resized()
{
    const auto now = getLocalBounds();

    const bool grewByHeightOnly = (! lastLocalBounds.isEmpty())
                               && (now.getHeight() > lastLocalBounds.getHeight());

    const bool isVerticalResizeDragging = (dragMode == DragMode::resize)
                                       && (resizeEdge == Edge::bottom || resizeEdge == Edge::bottomRight);

    const auto frame = getCurrentFrame();
    if (frame.isNull())
    {
        lastLocalBounds = now;
        return;
    }

    const auto playArea = now.withTrimmedTop (juce::jmin (hudHeight, now.getHeight()));
    const auto sz = getScaledFrameSize (frame);
    const float minX = 0.0f;
    const float maxX = (float) juce::jmax (0, playArea.getWidth() - sz.x);
    const float floorY = getStageFloorYForHeight (sz.y);
    const float halfW = (float) sz.x * 0.5f;
    const float anchorMin = juce::jmin (halfW, (float) playArea.getWidth() - halfW);
    const float anchorMax = juce::jmax (halfW, (float) playArea.getWidth() - halfW);

    if (! hasPetPosition)
    {
        petGroundAnchorX = juce::jlimit (anchorMin, anchorMax, (anchorMin + anchorMax) * 0.5f);
        petPos.x = juce::jlimit (minX, maxX, petGroundAnchorX - halfW);
        petPos.y = floorY;
        jumpFightBaseY = floorY;
        bondActionBaseY = floorY;
        hasPetPosition = true;
    }

    else
    {
        // carried 拖拽期间不在此修改 petPos——mouseDrag 已全权接管，
        // 避免与 setTopLeftPosition 触发的异步重绘产生竞态闪烁。
        if (motionMode == MotionMode::carried)
        {
            lastLocalBounds = now;
            return;
        }

        petGroundAnchorX = juce::jlimit (anchorMin, anchorMax, petGroundAnchorX);

        petPos.x = juce::jlimit (minX, maxX, petGroundAnchorX - halfW);
        petPos.y = juce::jlimit (0.0f, floorY, petPos.y);

        if (motionMode != MotionMode::falling && motionMode != MotionMode::startledIntro)
        {
            petPos.y = floorY;
            jumpFightBaseY = floorY;
            bondActionBaseY = floorY;
        }
    }

    if (motionMode == MotionMode::egg || motionMode == MotionMode::hatching)
    {
        petGroundAnchorX = juce::jlimit (anchorMin, anchorMax, (anchorMin + anchorMax) * 0.5f);
        petPos.x = juce::jlimit (minX, maxX, petGroundAnchorX - halfW);
        petPos.y = floorY;
    }

    if (isVerticalResizeDragging
        && grewByHeightOnly
        && motionMode != MotionMode::egg
        && motionMode != MotionMode::hatching
        // ---- 修复"拖动高度时动画卡住" ----
        //
        // 原问题：用户持续向下拖动 resize 时，每一次 mouseDrag 都会 setBounds →
        //        resized 被调用。若此处无下面三项保护，则每个 drag tick 都会
        //        switchMotionMode(startledIntro)。
        //        · 第一次拖动时 motionMode 是 patrol → 切到 startledIntro，合理。
        //        · startledIntro 播完会自动过渡到 falling；但若此时用户仍在拖动、
        //          高度又一次增大，resized 再次触发，旧逻辑没有排除 falling，
        //          于是 switchMotionMode 从 falling 切回 startledIntro →
        //          forceAnimation(startled, restartFrame=true) → currentFrameIdx=0。
        //        · 同理，刚切到 landingFall 又会被打回 startledIntro。
        //        · 动画帧节律是 1 秒 1 帧（animFrameIntervalSec=1.0f），若每次 drag
        //          tick（最密集 60Hz）都重置 currentFrameIdx，则角色**永远卡在
        //          startledIntro 的第 0 帧**无法前进 → 视觉上"卡住"。
        //
        // 修复：仅当 motionMode **不在**瞬时状态链（startledIntro/falling/landingFall）
        //       时才触发一次 startledIntro。这样：
        //         · 初次拖动：patrol → startledIntro（正常触发）
        //         · 后续持续拖动：已在 startledIntro/falling/landingFall → 不再打断
        //         · 播完 landingFall 后若仍在拖动且高度又变大 → patrol 结束后再次
        //           触发 startledIntro，形成"每一轮摔倒结束才再摔一次"的合理节奏
        && motionMode != MotionMode::startledIntro
        && motionMode != MotionMode::falling
        && motionMode != MotionMode::landingFall
        && hasAnimation ((int) PetAnim::startled))
    {
        idleTicksRemaining = 0;
        switchMotionMode (MotionMode::startledIntro);
    }

    lastLocalBounds = now;
}

void VirtuPetModule::mouseMove (const juce::MouseEvent& e)
{
    if (motionMode == MotionMode::egg && eggTapCount == 0 && ! eggHintShownOnHover_)
    {
        eggHintShownOnHover_ = true;
        if (interactiveBubbleTicks <= 0)
            triggerEggHatchHintBubble();
    }

    if (! focused)
    {
        updateCursorFor (Edge::none);
        return;
    }

    // 锁定态：不展示 resize 光标，也不展示删除按钮 hover，但允许投喂按钮 hover。
    const bool locked = isPanelLayoutLocked (*this);

    const bool hoveredFeed = getFeedButtonBounds().contains (e.getPosition());
    if (hoveredFeed != feedBtnHovered)
    {
        feedBtnHovered = hoveredFeed;
        repaintSelfAndParent (getFeedButtonBounds());
    }

    const bool hoveredDel = (! locked) && getDeleteButtonBounds().contains (e.getPosition());
    if (hoveredDel != deleteBtnHovered)
    {
        deleteBtnHovered = hoveredDel;
        repaintSelfAndParent (getDeleteButtonBounds());
    }

    if (hoveredFeed)
    {
        setMouseCursor (juce::MouseCursor::PointingHandCursor);
        return;
    }

    if (locked)
    {
        setMouseCursor (juce::MouseCursor::NormalCursor);
        return;
    }

    if (! hoveredDel)
        updateCursorFor (detectEdge (e.getPosition()));
    else
        setMouseCursor (juce::MouseCursor::NormalCursor);

}

void VirtuPetModule::mouseExit (const juce::MouseEvent& e)
{
    juce::ignoreUnused (e);
    deleteBtnHovered = false;
    feedBtnHovered = false;
    if (dragMode == DragMode::none)
        setMouseCursor (juce::MouseCursor::NormalCursor);
    repaintSelfAndParent (getDeleteButtonBounds().getUnion (getFeedButtonBounds()));
}

void VirtuPetModule::mouseDown (const juce::MouseEvent& e)
{
    // 右键 → 打开小宠快捷菜单（投喂 / 表演好感绝活 / 工作区菜单 / 移除）
    if (e.mods.isPopupMenu())
    {
        showContextPopupMenu (e.getPosition());
        return;
    }

    const bool wasAlreadyFocused = focused;

    // ★ carried 闪烁修复：使用 toFront(false) 改变 z-order 但不触发重绘。
    // 后续 setFocusVisual(true) → repaintSelfAndParent() 统一处理视觉刷新。
    toFront (false);
    if (onBroughtToFront)
        onBroughtToFront (*this);

    setFocusVisual (true);

    const auto pos = e.getPosition();

    // 仅当聚焦前按钮已可见时才按按钮语义捕获按下（未聚焦首次点击直接走画布互动/拖拽）
    if (wasAlreadyFocused && getFeedButtonBounds().contains (pos))
    {
        feedBtnPressed = true;
        repaintSelfAndParent (getFeedButtonBounds());
        return;
    }

    // 布局锁定态：删除 / resize / move 均不启动，但仍支持点击投喂互动。
    if (isPanelLayoutLocked (*this))
    {
        triggerInteractiveFeedOrPat (pos, false);
        return;
    }

    if (wasAlreadyFocused && getDeleteButtonBounds().contains (pos))
    {
        deleteBtnPressed = true;
        repaintSelfAndParent (getDeleteButtonBounds());
        return;
    }

    const auto edge = detectEdge (pos);

    if (edge != Edge::none)
    {
        dragMode = DragMode::resize;
        resizeEdge = edge;
        dragMovedBeyondThreshold = true;
        dragStartMouse = e.getEventRelativeTo (getParentComponent()).getPosition();
        dragStartBounds = getBounds();
        return;
    }

    dragMode = DragMode::move;
    dragMovedBeyondThreshold = false;
    dragStartMouse = e.getEventRelativeTo (getParentComponent()).getPosition();
    dragStartBounds = getBounds();

    repaintSelfAndParent();
}

void VirtuPetModule::mouseDrag (const juce::MouseEvent& e)
{
    if (dragMode == DragMode::none)
        return;

    const auto mouseInParent = e.getEventRelativeTo (getParentComponent()).getPosition();
    const auto delta = mouseInParent - dragStartMouse;

    if (dragMode == DragMode::move)
    {
        constexpr float kCarriedTriggerDistPx = 4.0f;
        if (! dragMovedBeyondThreshold)
        {
            if (delta.getDistanceFromOrigin() < kCarriedTriggerDistPx)
                return;

            dragMovedBeyondThreshold = true;
            feedPhase = FeedPhase::none;
            setMouseCursor (juce::MouseCursor::DraggingHandCursor);
        }

        auto newTopLeft = dragStartBounds.getTopLeft() + delta;

        if (auto* parent = getParentComponent())
        {
            const int maxX = juce::jmax (0, parent->getWidth()  - getWidth());
            const int maxY = juce::jmax (0, parent->getHeight() - getHeight());
            newTopLeft.x = juce::jlimit (0, maxX, newTopLeft.x);
            newTopLeft.y = juce::jlimit (0, maxY, newTopLeft.y);
        }

        // ------- carried 状态触发与同步（在 setTopLeftPosition 之前完成）-------
        if (motionMode != MotionMode::carried
            && motionMode != MotionMode::egg
            && motionMode != MotionMode::hatching)
        {
            carriedPetWsX = (float) dragStartBounds.getX() + petPos.x;
            carriedPetWsY = (float) dragStartBounds.getY() + petPos.y;
            carriedDragSuppressRepaint = true;
            switchMotionMode (MotionMode::carried);
        }

        if (motionMode == MotionMode::carried)
        {
            const auto cf = getCurrentFrame();
            if (! cf.isNull())
            {
                const auto cfSz = getScaledFrameSize (cf);
                // 用 newTopLeft（将生效的坐标）预计算，而非 getX()/getY()（当前坐标）
                const float desiredX = carriedPetWsX - (float) newTopLeft.x;
                const float desiredY = carriedPetWsY - (float) newTopLeft.y;

                const auto area = getLocalBounds();
                const auto playArea = area.withTrimmedTop (juce::jmin (hudHeight, area.getHeight()));
                const float cfHalfW = (float) cfSz.x * 0.5f;
                const float cfFloorY = getStageFloorYForHeight (cfSz.y);

                const float pMinX = 0.0f;
                const float pMinY = (float) playArea.getY();  // HUD 下边界，宠物不可进入 HUD 区
                const float pMaxX = (float) juce::jmax (0, playArea.getWidth() - cfSz.x);
                petPos.x = juce::jlimit (pMinX, pMaxX, desiredX);
                petPos.y = juce::jlimit (pMinY, cfFloorY, desiredY);

                // 夹持后同步锚点，避免反向拖动时粘滞在边界
                carriedPetWsX = (float) newTopLeft.x + petPos.x;
                carriedPetWsY = (float) newTopLeft.y + petPos.y;
                petGroundAnchorX = petPos.x + cfHalfW;
            }
        }

        setTopLeftPosition (newTopLeft);  // petPos 已就绪 → 重绘使用正确坐标
    }
    else
    {
        auto newBounds = dragStartBounds;

        if (resizeEdge == Edge::right || resizeEdge == Edge::bottomRight)
            newBounds.setWidth (juce::jmax (minW, dragStartBounds.getWidth() + delta.x));
        if (resizeEdge == Edge::bottom || resizeEdge == Edge::bottomRight)
            newBounds.setHeight (juce::jmax (minH, dragStartBounds.getHeight() + delta.y));

        if (auto* parent = getParentComponent())
        {
            newBounds.setWidth  (juce::jmin (newBounds.getWidth(),  parent->getWidth()  - newBounds.getX()));
            newBounds.setHeight (juce::jmin (newBounds.getHeight(), parent->getHeight() - newBounds.getY()));
        }

        setBounds (newBounds);
    }

    if (onBoundsDragging)
        onBoundsDragging (*this);
}

void VirtuPetModule::mouseUp (const juce::MouseEvent& e)
{
    if (feedBtnPressed)
    {
        feedBtnPressed = false;
        const bool stillOnFeed = getFeedButtonBounds().contains (e.getPosition());
        repaintSelfAndParent (getFeedButtonBounds());

        if (stillOnFeed)
            triggerInteractiveFeedOrPat (e.getPosition(), true);
        return;
    }

    if (deleteBtnPressed)
    {
        deleteBtnPressed = false;
        const bool stillOnDel = getDeleteButtonBounds().contains (e.getPosition());
        repaintSelfAndParent (getDeleteButtonBounds());

        if (stillOnDel && onCloseClicked)
        {
            showConfirmOverlay();
        }
        return;
    }

    if (dragMode != DragMode::none)
    {
        const bool wasClickWithoutDrag = (dragMode == DragMode::move && ! dragMovedBeyondThreshold);
        const bool didTransformBounds  = (dragMode == DragMode::resize || dragMovedBeyondThreshold);

        // 拖动松手：若正处于 carried 状态 → 宠物触发物理跌落
        if (motionMode == MotionMode::carried)
        {
            carriedDragSuppressRepaint = false;

            const auto frozenPos = petPos;
            fallVelocityPxPerTick = 0.0f;
            switchMotionMode (MotionMode::falling);
            petPos = frozenPos;
            petGroundAnchorX = petPos.x + (float) getScaledFrameSize (getCurrentFrame()).x * 0.5f;

            hasQueuedPetDirty = false;   // 丢弃 switchMotionMode 积累的 dirty bounds
            repaintSelfAndParent();      // 全量重绘，确保 petPos 正确
        }

        dragMode = DragMode::none;
        resizeEdge = Edge::none;
        dragMovedBeyondThreshold = false;
        setMouseCursor (juce::MouseCursor::NormalCursor);

        if (didTransformBounds && onBoundsChangedByUser)
            onBoundsChangedByUser (*this);

        if (wasClickWithoutDrag)
            triggerInteractiveFeedOrPat (e.getPosition(), false);
    }
}

void VirtuPetModule::setOfflineDeterministicClock (bool enabled)
{
    if (enabled)
    {
        offlineDeterministicClock_ = true;
        offlineClockInitialized_   = false;
        offlineLastSimTimeSec_     = 0.0;
        offlineTickAccumSec_       = 0.0;
        stopTimer();
        currentVisualHz  = ticksPerSecond;
        currentTickDtSec = 1.0f / (float) ticksPerSecond;
    }
    else
    {
        offlineDeterministicClock_ = false;
        offlineClockInitialized_   = false;
        offlineLastSimTimeSec_     = 0.0;
        offlineTickAccumSec_       = 0.0;
        currentVisualHz  = getTargetVisualHzForMode (motionMode);
        currentTickDtSec = 1.0f / (float) juce::jmax (1, currentVisualHz);
        startTimerHz (currentVisualHz);
    }
}

void VirtuPetModule::advanceOfflineTimeTo (double simTimeSeconds)
{
    if (! offlineDeterministicClock_)
        setOfflineDeterministicClock (true);

    double deltaSec = 0.0;
    if (! offlineClockInitialized_)
    {
        offlineClockInitialized_ = true;
        if (simTimeSeconds > 0.0 && simTimeSeconds <= 0.5)
            deltaSec = simTimeSeconds;
        offlineLastSimTimeSec_ = simTimeSeconds;
    }
    else
    {
        deltaSec = simTimeSeconds - offlineLastSimTimeSec_;
        offlineLastSimTimeSec_ = simTimeSeconds;
        if (deltaSec < 0.0)
        {
            offlineTickAccumSec_ = 0.0;
            deltaSec = 0.0;
        }
    }

    deltaSec = juce::jmin (deltaSec, 2.0);
    offlineTickAccumSec_ += deltaSec;

    constexpr double kFixedTickSec = 1.0 / (double) ticksPerSecond;
    currentVisualHz  = ticksPerSecond;
    currentTickDtSec = (float) kFixedTickSec;

    int steppedTicks = 0;
    while (offlineTickAccumSec_ + 1.0e-9 >= kFixedTickSec && steppedTicks < 60)
    {
        offlineTickAccumSec_ -= kFixedTickSec;
        if (offlineTickAccumSec_ < 0.0)
            offlineTickAccumSec_ = 0.0;
        stepSimulationTick();
        ++steppedTicks;
    }
}

void VirtuPetModule::timerCallback()
{
    if (! offlineDeterministicClock_)
    {
        const int targetHz = getTargetVisualHzForMode (evaluateAutoMotionMode());

        if (targetHz != currentVisualHz)
        {
            currentVisualHz = targetHz;
            currentTickDtSec = 1.0f / (float) juce::jmax (1, currentVisualHz);
            startTimerHz (currentVisualHz);

            if (currentVisualHz >= ticksPerSecond)
                flushVisualRepaintQueue (true);
        }
    }
    else
    {
        currentVisualHz  = ticksPerSecond;
        currentTickDtSec = 1.0f / (float) ticksPerSecond;
    }

    stepSimulationTick();
}

void VirtuPetModule::stepSimulationTick()
{
    const auto prevInteractiveDirty = getInteractiveOverlayVisualBounds();
    const bool hadInteractiveFx = hasActiveFeedInteraction() || ! prevInteractiveDirty.isEmpty();

    updateNeeds();

    switchMotionMode (evaluateAutoMotionMode());

    stepWander();
    stepInteractiveFeeding();

    frameAccumSec += currentTickDtSec;
    const float animFrameIntervalSec = (feedPhase == FeedPhase::chasing || feedPhase == FeedPhase::munching)
                                           ? 0.35f
                                       : (motionMode == MotionMode::patrol && isBondSignatureAction (currentPatrolAction))
                                           ? 0.42f
                                           : 1.0f;
    if (frameAccumSec >= animFrameIntervalSec)
    {
        frameAccumSec = std::fmod (frameAccumSec, animFrameIntervalSec);
        stepOneFrame();
    }

    const auto nextInteractiveDirty = getInteractiveOverlayVisualBounds();
    if (hadInteractiveFx || hasActiveFeedInteraction() || ! nextInteractiveDirty.isEmpty())
    {
        enqueuePetDirtyRepaint (prevInteractiveDirty.getUnion (nextInteractiveDirty)
                                                    .getUnion (lastInteractiveDirtyBounds));
        lastInteractiveDirtyBounds = nextInteractiveDirty;
    }

    flushVisualRepaintQueue (offlineDeterministicClock_);
}

bool VirtuPetModule::loadRandomRoleAnimations()
{
    for (auto& arr : animFrames)
        arr.clearQuick();
    for (auto& arr : animFramesRight)
        arr.clearQuick();
    availableAnimIds.clearQuick();

    currentAnimId = 1;
    currentFrameIdx = 0;
    hasPetPosition = false;
    showSpeechBubble = false;
    currentSpeechText.clear();
    jumpFightActive = false;
    jumpFightTick = 0;
    bondActionTick = 0;
    bondActionTotalTicks = 0;

    const bool hasEggFrames = loadRandomEggFrames (eggFrames, eggStyleId);

    const auto root = findVirtuPetAssetsRoot();
    const auto mirrorRoot = findVirtuPetMirrorAssetsRoot();

    if (root.isDirectory())

    {
        juce::Array<juce::File> roleDirs;
        root.findChildFiles (roleDirs, juce::File::findDirectories, false);
        if (! roleDirs.isEmpty())
        {
            auto chosenRoleDir = roleDirs.getReference (
                juce::Random::getSystemRandom().nextInt (roleDirs.size()));

            if (loadRoleFramesFromDirectory (chosenRoleDir, mirrorRoot, animFrames, animFramesRight, availableAnimIds))

            {
                roleName = chosenRoleDir.getFileName();
                eggTapCount = 0;
                eggHintShownOnHover_ = false;
                motionMode = hasEggFrames ? MotionMode::egg : MotionMode::patrol;
                if (motionMode == MotionMode::egg)
                    triggerEggHatchHintBubble();
                else
                    beginPatrolCycle();
                hasPetPosition = false;
                repaintSelfAndParent();
                return true;
            }
        }
    }

    // 兜底：如果切帧目录不可用，退化为 role 目录随机单图（至少有可见内容）
    const auto rolePngDir = findVirtuPetRolePngDir();
    if (! rolePngDir.isDirectory())
        return false;

    juce::Array<juce::File> rolePngs;
    rolePngDir.findChildFiles (rolePngs, juce::File::findFiles, false, "*.png");
    if (rolePngs.isEmpty())
        return false;

    auto selected = rolePngs.getReference (juce::Random::getSystemRandom().nextInt (rolePngs.size()));
    auto single = y2k::winwic::decodeFileSafe (selected);
    if (single.isNull())
        return false;

    roleName = selected.getFileNameWithoutExtension();
    currentAnimId = 1;
    currentFrameIdx = 0;
    animFrames[0].clearQuick();
    animFrames[0].add (single);
    for (auto& arr : animFramesRight)
        arr.clearQuick();

    availableAnimIds.clearQuick();
    availableAnimIds.add (1);
    eggTapCount = 0;
    eggHintShownOnHover_ = false;
    motionMode = hasEggFrames ? MotionMode::egg : MotionMode::patrol;
    if (motionMode == MotionMode::egg)
        triggerEggHatchHintBubble();
    else
        beginPatrolCycle();
    hasPetPosition = false;

    repaintSelfAndParent();
    return true;

}

void VirtuPetModule::chooseNextAnimation()
{
    if (availableAnimIds.isEmpty())
        return;

    const auto oldFrame = getCurrentFrame();
    if (! oldFrame.isNull())
        petGroundAnchorX = petPos.x + (float) getScaledFrameSize (oldFrame).x * 0.5f;

    const int nextAnim = chooseNextAnimByState();
    currentAnimId = juce::jlimit (1, 33, nextAnim);
    currentFrameIdx = 0;

    const auto newFrame = getCurrentFrame();
    if (! newFrame.isNull())
        petPos.x = petGroundAnchorX - (float) getScaledFrameSize (newFrame).x * 0.5f;
}

void VirtuPetModule::stepOneFrame()
{
    const auto oldMode = motionMode;
    const int oldAnimId = currentAnimId;
    const int oldFrameIdx = currentFrameIdx;
    const bool oldBubbleVisible = showSpeechBubble;
    const auto oldBubbleText = currentSpeechText;
    const auto oldFrame = getCurrentFrame();
    const auto oldPetBounds = getPetVisualBoundsFor (oldFrame, petPos, oldBubbleVisible, oldBubbleText, oldMode);

    if (motionMode == MotionMode::egg)
    {
        currentFrameIdx = 0;

        if (oldFrameIdx != currentFrameIdx)
            enqueuePetDirtyRepaint (oldPetBounds.getUnion (getCurrentPetVisualBounds()));
        return;
    }

    if (motionMode == MotionMode::hatching)
    {
        if (eggFrames.size() < 4)
        {
            onAnimationFinished();
        }
        else
        {
            ++currentFrameIdx;
            if (currentFrameIdx >= 4)
                onAnimationFinished();
        }

        const auto newPetBounds = getCurrentPetVisualBounds();
        const bool changed = oldMode != motionMode
                          || oldAnimId != currentAnimId
                          || oldFrameIdx != currentFrameIdx
                          || oldBubbleVisible != showSpeechBubble
                          || oldBubbleText != currentSpeechText
                          || oldPetBounds != newPetBounds;
        if (changed)
            enqueuePetDirtyRepaint (oldPetBounds.getUnion (newPetBounds));
        return;
    }

    // carried 期间冻结动画帧推进：petPos 由 mouseDrag 独占管理，
    // 不走 forceAnimation 锚点反算，避免浮点漂移导致携带闪烁与松手跳位。
    if (motionMode == MotionMode::carried)
        return;

    if (availableAnimIds.isEmpty())
        return;

    const auto* frames = &getFramesForAnim (currentAnimId);
    const auto* rightFrames = &getRightFramesForAnim (currentAnimId);
    if (shouldUseRightVariantForAnim (currentAnimId) && ! rightFrames->isEmpty())
        frames = rightFrames;

    if (frames->isEmpty())
    {
        chooseNextAnimation();
        frames = &getFramesForAnim (currentAnimId);
        rightFrames = &getRightFramesForAnim (currentAnimId);
        if (shouldUseRightVariantForAnim (currentAnimId) && ! rightFrames->isEmpty())
            frames = rightFrames;
        if (frames->isEmpty())
            return;
    }

    ++currentFrameIdx;
    if (currentFrameIdx >= frames->size())
        onAnimationFinished();

    const auto newPetBounds = getCurrentPetVisualBounds();
    const bool changed = oldMode != motionMode
                      || oldAnimId != currentAnimId
                      || oldFrameIdx != currentFrameIdx
                      || oldBubbleVisible != showSpeechBubble
                      || oldBubbleText != currentSpeechText
                      || oldPetBounds != newPetBounds;
    if (changed)
        enqueuePetDirtyRepaint (oldPetBounds.getUnion (newPetBounds));
}

int VirtuPetModule::randomAnimFrom (std::initializer_list<int> ids) const
{
    juce::Array<int> candidates;
    for (int id : ids)
    {
        const int safeId = juce::jlimit (1, 33, id);
        if (availableAnimIds.contains (safeId))
            candidates.addIfNotAlreadyThere (safeId);
    }

    if (candidates.isEmpty())
    {
        if (availableAnimIds.isEmpty())
            return 1;  // 防御：没有任何可用动画资源时返回 1
        return availableAnimIds.getReference (juce::Random::getSystemRandom().nextInt (availableAnimIds.size()));
    }

    return candidates.getReference (juce::Random::getSystemRandom().nextInt (candidates.size()));
}

bool VirtuPetModule::hasAnimation (int animId) const
{
    const int safeId = juce::jlimit (1, 33, animId);
    return availableAnimIds.contains (safeId) && ! animFrames[(size_t) (safeId - 1)].isEmpty();
}

void VirtuPetModule::forceAnimation (int animId, bool restartFrame)
{
    if (! hasAnimation (animId))
        return;

    const auto oldFrame = getCurrentFrame();
    if (! oldFrame.isNull())
        petGroundAnchorX = petPos.x + (float) getScaledFrameSize (oldFrame).x * 0.5f;

    currentAnimId = juce::jlimit (1, 33, animId);
    if (restartFrame)
        currentFrameIdx = 0;

    const auto newFrame = getCurrentFrame();
    if (! newFrame.isNull())
        petPos.x = petGroundAnchorX - (float) getScaledFrameSize (newFrame).x * 0.5f;
}

void VirtuPetModule::playToyReaction (int animId)
{
    // 仅触发动画，不改饥饿/健康/运动状态（决策 6）。
    forceAnimation (animId, true);
}

bool VirtuPetModule::shouldUseRightVariantForAnim (int animId) const
{
    const int safeId = juce::jlimit (1, 33, animId);

    if (feedPhase == FeedPhase::chasing || feedPhase == FeedPhase::munching)
    {
        if (! feedMirrorX)
            return false;

        return safeId == (int) PetAnim::runLeftToFood
            || safeId == (int) PetAnim::runLeftToHate
            || safeId == (int) PetAnim::runLeftToLike
            || safeId == (int) PetAnim::eatLeft
            || safeId == (int) PetAnim::lookLeft
            || safeId == (int) PetAnim::moveLeft
            || safeId == (int) PetAnim::dazeThenWalkLeft;
    }

    if (motionMode == MotionMode::patrol)
    {
        if (! patrolMirrorX)
            return false;

        return safeId == (int) PetAnim::lookLeft
            || safeId == (int) PetAnim::moveLeft
            || safeId == (int) PetAnim::runLeftToLike;
    }

    if (motionMode == MotionMode::eating)
    {
        if (! eatingMirrorX)
            return false;

        return safeId == (int) PetAnim::runLeftToFood
            || safeId == (int) PetAnim::runLeftToHate
            || safeId == (int) PetAnim::runLeftToLike
            || safeId == (int) PetAnim::eatLeft;
    }

    return false;
}

const juce::Array<juce::Image>& VirtuPetModule::getFramesForAnim (int animId) const
{
    const int safeId = juce::jlimit (1, 33, animId);
    return animFrames[(size_t) (safeId - 1)];
}

const juce::Array<juce::Image>& VirtuPetModule::getRightFramesForAnim (int animId) const
{
    const int safeId = juce::jlimit (1, 33, animId);
    return animFramesRight[(size_t) (safeId - 1)];
}

bool VirtuPetModule::hasRightVariantFrames (int animId) const
{
    const auto& rightFrames = getRightFramesForAnim (animId);
    return ! rightFrames.isEmpty();
}

int VirtuPetModule::chooseNextAnimByState() const

{
    switch (motionMode)
    {
        case MotionMode::egg:
        case MotionMode::hatching:
            return 1;

        case MotionMode::toilet:
            return hasAnimation ((int) PetAnim::toiletSquat)
                ? (int) PetAnim::toiletSquat
                : randomAnimFrom ({ (int) PetAnim::wantToToilet, (int) PetAnim::depressed });

        case MotionMode::patrol:
        {
            if (patrolLockedAnimId > 0 && hasAnimation (patrolLockedAnimId))
                return patrolLockedAnimId;

            switch (currentPatrolAction)
            {
                case PatrolAction::lookLeftSlow:
                case PatrolAction::lookRightSlow:
                    return hasAnimation ((int) PetAnim::lookLeft)
                        ? (int) PetAnim::lookLeft
                        : randomAnimFrom ({ (int) PetAnim::lookAround });

                case PatrolAction::moveLeftFast:
                case PatrolAction::moveRightFast:
                    return hasAnimation ((int) PetAnim::moveLeft)
                        ? (int) PetAnim::moveLeft
                        : randomAnimFrom ({ (int) PetAnim::dazeThenWalkLeft });

                case PatrolAction::talk:
                    return randomAnimFrom ({ (int) PetAnim::talkHappier,
                                             (int) PetAnim::talkHappiest,
                                             (int) PetAnim::talkShy });

                case PatrolAction::jumpFight:
                    return hasAnimation ((int) PetAnim::fight)
                        ? (int) PetAnim::fight
                        : randomAnimFrom ({ (int) PetAnim::moveLeft });

                case PatrolAction::beatBounce:
                    return randomAnimFrom ({ (int) PetAnim::talkHappy,
                                             (int) PetAnim::talkHappier,
                                             (int) PetAnim::runLeftToLike });

                case PatrolAction::affectionDash:
                    return randomAnimFrom ({ (int) PetAnim::runLeftToLike,
                                             (int) PetAnim::moveLeft,
                                             (int) PetAnim::talkShy });

                case PatrolAction::starEncore:
                    return randomAnimFrom ({ (int) PetAnim::talkHappiest,
                                             (int) PetAnim::full,
                                             (int) PetAnim::fight });

                case PatrolAction::soulmateSerenade:
                    return randomAnimFrom ({ (int) PetAnim::talkHappiest,
                                             (int) PetAnim::talkShy,
                                             (int) PetAnim::full });
            }
            break;
        }

        case MotionMode::startledIntro:
            return hasAnimation ((int) PetAnim::startled)
                ? (int) PetAnim::startled
                : randomAnimFrom ({ (int) PetAnim::shocked, (int) PetAnim::fall });

        case MotionMode::falling:
            return hasAnimation ((int) PetAnim::startled)
                ? (int) PetAnim::startled
                : randomAnimFrom ({ (int) PetAnim::shocked });

        case MotionMode::landingFall:
            return hasAnimation ((int) PetAnim::fall)
                ? (int) PetAnim::fall
                : randomAnimFrom ({ (int) PetAnim::shocked, (int) PetAnim::lookAround });

        case MotionMode::drowsy:
            return hasAnimation ((int) PetAnim::wantToEat)
                ? (int) PetAnim::wantToEat
                : randomAnimFrom ({ (int) PetAnim::depressed, (int) PetAnim::lookAround });

        case MotionMode::sleeping:
            return hasAnimation ((int) PetAnim::sleep)
                ? (int) PetAnim::sleep
                : randomAnimFrom ({ (int) PetAnim::dazeThenWalkLeft, (int) PetAnim::lookAround });

        case MotionMode::eating:
            return randomAnimFrom ({ (int) PetAnim::runLeftToFood,
                                     (int) PetAnim::runLeftToHate,
                                     (int) PetAnim::runLeftToLike,
                                     (int) PetAnim::eatLeft });

        case MotionMode::hungry:
            return hasAnimation ((int) PetAnim::depressed)
                ? (int) PetAnim::depressed
                : randomAnimFrom ({ (int) PetAnim::wantToEat, (int) PetAnim::cry });

        case MotionMode::starving:
            return hasAnimation ((int) PetAnim::talkVeryNegative)
                ? (int) PetAnim::talkVeryNegative
                : randomAnimFrom ({ (int) PetAnim::depressed, (int) PetAnim::cry });

        case MotionMode::sick:
            return hasAnimation ((int) PetAnim::almostSick)
                ? (int) PetAnim::almostSick
                : randomAnimFrom ({ (int) PetAnim::sick, (int) PetAnim::nearDeath });

        case MotionMode::criticalSick:
            return hasAnimation ((int) PetAnim::sick)
                ? (int) PetAnim::sick
                : randomAnimFrom ({ (int) PetAnim::almostSick, (int) PetAnim::nearDeath });

        case MotionMode::dead:
            return hasAnimation ((int) PetAnim::death)
                ? (int) PetAnim::death
                : randomAnimFrom ({ (int) PetAnim::nearDeath, (int) PetAnim::sick });
    }

    return randomAnimFrom ({ (int) PetAnim::lookAround });
}

void VirtuPetModule::onAnimationFinished()
{
    currentFrameIdx = 0;

    switch (motionMode)
    {
        case MotionMode::egg:
            currentFrameIdx = 0;
            break;

        case MotionMode::hatching:
                switchMotionMode (MotionMode::patrol);
            break;

        case MotionMode::toilet:
            forceAnimation ((int) PetAnim::toiletSquat, true);
            break;

        case MotionMode::patrol:
            chooseNextAnimation();
            break;

        case MotionMode::startledIntro:
                switchMotionMode (MotionMode::falling);
            break;

        case MotionMode::falling:
            forceAnimation ((int) PetAnim::startled);
            break;

        case MotionMode::carried:
            // 拖动期间持续循环 startled 动画
            forceAnimation ((int) PetAnim::startled, true);
            break;

        case MotionMode::landingFall:
                switchMotionMode (MotionMode::patrol);
            break;

        case MotionMode::drowsy:
            forceAnimation ((int) PetAnim::wantToEat, true);
            break;

        case MotionMode::sleeping:
            forceAnimation ((int) PetAnim::sleep, true);
            break;

        case MotionMode::eating:
            forceAnimation (eatingCurrentAnimId, true);
            break;

        case MotionMode::hungry:
        case MotionMode::starving:
        case MotionMode::sick:
        case MotionMode::criticalSick:
        case MotionMode::dead:
            chooseNextAnimation();
            break;

    }
}

void VirtuPetModule::setSignalLevel01 (float level01) noexcept
{
    signalLevel01 = juce::jlimit (0.0f, 1.0f, level01);
}

bool VirtuPetModule::isInEggPhase() const noexcept
{
    return motionMode == MotionMode::egg || motionMode == MotionMode::hatching;
}

void VirtuPetModule::updateNeeds()
{
    // 使用当前 tick 时长，保证动态刷新率下需求变化仍按真实时间推进
    const float dt = currentTickDtSec;

    const float growthBaseRate = 1.2f;
    const float growthGainK = 12.0f;
    const float quietDecayRate = 0.8f;
    const float prevHunger = hunger;
    const float prevHealth = health;

    const bool hasSignal = signalLevel01 > 0.02f;

    if (hasSignal)
        silentTicks = 0;
    else
        silentTicks = juce::jmin (sleepSilentTicks + ticksPerSecond * 60, silentTicks + 1);

    if (motionMode == MotionMode::eating)
    {
        if (hasSignal)
            eatingLowSignalTicksRemaining = eatingLowSignalHoldTicks;
        else
            eatingLowSignalTicksRemaining = juce::jmax (0, eatingLowSignalTicksRemaining - 1);
    }
    else
    {
        eatingLowSignalTicksRemaining = 0;
    }

    float hungerDelta = 0.0f;
    if (hasSignal)
    {
        hungerDelta = growthBaseRate + growthGainK * signalLevel01;
    }
    else if (silentTicks > hungerDecaySilentDelayTicks)
    {
        hungerDelta = -quietDecayRate;
    }

    hungerDeltaPerSecond = hungerDelta;
    hunger += hungerDelta * dt;

    float healthDelta = 0.0f;
    if (hunger < 40.0f)
        healthDelta -= 0.35f * dt;
    if (hunger > 70.0f)
        healthDelta += 0.5f * dt;
    if (hunger > 90.0f)
        healthDelta += 1.2f * dt;

    health += healthDelta;

    hunger = juce::jlimit (0.0f, 100.0f, hunger);
    health = juce::jlimit (0.0f, 100.0f, health);

    const bool hungerIncreasingThisTick = hunger > prevHunger + 0.0001f;

    if (! hungerRiseFrom50Tracking)
    {
        if (prevHunger <= 50.0f
            && hunger >= 50.0f
            && hunger < 100.0f
            && hungerIncreasingThisTick)
        {
            hungerRiseFrom50Tracking = true;
        }
    }
    else
    {
        if (! hungerIncreasingThisTick || hunger < 50.0f)
        {
            hungerRiseFrom50Tracking = false;
        }
        else if (hunger >= 100.0f)
        {
            hungerRiseFrom50Tracking = false;
            toiletTriggerPending = true;
        }
    }

    if (std::abs (hunger - prevHunger) >= 0.1f || std::abs (health - prevHealth) >= 0.1f)
        repaintSelfAndParent (getHudBounds());
}

void VirtuPetModule::drawPixelBar (juce::Graphics& g,
                                     juce::Rectangle<int> area,
                                     float value01,
                                     juce::Colour fill,
                                     juce::StringRef label) const
{
    if (area.getWidth() < 8 || area.getHeight() < 6)
        return;

    value01 = juce::jlimit (0.0f, 1.0f, value01);

    const auto& tokens = PinkXP::getSkinTokens();
    const bool smoothBar = (tokens.frameStyle == PinkXP::FrameStyle::modernStudio
                            || tokens.frameStyle == PinkXP::FrameStyle::frostedGlass);
    const bool isDarkFace = PinkXP::face.getPerceivedBrightness() < 0.45f;

    // 1. 左侧独立高对比标签槽（与 LED 电平槽彻底分离，杜绝亮橙/亮绿灯块与文字重叠发糊）
    const juce::String shown = y2k::tr (label);
    const auto font = PinkXP::fitFontToHeight (PinkXP::getFont (8.0f, juce::Font::bold),
                                               (float) juce::jmax (1, area.getHeight() - 2));
    const int measuredTextW = (int) std::ceil (PinkXP::SymbolGlyphs::getTextWidth (shown, font));
    const int maxLabelW     = juce::jmax (0, area.getWidth() - 18); // 至少保留 18px 给电平条
    const int labelW        = juce::jmin (maxLabelW, measuredTextW + 6);

    if (shown.isNotEmpty() && labelW >= 12)
    {
        const auto labelArea = area.removeFromLeft (labelW);
        area.removeFromLeft (2);

        const auto badgeFill = (tokens.frameStyle == PinkXP::FrameStyle::modernStudio)
                                   ? (isDarkFace ? PinkXP::face.interpolatedWith (juce::Colours::white, 0.08f)
                                                 : PinkXP::content)
                                   : PinkXP::btnFace;
        if (tokens.isChromaKey)
            drawKeyedPetBadge (g, labelArea, badgeFill, tokens);
        else
            PinkXP::Craft::drawBadgePill (g, labelArea, badgeFill);

        g.setColour (PinkXP::readableInkOn (badgeFill));
        PinkXP::SymbolGlyphs::drawText (g, shown, labelArea.reduced (1, 0),
                                        juce::Justification::centred, font);
    }

    if (area.getWidth() < 6)
        return;

    // 2. 主题感知凹槽底色（替代写死的 0xff1a1a1a，在任意主题下协调且保持高对比度）
    const auto troughFill = smoothBar
        ? (isDarkFace ? PinkXP::face.darker (0.36f)
                      : PinkXP::face.darker (0.11f))
        : PinkXP::dark.interpolatedWith (PinkXP::content, 0.12f).darker (0.28f);

    if (tokens.frameStyle == PinkXP::FrameStyle::modernStudio)
    {
        // Modern Minimal：精致圆角微胶囊凹槽 + 细腻 1px 描边
        const auto rf = area.toFloat();
        const float rad = juce::jmin (tokens.barCellRadius + 2.0f, rf.getHeight() * 0.5f);
        g.setColour (troughFill);
        g.fillRoundedRectangle (rf, rad);
        g.setColour (PinkXP::skinHairlineOn (troughFill, isDarkFace ? 0.20f : 0.22f));
        g.drawRoundedRectangle (rf.reduced (0.5f), rad, 1.0f);
    }
    else if (tokens.isChromaKey)
    {
        drawKeyedPetTrough (g, area, troughFill, tokens, isDarkFace);
    }
    else
    {
        PinkXP::Craft::drawPanelWell (g, area, troughFill, PinkXP::WellKind::trough);
    }

    const int inset = (smoothBar || area.getHeight() < 10) ? 1 : 2;
    auto inner = area.reduced (inset);
    if (! inner.isEmpty())
    {
        if (smoothBar)
        {
            // Modern / Frosted Glass / Green Screen 悬停：精致圆角微进度条
            const auto innerF = inner.toFloat();
            const float fillW = innerF.getWidth() * value01;
            if (fillW > 0.5f)
                PinkXP::Craft::drawMeterCell (g, innerF.withWidth (fillW), fill, true);
        }
        else
        {
            // Pixel XP / Chrome / Neon / CRT：分段硬件像素 LED 格（经由 Craft::drawMeterCell）
            const int cellGap  = juce::jmax (1, tokens.defaultCellGapPx);
            const int cellW    = 3;
            const int step     = cellW + cellGap;
            const int segCount = juce::jmax (1, inner.getWidth() / step);
            const int lit      = juce::roundToInt ((float) segCount * value01);

            for (int i = 0; i < segCount; ++i)
            {
                juce::Rectangle<int> seg (inner.getX() + i * step, inner.getY(), cellW, inner.getHeight());
                PinkXP::Craft::drawMeterCell (g, seg, fill, i < lit);
            }
        }
    }
}

juce::Rectangle<int> VirtuPetModule::getHudBounds() const
{
    auto b = getLocalBounds();
    return b.removeFromTop (juce::jmin (hudHeight, b.getHeight()));
}

VirtuPetModule::MotionMode VirtuPetModule::evaluateAutoMotionMode() const
{
    // egg/hatching 启动流程：蛋阶段等待音频，孵化阶段必须完整播放
    if (motionMode == MotionMode::egg)
        return signalLevel01 > 0.0f ? MotionMode::hatching : MotionMode::egg;

    if (motionMode == MotionMode::hatching)
        return MotionMode::hatching;

    // 最高优先级：toilet（触发后持续 6 秒）
    if (motionMode == MotionMode::toilet && toiletTicksRemaining > 0)
        return MotionMode::toilet;

    if (toiletTriggerPending)
        return MotionMode::toilet;

    // 瞬时状态链优先：由边界拖拽触发后，必须完整经历 惊吓 -> 下落 -> 摔倒
    // carried 也属于不可打断的瞬时状态（拖动中）
    if (motionMode == MotionMode::startledIntro
        || motionMode == MotionMode::falling
        || motionMode == MotionMode::landingFall
        || motionMode == MotionMode::carried)
        return motionMode;

    // 需求状态优先级：死亡 > 吃饭(含低信号保持) > 重病 > 生病 > 睡觉 > 困倦 > 极度饥饿 > 饥饿 > 巡逻
    if (health <= 0.0f)
        return MotionMode::dead;

    if (motionMode == MotionMode::eating
        && signalLevel01 <= 0.02f
        && eatingLowSignalTicksRemaining > 0)
        return MotionMode::eating;

    if (hunger < 100.0f && hungerDeltaPerSecond > 0.0f)
        return MotionMode::eating;

    if (health < 25.0f)
        return MotionMode::criticalSick;

    if (health < 50.0f)
        return MotionMode::sick;

    if (silentTicks >= sleepSilentTicks)
        return MotionMode::sleeping;

    if (silentTicks >= drowsySilentTicks)
        return MotionMode::drowsy;

    if (hunger <= 0.0f)
        return MotionMode::starving;

    if (hunger < 40.0f)
        return MotionMode::hungry;

    return MotionMode::patrol;
}

void VirtuPetModule::switchMotionMode (MotionMode newMode)

{
    if (motionMode == newMode)
        return;

    const auto oldMode = motionMode;
    const bool oldBubbleVisible = showSpeechBubble;
    const auto oldBubbleText = currentSpeechText;
    const auto oldFrame = getCurrentFrame();
    const auto oldPetBounds = getPetVisualBoundsFor (oldFrame, petPos, oldBubbleVisible, oldBubbleText, oldMode);

    motionMode = newMode;

    showSpeechBubble = false;
    currentSpeechText.clear();
    jumpFightActive = false;
    jumpFightTick = 0;
    bondActionTick = 0;
    bondActionTotalTicks = 0;
    patrolMirrorX = false;
    eatingMirrorX = false;
    eatingLowSignalTicksRemaining = 0;

    switch (motionMode)
    {
        case MotionMode::egg:
            currentFrameIdx = 0;
            break;

        case MotionMode::hatching:
            currentFrameIdx = 0;
            break;

        case MotionMode::toilet:
            toiletTriggerPending = false;
            hungerRiseFrom50Tracking = false;
            toiletTicksRemaining = toiletDurationTicks;
            forceAnimation ((int) PetAnim::toiletSquat);
            break;

        case MotionMode::patrol:
            beginPatrolCycle();
            break;

        case MotionMode::startledIntro:
            forceAnimation ((int) PetAnim::startled);
            break;

        case MotionMode::falling:
            fallVelocityPxPerTick = 0.0f;
            forceAnimation ((int) PetAnim::startled);
            break;

        case MotionMode::landingFall:
            forceAnimation ((int) PetAnim::fall);
            break;

        case MotionMode::carried:
            // 拖动拖动——播放和下跌同样的 startled 动画
            // carriedPetWsX/Y 已在 mouseDown 中记录，此处不动
            forceAnimation ((int) PetAnim::startled);
            break;

        case MotionMode::drowsy:
            forceAnimation ((int) PetAnim::wantToEat);
            break;

        case MotionMode::sleeping:
            forceAnimation ((int) PetAnim::sleep);
            break;

        case MotionMode::eating:
        {
            eatingCurrentAnimId = randomAnimFrom ({ (int) PetAnim::runLeftToFood,
                                                    (int) PetAnim::runLeftToHate,
                                                    (int) PetAnim::runLeftToLike,
                                                    (int) PetAnim::eatLeft });
            eatingAnimTicksRemaining = eatingSwitchTicks;
            eatingMoveDir = juce::Random::getSystemRandom().nextBool() ? 1.0f : -1.0f;
            eatingMirrorX = (eatingMoveDir > 0.0f);
            eatingLowSignalTicksRemaining = eatingLowSignalHoldTicks;
            eatingMoveRetargetTicksRemaining = juce::Random::getSystemRandom().nextInt (ticksPerSecond * 3 / 2) + ticksPerSecond / 2;
            forceAnimation (eatingCurrentAnimId);
            break;
        }

        case MotionMode::hungry:
            forceAnimation ((int) PetAnim::depressed);
            break;

        case MotionMode::starving:
            forceAnimation ((int) PetAnim::talkVeryNegative);
            break;

        case MotionMode::sick:
            forceAnimation ((int) PetAnim::almostSick);
            break;

        case MotionMode::criticalSick:
            forceAnimation ((int) PetAnim::sick);
            break;

        case MotionMode::dead:
            forceAnimation ((int) PetAnim::death);
            break;
    }

    enqueuePetDirtyRepaint (oldPetBounds.getUnion (getCurrentPetVisualBounds()));
}

juce::Image VirtuPetModule::getCurrentFrame() const

{
    if (motionMode == MotionMode::egg || motionMode == MotionMode::hatching)
    {
        if (eggFrames.isEmpty())
            return {};

        const int maxIdx = juce::jmax (0, eggFrames.size() - 1);
        const int frameIdx = (motionMode == MotionMode::egg)
            ? ((eggTapCount >= 2 && maxIdx >= 1) ? 1 : 0)
            : juce::jlimit (0, maxIdx, currentFrameIdx);
        return eggFrames.getReference (frameIdx);
    }

    const auto& baseFrames = getFramesForAnim (currentAnimId);
    const auto& rightFrames = getRightFramesForAnim (currentAnimId);
    const bool useRight = shouldUseRightVariantForAnim (currentAnimId) && ! rightFrames.isEmpty();
    const auto& frames = useRight ? rightFrames : baseFrames;

    if (frames.isEmpty())
        return {};

    const int frameIdx = juce::jlimit (0, frames.size() - 1, currentFrameIdx);
    return frames.getReference (frameIdx);
}

int VirtuPetModule::getPetSpriteScale() const noexcept
{
    const int w = getWidth();
    const int h = getHeight();
    if (h >= 320 && w >= 168)
        return 3;
    if (h >= 180 && w >= 116)
        return 2;
    return 1;
}

juce::Point<int> VirtuPetModule::getScaledFrameSize (const juce::Image& frame) const noexcept
{
    if (frame.isNull())
        return { 0, 0 };
    const int s = getPetSpriteScale();
    return { frame.getWidth() * s, frame.getHeight() * s };
}

float VirtuPetModule::getStageFloorYForHeight (int drawnFrameHeight) const noexcept
{
    const int areaH = getHeight();
    if (areaH <= 0)
        return 0.0f;
    if (areaH < 180)
        return (float) juce::jmax (0, areaH - drawnFrameHeight);

    const int playTop = juce::jmin (hudHeight, areaH);
    const int playH   = juce::jmax (0, areaH - playTop);
    const int stageContentH = drawnFrameHeight + 24;
    const int topPad  = juce::jmax (16, (playH - stageContentH) / 2 + 16);
    const int maxFloorY = juce::jmax (playTop, areaH - drawnFrameHeight - 4);
    return (float) juce::jlimit (playTop, maxFloorY, playTop + topPad);
}

juce::Rectangle<int> VirtuPetModule::getPetVisualBoundsFor (const juce::Image& frame,
                                                              juce::Point<float> pos,
                                                              bool bubbleVisible,
                                                              const juce::String& bubbleText,
                                                              MotionMode mode) const
{
    if (frame.isNull())
        return {};

    const auto sz = getScaledFrameSize (frame);
    auto bounds = juce::Rectangle<int> ((int) std::floor (pos.x),
                                        (int) std::floor (pos.y),
                                        sz.x,
                                        sz.y);
    if (getHeight() >= 180)
        bounds = bounds.withBottom (bounds.getBottom() + 5).expanded (4, 0);
    if (eggWobbleTicks > 0)
        bounds = bounds.expanded (3, 3);

    const bool hasInteractiveSpeech = (interactiveBubbleTicks > 0
                                       && interactiveBubbleText.isNotEmpty()
                                       && mode != MotionMode::carried);
    const bool hasIdleSpeech = (! hasInteractiveSpeech
                                && mode == MotionMode::patrol
                                && bubbleVisible
                                && bubbleText.isNotEmpty());
    if (hasInteractiveSpeech || hasIdleSpeech)
    {
        const juce::String shownSpeech = hasInteractiveSpeech ? interactiveBubbleText
                                                              : y2k::tr (bubbleText);
        const auto bubbleFont = PinkXP::getFont (8.5f, juce::Font::plain);
        const int bubblePaddingX = 6;
        const int bubblePaddingY = 3;
        const int bubbleMinW = 36;
        const int bubbleMaxW = juce::jmax (bubbleMinW, getWidth() - 6);
        const int maxTextW = juce::jmax (16, bubbleMaxW - bubblePaddingX * 2);
        const int singleLineW = juce::jmax (16, (int) std::ceil (PinkXP::SymbolGlyphs::getTextWidth (shownSpeech, bubbleFont)) + 2);
        const int textW = juce::jlimit (16, maxTextW, singleLineW);

        juce::AttributedString bubbleTextLayout;
        bubbleTextLayout.setJustification (juce::Justification::centred);
        bubbleTextLayout.setWordWrap (juce::AttributedString::WordWrap::byWord);
        PinkXP::SymbolGlyphs::appendRuns (bubbleTextLayout, shownSpeech, bubbleFont, PinkXP::ink);

        juce::TextLayout textLayout;
        textLayout.createLayout (bubbleTextLayout, (float) textW);

        const int textH = juce::jmax ((int) std::ceil (bubbleFont.getHeight()), (int) std::ceil (textLayout.getHeight()));
        const int bubbleW = juce::jlimit (bubbleMinW, bubbleMaxW, textW + bubblePaddingX * 2);
        const int bubbleH = juce::jmax (14, textH + bubblePaddingY * 2);

        auto bubble = juce::Rectangle<int> ((int) std::floor (pos.x) + sz.x / 2 - bubbleW / 2,
                                            (int) std::floor (pos.y) - bubbleH - 4,
                                            bubbleW,
                                            bubbleH);
        bubble = bubble.withX (juce::jlimit (0, juce::jmax (0, getWidth() - bubble.getWidth()), bubble.getX()));
        bubble = bubble.withY (juce::jlimit (0, juce::jmax (0, getHeight() - bubble.getHeight()), bubble.getY()));

        // 包含硬阴影（+2px）与下方阶梯像素对话尾（+4px），确保 non-opaque 脏区清干净
        bounds = bounds.getUnion (bubble.withBottom (bubble.getBottom() + 4).expanded (2));
    }

    return bounds.getIntersection (getLocalBounds());
}

juce::Rectangle<int> VirtuPetModule::getCurrentPetVisualBounds() const
{
    return getPetVisualBoundsFor (getCurrentFrame(), petPos, showSpeechBubble, currentSpeechText, motionMode);
}

int VirtuPetModule::getTargetVisualHzForMode (MotionMode mode) const noexcept
{
    if (hasActiveFeedInteraction())
        return 20;

    switch (mode)
    {
        case MotionMode::patrol:
        case MotionMode::startledIntro:
        case MotionMode::falling:
        case MotionMode::landingFall:
        case MotionMode::hatching:
        case MotionMode::eating:
        case MotionMode::carried:
            return 20;

        case MotionMode::drowsy:
        case MotionMode::hungry:
        case MotionMode::starving:
        case MotionMode::sick:
        case MotionMode::criticalSick:
        case MotionMode::toilet:
            return 10;

        case MotionMode::egg:
        case MotionMode::sleeping:
        case MotionMode::dead:
            return 5;
    }

    return 10;
}

void VirtuPetModule::enqueuePetDirtyRepaint (juce::Rectangle<int> area)
{
    // 反馈修复（外网 #2）：脏区向外扩 1px —— 动画帧切换/镜像路径的最近邻采样
    // 可能在计算边界的相邻像素上留下旧帧残影，扩张后 repaintSelfAndParent
    // 会把旧帧边缘也彻底清底，杜绝细黑线残留。
    area = area.expanded (1);
    area = area.getIntersection (getLocalBounds());
    if (area.isEmpty())
        return;

    if (hasQueuedPetDirty)
        queuedPetDirtyBounds = queuedPetDirtyBounds.getUnion (area);
    else
        queuedPetDirtyBounds = area;

    hasQueuedPetDirty = true;
}

// ---- non-opaque 正确重绘：先让父组件 repaint 对应区域，再 repaint 本组件 ----
// 组件是 non-opaque（背景需要透出 workspace 半透明 content + 桌面），
// 必须让父组件先把底色画一遍再把本组件叠上去，否则旧像素残留形成拖影或
// focus/delete 的残留。JUCE 对嵌套 non-opaque 链路的 repaint 不会自动追到根，
// 所以在这里显式转换坐标并调父组件 repaint()。
void VirtuPetModule::repaintSelfAndParent (juce::Rectangle<int> localRect)
{
    localRect = localRect.getIntersection (getLocalBounds());
    if (localRect.isEmpty())
        return;

    if (auto* parent = getParentComponent())
    {
        const auto parentRect = localRect + getBounds().getTopLeft();
        parent->repaint (parentRect);
    }

    repaint (localRect);
}

void VirtuPetModule::repaintSelfAndParent()
{
    repaintSelfAndParent (getLocalBounds());
}

void VirtuPetModule::flushVisualRepaintQueue (bool forceNow)
{
    if (! hasQueuedPetDirty)
        return;

    // carried 拖拽期间抑制 timer 驱动的异步重绘，避免与 setTopLeftPosition
    // 触发的内置重绘产生竞态导致 non-opaque 组件闪烁。
    if (carriedDragSuppressRepaint && ! forceNow)
    {
        hasQueuedPetDirty = false;
        queuedPetDirtyBounds = {};
        return;
    }

    const auto dirty = queuedPetDirtyBounds.getIntersection (getLocalBounds());
    hasQueuedPetDirty = false;
    queuedPetDirtyBounds = {};

    if (! dirty.isEmpty())
        repaintSelfAndParent (dirty);
}

void VirtuPetModule::beginPatrolCycle()

{
    if (availableAnimIds.isEmpty())
        return;  // 防御：没有任何可用动画资源时放弃巡逻

    currentPatrolAction = PatrolAction::lookLeftSlow;
    patrolActionTicksRemaining = 0;
    patrolCooldownTicksRemaining = patrolCycleTicks;
    patrolLockedAnimId = 0;
    patrolFaceLeft = true;
    patrolMirrorX = false;
    patrolActionMoveDir = 0.0f;
    patrolActionSpeedPxPerTick = 0.0f;
    showSpeechBubble = false;
    currentSpeechText.clear();
    jumpFightActive = false;
    jumpFightTick = 0;
    bondActionTick = 0;
    bondActionTotalTicks = 0;

    forceAnimation (hasAnimation ((int) PetAnim::dazeThenWalkLeft)
                        ? (int) PetAnim::dazeThenWalkLeft
                        : randomAnimFrom ({ (int) PetAnim::lookLeft, (int) PetAnim::moveLeft }));
}

void VirtuPetModule::beginPatrolAction (PatrolAction action)
{
    currentPatrolAction = action;
    patrolCooldownTicksRemaining = 0;
    patrolLockedAnimId = 0;
    showSpeechBubble = false;
    currentSpeechText.clear();
    jumpFightActive = false;
    jumpFightTick = 0;
    bondActionTick = 0;
    bondActionTotalTicks = 0;

    switch (currentPatrolAction)
    {
        case PatrolAction::lookLeftSlow:
            patrolActionTicksRemaining = patrolCycleTicks;
            patrolFaceLeft = true;
            patrolMirrorX = false;
            patrolActionMoveDir = -1.0f;
            patrolActionSpeedPxPerTick = 0.45f;
            patrolLockedAnimId = (int) PetAnim::lookLeft;
            forceAnimation (patrolLockedAnimId);
            break;

        case PatrolAction::lookRightSlow:
            patrolActionTicksRemaining = patrolCycleTicks;
            patrolFaceLeft = false;
            patrolMirrorX = true;
            patrolActionMoveDir = 1.0f;
            patrolActionSpeedPxPerTick = 0.45f;
            patrolLockedAnimId = (int) PetAnim::lookLeft;
            forceAnimation (patrolLockedAnimId);
            break;

        case PatrolAction::moveLeftFast:
            patrolActionTicksRemaining = patrolFastMoveTicks;
            patrolFaceLeft = true;
            patrolMirrorX = false;
            patrolActionMoveDir = -1.0f;
            patrolActionSpeedPxPerTick = 1.25f;
            patrolLockedAnimId = (int) PetAnim::moveLeft;
            forceAnimation (patrolLockedAnimId);
            break;

        case PatrolAction::moveRightFast:
            patrolActionTicksRemaining = patrolFastMoveTicks;
            patrolFaceLeft = false;
            patrolMirrorX = true;
            patrolActionMoveDir = 1.0f;
            patrolActionSpeedPxPerTick = 1.25f;
            patrolLockedAnimId = (int) PetAnim::moveLeft;
            forceAnimation (patrolLockedAnimId);
            break;

        case PatrolAction::talk:
            patrolActionTicksRemaining = patrolCycleTicks;
            patrolFaceLeft = true;
            patrolMirrorX = false;
            patrolActionMoveDir = 0.0f;
            patrolActionSpeedPxPerTick = 0.0f;
            showSpeechBubble = true;
            currentSpeechText = pickExclusiveIdleLineForCurrentLevel();
            patrolLockedAnimId = randomAnimFrom ({ (int) PetAnim::talkHappier,
                                                   (int) PetAnim::talkHappiest,
                                                   (int) PetAnim::talkShy });
            forceAnimation (patrolLockedAnimId);
            break;

        case PatrolAction::jumpFight:
            patrolActionTicksRemaining = jumpFightTotalTicks;
            patrolFaceLeft = true;
            patrolMirrorX = false;
            patrolActionMoveDir = 0.0f;
            patrolActionSpeedPxPerTick = 0.0f;
            jumpFightActive = true;
            jumpFightTick = 0;
            jumpFightBaseY = petPos.y;
            patrolLockedAnimId = (int) PetAnim::fight;
            forceAnimation (patrolLockedAnimId);
            break;

        case PatrolAction::beatBounce:
        {
            bondActionTick = 0;
            bondActionTotalTicks = 64; // 3.2s 节拍三连跳步
            bondActionBaseY = petPos.y;
            patrolActionTicksRemaining = bondActionTotalTicks;
            patrolFaceLeft = true;
            patrolMirrorX = false;
            patrolActionMoveDir = 0.0f;
            patrolActionSpeedPxPerTick = 0.0f;
            showSpeechBubble = true;
            currentSpeechText = pickExclusiveIdleLineForCurrentLevel();
            patrolLockedAnimId = randomAnimFrom ({ (int) PetAnim::talkHappy,
                                                   (int) PetAnim::talkHappier,
                                                   (int) PetAnim::talkHappiest });
            forceAnimation (patrolLockedAnimId);
            break;
        }

        case PatrolAction::affectionDash:
        {
            bondActionTick = 0;
            bondActionTotalTicks = 76; // 3.8s 爱心来回冲刺 + 害羞收尾
            bondActionBaseY = petPos.y;
            const auto area = getLocalBounds();
            const float centerX = (float) area.getWidth() * 0.5f;
            bondActionDashDir = (petGroundAnchorX <= centerX) ? 1.0f : -1.0f;
            patrolActionTicksRemaining = bondActionTotalTicks;
            patrolFaceLeft = (bondActionDashDir < 0.0f);
            patrolMirrorX = (bondActionDashDir > 0.0f);
            patrolActionMoveDir = bondActionDashDir;
            patrolActionSpeedPxPerTick = 1.65f;
            showSpeechBubble = true;
            currentSpeechText = pickExclusiveIdleLineForCurrentLevel();
            patrolLockedAnimId = randomAnimFrom ({ (int) PetAnim::runLeftToLike,
                                                   (int) PetAnim::moveLeft });
            forceAnimation (patrolLockedAnimId);
            break;
        }

        case PatrolAction::starEncore:
        {
            bondActionTick = 0;
            bondActionTotalTicks = 72; // 3.6s 星光双段高跃 + 金星烟花
            bondActionBaseY = petPos.y;
            patrolActionTicksRemaining = bondActionTotalTicks;
            patrolFaceLeft = true;
            patrolMirrorX = false;
            patrolActionMoveDir = 0.0f;
            patrolActionSpeedPxPerTick = 0.0f;
            showSpeechBubble = true;
            currentSpeechText = pickExclusiveIdleLineForCurrentLevel();
            patrolLockedAnimId = randomAnimFrom ({ (int) PetAnim::talkHappiest,
                                                   (int) PetAnim::full });
            forceAnimation (patrolLockedAnimId);
            break;
        }

        case PatrolAction::soulmateSerenade:
        {
            bondActionTick = 0;
            bondActionTotalTicks = 96; // 4.8s 满级三段式心心大巡演
            bondActionBaseY = petPos.y;
            patrolActionTicksRemaining = bondActionTotalTicks;
            patrolFaceLeft = true;
            patrolMirrorX = false;
            patrolActionMoveDir = 0.0f;
            patrolActionSpeedPxPerTick = 0.0f;
            showSpeechBubble = true;
            currentSpeechText = pickExclusiveIdleLineForCurrentLevel();
            patrolLockedAnimId = randomAnimFrom ({ (int) PetAnim::talkShy,
                                                   (int) PetAnim::talkHappiest });
            forceAnimation (patrolLockedAnimId);
            break;
        }
    }
}

bool VirtuPetModule::isBondSignatureAction (PatrolAction action) noexcept
{
    return action == PatrolAction::beatBounce
        || action == PatrolAction::affectionDash
        || action == PatrolAction::starEncore
        || action == PatrolAction::soulmateSerenade;
}

VirtuPetModule::PatrolAction VirtuPetModule::getHighestUnlockedBondAction() const noexcept
{
    const int lv = getIntimacyLevel();
    if (lv >= 9) return PatrolAction::soulmateSerenade;
    if (lv >= 7) return PatrolAction::starEncore;
    if (lv >= 5) return PatrolAction::affectionDash;
    if (lv >= 3) return PatrolAction::beatBounce;
    return PatrolAction::talk;
}

void VirtuPetModule::stepBondSignatureAction()
{
    if (! isBondSignatureAction (currentPatrolAction) || bondActionTotalTicks <= 0)
        return;

    const auto frame = getCurrentFrame();
    const auto sz = frame.isNull() ? juce::Point<int> (36, 36) : getScaledFrameSize (frame);
    const float floorY = getStageFloorYForHeight (sz.y);
    bondActionBaseY = floorY;
    const float petCenterX = petGroundAnchorX;
    const float petTopY    = petPos.y;

    const int t = bondActionTick;
    const int total = juce::jmax (1, bondActionTotalTicks);

    switch (currentPatrolAction)
    {
        case PatrolAction::beatBounce:
        {
            // 三拍节拍弹跳，每拍切换左右朝向并在顶点飘出星/爱心粒子
            const float progress = (float) t / (float) total;
            const float hop = std::abs (std::sin (progress * juce::MathConstants<float>::pi * 3.0f));
            petPos.y = bondActionBaseY - hop * 7.5f;

            if (t == 21 || t == 42)
            {
                patrolMirrorX = ! patrolMirrorX;
                patrolFaceLeft = ! patrolMirrorX;
            }
            if (t == 10 || t == 31 || t == 52)
                spawnFeedParticles (petCenterX, petTopY + 2.0f, 3, false, false);
            break;
        }

        case PatrolAction::affectionDash:
        {
            // Phase A (0..23): 欢快冲刺 + 爱心足迹；Phase B (24..47): 折返冲刺；Phase C (48..75): 害羞小跳撒娇
            if (t < 24)
            {
                patrolActionMoveDir = bondActionDashDir;
                patrolActionSpeedPxPerTick = 1.65f;
                patrolMirrorX = (bondActionDashDir > 0.0f);
                patrolFaceLeft = ! patrolMirrorX;
                const float bounce = std::abs (std::sin ((float) t * 0.45f)) * 2.5f;
                petPos.y = bondActionBaseY - bounce;
                if (t % 6 == 2)
                    spawnFeedParticles (petCenterX, petTopY + (float) sz.y * 0.35f, 1, false, false);
            }
            else if (t < 48)
            {
                const float revDir = -bondActionDashDir;
                patrolActionMoveDir = revDir;
                patrolActionSpeedPxPerTick = 1.65f;
                patrolMirrorX = (revDir > 0.0f);
                patrolFaceLeft = ! patrolMirrorX;
                const float bounce = std::abs (std::sin ((float) t * 0.45f)) * 2.5f;
                petPos.y = bondActionBaseY - bounce;
                if (t % 6 == 2)
                    spawnFeedParticles (petCenterX, petTopY + (float) sz.y * 0.35f, 1, false, false);
            }
            else
            {
                if (t == 48)
                {
                    patrolActionMoveDir = 0.0f;
                    patrolActionSpeedPxPerTick = 0.0f;
                    patrolMirrorX = false;
                    patrolFaceLeft = true;
                    patrolLockedAnimId = randomAnimFrom ({ (int) PetAnim::talkShy, (int) PetAnim::talkHappiest });
                    forceAnimation (patrolLockedAnimId);
                    spawnFeedParticles (petCenterX, petTopY + 2.0f, 5, false, false);
                }
                const float p = (float) (t - 48) / (float) juce::jmax (1, total - 48);
                const float hop = std::abs (std::sin (p * juce::MathConstants<float>::pi * 2.0f));
                petPos.y = bondActionBaseY - hop * 5.0f;
            }
            break;
        }

        case PatrolAction::starEncore:
        {
            // 双段高跃 + 空中转身 + 顶点金星爱心烟花
            const float progress = (float) t / (float) total;
            const float hop = std::abs (std::sin (progress * juce::MathConstants<float>::pi * 2.0f));
            petPos.y = bondActionBaseY - hop * 10.5f;

            if (t == 36)
            {
                patrolMirrorX = ! patrolMirrorX;
                patrolFaceLeft = ! patrolMirrorX;
                patrolLockedAnimId = randomAnimFrom ({ (int) PetAnim::full, (int) PetAnim::talkHappiest });
                forceAnimation (patrolLockedAnimId);
            }
            if (t == 18 || t == 54)
                spawnFeedParticles (petCenterX, petTopY + 1.0f, 7, false, false);
            break;
        }

        case PatrolAction::soulmateSerenade:
        {
            // 阶段 1 (0..23): 害羞小摇摆；阶段 2 (24..65): 三连跃转体舞；阶段 3 (66..95): 满级爱心金星喷泉大结局
            if (t < 24)
            {
                const float sway = std::abs (std::sin ((float) t * 0.28f)) * 2.2f;
                petPos.y = bondActionBaseY - sway;
                if (t == 6 || t == 18)
                    spawnFeedParticles (petCenterX, petTopY + 2.0f, 2, false, false);
            }
            else if (t < 66)
            {
                if (t == 24)
                {
                    patrolLockedAnimId = randomAnimFrom ({ (int) PetAnim::talkHappiest, (int) PetAnim::talkHappy });
                    forceAnimation (patrolLockedAnimId);
                }
                if (t == 38 || t == 52)
                {
                    patrolMirrorX = ! patrolMirrorX;
                    patrolFaceLeft = ! patrolMirrorX;
                }
                const float p = (float) (t - 24) / 42.0f;
                const float hop = std::abs (std::sin (p * juce::MathConstants<float>::pi * 3.0f));
                petPos.y = bondActionBaseY - hop * 9.5f;
                if (t == 31 || t == 45 || t == 59)
                    spawnFeedParticles (petCenterX, petTopY + 1.0f, 4, false, false);
            }
            else
            {
                if (t == 66)
                {
                    patrolMirrorX = false;
                    patrolFaceLeft = true;
                    patrolLockedAnimId = randomAnimFrom ({ (int) PetAnim::full, (int) PetAnim::talkHappiest });
                    forceAnimation (patrolLockedAnimId);
                    spawnFavoriteHeartCritBurst (petCenterX, petTopY + 1.0f);
                }
                const float p = (float) (t - 66) / (float) juce::jmax (1, total - 66);
                const float hop = std::abs (std::sin (p * juce::MathConstants<float>::pi * 2.0f));
                petPos.y = bondActionBaseY - hop * 6.5f;
            }
            break;
        }

        default:
            break;
    }

    ++bondActionTick;
    if (bondActionTick >= bondActionTotalTicks)
        petPos.y = bondActionBaseY;
}

void VirtuPetModule::stepJumpFight()
{
    if (! jumpFightActive)
        return;

    const float progress = (float) jumpFightTick / (float) juce::jmax (1, jumpFightTotalTicks - 1);
    const float phase = progress * juce::MathConstants<float>::twoPi * (float) jumpFightCount;
    const float hop = juce::jmax (0.0f, std::sin (phase));
    petPos.y = jumpFightBaseY - hop * jumpFightAmplitudePx;

    ++jumpFightTick;
    if (jumpFightTick >= jumpFightTotalTicks)
    {
        jumpFightActive = false;
        petPos.y = jumpFightBaseY;
    }
}

void VirtuPetModule::stepPatrolAction()
{
    if (motionMode != MotionMode::patrol)
        return;

    const bool allowMovement = (! focused) || (currentPatrolAction == PatrolAction::affectionDash);

    auto finishCurrentAction = [this]()
    {
        patrolActionTicksRemaining = 0;
        patrolCooldownTicksRemaining = patrolCycleTicks;
        patrolMirrorX = false;
        patrolActionMoveDir = 0.0f;
        patrolActionSpeedPxPerTick = 0.0f;
        jumpFightActive = false;
        bondActionTick = 0;
        bondActionTotalTicks = 0;

        patrolLockedAnimId = hasAnimation ((int) PetAnim::dazeThenWalkLeft)
                                 ? (int) PetAnim::dazeThenWalkLeft
                                 : 0;
        if (showSpeechBubble)
        {
            showSpeechBubble = false;
            currentSpeechText.clear();
        }
        if (patrolLockedAnimId > 0)
            forceAnimation (patrolLockedAnimId);
    };

    // Lv.9 满级常驻轻微像素星光氛围（约每 4.5 秒飘出 1 颗小爱心/星）
    if (getIntimacyLevel() >= 9 && activeParticles.size() < 6)
    {
        if (--lv9AuraCooldownTicks <= 0)
        {
            lv9AuraCooldownTicks = 90;
            spawnFeedParticles (petGroundAnchorX, petPos.y + 3.0f, 1, false, false);
        }
    }

    if (patrolActionTicksRemaining > 0)
    {
        if (allowMovement)
            petGroundAnchorX += patrolActionMoveDir * patrolActionSpeedPxPerTick;

        if (jumpFightActive)
            stepJumpFight();

        if (isBondSignatureAction (currentPatrolAction))
            stepBondSignatureAction();

        const bool isEdgeStopAction = currentPatrolAction == PatrolAction::lookLeftSlow
                                   || currentPatrolAction == PatrolAction::lookRightSlow
                                   || currentPatrolAction == PatrolAction::moveLeftFast
                                   || currentPatrolAction == PatrolAction::moveRightFast;

        if (isEdgeStopAction)
        {
            const auto frame = getCurrentFrame();
            if (! frame.isNull())
            {
                const auto area = getLocalBounds();
                const auto playArea = area.withTrimmedTop (juce::jmin (hudHeight, area.getHeight()));
                const float halfW = (float) getScaledFrameSize (frame).x * 0.5f;
                const float anchorMin = juce::jmin (halfW, (float) playArea.getWidth() - halfW);
                const float anchorMax = juce::jmax (halfW, (float) playArea.getWidth() - halfW);

                petGroundAnchorX = juce::jlimit (anchorMin, anchorMax, petGroundAnchorX);

                const bool hitLeftEdge = petGroundAnchorX <= anchorMin + 0.01f;
                const bool hitRightEdge = petGroundAnchorX >= anchorMax - 0.01f;
                if (hitLeftEdge || hitRightEdge)
                {
                    finishCurrentAction();
                    return;
                }
            }
        }

        --patrolActionTicksRemaining;
        if (patrolActionTicksRemaining <= 0)
            finishCurrentAction();

        return;
    }

    if (patrolCooldownTicksRemaining > 0)
    {
        --patrolCooldownTicksRemaining;
        if (patrolCooldownTicksRemaining > 0)
            return;
    }

    juce::Array<PatrolAction> candidates;

    const auto area = getLocalBounds();
    const auto playArea = area.withTrimmedTop (juce::jmin (hudHeight, area.getHeight()));
    const float playCenterX = (float) playArea.getWidth() * 0.5f;

    if (petGroundAnchorX <= playCenterX)
    {
        // 在左侧：不随机到行为1和3（向左）
        candidates.add (PatrolAction::lookRightSlow);
        candidates.add (PatrolAction::moveRightFast);
    }
    else
    {
        // 在右侧：不随机到行为2和4（向右）
        candidates.add (PatrolAction::lookLeftSlow);
        candidates.add (PatrolAction::moveLeftFast);
    }

    candidates.add (PatrolAction::talk);
    candidates.add (PatrolAction::jumpFight);

    // 按好感等级将已解锁的专属羁绊动作加入日常自主巡逻池
    const int lv = getIntimacyLevel();
    if (lv >= 3)
        candidates.add (PatrolAction::beatBounce);
    if (lv >= 5)
        candidates.add (PatrolAction::affectionDash);
    if (lv >= 7)
        candidates.add (PatrolAction::starEncore);
    if (lv >= 9)
    {
        candidates.add (PatrolAction::soulmateSerenade);
        candidates.add (PatrolAction::soulmateSerenade); // 满级更高概率表演大巡演
    }

    beginPatrolAction (candidates.getReference (juce::Random::getSystemRandom().nextInt (candidates.size())));
}

juce::String VirtuPetModule::getRoleName() const noexcept
{
    return roleName;
}

float VirtuPetModule::getHunger() const noexcept
{
    return hunger;
}

float VirtuPetModule::getHealth() const noexcept
{
    return health;
}

void VirtuPetModule::restorePersistentState (const juce::String& savedRoleName,
                                               float savedHunger,
                                               float savedHealth)
{
    hunger = juce::jlimit (0.0f, 100.0f, savedHunger);
    health = juce::jlimit (0.0f, 100.0f, savedHealth);
    intimacyPoints_ = 0;
    lastFeedWasFavoriteCrit_ = false;

    if (savedRoleName.isEmpty())
    {
        // 新建模块（或延迟构造且无存档角色）：确保角色帧已加载
        if (availableAnimIds.isEmpty() && eggFrames.isEmpty())
            loadRandomRoleAnimations();
        repaintSelfAndParent();
        return;
    }

    const auto root = findVirtuPetAssetsRoot();
    const auto mirrorRoot = findVirtuPetMirrorAssetsRoot();
    if (root.isDirectory())
    {
        juce::Array<juce::File> roleDirs;
        root.findChildFiles (roleDirs, juce::File::findDirectories, false);

        for (const auto& dir : roleDirs)
        {
            if (dir.getFileName() == savedRoleName)
            {
                if (loadRoleFramesFromDirectory (dir, mirrorRoot, animFrames, animFramesRight, availableAnimIds))
                {
                    roleName = savedRoleName;
                    currentAnimId = 1;
                    currentFrameIdx = 0;
                    eggTapCount = 0;
                    eggWobbleTicks = 0;
                    interactiveBubbleTicks = 0;
                    interactiveBubbleText.clear();
                    hasPetPosition = false;
                    motionMode = MotionMode::patrol;
                    beginPatrolCycle();
                    repaintSelfAndParent();
                    return;
                }
                break;
            }
        }
    }

    // 如果找不到历史角色：若之前延迟加载则补载随机角色，否则保留当前随机角色
    if (availableAnimIds.isEmpty() && eggFrames.isEmpty())
        loadRandomRoleAnimations();
    beginPatrolCycle();
    repaintSelfAndParent();
}

juce::ValueTree VirtuPetModule::saveModuleSpecificState() const
{
    juce::ValueTree st ("state");
    st.setProperty ("intimacyPoints", intimacyPoints_, nullptr);
    st.setProperty ("intimacyLevel",  getIntimacyLevel(), nullptr);
    if (roleName.isNotEmpty())
        st.setProperty ("roleName", roleName, nullptr);
    st.setProperty ("hunger", (double) hunger, nullptr);
    st.setProperty ("health", (double) health, nullptr);
    return st;
}

void VirtuPetModule::restoreModuleSpecificState (const juce::ValueTree& state)
{
    if (! state.isValid())
    {
        intimacyPoints_ = 0;
        repaintSelfAndParent (getHudBounds());
        return;
    }

    int restoredPts = 0;
    if (state.hasProperty ("intimacyPoints"))
    {
        restoredPts = juce::jlimit (0, 9999, (int) state.getProperty ("intimacyPoints", 0));
    }
    else if (state.hasProperty ("intimacyLevel"))
    {
        static constexpr int kThresholds[9] = { 0, 2, 5, 9, 14, 20, 27, 35, 45 };
        const int lvl = juce::jlimit (1, 9, (int) state.getProperty ("intimacyLevel", 1));
        restoredPts = kThresholds[lvl - 1];
    }

    if (state.hasProperty ("roleName"))
    {
        const auto stRole = state.getProperty ("roleName").toString();
        if (stRole.isNotEmpty() && (stRole != roleName || isInEggPhase()))
        {
            const float stHng = (float) (double) state.getProperty ("hunger", (double) hunger);
            const float stHp  = (float) (double) state.getProperty ("health", (double) health);
            restorePersistentState (stRole, stHng, stHp);
        }
    }

    intimacyPoints_ = restoredPts;
    repaintSelfAndParent (getHudBounds());
}

void VirtuPetModule::stepWander()

{
    const auto oldMode = motionMode;
    const int oldAnimId = currentAnimId;
    const int oldFrameIdx = currentFrameIdx;
    const auto oldPos = petPos;
    const bool oldMirrorX = patrolMirrorX;
    const bool oldBubbleVisible = showSpeechBubble;
    const auto oldBubbleText = currentSpeechText;
    const auto oldFrame = getCurrentFrame();
    const auto oldPetBounds = getPetVisualBoundsFor (oldFrame, oldPos, oldBubbleVisible, oldBubbleText, oldMode);

    const auto frame = getCurrentFrame();
    if (frame.isNull())
        return;

    const auto area = getLocalBounds();
    const auto playArea = area.withTrimmedTop (juce::jmin (hudHeight, area.getHeight()));
    const auto sz = getScaledFrameSize (frame);
    const float halfW = (float) sz.x * 0.5f;
    const float anchorMin = juce::jmin (halfW, (float) playArea.getWidth() - halfW);
    const float anchorMax = juce::jmax (halfW, (float) playArea.getWidth() - halfW);
    const float floorY = getStageFloorYForHeight (sz.y);

    if (! hasPetPosition)
    {
        petGroundAnchorX = juce::jlimit (anchorMin, anchorMax, (anchorMin + anchorMax) * 0.5f);
        petPos = { juce::jlimit (0.0f, (float) juce::jmax (0, playArea.getWidth() - sz.x), petGroundAnchorX - halfW), floorY };
        jumpFightBaseY = floorY;
        bondActionBaseY = floorY;
        hasPetPosition = true;
    }

    switch (motionMode)
    {
        case MotionMode::egg:
        case MotionMode::hatching:
            petPos.y = floorY;
            break;

        case MotionMode::toilet:
            petPos.y = floorY;
            toiletTicksRemaining = juce::jmax (0, toiletTicksRemaining - 1);
            break;

        case MotionMode::patrol:
        {
            if (! jumpFightActive && ! isBondSignatureAction (currentPatrolAction))
                petPos.y = floorY;

            stepPatrolAction();
            break;
        }

        case MotionMode::startledIntro:
            break;

        case MotionMode::falling:
        {
            fallVelocityPxPerTick += gravityPxPerTick2;
            petPos.y += fallVelocityPxPerTick;

            if (petPos.y >= floorY)
            {
                petPos.y = floorY;
                switchMotionMode (MotionMode::landingFall);
            }

            break;
        }

        case MotionMode::landingFall:
            petPos.y = floorY;
            break;

        case MotionMode::carried:
            // petPos 同步（含夹持与锚点更新）已由 mouseDrag 在每次鼠标移动时实时完成。
            // 动画帧推进由 stepOneFrame + flushVisualRepaintQueue 处理。
            // 此处不做额外计算，避免与 mouseDrag 重绘路径竞争导致 non-opaque 组件闪烁。
            break;

        case MotionMode::drowsy:
        case MotionMode::sleeping:
            petPos.y = floorY;
            break;

        case MotionMode::eating:
        {
            petPos.y = floorY;

            if (--eatingAnimTicksRemaining <= 0)
            {
                const int oldEatingAnimId = eatingCurrentAnimId;
                for (int attempt = 0; attempt < 4; ++attempt)
                {
                    eatingCurrentAnimId = randomAnimFrom ({ (int) PetAnim::runLeftToFood,
                                                            (int) PetAnim::runLeftToHate,
                                                            (int) PetAnim::runLeftToLike,
                                                            (int) PetAnim::eatLeft });
                    if (eatingCurrentAnimId != oldEatingAnimId)
                        break;
                }

                eatingAnimTicksRemaining = eatingSwitchTicks;
                forceAnimation (eatingCurrentAnimId, true);
            }

            if (--eatingMoveRetargetTicksRemaining <= 0)
            {
                eatingMoveDir = juce::Random::getSystemRandom().nextBool() ? 1.0f : -1.0f;
                eatingMoveRetargetTicksRemaining = juce::Random::getSystemRandom().nextInt (ticksPerSecond * 2) + ticksPerSecond / 2;
            }

            eatingMirrorX = (eatingMoveDir > 0.0f);
            const float eatingSpeedByHealth = juce::jmap (juce::jlimit (0.0f, 100.0f, health),
                                                          0.0f,
                                                          100.0f,
                                                          eatingMoveSpeedPxPerTick * 0.5f,
                                                          eatingMoveSpeedPxPerTick * 1.8f);
            petGroundAnchorX += eatingMoveDir * eatingSpeedByHealth;
            if (petGroundAnchorX <= anchorMin + 0.01f)
            {
                petGroundAnchorX = anchorMin;
                eatingMoveDir = 1.0f;
                eatingMirrorX = true;
            }
            else if (petGroundAnchorX >= anchorMax - 0.01f)
            {
                petGroundAnchorX = anchorMax;
                eatingMoveDir = -1.0f;
                eatingMirrorX = false;
            }
            break;
        }

        case MotionMode::hungry:
        case MotionMode::starving:
        case MotionMode::sick:
        case MotionMode::criticalSick:
        case MotionMode::dead:
            petPos.y = floorY;
            break;
    }

    petGroundAnchorX = juce::jlimit (anchorMin, anchorMax, petGroundAnchorX);

    const float minX = 0.0f;
    const float maxX = (float) juce::jmax (0, playArea.getWidth() - sz.x);
    petPos.x = juce::jlimit (minX, maxX, petGroundAnchorX - halfW);
    petPos.y = juce::jlimit ((float) playArea.getY(), floorY, petPos.y);

    const auto newPetBounds = getCurrentPetVisualBounds();
    const bool moved = std::abs (petPos.x - oldPos.x) > 0.01f || std::abs (petPos.y - oldPos.y) > 0.01f;
    const bool changed = moved
                      || oldMirrorX != patrolMirrorX
                      || oldMode != motionMode
                      || oldAnimId != currentAnimId
                      || oldFrameIdx != currentFrameIdx
                      || oldBubbleVisible != showSpeechBubble
                      || oldBubbleText != currentSpeechText
                      || oldPetBounds != newPetBounds;

    if (changed)
        enqueuePetDirtyRepaint (oldPetBounds.getUnion (newPetBounds));
}

juce::Rectangle<int> VirtuPetModule::getFocusBounds() const
{
    return getLocalBounds().reduced (1);
}

juce::Rectangle<int> VirtuPetModule::getDeleteButtonBounds() const
{
    auto focus = getFocusBounds();
    return { focus.getRight() - deleteButtonSize - 2, focus.getY() + 2, deleteButtonSize, deleteButtonSize };
}

juce::Rectangle<int> VirtuPetModule::getFeedButtonBounds() const
{
    if (! focused || getWidth() < 36 || getHeight() < 48)
        return {};
    auto focus = getFocusBounds();
    if (getWidth() < 96)
        return { focus.getX() + 2, 19, 15, 15 };
    const int btnW = (getWidth() < 140) ? 38 : 44;
    return { focus.getX() + 3, 19, btnW, 15 };
}

juce::Rectangle<int> VirtuPetModule::getIntimacyBadgeBounds() const
{
    if (! focused || getWidth() < 64 || getHeight() < 64)
        return {};

    const auto focus = getFocusBounds();
    constexpr int badgeW = 40;

    if (getWidth() >= 180)
    {
        const auto delRc = getDeleteButtonBounds();
        return { delRc.getX() - 3 - badgeW, 19, badgeW, 15 };
    }

    if (getHeight() >= 84)
        return { focus.getRight() - 3 - badgeW, 36, badgeW, 14 };

    const auto delRc = getDeleteButtonBounds();
    const int leftAnchor = getFeedButtonBounds().getRight();
    if (delRc.getX() - leftAnchor >= badgeW + 6)
        return { delRc.getX() - 3 - badgeW, 19, badgeW, 15 };

    return {};
}

void VirtuPetModule::showContextPopupMenu (juce::Point<int> localPos)
{
    juce::PopupMenu menu;
    juce::String header = y2k::tr ("VirtuPet");
    if (roleName.isNotEmpty() && ! isInEggPhase())
    {
        header << juce::String::fromUTF8 (" \xc2\xb7 ")
               << y2k::tr (roleName)
               << " (Lv." << juce::String (getIntimacyLevel())
               << " " << getIntimacyTierTitle() << ")";
    }
    menu.addSectionHeader (header);

    menu.addItem (1, y2k::tr ("Feed Pet"));

    if (! isInEggPhase() && getIntimacyLevel() >= 3)
        menu.addItem (4, y2k::tr (juce::String::fromUTF8 ("Perform Bond Trick \xe2\x99\xaa")));

    const bool hasWsMenu = (bool) onRightClick;
    const bool canRemove = (! isPanelLayoutLocked (*this)) && (bool) onCloseClicked;
    if (hasWsMenu || canRemove)
        menu.addSeparator();
    if (hasWsMenu)
        menu.addItem (2, y2k::tr ("Workspace Menu..."));
    if (canRemove)
        menu.addItem (3, y2k::tr ("Remove Pet..."));

    auto opts = juce::PopupMenu::Options()
                    .withTargetComponent (this)
                    .withTargetScreenArea (localAreaToGlobal (juce::Rectangle<int> (localPos.x, localPos.y, 1, 1)));
    opts = PinkXP::withFullScreenMenuArea (opts, *this);

    juce::Component::SafePointer<VirtuPetModule> safeThis (this);
    menu.showMenuAsync (opts, [safeThis, localPos] (int result)
    {
        if (safeThis == nullptr || result <= 0)
            return;

        if (result == 1)
        {
            safeThis->triggerInteractiveFeedOrPat (localPos, true);
        }
        else if (result == 2)
        {
            if (safeThis->onRightClick)
                safeThis->onRightClick (*safeThis, localPos);
        }
        else if (result == 3)
        {
            safeThis->showConfirmOverlay();
        }
        else if (result == 4)
        {
            safeThis->triggerBondSignatureAction (true);
        }
    });
}

// 悬停提示：VirtuPet 顶部聚焦后显示 [FEED]、[Lv.X ♥] 与右上角 × 删除按钮
ModulePanel::HoverHelp VirtuPetModule::getHoverHelp (juce::Point<int> localPos) const
{
    HoverHelp h;

    if (focused && getFeedButtonBounds().contains (localPos))
    {
        h.text = y2k::help::make ("Feed pet",
                                  "Drop a Y2K pixel snack to feed, heal, or revive your pet. "
                                  "You can also click anywhere inside the box!");
        return h;
    }

    if (focused && getIntimacyBadgeBounds().contains (localPos))
    {
        const int lv = getIntimacyLevel();
        juce::String desc;
        if (lv >= 9)
        {
            desc = y2k::trf (juce::String::fromUTF8 ("Lv.{0} ({1}) \xe2\x80\x94 MAX bond! All exclusive lines & actions unlocked. Favorite snack: {2} (2x \xe2\x99\xa5)."),
                             juce::String (lv),
                             getIntimacyTierTitle(),
                             getFavoriteSnackName());
        }
        else
        {
            const int nextUnlockLv = (lv < 3) ? 3 : (lv < 5) ? 5 : (lv < 7) ? 7 : 9;
            desc = y2k::trf (juce::String::fromUTF8 ("Lv.{0} ({1}) \xe2\x80\x94 Feed or pat to unlock exclusive lines & actions (next at Lv.{2})! Favorite snack: {3} (2x \xe2\x99\xa5)."),
                             juce::String (lv),
                             getIntimacyTierTitle(),
                             juce::String (nextUnlockLv),
                             getFavoriteSnackName());
        }
        h.text = y2k::help::make ("Intimacy Level", desc);
        return h;
    }

    if (focused && getDeleteButtonBounds().contains (localPos))
    {
        h.text = y2k::help::make ("Remove pet", "Say goodbye to this pet (asks for confirmation). "
                                                "A new egg can be added with a right-click.");
        return h;
    }

    h.text = y2k::help::moduleHelp (ModuleType::virtuPet);
    if (isInEggPhase())
        h.text << "\n\nStill an egg: play music or click to hatch it!";
    else
        h.text << "\n\nTip: Click inside to drop pixel snacks or pat your pet!";
    h.contentZone = true;
    return h;
}

bool VirtuPetModule::hasActiveFeedInteraction() const noexcept
{
    return ! activeSnacks.empty()
        || ! activeParticles.empty()
        || feedPhase != FeedPhase::none
        || interactiveBubbleTicks > 0
        || eggWobbleTicks > 0;
}

void VirtuPetModule::triggerEggHatchHintBubble()
{
    showInteractiveBubble (y2k::tr (juce::String::fromUTF8 ("Click 3x to hatch! \xe2\x99\xaa")), 3 * ticksPerSecond);
}

void VirtuPetModule::showInteractiveBubble (const juce::String& displayText, int durationTicks)
{
    const auto oldBounds = getCurrentPetVisualBounds().getUnion (getInteractiveOverlayVisualBounds());
    interactiveBubbleText = displayText;
    interactiveBubbleTicks = juce::jmax (10, durationTicks);

    // 确保蛋模式 (5Hz) 下弹出的 60-tick 气泡严格以 20Hz 计时 (= 精确 3.0 秒)
    if (currentVisualHz < ticksPerSecond)
    {
        currentVisualHz  = ticksPerSecond;
        currentTickDtSec = 1.0f / (float) ticksPerSecond;
        if (! offlineDeterministicClock_)
            startTimerHz (ticksPerSecond);
    }

    enqueuePetDirtyRepaint (oldBounds.getUnion (getCurrentPetVisualBounds()));
}

VirtuPetModule::SnackKind VirtuPetModule::getFavoriteSnackKind() const noexcept
{
    if (roleName.isEmpty())
        return SnackKind::berryCake;

    juce::uint32 h = 2166136261u;
    const auto lower = roleName.toLowerCase();
    for (int i = 0; i < lower.length(); ++i)
    {
        h ^= (juce::uint32) lower[i];
        h *= 16777619u;
    }
    return static_cast<SnackKind> (h % 5u);
}

int VirtuPetModule::getFavoriteSnackIndex() const noexcept
{
    return (int) getFavoriteSnackKind();
}

juce::String VirtuPetModule::getFavoriteSnackName() const
{
    switch (getFavoriteSnackKind())
    {
        case SnackKind::onigiri:     return y2k::tr ("Rice Ball");
        case SnackKind::cyberBurger: return y2k::tr ("Cyber Burger");
        case SnackKind::berryCake:   return y2k::tr ("Berry Cake");
        case SnackKind::pixelSoda:   return y2k::tr ("Pixel Soda");
        case SnackKind::starCookie:
        default:                     return y2k::tr ("Star Cookie");
    }
}

int VirtuPetModule::computeIntimacyLevelFromPoints (int points) noexcept
{
    static constexpr int kThresholds[9] = { 0, 2, 5, 9, 14, 20, 27, 35, 45 };
    const int safePts = juce::jmax (0, points);
    for (int i = 8; i >= 0; --i)
        if (safePts >= kThresholds[i])
            return i + 1;
    return 1;
}

int VirtuPetModule::getIntimacyLevel() const noexcept
{
    return computeIntimacyLevelFromPoints (intimacyPoints_);
}

int VirtuPetModule::getIntimacyTier() const noexcept
{
    const int lv = getIntimacyLevel();
    if (lv >= 9) return 4;
    if (lv >= 7) return 3;
    if (lv >= 5) return 2;
    if (lv >= 3) return 1;
    return 0;
}

juce::String VirtuPetModule::getIntimacyTierTitle() const
{
    switch (getIntimacyTier())
    {
        case 4:  return y2k::tr ("MAX Soulmate");
        case 3:  return y2k::tr ("Soulmate Crew");
        case 2:  return y2k::tr ("Studio Bestie");
        case 1:  return y2k::tr ("Beat Buddy");
        default: return y2k::tr ("New Pal");
    }
}

juce::String VirtuPetModule::pickExclusiveIdleLineForCurrentLevel() const
{
    auto& rng = juce::Random::getSystemRandom();
    const int tier = getIntimacyTier();

    static const char* const kBaseLines[] = {
        "Hmm... I should keep practicing my idle face.",
        "I wonder what's for dinner today.",
        "Nice breeze. Let me zone out for a bit.",
        "Please wait, I'm thinking about life.",
        "Should I go find a snack now?"
    };
    static const char* const kTier1Lines[] = {
        "This beat hits right in my pixels \xe2\x99\xaa",
        "Saved u a front-row desk seat~",
        "Mix sounds fire today! Keep going \xe2\x99\xaa"
    };
    static const char* const kTier2Lines[] = {
        "Drink some water while mixing! \xe2\x99\xa5",
        "I memorized your favorite BPM \xe2\x99\xaa",
        "You + this track = unstoppable \xe2\x99\xa5"
    };
    static const char* const kTier3Lines[] = {
        "Our studio time is my whole world \xe2\x99\xa5",
        "Drop the bass! I'll watch the peak \xe2\x98\x85",
        "Hehe, smelling my favorite snack? \xe2\x99\xaa"
    };
    static const char* const kTier4Lines[] = {
        "MAX Lv.9 \xe2\x99\xa5 Forever your #1 desk pal!",
        "Even at 0 dBFS, my love never clips \xe2\x99\xa5",
        "Y2K forever! Let's make a classic \xe2\x98\x85"
    };

    if (tier >= 4)
        return juce::String::fromUTF8 (kTier4Lines[rng.nextInt (3)]);
    if (tier == 3)
        return juce::String::fromUTF8 (kTier3Lines[rng.nextInt (3)]);
    if (tier == 2)
        return juce::String::fromUTF8 (kTier2Lines[rng.nextInt (3)]);
    if (tier == 1)
        return juce::String::fromUTF8 (kTier1Lines[rng.nextInt (3)]);

    return juce::String::fromUTF8 (kBaseLines[rng.nextInt (5)]);
}

juce::String VirtuPetModule::pickExclusivePatLineForCurrentLevel() const
{
    auto& rng = juce::Random::getSystemRandom();
    const int tier = getIntimacyTier();

    static const char* const kBasePat[] = {
        "Hehe~ *purr*",
        "So cozy~",
        "Besties!!"
    };
    static const char* const kTier1Pat[] = {
        "Right behind the ears! \xe2\x99\xaa",
        "Desk buddy reporting in \xe2\x99\xaa"
    };
    static const char* const kTier2Pat[] = {
        "My favorite human!! *nuzzle* \xe2\x99\xa5",
        "Never leaving your desk, promise \xe2\x99\xa5"
    };
    static const char* const kTier3Pat[] = {
        "Heart synced to 128 BPM \xe2\x99\xa5",
        "Soulmate buff! Zero clipping \xe2\x98\x85"
    };
    static const char* const kTier4Pat[] = {
        "MAX LOVE!! \xe2\x98\x85\xe2\x99\xa5 You're my everything!",
        "Lv.9 Soulmate hug!! *sparkle* \xe2\x99\xa5"
    };

    if (tier >= 4)
        return y2k::tr (juce::String::fromUTF8 (kTier4Pat[rng.nextInt (2)]));
    if (tier == 3)
        return y2k::tr (juce::String::fromUTF8 (kTier3Pat[rng.nextInt (2)]));
    if (tier == 2)
        return y2k::tr (juce::String::fromUTF8 (kTier2Pat[rng.nextInt (2)]));
    if (tier == 1)
        return y2k::tr (juce::String::fromUTF8 (kTier1Pat[rng.nextInt (2)]));

    return y2k::tr (juce::String::fromUTF8 (kBasePat[rng.nextInt (3)]));
}

juce::String VirtuPetModule::getMilestoneUnlockBubbleText (int newLevel) const
{
    if (newLevel == 3)
        return y2k::tr (juce::String::fromUTF8 ("Lv.3 Unlocked! Beat Dance & new lines \xe2\x99\xaa"));
    if (newLevel == 5)
        return y2k::tr (juce::String::fromUTF8 ("Lv.5 Unlocked! Heart Zoomies & bestie talk \xe2\x99\xa5"));
    if (newLevel == 7)
        return y2k::tr (juce::String::fromUTF8 ("Lv.7 Unlocked! Star Encore & soulmate talk \xe2\x98\x85"));
    if (newLevel >= 9)
        return y2k::tr (juce::String::fromUTF8 ("MAX Lv.9 \xe2\x99\xa5 Heart Serenade unlocked!"));
    return {};
}

bool VirtuPetModule::triggerBondSignatureAction (bool showLine)
{
    if (isInEggPhase() || motionMode == MotionMode::dead || getIntimacyLevel() < 3)
        return false;

    const auto action = getHighestUnlockedBondAction();
    if (! isBondSignatureAction (action))
        return false;

    silentTicks = 0;
    feedPhase = FeedPhase::none;
    if (motionMode != MotionMode::patrol)
        switchMotionMode (MotionMode::patrol);

    beginPatrolAction (action);
    if (! showLine)
    {
        showSpeechBubble = false;
        currentSpeechText.clear();
    }
    repaintSelfAndParent();
    return true;
}

void VirtuPetModule::setIntimacyPointsForTest (int points) noexcept
{
    intimacyPoints_ = juce::jlimit (0, 9999, points);
    repaintSelfAndParent (getHudBounds());
}

bool VirtuPetModule::addIntimacyPoints (int delta) noexcept
{
    if (delta <= 0)
        return false;
    const int prevLvl = getIntimacyLevel();
    intimacyPoints_ = juce::jlimit (0, 9999, intimacyPoints_ + delta);
    return getIntimacyLevel() > prevLvl;
}

void VirtuPetModule::spawnFavoriteHeartCritBurst (float centerX, float topY)
{
    auto& rng = juce::Random::getSystemRandom();
    for (int i = 0; i < 12; ++i)
    {
        if (activeParticles.size() >= 28)
            activeParticles.erase (activeParticles.begin());

        FeedParticle p;
        if (i % 4 == 3)
        {
            p.kind = ParticleKind::star;
            p.colour = juce::Colour (0xffffdf4d);
        }
        else
        {
            p.kind = ParticleKind::heart;
            p.colour = (i % 2 == 0) ? juce::Colour (0xffff2e88) : juce::Colour (0xffff7eb6);
        }
        p.vx = (rng.nextFloat() * 2.2f) - 1.1f;
        p.vy = -1.15f - rng.nextFloat() * 0.90f;
        p.maxTicks = 26 + rng.nextInt (12);
        p.ticksLeft = p.maxTicks;
        p.x = centerX + (rng.nextFloat() * 28.0f - 14.0f);
        p.y = topY + (rng.nextFloat() * 12.0f - 6.0f);
        activeParticles.push_back (p);
    }
}

void VirtuPetModule::spawnFeedParticles (float centerX,
                                         float topY,
                                         int count,
                                         bool includeCrumbs,
                                         bool includeHealPlus)
{
    auto& rng = juce::Random::getSystemRandom();
    for (int i = 0; i < count; ++i)
    {
        if (activeParticles.size() >= 24)
            activeParticles.erase (activeParticles.begin());

        FeedParticle p;
        if (includeCrumbs && (i % 2 == 1))
        {
            p.kind = ParticleKind::crumb;
            p.vx = (rng.nextFloat() * 2.4f) - 1.2f;
            p.vy = -1.0f - rng.nextFloat() * 1.1f;
            p.maxTicks = 12 + rng.nextInt (6);
            p.colour = (i % 4 == 1) ? juce::Colour (0xfff6b95e) : juce::Colour (0xffff85b8);
        }
        else if (includeHealPlus && (i % 3 == 2))
        {
            p.kind = ParticleKind::plus;
            p.vx = (rng.nextFloat() * 1.2f) - 0.6f;
            p.vy = -0.85f - rng.nextFloat() * 0.55f;
            p.maxTicks = 20 + rng.nextInt (8);
            p.colour = juce::Colour (0xff5bd48a);
        }
        else if (i % 2 == 0)
        {
            p.kind = ParticleKind::heart;
            p.vx = (rng.nextFloat() * 1.5f) - 0.75f;
            p.vy = -0.95f - rng.nextFloat() * 0.65f;
            p.maxTicks = 22 + rng.nextInt (10);
            p.colour = juce::Colour (0xffff4d94);
        }
        else
        {
            p.kind = ParticleKind::star;
            p.vx = (rng.nextFloat() * 1.6f) - 0.8f;
            p.vy = -0.90f - rng.nextFloat() * 0.65f;
            p.maxTicks = 20 + rng.nextInt (10);
            p.colour = juce::Colour (0xffffd84d);
        }

        p.x = centerX + (rng.nextFloat() * 20.0f - 10.0f);
        p.y = topY + (rng.nextFloat() * 10.0f - 4.0f);
        p.ticksLeft = p.maxTicks;
        activeParticles.push_back (p);
    }
}

void VirtuPetModule::triggerInteractiveFeedOrPat (juce::Point<int> localPos, bool fromFeedButton)
{
    const auto nowMs = juce::Time::getMillisecondCounter();
    if (nowMs - lastInteractMs <= 4200)
        interactCombo = juce::jmin (99, interactCombo + 1);
    else
        interactCombo = 1;
    lastInteractMs = nowMs;

    // 确保互动时立即进入 20Hz 丝滑帧率（离线导出时钟模式下不启动真实 Timer）
    if (currentVisualHz < 20)
    {
        currentVisualHz = 20;
        currentTickDtSec = 1.0f / 20.0f;
        if (! offlineDeterministicClock_)
            startTimerHz (20);
    }

    const auto area = getLocalBounds();
    const auto playArea = area.withTrimmedTop (juce::jmin (hudHeight, area.getHeight()));
    const auto frame = getCurrentFrame();
    const auto sz = frame.isNull() ? juce::Point<int> { 36 * getPetSpriteScale(), 36 * getPetSpriteScale() }
                                   : getScaledFrameSize (frame);
    const float stageFloorYf = getStageFloorYForHeight (sz.y);
    const float petCenterX = frame.isNull() ? (float) area.getCentreX()
                                            : (petPos.x + (float) sz.x * 0.5f);
    const float petTopY    = frame.isNull() ? (float) playArea.getCentreY() : petPos.y;

    // 1) 蛋 / 孵化阶段：敲壳互动加速破壳！
    if (motionMode == MotionMode::egg || motionMode == MotionMode::hatching)
    {
        eggWobbleTicks = 12;
        spawnFeedParticles (petCenterX, petTopY + 4.0f, 3, false, false);

        if (motionMode == MotionMode::egg)
        {
            ++eggTapCount;
            if (eggTapCount == 1)
            {
                showInteractiveBubble (y2k::tr ("*tap tap*"), 34);
            }
            else if (eggTapCount == 2)
            {
                showInteractiveBubble (y2k::tr ("*crack...*"), 34);
            }
            else
            {
                eggTapCount = 0;
                showInteractiveBubble (y2k::tr ("Hatching!!"), 44);
                switchMotionMode (MotionMode::hatching);
                spawnFeedParticles (petCenterX, petTopY + 2.0f, 5, false, true);
            }
        }
        repaintSelfAndParent();
        return;
    }

    // 唤醒睡眠 / 犯困计时
    silentTicks = 0;

    // 2) 若宠物已吃饱且直接点击在宠物身上（非点击 [FEED] 按钮、场上无待吃零食）→ 摸头撒娇互动！
    const juce::Rectangle<int> petHitBox ((int) std::floor (petPos.x) - 3,
                                          (int) std::floor (petPos.y) - 3,
                                          sz.x + 6,
                                          sz.y + 6);
    if (! fromFeedButton
        && activeSnacks.empty()
        && health > 60.0f
        && hunger >= 92.0f
        && petHitBox.contains (localPos))
    {
        hunger = juce::jmin (100.0f, hunger + 3.0f);
        health = juce::jmin (100.0f, health + 4.0f);
        const bool leveledUp = addIntimacyPoints (1);
        const int curLv = getIntimacyLevel();

        if (motionMode != MotionMode::patrol)
            switchMotionMode (MotionMode::patrol);

        const auto milestoneText = leveledUp ? getMilestoneUnlockBubbleText (curLv) : juce::String {};
        if (milestoneText.isNotEmpty() && triggerBondSignatureAction (false))
        {
            showInteractiveBubble (milestoneText, 64);
        }
        else if (curLv >= 3 && interactCombo >= 3 && triggerBondSignatureAction (false))
        {
            showInteractiveBubble (pickExclusivePatLineForCurrentLevel(), 54);
        }
        else
        {
            const float floorY = frame.isNull() ? petPos.y : stageFloorYf;
            feedPhase = FeedPhase::happyBounce;
            feedHappyTotalTicks = (curLv >= 5) ? 22 : 18;
            feedPhaseTicksRemaining = feedHappyTotalTicks;
            feedHappyBaseY = floorY;

            forceAnimation (randomAnimFrom ({ (int) PetAnim::talkHappiest,
                                              (int) PetAnim::talkShy,
                                              (int) PetAnim::talkHappier,
                                              (int) PetAnim::full }), true);
            if (curLv >= 9)
                spawnFavoriteHeartCritBurst (petCenterX, petTopY + 2.0f);
            else
                spawnFeedParticles (petCenterX, petTopY + 2.0f, (curLv >= 5) ? 7 : 5, false, false);

            if (leveledUp)
                showInteractiveBubble (y2k::trf (juce::String::fromUTF8 ("Level Up!! Lv.{0} \xe2\x99\xa5"), juce::String (curLv)), 50);
            else if (curLv >= 3)
                showInteractiveBubble (pickExclusivePatLineForCurrentLevel(), 48);
            else if (interactCombo >= 3)
                showInteractiveBubble (y2k::trf ("Love u!! x{0}", juce::String (interactCombo)), 46);
            else
                showInteractiveBubble (pickExclusivePatLineForCurrentLevel(), 44);
        }
        repaintSelfAndParent();
        return;
    }

    // 3) 急救复苏：若宠物处于死亡态，投喂直接满血唤醒去追零食！
    bool revivedNow = false;
    if (health <= 0.0f || motionMode == MotionMode::dead)
    {
        revivedNow = true;
        health = juce::jmax (40.0f, health + 40.0f);
        hunger = juce::jmax (30.0f, hunger + 30.0f);
        switchMotionMode (MotionMode::patrol);
        spawnFeedParticles (petCenterX, petTopY + 2.0f, 6, false, true);
        showInteractiveBubble (y2k::tr ("Revived! Thank u!!"), 52);
    }

    // 4) 投下一枚随机/轮换 Y2K 像素零食！
    if (activeSnacks.size() >= 4)
        activeSnacks.erase (activeSnacks.begin());

    DroppedSnack snack;
    snack.kind = static_cast<SnackKind> (nextSnackKindIdx % 5);
    nextSnackKindIdx = (nextSnackKindIdx + 1) % 5;

    const float minSnackX = 10.0f;
    const float maxSnackX = (float) juce::jmax (12, area.getWidth() - 10);
    const float snackStageFloorY = juce::jmax (20.0f, stageFloorYf + (float) sz.y - 13.0f);
    if (fromFeedButton || localPos.y < playArea.getY() - 6)
    {
        // 从顶部 [FEED] 按钮投喂时，优先掉在宠物另一侧，触发可爱的奔跑追食！
        auto& rng = juce::Random::getSystemRandom();
        const bool dropRight = (petCenterX < (float) area.getWidth() * 0.52f);
        const float rawX = dropRight
            ? ((float) area.getWidth() * 0.62f + rng.nextFloat() * ((float) area.getWidth() * 0.25f))
            : ((float) area.getWidth() * 0.13f + rng.nextFloat() * ((float) area.getWidth() * 0.25f));
        snack.x = juce::jlimit (minSnackX, maxSnackX, rawX);
        snack.y = (float) juce::jmax (24, playArea.getY() - 4);
    }
    else
    {
        snack.x = juce::jlimit (minSnackX, maxSnackX, (float) localPos.x);
        const float maxDropY = juce::jmax ((float) playArea.getY(), snackStageFloorY - 8.0f);
        snack.y = juce::jlimit ((float) juce::jmax (18, playArea.getY() - 8), maxDropY, (float) localPos.y - 6.0f);
    }
    snack.vy = 0.6f;
    snack.bounced = false;
    snack.landed = false;
    snack.idleTick = 0;
    activeSnacks.push_back (snack);

    if (! revivedNow && motionMode != MotionMode::carried && motionMode != MotionMode::falling)
    {
        if (motionMode != MotionMode::patrol)
            switchMotionMode (MotionMode::patrol);
        if (feedPhase != FeedPhase::munching)
            feedPhase = FeedPhase::chasing;
    }

    repaintSelfAndParent();
}

void VirtuPetModule::stepInteractiveFeeding()
{
    if (eggWobbleTicks > 0)
        --eggWobbleTicks;

    if (interactiveBubbleTicks > 0)
    {
        --interactiveBubbleTicks;
        if (interactiveBubbleTicks == 0)
            interactiveBubbleText.clear();
    }

    // 1) 更新粒子上升与消散
    for (auto it = activeParticles.begin(); it != activeParticles.end();)
    {
        it->x += it->vx;
        it->y += it->vy;
        if (it->kind == ParticleKind::crumb)
            it->vy += 0.22f;
        else
            it->vx *= 0.94f;

        if (--(it->ticksLeft) <= 0)
            it = activeParticles.erase (it);
        else
            ++it;
    }

    // 2) 更新掉落零食重力与弹跳（落点对齐当前舞台地平线）
    const auto area = getLocalBounds();
    const auto frameForStage = getCurrentFrame();
    const int stageDrawnH = frameForStage.isNull() ? (40 * getPetSpriteScale())
                                                   : getScaledFrameSize (frameForStage).y;
    const float stageFloorForSnacks = getStageFloorYForHeight (stageDrawnH);
    const float snackFloorY = juce::jmax (20.0f, stageFloorForSnacks + (float) stageDrawnH - 13.0f);
    for (auto& snack : activeSnacks)
    {
        snack.x = juce::jlimit (9.0f, (float) juce::jmax (10, area.getWidth() - 9), snack.x);
        if (! snack.landed)
        {
            snack.vy += 0.58f;
            snack.y += snack.vy;
            if (snack.y >= snackFloorY)
            {
                snack.y = snackFloorY;
                if (! snack.bounced && snack.vy > 1.8f)
                {
                    snack.bounced = true;
                    snack.vy = -2.1f;
                }
                else
                {
                    snack.vy = 0.0f;
                    snack.landed = true;
                }
            }
        }
        else
        {
            snack.y = snackFloorY;
            ++snack.idleTick;
        }
    }

    // 不可打断的拖拽 / 跌落 / 蛋阶段暂不执行追食位移
    if (motionMode == MotionMode::egg
        || motionMode == MotionMode::hatching
        || motionMode == MotionMode::carried
        || motionMode == MotionMode::falling
        || motionMode == MotionMode::startledIntro
        || motionMode == MotionMode::landingFall)
    {
        return;
    }

    const auto frame = getCurrentFrame();
    if (frame.isNull())
        return;

    const auto playArea = area.withTrimmedTop (juce::jmin (hudHeight, area.getHeight()));
    const auto sz = getScaledFrameSize (frame);
    const float halfW = (float) sz.x * 0.5f;
    const float anchorMin = juce::jmin (halfW, (float) playArea.getWidth() - halfW);
    const float anchorMax = juce::jmax (halfW, (float) playArea.getWidth() - halfW);
    const float floorY = getStageFloorYForHeight (sz.y);
    const float minX = 0.0f;
    const float maxX = (float) juce::jmax (0, playArea.getWidth() - sz.x);

    // 3) 开心弹跳收尾阶段
    if (feedPhase == FeedPhase::happyBounce)
    {
        if (! activeSnacks.empty())
        {
            petPos.y = floorY;
            feedPhase = FeedPhase::chasing;
        }
        else
        {
            const int elapsed = juce::jmax (0, feedHappyTotalTicks - feedPhaseTicksRemaining);
            const float progress = (float) elapsed / (float) juce::jmax (1, feedHappyTotalTicks);
            const float hop = std::abs (std::sin (progress * juce::MathConstants<float>::pi * 2.0f));
            petPos.y = juce::jlimit ((float) playArea.getY(), floorY, floorY - hop * 6.5f);

            if (--feedPhaseTicksRemaining <= 0)
            {
                petPos.y = floorY;
                feedPhase = FeedPhase::none;
                if (motionMode == MotionMode::patrol)
                    beginPatrolCycle();
            }
            return;
        }
    }

    // 4) 咀嚼享用阶段
    if (feedPhase == FeedPhase::munching)
    {
        petPos.y = floorY;
        if (feedPhaseTicksRemaining % 4 == 0 && ! activeSnacks.empty())
            spawnFeedParticles (activeSnacks.front().x, activeSnacks.front().y - 2.0f, 1, true, false);

        if (--feedPhaseTicksRemaining <= 0)
        {
            SnackKind eatenKind = SnackKind::onigiri;
            if (! activeSnacks.empty())
            {
                eatenKind = activeSnacks.front().kind;
                activeSnacks.erase (activeSnacks.begin());
            }

            const bool isFavorite = (eatenKind == getFavoriteSnackKind());
            lastFeedWasFavoriteCrit_ = isFavorite;

            const float prevHng = hunger;
            const float prevHp  = health;
            const float hngGain = isFavorite ? 32.0f : 22.0f;
            const float hpGain  = isFavorite ? ((prevHp < 55.0f) ? 34.0f : 26.0f)
                                             : ((prevHp < 55.0f) ? 26.0f : 18.0f);
            hunger = juce::jlimit (0.0f, 100.0f, hunger + hngGain);
            health = juce::jlimit (0.0f, 100.0f, health + hpGain);
            const int prevLv = getIntimacyLevel();
            const bool leveledUp = addIntimacyPoints (isFavorite ? 2 : 1);
            const int curLv = getIntimacyLevel();
            silentTicks = 0;
            if (leveledUp || isFavorite
                || std::abs (hunger - prevHng) >= 0.05f
                || std::abs (health - prevHp) >= 0.05f)
            {
                repaintSelfAndParent (getHudBounds());
            }

            // 若本次升级跨过 Lv.3 / Lv.5 / Lv.7 / Lv.9 里程碑，立刻表演对应专属羁绊动作并播报解锁！
            const int crossedMilestone = (prevLv < 9 && curLv >= 9) ? 9
                                       : (prevLv < 7 && curLv >= 7) ? 7
                                       : (prevLv < 5 && curLv >= 5) ? 5
                                       : (prevLv < 3 && curLv >= 3) ? 3
                                                                    : 0;
            const auto milestoneText = (crossedMilestone > 0) ? getMilestoneUnlockBubbleText (crossedMilestone) : juce::String {};
            bool triggeredMilestoneAction = false;

            if (isFavorite)
            {
                spawnFavoriteHeartCritBurst (petGroundAnchorX, petPos.y + 2.0f);
                if (milestoneText.isNotEmpty())
                    showInteractiveBubble (milestoneText, 64);
                else if (leveledUp)
                    showInteractiveBubble (y2k::trf (juce::String::fromUTF8 ("FAVORITE!! 2x \xe2\x99\xa5 Lv.{0}!"), juce::String (curLv)), 56);
                else
                    showInteractiveBubble (y2k::tr (juce::String::fromUTF8 ("FAVORITE!! 2x \xe2\x99\xa5")), 54);
            }
            else
            {
                spawnFeedParticles (petGroundAnchorX, petPos.y + 2.0f, 6, false, prevHp < 80.0f);

                if (milestoneText.isNotEmpty())
                {
                    showInteractiveBubble (milestoneText, 64);
                }
                else if (leveledUp)
                {
                    showInteractiveBubble (y2k::trf (juce::String::fromUTF8 ("Level Up!! Lv.{0} \xe2\x99\xa5"), juce::String (curLv)), 50);
                }
                else if (hunger >= 99.0f)
                {
                    showInteractiveBubble (y2k::tr ("So full & happy~"), 48);
                }
                else if (interactCombo >= 2)
                {
                    showInteractiveBubble (y2k::trf ("Yummy!! Combo x{0}", juce::String (interactCombo)), 48);
                }
                else
                {
                    const char* snackLine = "Nom nom! Rice ball~";
                    switch (eatenKind)
                    {
                        case SnackKind::onigiri:     snackLine = "Nom nom! Rice ball~"; break;
                        case SnackKind::cyberBurger: snackLine = "Cyber burger! +22";   break;
                        case SnackKind::berryCake:   snackLine = "Sweet cake!! +22";    break;
                        case SnackKind::pixelSoda:   snackLine = "Fizzy pop! *burp*";   break;
                        case SnackKind::starCookie:  snackLine = "Crunchy star! +22";   break;
                    }
                    showInteractiveBubble (y2k::tr (snackLine), 46);
                }
            }

            if (! activeSnacks.empty())
            {
                feedPhase = FeedPhase::chasing;
            }
            else
            {
                if (crossedMilestone > 0)
                    triggeredMilestoneAction = triggerBondSignatureAction (false);

                if (! triggeredMilestoneAction)
                {
                    feedPhase = FeedPhase::happyBounce;
                    feedHappyTotalTicks = isFavorite ? 24 : 18;
                    feedPhaseTicksRemaining = feedHappyTotalTicks;
                    feedHappyBaseY = floorY;
                    if (motionMode != MotionMode::patrol)
                        switchMotionMode (MotionMode::patrol);
                    forceAnimation (randomAnimFrom ({ (int) PetAnim::full,
                                                      (int) PetAnim::talkHappiest,
                                                      (int) PetAnim::talkHappier }), true);
                }
            }
        }
        return;
    }

    // 5) 追逐零食阶段：一旦场上有零食，宠物立刻朝最近的第一枚零食奔跑！
    if (! activeSnacks.empty())
    {
        silentTicks = 0;
        if (motionMode == MotionMode::sleeping
            || motionMode == MotionMode::drowsy
            || motionMode == MotionMode::hungry
            || motionMode == MotionMode::starving
            || motionMode == MotionMode::sick
            || motionMode == MotionMode::criticalSick)
        {
            switchMotionMode (MotionMode::patrol);
        }

        feedPhase = FeedPhase::chasing;
        const auto& target = activeSnacks.front();
        const float targetAnchorX = juce::jlimit (anchorMin, anchorMax, target.x);
        const float dx = targetAnchorX - petGroundAnchorX;

        if (std::abs (dx) > 1.0f)
            feedMirrorX = (dx > 0.0f);

        const int chaseAnim = hasAnimation ((int) PetAnim::runLeftToFood) ? (int) PetAnim::runLeftToFood
                            : hasAnimation ((int) PetAnim::runLeftToLike) ? (int) PetAnim::runLeftToLike
                                                                          : (int) PetAnim::moveLeft;
        if (currentAnimId != chaseAnim)
            forceAnimation (chaseAnim, true);

        const int spriteScale = getPetSpriteScale();
        const float chaseSpeedPx = 2.6f * (spriteScale >= 3 ? 1.35f : (spriteScale == 2 ? 1.15f : 1.0f));
        if (std::abs (dx) > chaseSpeedPx)
            petGroundAnchorX += (dx > 0.0f ? chaseSpeedPx : -chaseSpeedPx);
        else
            petGroundAnchorX = targetAnchorX;

        petGroundAnchorX = juce::jlimit (anchorMin, anchorMax, petGroundAnchorX);
        petPos.x = juce::jlimit (minX, maxX, petGroundAnchorX - halfW);
        petPos.y = floorY;

        // 跑到零食旁且零食已落地（或接近地面）→ 开始大口吃！
        if (std::abs (petGroundAnchorX - targetAnchorX) <= (float) (8 * juce::jmax (1, spriteScale / 2 + 1))
            && (target.landed || target.y >= snackFloorY - 12.0f))
        {
            feedPhase = FeedPhase::munching;
            feedPhaseTicksRemaining = 12;
            feedMirrorX = (target.x > petGroundAnchorX + 1.0f) ? true : feedMirrorX;
            const int eatAnim = hasAnimation ((int) PetAnim::eatLeft) ? (int) PetAnim::eatLeft
                                                                      : (int) PetAnim::talkHappiest;
            forceAnimation (eatAnim, true);
            spawnFeedParticles (target.x, target.y - 1.0f, 2, true, false);
        }
    }
    else if (feedPhase == FeedPhase::chasing)
    {
        feedPhase = FeedPhase::none;
    }
}

juce::Rectangle<int> VirtuPetModule::getInteractiveOverlayVisualBounds() const
{
    juce::Rectangle<int> total;
    auto unite = [&total] (juce::Rectangle<int> r)
    {
        if (r.isEmpty())
            return;
        total = total.isEmpty() ? r : total.getUnion (r);
    };

    for (const auto& s : activeSnacks)
        unite ({ (int) std::floor (s.x - 10.0f), (int) std::floor (s.y) - 4, 24, 22 });

    for (const auto& p : activeParticles)
        unite ({ (int) std::floor (p.x) - 6, (int) std::floor (p.y) - 6, 14, 14 });

    if (interactiveBubbleTicks > 0)
        unite (getCurrentPetVisualBounds());

    if (focused)
    {
        unite (getFeedButtonBounds().expanded (2));
        unite (getIntimacyBadgeBounds().expanded (2));
    }

    return total.getIntersection (getLocalBounds());
}

void VirtuPetModule::drawPixelSnack (juce::Graphics& g, SnackKind kind, int leftX, int topY)
{
    // 统一 12x12 硬边纯整数像素美食绘制（零浮点模糊、1px 深色像素描边）
    const auto outline = juce::Colour (0xff2b1628);

    switch (kind)
    {
        case SnackKind::onigiri:
        {
            // 日式像素饭团：白米三角 + 海苔贴片 + 粉梅子点
            g.setColour (outline);
            g.fillRect (leftX + 4, topY + 1, 4, 1);
            g.fillRect (leftX + 3, topY + 2, 6, 2);
            g.fillRect (leftX + 2, topY + 4, 8, 2);
            g.fillRect (leftX + 1, topY + 6, 10, 4);
            g.fillRect (leftX + 2, topY + 10, 8, 1);

            g.setColour (juce::Colour (0xfffffafc));
            g.fillRect (leftX + 4, topY + 2, 4, 2);
            g.fillRect (leftX + 3, topY + 4, 6, 2);
            g.fillRect (leftX + 2, topY + 6, 8, 4);

            // 粉红梅子心
            g.setColour (juce::Colour (0xffff5c9e));
            g.fillRect (leftX + 5, topY + 4, 2, 2);

            // 海苔底部包边
            g.setColour (juce::Colour (0xff26352c));
            g.fillRect (leftX + 4, topY + 7, 4, 3);
            break;
        }

        case SnackKind::cyberBurger:
        {
            // 赛博像素汉堡：芝麻面包顶 + 翠绿生菜 + 芝士肉饼 + 底包
            g.setColour (outline);
            g.fillRect (leftX + 2, topY + 1, 8, 10);
            g.fillRect (leftX + 1, topY + 2, 10, 8);

            // 顶部面包 + 芝麻点
            g.setColour (juce::Colour (0xfff2a23a));
            g.fillRect (leftX + 2, topY + 2, 8, 3);
            g.setColour (juce::Colour (0xffffefc2));
            g.fillRect (leftX + 3, topY + 2, 1, 1);
            g.fillRect (leftX + 6, topY + 3, 1, 1);
            g.fillRect (leftX + 8, topY + 2, 1, 1);

            // 翠绿生菜 + 芝士黄
            g.setColour (juce::Colour (0xff4ce07a));
            g.fillRect (leftX + 2, topY + 5, 8, 1);
            g.setColour (juce::Colour (0xffffdc4a));
            g.fillRect (leftX + 3, topY + 6, 6, 1);

            // 烤肉饼 + 底面包
            g.setColour (juce::Colour (0xff8a3d2e));
            g.fillRect (leftX + 2, topY + 7, 8, 1);
            g.setColour (juce::Colour (0xffe89630));
            g.fillRect (leftX + 2, topY + 8, 8, 2);
            break;
        }

        case SnackKind::berryCake:
        {
            // 草莓奶油像素蛋糕：红草莓顶 + 白奶油层 + 粉海绵夹心
            g.setColour (outline);
            g.fillRect (leftX + 4, topY + 1, 4, 3);
            g.fillRect (leftX + 1, topY + 4, 10, 7);

            // 顶部红草莓 + 绿蒂
            g.setColour (juce::Colour (0xff4ce07a));
            g.fillRect (leftX + 5, topY + 1, 2, 1);
            g.setColour (juce::Colour (0xffff3868));
            g.fillRect (leftX + 5, topY + 2, 2, 2);

            // 奶油与草莓海绵层
            g.setColour (juce::Colour (0xfffff7fa));
            g.fillRect (leftX + 2, topY + 5, 8, 2);
            g.setColour (juce::Colour (0xffff82b4));
            g.fillRect (leftX + 2, topY + 7, 8, 1);
            g.setColour (juce::Colour (0xffffd699));
            g.fillRect (leftX + 2, topY + 8, 8, 2);
            break;
        }

        case SnackKind::pixelSoda:
        {
            // Y2K 霓虹汽水罐 + 粉色弯吸管
            g.setColour (juce::Colour (0xffff4d94));
            g.fillRect (leftX + 6, topY,     3, 1);
            g.fillRect (leftX + 6, topY + 1, 1, 2);

            g.setColour (outline);
            g.fillRect (leftX + 3, topY + 3, 6, 8);

            g.setColour (juce::Colour (0xff3de0ff));
            g.fillRect (leftX + 4, topY + 4, 4, 6);
            g.setColour (juce::Colour (0xffffffff));
            g.fillRect (leftX + 4, topY + 4, 1, 6);
            g.setColour (juce::Colour (0xffff4d94));
            g.fillRect (leftX + 4, topY + 6, 4, 2);
            break;
        }

        case SnackKind::starCookie:
        default:
        {
            // 像素星星曲奇饼干
            g.setColour (outline);
            g.fillRect (leftX + 5, topY + 1, 2, 10);
            g.fillRect (leftX + 1, topY + 4, 10, 3);
            g.fillRect (leftX + 3, topY + 3, 6, 6);
            g.fillRect (leftX + 2, topY + 8, 3, 2);
            g.fillRect (leftX + 7, topY + 8, 3, 2);

            g.setColour (juce::Colour (0xffffcf4d));
            g.fillRect (leftX + 5, topY + 2, 2, 7);
            g.fillRect (leftX + 2, topY + 5, 8, 1);
            g.fillRect (leftX + 3, topY + 4, 6, 4);
            g.fillRect (leftX + 3, topY + 8, 2, 1);
            g.fillRect (leftX + 7, topY + 8, 2, 1);

            g.setColour (juce::Colour (0xfffff4b8));
            g.fillRect (leftX + 5, topY + 3, 1, 2);
            g.fillRect (leftX + 4, topY + 5, 2, 1);
            break;
        }
    }
}

void VirtuPetModule::drawFeedParticle (juce::Graphics& g, const FeedParticle& p)
{
    const float alpha = juce::jlimit (0.18f, 1.0f,
                                      (float) p.ticksLeft / (float) juce::jmax (1, p.maxTicks));
    const int px = (int) std::round (p.x);
    const int py = (int) std::round (p.y);

    g.setColour (p.colour.withAlpha (alpha));
    switch (p.kind)
    {
        case ParticleKind::heart:
            // 7x6 硬边像素爱心
            g.fillRect (px + 1, py,     2, 1);
            g.fillRect (px + 4, py,     2, 1);
            g.fillRect (px,     py + 1, 7, 2);
            g.fillRect (px + 1, py + 3, 5, 1);
            g.fillRect (px + 2, py + 4, 3, 1);
            g.fillRect (px + 3, py + 5, 1, 1);
            break;

        case ParticleKind::star:
            // 5x5 像素十字闪星
            g.fillRect (px + 2, py,     1, 5);
            g.fillRect (px,     py + 2, 5, 1);
            g.setColour (juce::Colours::white.withAlpha (alpha));
            g.fillRect (px + 2, py + 2, 1, 1);
            break;

        case ParticleKind::plus:
            // 5x5 像素治愈 '+' 号
            g.fillRect (px + 2, py,     1, 5);
            g.fillRect (px,     py + 2, 5, 1);
            break;

        case ParticleKind::crumb:
        default:
            g.fillRect (px, py, 2, 2);
            break;
    }
}

VirtuPetModule::Edge VirtuPetModule::detectEdge (juce::Point<int> pos) const
{
    const auto b = getLocalBounds();
    const bool nearRight  = pos.x >= b.getRight()  - edgeHotSize;
    const bool nearBottom = pos.y >= b.getBottom() - edgeHotSize;

    if (nearRight && nearBottom) return Edge::bottomRight;
    if (nearRight)               return Edge::right;
    if (nearBottom)              return Edge::bottom;
    return Edge::none;
}

void VirtuPetModule::updateCursorFor (Edge e)
{
    switch (e)
    {
        case Edge::right:        setMouseCursor (juce::MouseCursor::LeftRightResizeCursor); break;
        case Edge::bottom:       setMouseCursor (juce::MouseCursor::UpDownResizeCursor); break;
        case Edge::bottomRight:  setMouseCursor (juce::MouseCursor::BottomRightCornerResizeCursor); break;
        default:                 setMouseCursor (juce::MouseCursor::NormalCursor); break;
    }
}

// ==========================================================
// VirtuPetConfirmOverlay —— 删除二次确认覆盖层
//   添加到 workspace 层级渲染，不受模块边界裁剪。
// ==========================================================

static juce::Rectangle<int> calcDlgBounds (const juce::Rectangle<int>& modArea)
{
    const int dlgW = juce::jlimit (160, 220, modArea.getWidth()  - 16);
    const int dlgH = juce::jlimit (90,  110, modArea.getHeight() - 16);
    return juce::Rectangle<int> (dlgW, dlgH).withCentre (modArea.getCentre());
}

VirtuPetConfirmOverlay::VirtuPetConfirmOverlay (
    const juce::Rectangle<int>& moduleBoundsInWorkspace,
    std::function<void()> onConfirm,
    std::function<void()> onDismiss)
    : onConfirmCb (std::move (onConfirm))
    , onDismissCb (std::move (onDismiss))
{
    // 对话框区域（workspace 坐标，居中于模块）
    const auto dlgInWorkspace = calcDlgBounds (moduleBoundsInWorkspace);

    // 覆盖层区域 = 模块 + 对话框的并集（确保两者都不被裁剪）
    const auto totalBounds = moduleBoundsInWorkspace.getUnion (dlgInWorkspace);
    setBounds (totalBounds);

    // 转为相对本组件坐标
    moduleArea = moduleBoundsInWorkspace.withPosition (
        moduleBoundsInWorkspace.getPosition() - getPosition());
    dlgBounds  = dlgInWorkspace.withPosition (
        dlgInWorkspace.getPosition() - getPosition());

    setOpaque (false);
    setInterceptsMouseClicks (true, true);
}

void VirtuPetConfirmOverlay::paint (juce::Graphics& g)
{
    const auto& tokens = PinkXP::getSkinTokens();

    // 半透明遮罩（仅覆盖模块区域，不遮住 workspace 其他内容）
    g.setColour (juce::Colours::black.withAlpha (0.55f));
    g.fillRect (moduleArea);

    // 对话框外壳：全风格统一经由 PinkXP::drawRaised
    PinkXP::drawRaised (g, dlgBounds, PinkXP::face);

    if (dlgBounds.getHeight() < 52) return;

    // 标题栏：使用 PinkXP::drawPinkTitleBar（彻底消除绕过标题栏工艺的原语分叉）
    const int titleH = juce::jmin (20, dlgBounds.getHeight() - 32);
    const juce::Rectangle<int> titleRow (dlgBounds.getX() + 2, dlgBounds.getY() + 2,
                                         juce::jmax (1, dlgBounds.getWidth() - 4), titleH);
    PinkXP::drawPinkTitleBar (g, titleRow, "r u sure?", 10.0f);
    g.setColour (PinkXP::titleBarDividerColour());
    g.fillRect (titleRow.getX(), titleRow.getBottom(), titleRow.getWidth(), 1);

    auto cancelBounds  = getButtonBounds (0);
    auto confirmBounds = getButtonBounds (1);

    // 正文卡片槽（Craft::drawPanelWell(..., WellKind::card)；键控模式下忠实跟随当前 SkinId）
    const bool modernDlg = (tokens.frameStyle == PinkXP::FrameStyle::modernStudio);
    const bool chromeDlg = (tokens.frameStyle == PinkXP::FrameStyle::machinedChrome);
    const bool glassDlg  = (tokens.frameStyle == PinkXP::FrameStyle::frostedGlass);
    const bool neonDlg   = (tokens.frameStyle == PinkXP::FrameStyle::neonTube);
    const bool crtDlg    = (tokens.frameStyle == PinkXP::FrameStyle::crtPhosphor);
    const bool isDarkFace = PinkXP::face.getPerceivedBrightness() < 0.45f;
    const auto cardFill = modernDlg
                            ? (isDarkFace ? PinkXP::face.interpolatedWith (juce::Colours::white, 0.048f)
                                          : PinkXP::content)
                        : chromeDlg
                            ? (isDarkFace ? PinkXP::face.interpolatedWith (juce::Colours::white, 0.085f)
                                          : PinkXP::face.interpolatedWith (PinkXP::content, 0.48f))
                        : glassDlg
                            ? (isDarkFace ? PinkXP::face.interpolatedWith (juce::Colours::white, 0.08f)
                                          : PinkXP::face.interpolatedWith (juce::Colours::white, 0.44f))
                        : neonDlg
                            ? (isDarkFace ? PinkXP::face.interpolatedWith (juce::Colours::black, 0.24f)
                                          : PinkXP::face.interpolatedWith (PinkXP::content, 0.48f))
                            : PinkXP::content;
    const int bodyTop = titleRow.getBottom() + 4;
    const int bodyH   = juce::jmax (1, cancelBounds.getY() - bodyTop - ((chromeDlg || glassDlg || neonDlg || crtDlg) ? 6 : 4));
    const juce::Rectangle<int> bodyArea (dlgBounds.getX() + 6, bodyTop,
                                         juce::jmax (1, dlgBounds.getWidth() - 12), bodyH);
    if (bodyArea.getHeight() >= 14)
    {
        if (tokens.isChromaKey)
            drawKeyedPetCard (g, bodyArea, cardFill, tokens);
        else
            PinkXP::Craft::drawPanelWell (g, bodyArea, cardFill, PinkXP::WellKind::card);

        g.setColour (PinkXP::readableInkOn (cardFill));
        g.setFont (PinkXP::getFont (9.0f));
        g.drawFittedText (y2k::tr ("say bye to ur pet? :)\ncan't undo this~"),
                          bodyArea.reduced (4, 2),
                          juce::Justification::centred, 2);
    }

    if ((chromeDlg || glassDlg || neonDlg || crtDlg) && cancelBounds.getY() - bodyArea.getBottom() >= 4)
    {
        const int seamY = cancelBounds.getY() - 3;
        const int seamW = juce::jmax (1, dlgBounds.getWidth() - 12);
        if (chromeDlg)
        {
            g.setColour (PinkXP::dark.withAlpha (isDarkFace ? 0.72f : 0.48f));
            g.fillRect (dlgBounds.getX() + 6, seamY, seamW, 1);
            g.setColour (PinkXP::hl.interpolatedWith (juce::Colours::white, 0.50f)
                                   .withAlpha (isDarkFace ? 0.26f : 0.74f));
            g.fillRect (dlgBounds.getX() + 6, seamY + 1, seamW, 1);
        }
        else if (glassDlg)
        {
            g.setColour (PinkXP::dark.withAlpha (isDarkFace ? 0.28f : 0.16f));
            g.fillRect (dlgBounds.getX() + 6, seamY, seamW, 1);
            g.setColour (juce::Colours::white.withAlpha (isDarkFace ? 0.16f : 0.65f));
            g.fillRect (dlgBounds.getX() + 6, seamY + 1, seamW, 1);
        }
        else
        {
            g.setColour (PinkXP::sel.withAlpha (neonDlg ? 0.72f : 0.65f));
            g.fillRect (dlgBounds.getX() + 6, seamY, seamW, 1);
        }
    }

    auto drawDlgBtn = [&] (juce::Rectangle<int> r, const char* key, bool hovered, bool primary)
    {
        juce::Colour fill;
        PinkXP::ControlState state = hovered ? PinkXP::ControlState::hover : PinkXP::ControlState::normal;
        if (modernDlg)
        {
            if (primary)
            {
                // Modern Minimal 主确认键：清晰强调色胶囊，与中性 Cancel 形成明确层级
                const auto rf = r.toFloat();
                const float rad = juce::jmin (tokens.controlRadius, rf.getHeight() * 0.45f);
                fill = hovered ? PinkXP::sel.brighter (0.08f) : PinkXP::sel;
                g.setColour (fill);
                g.fillRoundedRectangle (rf, rad);
                g.setColour (PinkXP::sel.darker (0.18f));
                g.drawRoundedRectangle (rf.reduced (0.5f), rad, 1.0f);
            }
            else
            {
                fill = PinkXP::btnFace;
                PinkXP::Craft::drawControlChrome (g, r, fill, state);
            }
        }
        else if (chromeDlg || glassDlg || neonDlg || crtDlg)
        {
            // Chrome / Glass / Neon / CRT：风格原生硬件按钮（主确认键带 active 强调态）
            fill = (crtDlg && (primary || hovered)) ? PinkXP::sel : PinkXP::btnFace;
            const auto craftState = hovered ? PinkXP::ControlState::hover
                                  : primary ? PinkXP::ControlState::active
                                            : PinkXP::ControlState::normal;
            PinkXP::Craft::drawControlChrome (g, r, fill, craftState);
        }
        else
        {
            fill = hovered ? PinkXP::pink200 : PinkXP::btnFace;
            PinkXP::Craft::drawControlChrome (g, r, fill, state);
        }

        const auto font = PinkXP::fitFontToHeight (PinkXP::getFont (9.0f, juce::Font::bold),
                                                   (float) juce::jmax (1, r.getHeight()));
        g.setColour (PinkXP::readableInkOn (fill));
        g.setFont (font);
        g.drawText (y2k::tr (key),
                    r.toFloat().translated (0.0f, PinkXP::opticalNudge (font)),
                    juce::Justification::centred, false);
    };

    drawDlgBtn (cancelBounds,  "Cancel", hoveredBtn == 0, false);
    drawDlgBtn (confirmBounds, "OK",     hoveredBtn == 1, true);
}

void VirtuPetConfirmOverlay::mouseDown (const juce::MouseEvent& e)
{
    const int hit = hitTestButton (e.getPosition());
    if (hit == 1)       // 确认 → 删除模块
    {
        auto cb = onConfirmCb;
        if (cb)
            cb();
    }
    else                // 取消 / 点击对话框外
    {
        auto cb = onDismissCb;
        if (cb)
            cb();
    }
}

void VirtuPetConfirmOverlay::mouseMove (const juce::MouseEvent& e)
{
    const int hit = hitTestButton (e.getPosition());
    if (hit != hoveredBtn)
    {
        hoveredBtn = hit;
        repaint();
    }
}

void VirtuPetConfirmOverlay::dismiss()
{
    auto cb = onDismissCb;
    if (cb)
        cb();
}

juce::Rectangle<int> VirtuPetConfirmOverlay::getButtonBounds (int idx) const
{
    auto inner = dlgBounds.reduced (6);
    inner.removeFromTop (juce::jmin (18, inner.getHeight() - 24));

    const int btnH = 20;
    auto btnRow = juce::Rectangle<int> (inner.getX(), inner.getBottom() - btnH,
                                         inner.getWidth(), btnH);
    const int btnW = juce::jmin (55, (btnRow.getWidth() - 8) / 2);

    if (idx == 0)
        return juce::Rectangle<int> (btnRow.getCentreX() - btnW - 4,
                                      btnRow.getY(), btnW, btnH);
    else
        return juce::Rectangle<int> (btnRow.getCentreX() + 4,
                                      btnRow.getY(), btnW, btnH);
}

int VirtuPetConfirmOverlay::hitTestButton (juce::Point<int> pos) const
{
    if (getButtonBounds (1).contains (pos)) return 1;
    if (getButtonBounds (0).contains (pos)) return 0;
    return -1;
}

// ==========================================================
// VirtuPetModule 覆盖层管理
// ==========================================================
void VirtuPetModule::showConfirmOverlay()
{
    if (confirmOverlay != nullptr) return;

    auto* ws = getParentComponent();
    if (ws == nullptr) return;

    confirmOverlay = std::make_unique<VirtuPetConfirmOverlay> (
        getBounds(),  // 模块在 workspace 坐标系中的矩形

        // 确认 → 删除模块
        [this]()
        {
            auto* self = this;
            auto closeCb = self->onCloseClicked;
            auto oldOverlay = std::move (self->confirmOverlay);
            oldOverlay.reset();
            if (closeCb)
                closeCb (*self);
        },

        // 取消 → 关闭覆盖层
        [this]()
        {
            auto* self = this;
            auto oldOverlay = std::move (self->confirmOverlay);
            oldOverlay.reset();
            self->repaintSelfAndParent();
        });

    ws->addAndMakeVisible (*confirmOverlay);
    confirmOverlay->toFront (false);
}

void VirtuPetModule::dismissConfirmOverlay()
{
    if (confirmOverlay != nullptr)
    {
        auto oldOverlay = std::move (confirmOverlay);
        oldOverlay.reset();
        repaintSelfAndParent();
    }
}