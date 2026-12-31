#include "source/ui/modules/VirtuPetModule.h"
#include "source/PetJamProfile.h"
#include "source/ui/modules/VirtuPetStage.h"
#include "source/ui/LiquidGlass.h"
#include "source/ui/PixelDesktop.h"
#include "source/ui/Millennium.h"
#include "source/ui/MillenniumGlyphs.h"
#include "source/ui/PurikuraStickers.h"
#include "source/ui/modules/VirtuPetDex.h"
#include "source/i18n/Localisation.h"
#include "source/steam/Y2KAchievements.h"
#include "source/ui/PinkXPStyle.h"
#include "source/ui/SkinCraft.h"
#include "source/ui/HoverHelp.h"
#include "source/ui/WindowTools.h"
#include "source/ui/WinWicImageLoader.h"
#include "source/ui/toys/ToyKit.h"

#include <algorithm>
#include <cmath>
#include <limits>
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
struct PetTrim
{
    juce::Colour edge = PinkXP::sel, glint = PinkXP::accent2;
};

void drawKeyedPetCard (juce::Graphics& g,
                       juce::Rectangle<int> rect,
                       juce::Colour fill,
                       const PinkXP::SkinTokens&, PetTrim trim = {})
{
    y2k::petui::drawCardSurface (g, rect, fill, /*keyMode=*/true, trim.edge, trim.glint);
}

void drawKeyedPetBadge (juce::Graphics& g,
                        juce::Rectangle<int> rect,
                        juce::Colour fill,
                        const PinkXP::SkinTokens& tokens, PetTrim trim = {})
{
    if (rect.isEmpty())
        return;

    juce::Graphics::ScopedSaveState ss (g);
    if (PinkXP::Millennium::enabled())
        return PinkXP::Millennium::drawKey (g, rect, fill, PinkXP::Millennium::Relief::raised);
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
            g.setColour (trim.edge.withAlpha (0.34f));
            g.drawRoundedRectangle (rf.reduced (0.5f), rad, 1.8f);
            g.setColour (trim.edge.interpolatedWith (juce::Colours::white, 0.30f).withAlpha (0.86f));
            g.drawRoundedRectangle (rf.reduced (0.75f), juce::jmax (0.5f, rad - 0.5f), 0.9f);
            break;
        }

        case PinkXP::FrameStyle::crtPhosphor:
            g.setColour (fill);
            g.fillRect (rect);
            g.setColour (trim.edge.withAlpha (0.84f));
            g.drawRect (rect, 1);
            break;

        case PinkXP::FrameStyle::frostedGlass:
        {
            const auto rf = rect.toFloat();
            const float rad = juce::jmin (tokens.badgeRadius, rf.getHeight() * 0.5f);
            if (PinkXP::Liquid::enabled())
            {
                PinkXP::Liquid::drawSurface (g, rf, PinkXP::Liquid::Surface::key, fill, trim.glint, rad);
                break;
            }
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
                         bool isDarkFace, PetTrim trim)
{
    if (rect.isEmpty())
        return;

    juce::Graphics::ScopedSaveState ss (g);
    if (PinkXP::Millennium::enabled())
        return PinkXP::Millennium::drawKey (g, rect, fill, PinkXP::Millennium::Relief::recessed);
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
            g.setColour (trim.edge.withAlpha (0.30f));
            g.drawRoundedRectangle (rf.reduced (0.5f), rad, 1.8f);
            g.setColour (trim.edge.withAlpha (0.82f));
            g.drawRoundedRectangle (rf.reduced (0.75f), juce::jmax (0.5f, rad - 0.5f), 0.9f);
            break;
        }

        case PinkXP::FrameStyle::crtPhosphor:
            g.setColour (fill);
            g.fillRect (rect);
            g.setColour (trim.edge.withAlpha (0.78f));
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
    auto appDataRoot = y2k::profile::appDataRoot();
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

    const auto userAppData = y2k::profile::appDataRoot();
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

// 无损纯 CPU 脚底基准线归一化（SoftwareImageType，零 Direct2D）：
//   · 原始 592x368 GBC 9 行精灵表真实行距为 40px（各行底线 y = row*40 + 39），
//     离线 xlsx 切图误按 41px 行距（y = row*41）裁切，导致第 r 行整体上漂 r 像素（最高 8 源像素 = 4x 下 32px），
//     且 Kusatchi moveLeft(30: maxY 32<->36)、runAwayLeft(32: 31<->34)、Nyorotchi(12: 36<->28)、
//     Oyajitchi(23: 37<->31) 等帧间底线悬空跳变，造成逐帧/切状态垂直瞬移与上下闪烁。
//   · 加载期一次性将每帧非透明最低像素行（alpha >= 16）严格贴齐画布底行（h - 1），零像素裁切、零运行期开销。
juce::Image normalizeSpriteFootBaseline (const juce::Image& src)
{
    if (src.isNull())
        return {};

    const int w = src.getWidth();
    const int h = src.getHeight();
    if (w <= 0 || h <= 1)
        return src;

    const juce::Image::BitmapData srcData (src, juce::Image::BitmapData::readOnly);
    int maxOpaqueY = -1;
    for (int y = h - 1; y >= 0 && maxOpaqueY < 0; --y)
    {
        for (int x = 0; x < w; ++x)
        {
            if (srcData.getPixelColour (x, y).getAlpha() >= 16)
            {
                maxOpaqueY = y;
                break;
            }
        }
    }

    if (maxOpaqueY < 0 || maxOpaqueY >= h - 1)
        return src;

    const int shiftY = (h - 1) - maxOpaqueY;
    juce::Image aligned (juce::Image::ARGB, w, h, true, juce::SoftwareImageType {});
    juce::Image::BitmapData dstData (aligned, juce::Image::BitmapData::writeOnly);

    const bool fastMemcpy = (srcData.pixelFormat == dstData.pixelFormat
                             && srcData.pixelStride == 4
                             && dstData.pixelStride == 4);
    const size_t rowBytes = (size_t) w * 4u;
    for (int y = 0; y <= maxOpaqueY; ++y)
    {
        const int dstY = y + shiftY;
        if (fastMemcpy)
        {
            std::memcpy (dstData.getLinePointer (dstY), srcData.getLinePointer (y), rowBytes);
        }
        else
        {
            for (int x = 0; x < w; ++x)
                dstData.setPixelColour (x, dstY, srcData.getPixelColour (x, y));
        }
    }
    return aligned;
}

int findTopOpaqueRow (const juce::Image& img) noexcept
{
    if (img.isNull())
        return 0;
    const int w = img.getWidth();
    const int h = img.getHeight();
    const juce::Image::BitmapData bd (img, juce::Image::BitmapData::readOnly);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x)
            if (bd.getPixelColour (x, y).getAlpha() >= 16)
                return y;
    return 0;
}

bool loadRandomEggFrames (juce::Array<juce::Image>& outEggFrames, int& outStyleId, int preferredStyle = 0)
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

    // Restore the actual shell first. If that asset disappeared, the other
    // complete styles still give the egg a playable hatching animation.
    if (const int preferred = styleOrder.indexOf (preferredStyle); preferred > 0)
        styleOrder.swap (0, preferred);

    for (const int styleId : styleOrder)
    {
        juce::Array<juce::Image> candidateFrames;
        bool validStyle = true;

        for (int frame = 1; frame <= frameCount; ++frame)
        {
            const int seq = (styleId - 1) * frameCount + (frame - 1);
            const auto fileName = juce::String::formatted ("egg_%03d_%d_%d.png", seq, styleId, frame);
            const auto image = normalizeSpriteFootBaseline (y2k::winwic::decodeFileSafe (eggDir.getChildFile (fileName)));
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
            auto src = normalizeSpriteFootBaseline (y2k::winwic::decodeFileSafe (pf));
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

#if defined(Y2K_PETJAM_INTEGRATED)
// The menu stays put in its host while the pet moves underneath it.
struct VirtuPetModule::PinnedHud final : juce::Component
{
    explicit PinnedHud (VirtuPetModule& p) : pet (p)
    {
        getProperties().set ("petjam.roomInput", true);
        setOpaque (false);
        setWantsKeyboardFocus (false);
        setMouseClickGrabsKeyboardFocus (false);
        setMouseCursor (juce::MouseCursor::PointingHandCursor);
    }

    VirtuPetModule& pet;
    juce::Rectangle<int> hoverZone;
    static constexpr int inset = 3;
    bool pressed = false;

    juce::Point<int> origin() const
    {
        return getScreenPosition() + juce::Point<int> (inset, inset) - pet.petScreenOrigin();
    }

    void paint (juce::Graphics& g) override
    {
        g.setOrigin (pet.petScreenOrigin() - getScreenPosition());
        pet.paintHoverPill (g);
    }

    bool hitTest (int x, int y) override
    {
        return getLocalBounds().reduced (inset).contains (x, y);
    }

    juce::MouseEvent local (const juce::MouseEvent& e) const
    {
        const auto pt = getScreenPosition() - pet.petScreenOrigin() + e.getPosition();
        return e.getEventRelativeTo (&pet).withNewPosition (pt.toFloat());
    }

    void mouseMove (const juce::MouseEvent& e) override { pet.mouseMove (local (e)); }
    void mouseEnter (const juce::MouseEvent& e) override { mouseMove (e); }
    void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) override
    {
        pet.mouseWheelMove (local (e), wheel);
    }
    void mouseExit (const juce::MouseEvent& e) override { pet.mouseExit (local (e)); }
    void mouseDown (const juce::MouseEvent& e) override
    {
        const auto ev = local (e);
        const auto pt = ev.getPosition();
        const auto hud = pet.computeHoverPillLayout();
        // Decoration, the arrow and disabled buttons are not drag handles.
        pressed = ev.mods.isLeftButtonDown() && (hud.shopBtn.contains (pt) || hud.pinballBtn.contains (pt)
            || pet.getFeedButtonBounds().contains (pt) || pet.getTrickButtonBounds().contains (pt)
            || pet.getScaleButtonBounds().contains (pt) || pet.getMinimiseButtonBounds().contains (pt)
            || pet.getMenuButtonBounds().contains (pt) || pet.getIntimacyBadgeBounds().contains (pt));
        if (pressed || ev.mods.isPopupMenu()) pet.mouseDown (ev);
    }
    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (pressed && pet.feedBtnPressed) pet.mouseDrag (local (e));
    }
    void mouseUp (const juce::MouseEvent& e) override
    {
        if (! pressed) return;
        pressed = false;
        pet.mouseUp (local (e));
    }
};

juce::Point<int> VirtuPetModule::petScreenOrigin() const
{
    if (getPeer() == nullptr && stageCallbacks_.getWindowScreenBounds)
        return stageCallbacks_.getWindowScreenBounds().getPosition();
    return localPointToGlobal (juce::Point<int>());
}

bool VirtuPetModule::hasPinnedHud() const
{
    return pinnedHud_ && pinnedHud_->isVisible();
}

juce::Component* VirtuPetModule::pinnedHudForTest() const
{
    return hasPinnedHud() ? pinnedHud_.get() : nullptr;
}

void VirtuPetModule::setPetRoomSurface (juce::Component* panel)
{
    const bool hosting = panel != nullptr;
    if (hosting == roomAttached_ && roomSurface_.getComponent() == panel) return;
    if (confirmOverlay) dismissConfirmOverlay();
    setFocusVisual (false);
    if (pinnedHud_)
    {
        pinnedHud_->setVisible (false);
        if (auto* parent = pinnedHud_->getParentComponent())
            parent->removeChildComponent (pinnedHud_.get());
        if (pinnedHud_->isOnDesktop()) pinnedHud_->removeFromDesktop();
    }
    roomSurface_ = panel;
    roomAttached_ = hosting;
    syncPetStage();
}

void VirtuPetModule::syncPetStage()
{
    // Both the room and the storage rack can hold this pet without an HWND.
    // Moving directly between them must never flash a desktop window.
    const bool parked = roomAttached_ || isPetStored();
    if (parked == petStageParked_ || ! stageCallbacks_.onRoomHostedChanged) return;
    petStageParked_ = parked;
    if (parked && pinnedHud_ && pinnedHud_->isOnDesktop())
    {
        pinnedHud_->setVisible (false);
        pinnedHud_->removeFromDesktop();
    }
    stageCallbacks_.onRoomHostedChanged (parked);
}

void VirtuPetModule::syncPinnedHud()
{
    const bool peerless = getPeer() == nullptr;
    if (! focused || isPetStored() || ! hasShopControls() || ! stageCallbacks_.moveWindowTopLeft
        || minimised_ || hiddenInTray_ || petJamDragging() || desktopFalling_
        || (roomAttached_ && ! roomSurface_)
        || (! (roomSurface_ ? roomSurface_->isShowing() : isShowing()) && ! y2k::profile::isQa()))
    {
        if (hasPinnedHud())
        {
            pinnedHud_->pressed = false;
            pinnedHud_->setVisible (false);
        }
        return;
    }
    const auto pill = computeHoverPillLayout().pillBounds;
    if (pill.isEmpty()) return;
    if (hasPinnedHud())
    {
        const int border = 2 * PinnedHud::inset;
        pinnedHud_->setSize (pill.getWidth() + border, pill.getHeight() + border);
        if (roomSurface_)
            pinnedHud_->setBounds (pinnedHud_->getBounds().constrainedWithin (roomSurface_->getLocalBounds()));
        return;
    }
    if (! pinnedHud_) pinnedHud_ = std::make_unique<PinnedHud> (*this);
    auto bounds = (pill + petScreenOrigin()).expanded (PinnedHud::inset);
    const auto body = getPetBodyHitBounds() + petScreenOrigin();
    if (auto* surface = roomSurface_.getComponent())
    {
        surface->addChildComponent (*pinnedHud_);
        pinnedHud_->setAlwaysOnTop (true);
        bounds = surface->getLocalArea (nullptr, bounds).constrainedWithin (surface->getLocalBounds());
        pinnedHud_->hoverZone = bounds.getUnion (surface->getLocalArea (nullptr, body)).expanded (12, 10);
    }
    else if (! peerless)
    {
        if (auto* display = juce::Desktop::getInstance().getDisplays().getDisplayForPoint (body.getCentre()))
            bounds = bounds.constrainedWithin (display->userArea);
        pinnedHud_->setAlwaysOnTop (true);
    }
    if (! roomSurface_) pinnedHud_->hoverZone = bounds.getUnion (body).expanded (12, 10);
    pinnedHud_->setBounds (bounds);
    if (! roomSurface_ && ! peerless && ! pinnedHud_->isOnDesktop())
        pinnedHud_->addToDesktop (juce::ComponentPeer::windowIsTemporary
                                  | juce::ComponentPeer::windowIgnoresKeyPresses
                                  | juce::ComponentPeer::windowIsSemiTransparent);
    pinnedHud_->setVisible (true);
    if (roomSurface_) pinnedHud_->toFront (false);
    pinnedHud_->repaint();
}

juce::Image VirtuPetModule::petJamDropFrame (bool landed) const
{
    const auto& frames = getFramesForAnim ((int) (landed ? PetAnim::fall : PetAnim::startled));
    return frames.isEmpty() ? getCurrentFrame() : frames.getFirst();
}

void VirtuPetModule::petJamTouchDown (bool highDrop)
{
    const auto size = getScaledFrameSize (getCurrentFrame());
    roomSquashTicks_ = 4;
    spawnLandingDustParticles (petGroundAnchorX, getStageFloorYForHeight (size.y) + size.y - 2.f,
                               highDrop ? 7 : 4, highDrop);
}
#endif

VirtuPetModule::VirtuPetModule (bool deferInitialRoleLoad)
    : ModulePanel (ModuleType::virtuPet)
{
    const auto initStageSz = computeStageSizeForScale (desktopScale_);
    setDefaultSize (initStageSz.x, initStageSz.y);
    setMinSize (minW, minH);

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
   #if defined(Y2K_PETJAM_INTEGRATED)
    pinnedHud_.reset();
   #endif
    windowMotion_.stopTimer();
    stopTimer();
    profileCardWindow_.reset();
    pixelDexWindow_.reset();
}

void VirtuPetModule::setFocusVisual (bool shouldFocus)

{
    if (focused == shouldFocus)
        return;

    focused = shouldFocus;
    if (! focused)
    {
        hoverGraceTicks_ = 0;
        deleteBtnHovered = false;
        deleteBtnPressed = false;
        feedBtnHovered = false;
        // 若正在按住 [FEED] 拖出零食，绝不悄悄清零 feedBtnPressed，否则松手后零食会卡在鼠标位置！
        if (! snackBaitActive_)
            feedBtnPressed = false;
        trickBtnHovered = false;
        trickBtnPressed = false;
        scaleBtnHovered = false;
        scaleBtnPressed = false;
        minimiseBtnHovered = false;
        minimiseBtnPressed = false;
        menuBtnHovered = false;
        menuBtnPressed = false;
       #if defined(Y2K_PETJAM_INTEGRATED)
        shopHovered_ = shopPressed_ = pinballHovered_ = pinballPressed_ = false;
       #endif
        lvBadgeHovered = false;
        lvBadgePressed = false;
        if (confirmOverlay == nullptr && dragMode == DragMode::none && ! snackBaitActive_)
            setMouseCursor (juce::MouseCursor::NormalCursor);
    }
    else if (motionMode == MotionMode::egg && ! eggHintShownOnHover_)
    {
        eggHintShownOnHover_ = true;
        if (interactiveBubbleTicks <= 0)
            triggerEggHatchHintBubble();
    }

   #if defined(Y2K_PETJAM_INTEGRATED)
    syncPinnedHud();
   #endif
    repaintSelfAndParent();
}

void VirtuPetModule::setDesktopStageCallbacks (DesktopStageCallbacks callbacks)
{
    cancelWindowAction();
    stageCallbacks_ = std::move (callbacks);
}

juce::Point<int> VirtuPetModule::computeStageSizeForScale (int scale) noexcept
{
    const int s = juce::jlimit (1, 4, scale);
    const int petPx = 40 * s;
    // 顶部预留足够空间：大跳高度 + 悬停微胶囊（44px）+ 互动气泡（24px）三层互不裁切
    return { juce::jmax (208, petPx + 128), juce::jmax (204, petPx + 152) };
}

int VirtuPetModule::getPhysicalPixelMultiplierForDpi (int logicalScale, float dpiScale) noexcept
{
    const int s = juce::jlimit (1, 4, logicalScale);
    const float safeDpi = juce::jmax (1.0f, dpiScale);
    return juce::jmax (1, (int) std::round ((float) s * safeDpi));
}

float VirtuPetModule::getActiveDpiScale() const noexcept
{
    if (offlineDeterministicClock_)
        return 1.0f;

    if (lastPaintDpiScale_ > 1.01f)
        return lastPaintDpiScale_;

    if (isOnDesktop())
    {
        const auto& displays = juce::Desktop::getInstance().getDisplays();
        if (const auto* disp = displays.getDisplayForComponent (this))
            if (disp->scale > 1.01)
                return (float) disp->scale;
    }

    return 1.0f;
}

#if defined(Y2K_PETJAM_INTEGRATED)
bool VirtuPetModule::hasShopControls() const
{
    return onPetShopOpen && ! shopVisible_ && ! offlineDeterministicClock_
        && ! isInEggPhase();
}

bool VirtuPetModule::petRoomPaused() const noexcept
{
    return shopVisible_ || dragMode != DragMode::none || confirmOverlay != nullptr;
}

bool VirtuPetModule::petJamDragging() const
{
    return dragMode == DragMode::move && dragMovedBeyondThreshold;
}

bool VirtuPetModule::petJamUsesNativeAction() const
{
    // Audio automatically refills hunger. Its random run/eat cels should
    // not replace the room pose whenever the signal crosses the threshold.
    // Explicit feeding still owns the sprite until the interaction ends.
    return petJamDragging() || snackBaitActive_ || feedPhase != FeedPhase::none
        || motionMode == MotionMode::toilet || motionMode == MotionMode::sleeping
        || motionMode == MotionMode::sick || motionMode == MotionMode::criticalSick
        || motionMode == MotionMode::dead;
}

juce::Point<int> VirtuPetModule::petJamFeetOnScreen() const
{
    const auto size = getScaledFrameSize (getCurrentFrame());
    const auto feet = hasPetPosition ? juce::Point<int> ((int) std::floor (petPos.x) + size.x / 2,
                                                         (int) std::floor (petPos.y) + size.y)
                                     : juce::Point<int> (getWidth() / 2, getFootOffsetFromWinTop());
    if (getPeer() == nullptr && stageCallbacks_.getWindowScreenBounds)
        return stageCallbacks_.getWindowScreenBounds().getPosition() + feet;
    return localPointToGlobal (feet);
}

void VirtuPetModule::setRoomSpeech (const juce::String& line)
{
    if (! roomLine_ && line.isEmpty()) return;
    // Share the existing idle line. Feed, clip and pat responses still own
    // the higher priority interactive slot and its original timeout.
    roomLine_ = showSpeechBubble = line.isNotEmpty();
    currentSpeechText = line;
    repaint();
}

juce::Rectangle<int> VirtuPetModule::fitRoomSpeech (juce::Rectangle<int> bubble, int x, int y, int w) const
{
    if (! roomLine_ || ! roomSurface_ || interactiveBubbleTicks > 0) return bubble;
    auto room = roomSurface_->getScreenBounds();
    if (auto* panel = dynamic_cast<ModulePanel*> (roomSurface_.getComponent()))
        room = panel->localAreaToGlobal (panel->getContentBounds());
    const auto safe = getLocalBounds().getIntersection (room - petScreenOrigin()).reduced (2);
    if (safe.getWidth() < bubble.getWidth() || safe.getHeight() < bubble.getHeight()) return {};
    if (bubble.getY() < safe.getY())
    {
        // A high needle can leave no space overhead. Keep the same native
        // frame beside the rider in that case, clear of the title bar.
        if (x + w + 3 + bubble.getWidth() <= safe.getRight()) bubble.setX (x + w + 3);
        else if (x - 3 - bubble.getWidth() >= safe.getX()) bubble.setX (x - 3 - bubble.getWidth());
        else return {};
        bubble.setY (y + (w - bubble.getHeight()) / 2);
    }
    return bubble.constrainedWithin (safe);
}

void VirtuPetModule::setPetJamAnchor (juce::Point<int> feetScreen)
{
    if (shopVisible_ || dragMode != DragMode::none || ! stageCallbacks_.moveWindowTopLeft
        || ! stageCallbacks_.getWindowScreenBounds || minimised_ || offlineDeterministicClock_)
        return;
    // The menu has its own screen anchor. A hover never stops the feet.
    if (petRoomPaused())
        return;
    const auto win = stageCallbacks_.getWindowScreenBounds();
    const auto size = getScaledFrameSize (getCurrentFrame());
    if (win.isEmpty() || size.x <= 0 || size.y <= 0)
        return;

    if (! jamAnchored_ || ! hasPetPosition)
    {
        jamAnchored_ = true;
        desktopFalling_ = perchedSurfaceTracked_ = false;
        desktopAirVx_ = desktopAirVy_ = desktopSubPixelMoveX_ = 0.0f;
        beatBounceOffsetY_ = beatBounceVy_ = clipShakeOffsetX_ = 0.0f;
        beatSquashTicks_ = landingSquashTicks_ = edgeSittingTicks_ = 0;
        if (motionMode == MotionMode::falling || motionMode == MotionMode::carried
            || motionMode == MotionMode::landingFall)
            switchMotionMode (MotionMode::patrol);
        hasPetPosition = true;
        petGroundAnchorX = (float) (getWidth() / 2);
        petPos = { petGroundAnchorX - (float) (size.x / 2), getStageFloorYForHeight (size.y) };
        repaintSelfAndParent();
    }

    // A room anchors the stage floor, never an animation's instantaneous
    // feet. Work in window-local coordinates, then position absolutely. A
    // screen -> local -> screen feedback loop oscillates at fractional DPI.
    // The room provides contextual chatter. Explicit alerts and feeding
    // still use interactiveBubbleTicks and take precedence over the room.
    if (! roomLine_) showSpeechBubble = false;
    const auto floor = juce::Point<int> (getWidth() / 2, getFootOffsetFromWinTop());
    auto* window = getTopLevelComponent();
    const auto offset = window ? window->getLocalPoint (this, floor) : floor;
    const auto topLeft = feetScreen - offset;
    if (topLeft != win.getPosition())
    {
        desktopWindowPosF_ = topLeft.toFloat();
        stageCallbacks_.moveWindowTopLeft (topLeft);
    }
}

void VirtuPetModule::clearPetJamAnchor()
{
    setRoomSpeech ({});
    if (! jamAnchored_) return;
    jamAnchored_ = false;
    if (dragMode == DragMode::none && ! minimised_)
        snapToTaskbarNow();
}

void VirtuPetModule::setPetShopVisible (bool active)
{
    if (shopVisible_ == active) return;
    shopVisible_ = active;
    paintedSprite_ = {};
    if (active)
    {
        setFocusVisual (false);
        setMouseCursor (juce::MouseCursor::NormalCursor);
    }
    repaintSelfAndParent();
}
#endif

bool VirtuPetModule::isDesktopMovementPaused() const noexcept
{
   #if defined(Y2K_PETJAM_INTEGRATED)
    if (jamAnchored_ || shopVisible_) return true;
    if (hasPinnedHud())
        return minimised_ || isWindowActionPlaying() || confirmOverlay != nullptr || dragMode != DragMode::none;
   #endif
    return minimised_ || isWindowActionPlaying() || focused || popupMenuOpen_ || confirmOverlay != nullptr
        || hoverGraceTicks_ > 0 || dragMode != DragMode::none;
}

int VirtuPetModule::getFootOffsetFromWinTop() const noexcept
{
    const auto frame = getCurrentFrame();
    const auto sz = frame.isNull()
                        ? juce::Point<int> { 40 * getPetSpriteScale(), 40 * getPetSpriteScale() }
                        : getScaledFrameSize (frame);
    const float floorY = getStageFloorYForHeight (sz.y);
    return (int) std::round (floorY) + sz.y;
}

int VirtuPetModule::computeWindowYForSurface (const LandingSurface& surf, int winH) const noexcept
{
    if (surf.kind == SurfaceKind::taskbar)
        return surf.surfaceY - winH;

    return surf.surfaceY - getFootOffsetFromWinTop();
}

std::vector<VirtuPetModule::LandingSurface> VirtuPetModule::getEffectiveLandingSurfaces() const
{
    std::vector<LandingSurface> surfaces;
    if (stageCallbacks_.getLandingSurfaces)
        surfaces = stageCallbacks_.getLandingSurfaces();

    bool hasTaskbar = false;
    for (const auto& s : surfaces)
    {
        if (s.kind == SurfaceKind::taskbar)
        {
            hasTaskbar = true;
            break;
        }
    }

    if (! hasTaskbar && stageCallbacks_.getMonitorWorkArea)
    {
        const auto work = stageCallbacks_.getMonitorWorkArea();
        if (! work.isEmpty())
        {
            LandingSurface tb;
            tb.id       = "taskbar";
            tb.leftX    = work.getX();
            tb.rightX   = work.getRight();
            tb.surfaceY = work.getBottom();
            tb.kind     = SurfaceKind::taskbar;
            surfaces.push_back (std::move (tb));
        }
    }
    return surfaces;
}

bool VirtuPetModule::findCurrentPerchedSurface (LandingSurface& outSurf) const
{
    const auto surfaces = getEffectiveLandingSurfaces();
    if (perchedSurfaceId_.isNotEmpty())
    {
        for (const auto& s : surfaces)
        {
            if (s.id == perchedSurfaceId_)
            {
                outSurf = s;
                return true;
            }
        }
    }

    for (const auto& s : surfaces)
    {
        if (s.kind == SurfaceKind::taskbar)
        {
            outSurf = s;
            return true;
        }
    }
    return false;
}

void VirtuPetModule::syncPerchedSurface (bool forceSnap)
{
   #if defined(Y2K_PETJAM_INTEGRATED)
    if (jamAnchored_ || shopVisible_) return;
   #endif
    // 蛋 / 孵化阶段保持空中悬停，不吸附落回任务栏（等孵化出小宠后再自然重力落到地面）
    if (desktopFalling_
        || isInEggPhase()
        || motionMode == MotionMode::carried
        || ! stageCallbacks_.moveWindowTopLeft
        || ! stageCallbacks_.getWindowScreenBounds
        || ! stageCallbacks_.getMonitorWorkArea)
    {
        return;
    }

    const auto win  = stageCallbacks_.getWindowScreenBounds();
    const auto work = stageCallbacks_.getMonitorWorkArea();
    if (win.isEmpty() || work.isEmpty())
        return;

    if (perchedSurfaceKind_ == SurfaceKind::taskbar && ! forceSnap)
        return;

    const auto surfaces = getEffectiveLandingSurfaces();
    const LandingSurface* matched = nullptr;
    for (const auto& s : surfaces)
    {
        if (s.id == perchedSurfaceId_)
        {
            matched = &s;
            break;
        }
    }

    if (matched == nullptr)
    {
        // 所落模块被删除 / 主软件最小化或隐藏：优雅松脚并受重力下落至下方平台或任务栏
        perchedSurfaceId_      = "taskbar";
        perchedSurfaceKind_    = SurfaceKind::taskbar;
        perchedSurfaceTracked_ = false;
        desktopFalling_         = true;
        desktopWindowPosF_      = win.getPosition().toFloat();
        desktopAirVx_           = 0.0f;
        desktopAirVy_           = 0.0f;
        desktopFallStartHeight_ = (float) juce::jmax (0, work.getBottom() - win.getBottom());
        switchMotionMode (MotionMode::falling);
        return;
    }

    const int dx = perchedSurfaceTracked_ ? (matched->leftX - perchedLastSurfaceLeftX_) : 0;
    const int targetY = computeWindowYForSurface (*matched, win.getHeight());
    const float anchorX = hasPetPosition ? petGroundAnchorX : ((float) win.getWidth() * 0.5f);
    const auto frame = getCurrentFrame();
    const int petW = frame.isNull() ? (40 * getPetSpriteScale()) : getScaledFrameSize (frame).x;
    const int footHalfW = juce::jmax (10, petW / 4);
    const int minFootX = matched->leftX + footHalfW;
    const int maxFootX = juce::jmax (minFootX, matched->rightX - footHalfW);
    const int minWinX  = minFootX - (int) std::round (anchorX);
    const int maxWinX  = maxFootX - (int) std::round (anchorX);

    int targetX = win.getX() + dx;
    if (matched->kind == SurfaceKind::taskbar)
    {
        targetX = juce::jlimit (work.getX(),
                                juce::jmax (work.getX(), work.getRight() - win.getWidth()),
                                targetX);
    }
    else
    {
        targetX = juce::jlimit (minWinX, maxWinX, targetX);
    }

    perchedLastSurfaceLeftX_  = matched->leftX;
    perchedLastSurfaceRightX_ = matched->rightX;
    perchedLastSurfaceY_      = matched->surfaceY;
    perchedSurfaceTracked_    = true;

    if (forceSnap || targetX != win.getX() || targetY != win.getY())
    {
        stageCallbacks_.moveWindowTopLeft ({ targetX, targetY });
        desktopWindowPosF_ = { (float) targetX, (float) targetY };
    }
}

void VirtuPetModule::stepHoverHudGrace()
{
    if (offlineDeterministicClock_ || ! focused)
        return;

   #if defined(Y2K_PETJAM_INTEGRATED)
    syncPinnedHud();
    if (hasPinnedHud() && pinnedHud_->pressed) { hoverGraceTicks_ = 16; return; }
   #endif

    if (dragMode != DragMode::none || popupMenuOpen_ || confirmOverlay != nullptr
        || feedBtnPressed || snackBaitActive_ || toyDragging_)
    {
        hoverGraceTicks_ = 16;
        return;
    }

    if (isShowing()
       #if defined(Y2K_PETJAM_INTEGRATED)
        || (roomSurface_ && roomSurface_->isShowing())
       #endif
       )
    {
        const auto screenMouse = juce::Desktop::getInstance().getMainMouseSource().getScreenPosition();
        const auto localMouse  = getLocalPoint (nullptr, screenMouse.roundToInt());
       #if defined(Y2K_PETJAM_INTEGRATED)
        if (hasPinnedHud())
        {
            const auto pt = roomSurface_ ? roomSurface_->getLocalPoint (nullptr, screenMouse.roundToInt())
                                         : screenMouse.roundToInt();
            if (pinnedHud_->hoverZone.contains (pt)
                || getPetBodyHitBounds().expanded (8).contains (localMouse))
            {
                hoverGraceTicks_ = 16;
                return;
            }
        }
        else
       #endif
        {
            const auto hoverZone = getPetBodyHitBounds()
                                       .getUnion (getFloatingHudPillBounds())
                                       .getUnion (getHoverHudBridgeBounds())
                                       .expanded (16, 12);
            if (hoverZone.contains (localMouse))
            {
                hoverGraceTicks_ = 16;
                return;
            }
        }
    }

    if (hoverGraceTicks_ > 0)
    {
        --hoverGraceTicks_;
        if (hoverGraceTicks_ <= 0 && (isFloating() || stageCallbacks_.moveWindowTopLeft != nullptr))
            setFocusVisual (false);
    }
}

void VirtuPetModule::setDesktopScale (int scale)
{
    const int clamped = juce::jlimit (1, 4, scale);
    desktopScaleExplicit_ = true;
    if (desktopScale_ == clamped && ! isFloating())
        return;

    desktopScale_ = clamped;
    const auto sz = computeStageSizeForScale (desktopScale_);
    setDefaultSize (sz.x, sz.y);

    if (stageCallbacks_.resizeWindowAnchoredBottomCenter)
        stageCallbacks_.resizeWindowAnchoredBottomCenter (sz.x, sz.y);

    hasPetPosition = false;
    syncPerchedSurface (true);

    if (stageCallbacks_.onPersistentStateChanged)
        stageCallbacks_.onPersistentStateChanged();

    repaintSelfAndParent();
}

void VirtuPetModule::setAudioReactionMode (AudioReactionMode mode) noexcept
{
    setThemeExclusive (false);
    audioReactionMode_ = mode;
    if (mode == AudioReactionMode::silentCompanion)
    {
        grooveBeatStreak_  = 0;
        grooveActiveTicks_ = 0;
        beatBounceOffsetY_ = 0.0f;
        beatBounceVy_      = 0.0f;
        clipAlertTicks_    = 0;
        clipShakeOffsetX_  = 0.0f;
    }
    if (stageCallbacks_.onPersistentStateChanged)
        stageCallbacks_.onPersistentStateChanged();
}

namespace
{
    bool isRunningInsideDawPluginHost() noexcept
    {
        const auto wt = juce::PluginHostType::getPluginLoadedAs();
        return wt != juce::AudioProcessor::wrapperType_Standalone
            && wt != juce::AudioProcessor::wrapperType_Undefined;
    }
}

void VirtuPetModule::setTaskbarClickThroughEnabled (bool enabled)
{
    if (enabled && isRunningInsideDawPluginHost())
        return;

    if (taskbarClickThrough_ == enabled)
        return;

    taskbarClickThrough_ = enabled;
    if (enabled)
    {
        setFocusVisual (false);
        showInteractiveBubble (y2k::tr (juce::String::fromUTF8 ("Click-through ON \xe2\x80\x94 recall from Tray")), 72);
    }
    if (stageCallbacks_.onClickThroughChanged)
        stageCallbacks_.onClickThroughChanged (enabled);
    if (stageCallbacks_.onPersistentStateChanged)
        stageCallbacks_.onPersistentStateChanged();
}

void VirtuPetModule::setStayPutMode (bool enabled)
{
    if (stayPutMode_ == enabled)
        return;

    stayPutMode_ = enabled;
    if (stayPutMode_)
    {
        patrolActionMoveDir = 0.0f;
        patrolActionSpeedPxPerTick = 0.0f;
        desktopSubPixelMoveX_ = 0.0f;
    }
    if (stageCallbacks_.onPersistentStateChanged)
        stageCallbacks_.onPersistentStateChanged();
    repaintSelfAndParent();
}

void VirtuPetModule::setAutoHideOnFullscreenEnabled (bool enabled)
{
    if (autoHideOnFullscreen_ == enabled)
        return;

    autoHideOnFullscreen_ = enabled;
    if (stageCallbacks_.onAutoHideFullscreenChanged)
        stageCallbacks_.onAutoHideFullscreenChanged (enabled);
    if (stageCallbacks_.onPersistentStateChanged)
        stageCallbacks_.onPersistentStateChanged();
}

void VirtuPetModule::setHiddenInTray (bool hidden) noexcept
{
    hiddenInTray_ = hidden && ! isRunningInsideDawPluginHost();
}

#if defined(Y2K_PETJAM_INTEGRATED)
void VirtuPetModule::setPetStored (bool stored)
{
    if (stored_ == stored) return;
    stored_ = stored;
    // Storage belongs to this pet. Global tray, fullscreen and power-saving
    // pauses may start or end independently while the pet is put away.
    if (stored)
    {
        cancelWindowAction();
        dismissConfirmOverlay();
        cancelSnackBaitTeaseMode();
        dismissDesktopToy();
        dragMode = DragMode::none;
        dragMovedBeyondThreshold = carriedDragSuppressRepaint = false;
        if (motionMode == MotionMode::carried) switchMotionMode (MotionMode::patrol);
        setFocusVisual (false);
        waitingForPointerMove_ = false;
        profileCardWindow_.reset();
        pixelDexWindow_.reset();
        signalLevel01 = 0.f;
        audioTelemetry_ = {};
        hasPendingAudioPeak_ = false;
        offlineClockInitialized_ = false;
        offlineTickAccumSec_ = 0.0;
    }
    updateSimulationTimer();
    repaintSelfAndParent();
}
#endif

void VirtuPetModule::prepareForTrayHide()
{
    cancelWindowAction();
    setFocusVisual (false);
    if (snackBaitActive_)
        cancelSnackBaitTeaseMode();
    if (activeToyKind_ != DesktopToyKind::none)
        dismissDesktopToy();
    if (taskbarClickThrough_)
        setTaskbarClickThroughEnabled (false);
    setSimulationPaused (true);
}

void VirtuPetModule::playWindowAction (WindowAction action, std::function<void()> onFinish)
{
    beginWindowAction (action, std::move (onFinish), isShowing() && ! WindowTools::prefersReducedMotion());
}

void VirtuPetModule::beginWindowAction (WindowAction action, std::function<void()> onFinish, bool animate)
{
    if (isWindowActionPlaying() && windowMotion_.action == action)
        return;

    cancelWindowAction();
    if (minimised_ || hiddenInTray_ || simulationPaused_ || offlineDeterministicClock_
        || ! animate || getCurrentFrame().isNull())
    {
        if (onFinish)
            onFinish();
        return;
    }

    windowMotion_.action = action;
    windowMotion_.progress = 0.0f;
    windowMotion_.startedMs = juce::Time::getMillisecondCounterHiRes();
    windowMotion_.onFinish = std::move (onFinish);
    windowMotion_.startTimerHz (30);
    repaintSelfAndParent();
}

void VirtuPetModule::cancelWindowAction()
{
    if (! isWindowActionPlaying())
        return;

    windowMotion_.stopTimer();
    windowMotion_.onFinish = {};
    windowMotion_.progress = 1.0f;
    repaintSelfAndParent();
}

void VirtuPetModule::WindowMotion::timerCallback()
{
    const double durationMs = action == WindowAction::minimise ? 240.0
                            : action == WindowAction::restore ? 320.0 : 380.0;
    owner.advanceWindowAction ((float) ((juce::Time::getMillisecondCounterHiRes() - startedMs) / durationMs));
}

void VirtuPetModule::advanceWindowAction (float progress)
{
    if (! isWindowActionPlaying())
        return;

    if (progress < 1.0f)
    {
        windowMotion_.progress = juce::jmax (windowMotion_.progress, progress);
        repaintSelfAndParent();
        return;
    }

    // The host may synchronously close the window or start another action.
    auto onFinish = std::move (windowMotion_.onFinish);
    cancelWindowAction();
    if (onFinish)
        onFinish();
}

VirtuPetModule::WindowPose VirtuPetModule::applyWindowPose (juce::Image& frame) const
{
    WindowPose pose;
    if (! isWindowActionPlaying() || frame.isNull())
        return pose;

    // Borrow a few expression frames without changing the simulated animation,
    // firing a trick/interaction or disturbing a meal, nap or hatch sequence.
    const float t = windowMotion_.progress;
    const bool returning = windowMotion_.action == WindowAction::restore;
    pose.bowingOut = windowMotion_.action == WindowAction::minimise;
    const bool canGreet = motionMode == MotionMode::patrol && feedPhase == FeedPhase::none
                       && ! desktopFalling_ && ! snackBaitActive_ && ! beatCatchActive_;
    if (canGreet)
    {
        const auto expression = pose.bowingOut ? PetAnim::talkShy
                              : returning ? PetAnim::talkHappiest : PetAnim::talkHappy;
        const auto& frames = getFramesForAnim ((int) expression);
        if (! frames.isEmpty())
        {
            const auto& face = frames.getReference (juce::jmin (frames.size() - 1, (int) (t * 4.0f)));
            if (face.getBounds() == frame.getBounds())
            {
                frame = face;
                pose.expression = true;
            }
        }
    }

    if (pose.bowingOut)
    {
        // Brief crouch, then duck below the floor.
        const float u = juce::jmax (0.0f, (t - 0.22f) / 0.78f);
        pose.sink = u * u * (3.0f - 2.0f * u);
        pose.crouch = canGreet && t < 0.34f;
        return pose;
    }

    // Restore peeks up from below. Open starts on the ground and hops higher.
    const float takeoff = returning ? 0.34f : 0.12f;
    if (returning && t < takeoff)
    {
        const float u = 1.0f - t / takeoff;
        pose.sink = u * u;
    }
    if (canGreet || motionMode == MotionMode::egg)
    {
        const float u = juce::jlimit (0.0f, 1.0f, (t - takeoff) / (0.84f - takeoff));
        pose.lift = 4.0f * u * (1.0f - u) * (returning ? 0.12f : 0.20f);
        pose.crouch = (! returning && t < takeoff) || (t >= 0.84f && t < 0.96f);
    }
    return pose;
}

void VirtuPetModule::setMinimised (bool minimised)
{
    if (minimised_ == minimised)
        return;

    cancelWindowAction();
    minimised_ = minimised;
    if (minimised_)
        setFocusVisual (false);
    updateSimulationTimer();
}

void VirtuPetModule::requestMinimise()
{
    if (minimised_ || hiddenInTray_ || ! hasMinimiseButton()
        || (isWindowActionPlaying() && windowMotion_.action == WindowAction::minimise))
        return;

   #if defined(Y2K_PETJAM_INTEGRATED)
    if (onPetStoreRequest)
    {
        onPetStoreRequest();
        return;
    }
   #endif
    auto request = stageCallbacks_.onMinimiseRequested;
    request();
}

bool VirtuPetModule::hasMinimiseButton() const noexcept
{
   #if defined(Y2K_PETJAM_INTEGRATED)
    if (onPetStoreRequest) return ! isPetStored();
    if (stageCallbacks_.onRoomHostedChanged) return false;
   #endif
    return ! isRunningInsideDawPluginHost()
        && (bool) stageCallbacks_.onMinimiseRequested;
}

void VirtuPetModule::snapToTaskbarNow()
{
    desktopFalling_        = false;
    desktopAirVx_          = 0.0f;
    desktopAirVy_          = 0.0f;
    perchedSurfaceId_      = "taskbar";
    perchedSurfaceKind_    = SurfaceKind::taskbar;
    perchedSurfaceTracked_ = false;
    if (stageCallbacks_.getMonitorWorkArea && stageCallbacks_.getWindowScreenBounds && stageCallbacks_.moveWindowTopLeft)
    {
        const auto work = stageCallbacks_.getMonitorWorkArea();
        const auto win  = stageCallbacks_.getWindowScreenBounds();
        if (! work.isEmpty() && ! win.isEmpty())
        {
            const int tx = juce::jlimit (work.getX(),
                                         juce::jmax (work.getX(), work.getRight() - win.getWidth()),
                                         win.getX());
            const int ty = work.getBottom() - win.getHeight();
            stageCallbacks_.moveWindowTopLeft ({ tx, ty });
            desktopWindowPosF_ = { (float) tx, (float) ty };
        }
    }
    if (motionMode == MotionMode::carried || motionMode == MotionMode::falling)
        switchMotionMode (MotionMode::patrol);
    repaintSelfAndParent();
}

bool VirtuPetModule::hitTest (int x, int y)
{
   #if JUCE_MAC
    if (isFloating())
        return hitTestDesktopPixel ({ x, y });
   #endif
    return hitTestPet ({ x, y }, false);
}

bool VirtuPetModule::hitTestDesktopPixel (juce::Point<int> pt) const
{
    return getLocalBounds().contains (pt) && hitTestPet (pt, true);
}

bool VirtuPetModule::hitTestPet (juce::Point<int> pt, bool pixelAccurate) const
{
   #if defined(Y2K_PETJAM_INTEGRATED)
    if (shopVisible_) return false;
   #endif
    if (minimised_ || (isWindowActionPlaying() && windowMotion_.action == WindowAction::minimise))
        return false;

    if (taskbarClickThrough_ && ! isRunningInsideDawPluginHost()
        && (isFloating() || stageCallbacks_.onClickThroughChanged != nullptr))
        return false;

    if (confirmOverlay != nullptr || snackBaitActive_ || toyDragging_)
        return true;

    bool checkAlpha = pixelAccurate;
   #if defined(Y2K_PETJAM_INTEGRATED)
    if (petJamFrame && ! checkAlpha)
        checkAlpha = ! getPetBodyHitBounds().contains (pt);
   #endif
    if (checkAlpha && paintedSprite_.isValid())
    {
        // Test the displayed frame, not the animation's next tick. Ignore the
        // ground shadow, decorative particles and the invisible hover bridge.
        const auto p = (pt.toFloat() + juce::Point<float> (0.5f, 0.5f)).transformedBy (localToSprite_);
        const int sx = (int) std::floor (p.x), sy = (int) std::floor (p.y);
        if (paintedSprite_.getBounds().contains (sx, sy) && paintedSprite_.getPixelAt (sx, sy).getAlpha() != 0)
            return true;
    }
    else if (! pixelAccurate && getPetBodyHitBounds().contains (pt))
        return true;

    // #4 空中节拍抛接音符热区
    if (beatCatchActive_)
    {
        const int r = 10 * getPetSpriteScale() + 8;
        const juce::Rectangle<int> bc ((int) std::round (beatCatchX_) - r,
                                       (int) std::round (beatCatchY_) - r,
                                       r * 2, r * 2);
        if (bc.contains (pt))
            return true;
    }

    // #5 经典像素便便点击冲水热区
    if (! activePoops_.empty())
    {
        const int ps = juce::jmax (1, getPetSpriteScale());
        const int pr = 8 * ps + 6;
        for (const auto& pp : activePoops_)
        {
            const juce::Rectangle<int> rc ((int) std::round (pp.x) - pr,
                                           (int) std::round (pp.y) - pr * 2,
                                           pr * 2, pr * 2 + 4);
            if (rc.contains (pt))
                return true;
        }
    }

    // #8 任务栏像素玩具热区（弹力球 / 复古迷你磁带统一热区，点击即可没收！）
    if (activeToyKind_ != DesktopToyKind::none && getDesktopToyHitBounds().contains (pt))
        return true;

    if (focused
       #if defined(Y2K_PETJAM_INTEGRATED)
        && ! hasPinnedHud()
       #endif
        && (! pixelAccurate || (motionMode != MotionMode::carried && ! desktopFalling_)))
    {
        const auto hud = computeHoverPillLayout();
       #if defined(Y2K_PETJAM_INTEGRATED)
        if (hud.shopBtn.contains (pt) || hud.pinballBtn.contains (pt)) return true;
       #endif
        if (! hud.pillBounds.isEmpty() && hud.pillBounds.expanded (pixelAccurate ? 0 : 4).contains (pt))
        {
            if (! pixelAccurate)
                return true;
            const auto contour = y2k::petui::buildSurfaceClipPath (hud.pillBounds, ! hud.wrappedTwoButtonRows, 0.0f);
            if (contour.isEmpty() || contour.contains ((float) pt.x + 0.5f, (float) pt.y + 0.5f))
                return true;
        }
        if (! pixelAccurate && getHoverHudBridgeBounds().contains (pt))
            return true;
    }

    const int snackSz = 12 * getPetSpriteScale();
    for (const auto& s : activeSnacks)
    {
        const juce::Rectangle<int> sr ((int) std::floor (s.x - (float) snackSz * 0.5f) - 4,
                                       (int) std::floor (s.y) - 4,
                                       snackSz + 8,
                                       snackSz + 8);
        if (sr.contains (pt))
            return true;
    }

    return false;
}

void VirtuPetModule::paint (juce::Graphics& g)

{
   #if defined(Y2K_PETJAM_INTEGRATED)
    if (shopVisible_) return;
   #endif
    const auto& tokens = PinkXP::getSkinTokens();
    const PetTrim trim { moduleAccent (PinkXP::sel, .71f), moduleAccent (PinkXP::accent2, .46f) };
    auto bounds = getLocalBounds();

    auto frame = getCurrentFrame();
    const auto pose = applyWindowPose (frame);
   #if defined(Y2K_PETJAM_INTEGRATED)
    if (petJamFrame && frame.isValid() && ! offlineDeterministicClock_ && ! isInEggPhase())
    {
        const auto dressed = petJamFrame (frame);
        if (dressed.isValid() && dressed.getBounds() == frame.getBounds())
            frame = dressed; // drawSprite records the exact decorated alpha mask.
    }
   #endif
    const float activeDpi = offlineDeterministicClock_
                                ? 1.0f
                                : juce::jmax (1.0f, g.getInternalContext().getPhysicalPixelScaleFactor());
    lastPaintDpiScale_ = activeDpi;

    if (frame.isNull())
    {
        paintedSprite_ = {};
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

        // 反馈修复（外网 #2）：绘制坐标与脏区计算统一 floor 取整，叠加踢鼓微弹跳 / 削波抖动（仅重音乐触发，不做泛人声摇摆）
        const int wobbleDx = (eggWobbleTicks > 0) ? (((eggWobbleTicks / 2) % 2 == 0) ? -2 : 2) : 0;
        const int wobbleDy = (eggWobbleTicks > 6) ? -2 : 0;
        const int clipDx   = (clipAlertTicks_ > 0) ? (int) std::round (clipShakeOffsetX_) : 0;
        const int beatDy   = (int) std::round (beatBounceOffsetY_);
        const int x = (int) std::floor (petPos.x) + wobbleDx + clipDx;
        const int restingY = (int) std::floor (petPos.y) + wobbleDy + beatDy;
        const int y = restingY + juce::roundToInt (pose.sink * (float) (stageBottomY - restingY)
                                                   - pose.lift * (float) sz.y);

        // 脚下像素接地影（悬空蛋 / 拎起 / 下落时不画假地影，落地后自然呈现立体接地感）
        if (motionMode != MotionMode::carried && ! desktopFalling_ && ! isInEggPhase() && ! PinkXP::isGreenScreenBackdrop())
        {
            const float liftPx = juce::jmax (0.0f, stageFloorYf - (float) y);
            const float shadowFactor = juce::jlimit (0.28f, 1.0f, 1.0f - liftPx / (float) juce::jmax (24, sz.y));
            const int shadowW = juce::jmax (14, (int) std::round ((float) sz.x * 0.56f * shadowFactor));
            const int shadowH = juce::jmax (2, spriteScale);
            const int shadowX = x + sz.x / 2 - shadowW / 2;
            const int shadowY = juce::jmin (getHeight() - shadowH - 1, stageBottomY - 1);
            g.setColour (juce::Colours::black.withAlpha (0.24f * shadowFactor * (1.0f - pose.sink)));
            g.fillRect (shadowX + spriteScale, shadowY, juce::jmax (4, shadowW - spriteScale * 2), shadowH);
            g.fillRect (shadowX, shadowY + juce::jmax (0, shadowH / 2), shadowW, juce::jmax (1, shadowH / 2));
        }

        // 落地 / 踢鼓弹性压扁系数 + 高 DPI 物理整数像素对齐（彻底消除 125%/150%/175% 下 1x/3x 非整数像素失真）
        const int physMult = getPhysicalPixelMultiplierForDpi (spriteScale, activeDpi);
        const float snappedLogicalScale = (float) physMult / activeDpi;
        const float snappedW = (float) frame.getWidth()  * snappedLogicalScale;
        const float snappedH = (float) frame.getHeight() * snappedLogicalScale;
        bool isSquashing = pose.crouch || landingSquashTicks_ > 0 || beatSquashTicks_ > 0;
       #if defined(Y2K_PETJAM_INTEGRATED)
        if (jamAnchored_ && ! petJamUsesNativeAction()) isSquashing = pose.crouch || roomSquashTicks_ > 0;
       #endif

        int drawW = sz.x;
        int drawH = sz.y;
        int drawX = x;
        int drawY = y;
        if (isSquashing)
        {
            const int squashPx = (pose.crouch || landingSquashTicks_ > 0) ? 2 * spriteScale : spriteScale;
            drawH = juce::jmax (8, sz.y - squashPx);
            drawW = sz.x + squashPx;
            drawX = x - squashPx / 2;
            drawY = y + (sz.y - drawH);
        }

        if (isThemeExclusive() && pose.sink < .98f && motionMode != MotionMode::dead)
        {
            y2k::exclusive::petStage (g, drawX+drawW/2, drawY+drawH, spriteScale,
                (drawH-getStableVisualTopInsetPx()) / juce::jmax(1,spriteScale), stageDrive_, stageAir_,
                stageBalance_, stagePhase_, moduleAccent(PinkXP::chartAnchor,.72f),
                moduleAccent(PinkXP::accent2,.42f), stageJoy_);
        }

        const bool shouldMirrorPatrol = (motionMode == MotionMode::patrol)
                                     && patrolMirrorX
                                     && (pose.expression || ! hasRightVariantFrames (currentAnimId));
        const bool shouldMirrorEating = (motionMode == MotionMode::eating)
                                     && eatingMirrorX
                                     && ! hasRightVariantFrames (currentAnimId);
        const bool shouldMirrorFeed   = (feedPhase == FeedPhase::chasing || feedPhase == FeedPhase::munching)
                                     && feedMirrorX
                                     && ! hasRightVariantFrames (currentAnimId);
        bool mirrorNow = shouldMirrorPatrol || shouldMirrorEating || shouldMirrorFeed;
       #if defined(Y2K_PETJAM_INTEGRATED)
        if (jamAnchored_ && ! petJamUsesNativeAction()) mirrorNow = false;
       #endif
        {
            juce::Graphics::ScopedSaveState spriteSs (g);
            if (pose.sink > 0.0f)
                g.reduceClipRegion (0, 0, getWidth(), stageBottomY);
            g.setOpacity (1.0f);
            g.setImageResamplingQuality (juce::Graphics::lowResamplingQuality);
            // Retain only a shared reference and the inverse of the actual
            // paint transform (DPI snapping, mirroring, bounce and squash).
            const auto drawSprite = [&] (const juce::AffineTransform& transform)
            {
                paintedSprite_ = frame;
                localToSprite_ = transform.inverted();
                g.drawImageTransformed (frame, transform, false);
            };

            if (! isSquashing)
            {
                // 脚底对齐 + 物理像素边界精确吸附：确保每个 40x40 像素格严格渲染为 physMult x physMult 整数物理像素块
                const float rawLeft = (float) drawX + ((float) drawW - snappedW) * 0.5f;
                const float rawTop  = (float) (drawY + drawH) - snappedH;
                const float alignedX = std::floor (rawLeft * activeDpi + 0.5f) / activeDpi;
                const float alignedY = std::floor (rawTop  * activeDpi + 0.5f) / activeDpi;

                // #3 混音室反相警报（phaseCorr < -0.30）：青/品红 1-bit 左右撕裂像素重影提醒制作人检查单声道！
                if (antiPhaseAlertTicks_ > 0)
                {
                    const float splitPx = (float) juce::jmax (2, 2 * spriteScale);
                    const auto drawGhost = [&] (float dx, juce::Colour tint)
                    {
                        const auto gt = mirrorNow
                                            ? juce::AffineTransform::scale (-snappedLogicalScale, snappedLogicalScale)
                                                  .translated (alignedX + snappedW + dx, alignedY)
                                            : juce::AffineTransform::scale (snappedLogicalScale, snappedLogicalScale)
                                                  .translated (alignedX + dx, alignedY);
                        g.setColour (tint.withAlpha (0.48f));
                        g.drawImageTransformed (frame, gt, true);
                    };
                    drawGhost (-splitPx, juce::Colour (0xff00f0ff));
                    drawGhost ( splitPx, juce::Colour (0xffff2e9c));
                    g.setOpacity (1.0f);
                }

                const auto t = mirrorNow
                                   ? juce::AffineTransform::scale (-snappedLogicalScale, snappedLogicalScale)
                                         .translated (alignedX + snappedW, alignedY)
                                   : juce::AffineTransform::scale (snappedLogicalScale, snappedLogicalScale)
                                         .translated (alignedX, alignedY);
                drawSprite (t);
            }
            else
            {
                const float scaleX = (float) (mirrorNow ? -drawW : drawW) / (float) frame.getWidth();
                const float scaleY =  (float) drawH / (float) juce::jmax (1, frame.getHeight());
                drawSprite (juce::AffineTransform::scale (scaleX, scaleY)
                                .translated ((float) (mirrorNow ? drawX + drawW : drawX), (float) drawY));
            }
        }

        if (pose.bowingOut || pose.sink > 0.0f)
            return;

        // ---- #9 屏幕/平台边缘坐下晃脚像素小细节 ----
        if (edgeSittingTicks_ > 0 && ! isInEggPhase() && motionMode == MotionMode::patrol)
        {
            const int ps = juce::jmax (1, spriteScale);
            const bool swingB = ((edgeSitAnimTick_ / 8) % 2) != 0;
            const int legBaseY = stageBottomY - ps;
            const int legCx = drawX + drawW / 2;
            g.setColour (PinkXP::dark.withAlpha (0.82f));
            g.fillRect (legCx - 3 * ps + (swingB ? ps : 0), legBaseY, 2 * ps, 2 * ps);
            g.fillRect (legCx + 1 * ps + (swingB ? 0 : ps), legBaseY, 2 * ps, 2 * ps);
        }

        // ---- #3 连续 3 次削波：头顶亮起像素红灯 CLIP 警示牌（点宠物可安抚）----
        if (consecutiveClipCount_ >= 3 && ! isInEggPhase() && ! focused)
        {
            const int headTop = drawY + getStableVisualTopInsetPx();
            const bool ledOn  = ((poopVisualTick_ / 4) % 2) == 0;
            const juce::Rectangle<int> signRc (drawX + drawW / 2 - 22, juce::jmax (2, headTop - 16), 44, 13);
            g.setColour (ledOn ? juce::Colour (0xffcc1133) : juce::Colour (0xff550818));
            g.fillRect (signRc);
            g.setColour (juce::Colours::white);
            g.drawRect (signRc, 1);
            g.setFont (PinkXP::getAxisFont (8.0f, juce::Font::bold));
            g.drawText ("CLIP!", signRc, juce::Justification::centred, false);
        }

        // ---- #5 经典拓麻歌子 1 FPS 冒热气像素便便 ----
        if (! activePoops_.empty())
        {
            const bool steamPhaseB = ((poopVisualTick_ / 20) % 2) != 0;
            for (const auto& pp : activePoops_)
                drawPixelPoop (g, (int) std::round (pp.x), (int) std::round (pp.y), spriteScale, steamPhaseB);
        }

        // ---- #8 任务栏像素玩具（弹力球 / 旋转迷你磁带）----
        if (activeToyKind_ != DesktopToyKind::none)
        {
            drawDesktopToySprite (g, activeToyKind_,
                                  (int) std::round (toyX_),
                                  (int) std::round (toyY_),
                                  spriteScale,
                                  toyAnimTick_);
        }

        // ---- #4 重音乐空中飘落节拍黑胶 / 磁带（可点击接住触发烟花）----
        if (beatCatchActive_)
        {
            drawBeatCatchVinyl (g,
                                (int) std::round (beatCatchX_),
                                (int) std::round (beatCatchY_),
                                spriteScale,
                                poopVisualTick_,
                                beatCatchIsCassette_);
        }

        // ---- #6 悬空拿零食逗宠：跟随鼠标指针的像素零食 ----
        if (snackBaitActive_)
        {
            if (snackBaitCursorFollowMode_)
            {
                // 铺一层肉眼完全不可见的 alpha=1 透明命中面，防止 Windows WS_EX_LAYERED 把透明像素上的鼠标移动/左键点击直接穿底漏掉
                g.setColour (juce::Colour::fromRGBA (0, 0, 0, 1));
                g.fillRect (getLocalBounds());
            }
            const int sx = snackBaitLocalPos_.x - (6 * spriteScale);
            const int sy = snackBaitLocalPos_.y - (6 * spriteScale);
            drawPixelSnack (g, snackBaitKind_, sx, sy, spriteScale, activeDpi);
        }

        // ---- #5 拓麻歌子经典横向像素水波冲水过场 ----
        if (flushWaveActive_)
        {
            const int ps = juce::jmax (2, 2 * spriteScale);
            const int waveX = (int) std::round (flushWaveProgress01_ * (float) (getWidth() + 36)) - 18;
            const int waveTop = juce::jmax (0, stageBottomY - 26 * spriteScale);
            const int waveH = juce::jmax (16, getHeight() - waveTop);
            g.setColour (juce::Colour (0xff38b6ff).withAlpha (0.86f));
            g.fillRect (waveX - 6 * ps, waveTop, 6 * ps, waveH);
            g.setColour (juce::Colour (0xffd8f5ff));
            for (int ry = waveTop; ry < waveTop + waveH; ry += 2 * ps)
            {
                const int notch = (((ry / (2 * ps)) % 2) == 0) ? 0 : ps;
                g.fillRect (waveX + notch, ry, 2 * ps, 2 * ps);
            }
        }

        // ---- 绘制掉落的 Y2K 像素零食（随宠物 spriteScale 同步纯整数倍放大）----
        const auto favKind = getFavoriteSnackKind();
        const int snackPxSize = 12 * spriteScale;
        for (const auto& snack : activeSnacks)
        {
            const int bobY = snack.landed ? (((snack.idleTick / 6) % 2 == 0) ? 0 : -spriteScale) : 0;
            const int sx = (int) std::floor (snack.x - (float) snackPxSize * 0.5f);
            const int sy = (int) std::floor (snack.y) + bobY;
            if (! PinkXP::isGreenScreenBackdrop())
            {
                const int floorShadowY = juce::jmin (getHeight() - 3, stageBottomY - 1);
                g.setColour (juce::Colours::black.withAlpha (snack.landed ? 0.24f : 0.14f));
                g.fillRect (sx + 2 * spriteScale,
                            juce::jmin (floorShadowY, sy + snackPxSize),
                            8 * spriteScale,
                            juce::jmax (2, spriteScale));
            }
            drawPixelSnack (g, snack.kind, sx, sy, spriteScale, activeDpi);

            // 最爱零食微闪金星提示（同步缩放）
            if (snack.kind == favKind && ((snack.idleTick / 5) % 2 == 0))
            {
                g.setColour (moduleAccent (juce::Colour (0xffffdf4d), .94f));
                g.fillRect (sx + 11 * spriteScale, sy - spriteScale, spriteScale, 3 * spriteScale);
                g.fillRect (sx + 10 * spriteScale, sy,               3 * spriteScale, spriteScale);
            }
        }

        // ---- 绘制爱心 / 星星 / 音符 / 落地尘埃 / 削波警报像素粒子（随 spriteScale 缩放）----
        for (const auto& part : activeParticles)
            drawFeedParticle (g, part, spriteScale);

        // ---- 互动区像素角标围栏 + 街机边界碰撞弹射灯条（彻底消除无指引的“空气墙”感）----
        drawPlayAreaBoundaryOverlay (g, stageBottomY, spriteScale);

        // 悬停菜单展开期间自动静默隐藏闲聊气泡（绝不把正在聊天的气泡挤上去导致跳动或残影）；
        // 仅保留用户主动触发的即时反馈气泡（投喂/摸头/升级/削波/副歌）并稳妥画在预留安全区。
        const bool hasInteractiveSpeech = (interactiveBubbleTicks > 0
                                           && interactiveBubbleText.isNotEmpty());
        const bool hasIdleSpeech = (! focused
                                    && ! hasInteractiveSpeech
                                    && motionMode == MotionMode::patrol
                                    && showSpeechBubble
                                    && currentSpeechText.isNotEmpty());
        if (hasInteractiveSpeech || hasIdleSpeech)
        {
            const juce::String shownSpeech = hasInteractiveSpeech ? interactiveBubbleText
                                                                  : y2k::tr (currentSpeechText);
            const auto bubbleFont = PinkXP::getFont (8.5f, interactiveBubbleIsClipAlert_ ? juce::Font::bold : juce::Font::plain);
            const auto bubbleSafe = y2k::petui::computeSafeContentInsets ({ 0, 0, juce::jmax (36, getWidth() - 6), 24 }, false);
            const int bubblePaddingX = juce::jmax (6, bubbleSafe.left);
            const int bubblePaddingY = juce::jmax (3, juce::jmin (5, bubbleSafe.top));
            const int bubbleMinW = juce::jmax (36, bubblePaddingX * 2 + 16);
            const int bubbleMaxW = juce::jmax (bubbleMinW, getWidth() - 6);
            const int maxTextW = juce::jmax (16, bubbleMaxW - bubblePaddingX * 2);
            const int singleLineW = juce::jmax (16, (int) std::ceil (PinkXP::SymbolGlyphs::getTextWidth (shownSpeech, bubbleFont)) + 2);
            const int textW = juce::jlimit (16, maxTextW, singleLineW);

            const auto bubbleFill = interactiveBubbleIsClipAlert_
                                        ? juce::Colour (0xff3a0c18).withAlpha (0.96f)
                                        : (PinkXP::isGreenScreenBackdrop() ? PinkXP::content : PinkXP::content.withAlpha (0.95f));
            const auto bubbleInk  = interactiveBubbleIsClipAlert_
                                        ? juce::Colour (0xffff6b8b)
                                        : PinkXP::readableInkOn (bubbleFill);

            juce::AttributedString bubbleText;
            bubbleText.setJustification (juce::Justification::centred);
            bubbleText.setWordWrap (juce::AttributedString::WordWrap::byWord);
            PinkXP::SymbolGlyphs::appendRuns (bubbleText, shownSpeech, bubbleFont, bubbleInk);

            juce::TextLayout textLayout;
            textLayout.createLayout (bubbleText, (float) textW);

            const int textH = juce::jmax ((int) std::ceil (bubbleFont.getHeight()), (int) std::ceil (textLayout.getHeight()));
            const int bubbleW = juce::jlimit (bubbleMinW, bubbleMaxW, textW + bubblePaddingX * 2);
            const int bubbleH = juce::jmax (14, textH + bubblePaddingY * 2);

            const auto pillRc = focused ? getFloatingHudPillBounds() : juce::Rectangle<int>{};
            // 贴合角色稳态头顶像素（跳过 40x40 PNG 顶部大片透明留白，且跨帧俯仰不上下乱跳）
            const int headInsetPx = getStableVisualTopInsetPx();
            const int visualHeadTopY = drawY + headInsetPx;
            const int stableVisualHeadTopY = (int) std::floor (stageFloorYf) + headInsetPx;
            const int anchorTopY = (! pillRc.isEmpty())
                                       ? pillRc.getY()
                                       : juce::jmin (visualHeadTopY, stableVisualHeadTopY);
            auto bubble = juce::Rectangle<int> (drawX + drawW / 2 - bubbleW / 2,
                                                anchorTopY - bubbleH - 4,
                                                bubbleW,
                                                bubbleH);

            bubble = bubble.withX (juce::jlimit (2, juce::jmax (2, getWidth() - bubble.getWidth() - 2), bubble.getX()));
            bubble = bubble.withY (juce::jlimit (2, juce::jmax (2, getHeight() - bubble.getHeight() - 2), bubble.getY()));
           #if defined(Y2K_PETJAM_INTEGRATED)
            bubble = fitRoomSpeech (bubble, drawX, drawY, drawW);
            if (bubble.isEmpty()) return; // Room lines are hidden while the HUD is focused.
           #endif

            const int tailPad = juce::jlimit (5, juce::jmax (5, bubble.getWidth() / 2 - 1),
                                              juce::jmax (5, (int) std::ceil (bubbleSafe.cornerRadius) + 2));
            const int tailX = juce::jlimit (bubble.getX() + tailPad,
                                            juce::jmax (bubble.getX() + tailPad, bubble.getRight() - tailPad - 1),
                                            drawX + drawW / 2);
            const bool drawTail = (bubble.getBottom() + 2 <= visualHeadTopY) && pillRc.isEmpty() && (bubble.getWidth() >= 18);

            if (PinkXP::Millennium::enabled())
            {
                // Millennium 9 套风格（翻盖待机/大头贴/泡泡/MD/海豚/红线等）：
                // 严格按 frameOutline 圆角/切角轮廓填色与描边，四角外保持 100% 透明零色块残留！
                const auto borderCol = interactiveBubbleIsClipAlert_
                                           ? juce::Colour (0xffff3868)
                                           : PinkXP::Millennium::edgeInk (bubbleFill);
                if (interactiveBubbleIsClipAlert_)
                {
                    juce::Graphics::ScopedSaveState ss (g);
                    if (const auto outerClip = y2k::petui::buildSurfaceClipPath (bubble, false, 0.0f); ! outerClip.isEmpty())
                        g.reduceClipRegion (outerClip);
                    const auto contour = PinkXP::Millennium::frameOutline (bubble);
                    g.setColour (bubbleFill);
                    if (! contour.isEmpty())
                    {
                        g.fillPath (contour);
                        g.setColour (borderCol);
                        g.strokePath (contour, juce::PathStrokeType (1.75f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
                    }
                    else
                    {
                        g.fillRect (bubble);
                        g.setColour (borderCol);
                        g.drawRect (bubble, 2);
                    }
                }
                else
                {
                    y2k::petui::drawDialogShell (g, bubble, bubbleFill, false);
                }

                if (drawTail)
                {
                    const auto rf = bubble.toFloat();
                    juce::Path tail;
                    tail.startNewSubPath ((float) (tailX - 3), rf.getBottom() - 1.5f);
                    tail.lineTo          ((float) (tailX + 3), rf.getBottom() - 1.5f);
                    tail.lineTo          ((float) tailX,       rf.getBottom() + 3.0f);
                    tail.closeSubPath();
                    g.setColour (bubbleFill);
                    g.fillPath (tail);
                    g.setColour (borderCol);
                    g.drawLine ((float) (tailX - 3), rf.getBottom() - 0.5f,
                                (float) tailX,       rf.getBottom() + 3.0f, 1.15f);
                    g.drawLine ((float) (tailX + 3), rf.getBottom() - 0.5f,
                                (float) tailX,       rf.getBottom() + 3.0f, 1.15f);
                }
            }
            else if (PinkXP::getCurrentSkin() == PinkXP::SkinId::pinkXP && PinkXP::Desktop::luna())
            {
                // Luna Desktop：阶梯圆角气泡，四角外保持 100% 透明
                PinkXP::Desktop::drawControl (g, bubble, bubbleFill, false, false);
                if (drawTail)
                {
                    const auto rf = bubble.toFloat();
                    const auto borderCol = interactiveBubbleIsClipAlert_ ? juce::Colour (0xffff3868) : PinkXP::sel.darker (0.35f);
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
            else if (tokens.frameStyle == PinkXP::FrameStyle::pixelBevel)
            {
                if (! PinkXP::isGreenScreenBackdrop())
                {
                    g.setColour (PinkXP::dark.withAlpha (0.28f));
                    g.fillRect (bubble.translated (2, 2));
                }

                g.setColour (bubbleFill);
                g.fillRect (bubble);

                const auto borderCol = interactiveBubbleIsClipAlert_ ? juce::Colour (0xffff3868) : moduleAccent (PinkXP::dark, .66f);
                g.setColour (borderCol);
                g.fillRect (bubble.getX(), bubble.getY(), bubble.getWidth(), 2);
                g.fillRect (bubble.getX(), bubble.getBottom() - 2, bubble.getWidth(), 2);
                g.fillRect (bubble.getX(), bubble.getY(), 2, bubble.getHeight());
                g.fillRect (bubble.getRight() - 2, bubble.getY(), 2, bubble.getHeight());

                if (bubble.getWidth() >= 8 && bubble.getHeight() >= 8)
                {
                    g.setColour ((interactiveBubbleIsClipAlert_ ? juce::Colour (0xffff8aa4) : PinkXP::hl).withAlpha (0.80f));
                    g.fillRect (bubble.getX() + 2, bubble.getY() + 2, bubble.getWidth() - 4, 1);
                    g.fillRect (bubble.getX() + 2, bubble.getY() + 2, 1, bubble.getHeight() - 4);
                }

                if (drawTail)
                {
                    const int ty = bubble.getBottom() - 2;
                    g.setColour (bubbleFill);
                    g.fillRect (tailX - 2, ty,     4, 2);
                    g.fillRect (tailX - 1, ty + 2, 3, 1);
                    g.fillRect (tailX,     ty + 3, 2, 1);

                    g.setColour (borderCol);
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
                g.setColour (bubbleFill);
                g.fillRect (bubble);
                if (! PinkXP::isGreenScreenBackdrop())
                {
                    g.setColour (juce::Colours::black.withAlpha (0.10f));
                    for (int py = bubble.getY() + 2; py < bubble.getBottom() - 1; py += 2)
                        g.fillRect (bubble.getX() + 1, py, bubble.getWidth() - 2, 1);
                }
                g.setColour (trim.edge);
                g.drawRect (bubble, 1);
                if (drawTail)
                {
                    const int ty = bubble.getBottom() - 1;
                    g.setColour (bubbleFill);
                    g.fillRect (tailX - 2, ty,     4, 1);
                    g.fillRect (tailX - 1, ty + 1, 3, 1);
                    g.fillRect (tailX,     ty + 2, 2, 1);
                    g.setColour (trim.edge);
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
                    drawKeyedPetCard (g, bubble, neonBubbleFill, tokens, trim);
                else
                    PinkXP::Craft::drawPanelWell (g, bubble, neonBubbleFill, PinkXP::WellKind::card);
                PinkXP::drawPixelCorners (g, bubble,
                                          trim.edge.interpolatedWith (juce::Colours::white, 0.55f), 4, 1);
                if (drawTail)
                {
                    juce::Path tail;
                    tail.startNewSubPath ((float) (tailX - 3), (float) (bubble.getBottom() - 1));
                    tail.lineTo          ((float) (tailX + 3), (float) (bubble.getBottom() - 1));
                    tail.lineTo          ((float) tailX,       (float) (bubble.getBottom() + 3));
                    tail.closeSubPath();
                    g.setColour (neonBubbleFill);
                    g.fillPath (tail);
                    g.setColour (trim.edge.interpolatedWith (juce::Colours::white, 0.35f).withAlpha (0.92f));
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
                    drawKeyedPetCard (g, bubble, bubbleFill, tokens, trim);
                else
                    PinkXP::Craft::drawPanelWell (g, bubble, bubbleFill, PinkXP::WellKind::card);

                // 顶部 1px 亮铬高光条 + 底部 1px 金属微刻线
                if (bubble.getWidth() >= 6 && bubble.getHeight() >= 6)
                {
                    const bool isDarkBubble = bubbleFill.getPerceivedBrightness() < 0.45f;
                    g.setColour (PinkXP::hl.interpolatedWith (juce::Colours::white, 0.52f)
                                           .withAlpha (isDarkBubble ? 0.34f : 0.78f));
                    g.fillRect (bubble.getX() + 1, bubble.getY() + 1, bubble.getWidth() - 2, 1);
                    g.setColour (trim.edge.withAlpha (0.75f));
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
                // Modern / Frosted Glass：遵循圆角轮廓且四角外严格保持 100% 透明
                const auto rf   = bubble.toFloat();
                const float rad = juce::jmin (tokens.cardRadius, rf.getHeight() * 0.45f);
                const auto borderCol = moduleAccent ((tokens.frameStyle == PinkXP::FrameStyle::frostedGlass)
                                           ? PinkXP::dark.withAlpha (0.34f)
                                           : PinkXP::skinHairlineOn (bubbleFill, 0.24f), .74f);

                if (PinkXP::Liquid::enabled())
                    PinkXP::Liquid::drawSurface (g, rf, PinkXP::Liquid::Surface::key, bubbleFill, trim.glint, rad);
                else
                {
                    g.setColour (bubbleFill);
                    if (rad > 0.01f)
                        g.fillRoundedRectangle (rf, rad);
                    else
                        g.fillRect (bubble);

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
                            const int sheenInset = juce::jmax (3, (int) std::round (rad * 0.65f));
                            g.setColour (juce::Colours::white.withAlpha (0.72f));
                            g.fillRect (bubble.getX() + sheenInset, bubble.getY() + 1,
                                        juce::jmax (1, bubble.getWidth() - sheenInset * 2), 1);
                        }
                    }

                    g.setColour (borderCol);
                    if (rad > 0.01f)
                        g.drawRoundedRectangle (rf.reduced (0.5f), rad, 1.0f);
                    else
                        g.drawRect (bubble, 1);
                }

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


   #if defined(Y2K_PETJAM_INTEGRATED)
    if (! hasPinnedHud())
   #endif
        paintHoverPill (g);
}

void VirtuPetModule::paintHoverPill (juce::Graphics& g)
{
    const auto& tokens = PinkXP::getSkinTokens();
    const PetTrim trim { moduleAccent (PinkXP::sel, .71f), moduleAccent (PinkXP::accent2, .46f) };
    const bool mapped = getFullParamValue ("colorMap") > 0;
    const bool hideChromaChrome = PinkXP::isChromaKeySkin() && ! PinkXP::isChromaRevealed (*this) && ! isFloating();
    if (focused && ! hideChromaChrome && motionMode != MotionMode::carried && ! desktopFalling_)
    {
        const auto hud = computeHoverPillLayout();
        const auto pillRc = hud.pillBounds;
        if (! pillRc.isEmpty())
        {
            // 隐形 1/255 Alpha 悬停热区桥接：视觉完全透明，但防止 Windows WS_EX_LAYERED 在宠物与胶囊间隙触发 HTTRANSPARENT 导致菜单瞬隐
            if (! PinkXP::isGreenScreenBackdrop())
            {
                const auto bridgeRc = getHoverHudBridgeBounds();
                if (! bridgeRc.isEmpty())
                {
                    g.setColour (juce::Colour::fromRGBA (0, 0, 0, 1));
                    g.fillRect (bridgeRc);
                }
            }

            const bool smoothCtrl = (! tokens.pixelSnapped && tokens.controlRadius > 0.5f);
            const bool craftCtrl  = (tokens.frameStyle == PinkXP::FrameStyle::machinedChrome
                                     || tokens.frameStyle == PinkXP::FrameStyle::frostedGlass
                                     || tokens.frameStyle == PinkXP::FrameStyle::neonTube
                                     || tokens.frameStyle == PinkXP::FrameStyle::crtPhosphor);
            const auto cardFill = PinkXP::content.withAlpha (0.94f);
            // Only the square pixel panels cast a rectangular offset shadow.
            // Rounded, clipped and stepped key rims provide their own relief.
            if (! PinkXP::isGreenScreenBackdrop() && ! PinkXP::Millennium::enabled()
                && !(PinkXP::getCurrentSkin() == PinkXP::SkinId::pinkXP && PinkXP::Desktop::luna())
                && tokens.frameStyle == PinkXP::FrameStyle::pixelBevel)
            {
                g.setColour (PinkXP::dark.withAlpha (0.30f));
                g.fillRect (pillRc.translated (2, 2));
            }
            y2k::petui::drawCardSurface (g, pillRc, cardFill, ! hud.wrappedTwoButtonRows, trim.edge, trim.glint);

            // 胶囊底缘居中像素小三角指向宠物头顶，形成清晰的视觉与热区锚点
            {
                const int cx = pillRc.getCentreX();
                const int by = pillRc.getBottom();
                g.setColour (PinkXP::dark.withAlpha (0.85f));
                g.fillRect (cx - 3, by,     7, 1);
                g.fillRect (cx - 2, by + 1, 5, 1);
                g.fillRect (cx - 1, by + 2, 3, 1);
                g.setColour (cardFill);
                g.fillRect (cx - 2, by - 1, 5, 2);
                g.fillRect (cx - 1, by + 1, 3, 1);
            }

           #if defined(Y2K_PETJAM_INTEGRATED)
            if (const auto rc = hud.pinballBtn; ! rc.isEmpty())
            {
                const auto ink = juce::Colour (0xff1a1232);
                g.setColour (ink);
                g.fillRect (rc);
                g.setColour (pinballPressed_ ? juce::Colour (0xffff4999)
                              : pinballHovered_ ? juce::Colour (0xffa2ff17) : juce::Colour (0xff65f6ff));
                g.fillRect (rc.reduced (1));
                const int x = rc.getX() + 4, y = rc.getCentreY() - 5 + (int) pinballPressed_;
                g.setColour (ink);
                g.fillRect (x + 4, y, 6, 6);
                g.fillRect (x + 3, y + 1, 8, 4);
                g.fillRect (x, y + 8, 6, 2);
                g.fillRect (x + 3, y + 6, 4, 2);
                g.setColour (juce::Colours::white);
                g.fillRect (x + 5, y + 1, 2, 2);
                g.setColour (ink);
                g.setFont (PinkXP::getNoteFont (juce::jmin (12.f, (float) rc.getHeight() - 1.f), juce::Font::bold));
                g.drawFittedText (juce::String::fromUTF8 ("弹珠台"), rc.withTrimmedLeft (15).withTrimmedRight (2),
                                  juce::Justification::centred, 1);
            }
            if (const auto rc = hud.shopBtn; ! rc.isEmpty())
            {
                const juce::Colour ink (0xff161130);
                g.setColour (ink);
                g.fillRect (rc);
                g.setColour (shopPressed_ ? juce::Colour (0xffff4999)
                             : shopHovered_ ? juce::Colour (0xffa2ff17) : juce::Colour (0xffffcf55));
                g.fillRect (rc.reduced (1));
                const int x = rc.getX() + 4 + (shopPressed_ ? 1 : 0);
                const int y = rc.getCentreY() - 4 + (shopPressed_ ? 1 : 0);
                g.setColour (ink);
                g.fillRect (x + 2, y, 5, 9);
                g.fillRect (x, y + 2, 9, 5);
                g.setColour (juce::Colour (0xfffff6a5));
                g.fillRect (x + 2, y + 2, 5, 5);
                g.setColour (ink);
                g.fillRect (x + 4, y + 3, 1, 3);
                g.setFont (PinkXP::getNoteFont (juce::jmin (12.0f, (float) rc.getHeight() - 1.0f), juce::Font::bold));
                auto label = juce::String::fromUTF8 ("商店");
                if (rc.getWidth() >= 60 && jamCoins_ < 1000) label += " " + juce::String (jamCoins_);
                g.drawFittedText (label, rc.withTrimmedLeft (14).withTrimmedRight (2), juce::Justification::centred, 1);
            }
           #endif
            const auto intimacyRc = hud.intimacyBadge;
            if (! hud.barsArea.isEmpty())
            {
                const int halfBarW = (hud.barsArea.getWidth() - 2) / 2;
                if (halfBarW >= 8)
                {
                    drawPixelBar (g, hud.barsArea.withWidth (halfBarW).reduced (0, 1),
                                  hunger / 100.0f, moduleAccent (juce::Colour (0xfff39c3d), .46f), "HNG");
                    drawPixelBar (g, hud.barsArea.withTrimmedLeft (halfBarW + 2).reduced (0, 1),
                                  health / 100.0f, moduleAccent (juce::Colour (0xff5bd48a), .83f), "HP");
                }
            }

            if (! intimacyRc.isEmpty())
            {
                const int lv = getIntimacyLevel();
                const bool isDarkFace = PinkXP::face.getPerceivedBrightness() < 0.45f;
                const auto baseBadgeFill = (tokens.frameStyle == PinkXP::FrameStyle::modernStudio)
                                               ? (isDarkFace ? PinkXP::face.interpolatedWith (juce::Colours::white, 0.10f)
                                                             : PinkXP::content)
                                               : PinkXP::btnFace;
                auto badgeFill = lvBadgePressed ? PinkXP::pink100
                                     : lvBadgeHovered ? PinkXP::pink200
                                                      : baseBadgeFill;
                if (mapped)
                    badgeFill = baseBadgeFill.interpolatedWith (trim.glint, lvBadgePressed ? .85f : lvBadgeHovered ? .6f : .19f);
                drawKeyedPetBadge (g, intimacyRc, badgeFill, tokens, trim);

                // Lv.X 徽章底部 2px 经验进度条（圆角皮肤按圆角弦长内缩，不刺出圆角徽章外沿）
                const int lvFloor = getIntimacyThresholdForLevel (lv);
                const int lvNext  = (lv >= 9) ? lvFloor : getIntimacyThresholdForLevel (lv + 1);
                const float lvRatio = (lv >= 9)
                                          ? 1.0f
                                          : juce::jlimit (0.0f, 1.0f,
                                                          (float) (intimacyPoints_ - lvFloor)
                                                              / (float) juce::jmax (1, lvNext - lvFloor));
                const auto curSkin = PinkXP::getCurrentSkin();
                const int xpInset = (curSkin == PinkXP::SkinId::flipPhone || curSkin == PinkXP::SkinId::airPop)
                                        ? juce::jmin (6, juce::jmax (2, intimacyRc.getWidth() / 6))
                                    : (curSkin == PinkXP::SkinId::purikura || curSkin == PinkXP::SkinId::glass)
                                        ? juce::jmin (4, juce::jmax (2, intimacyRc.getWidth() / 8))
                                        : 2;
                const int xpTrackW = juce::jmax (0, intimacyRc.getWidth() - xpInset * 2);
                const int xpFillW  = (int) std::round ((float) xpTrackW * lvRatio);
                if (xpTrackW > 0)
                {
                    g.setColour (PinkXP::ink.withAlpha (0.20f));
                    g.fillRect (intimacyRc.getX() + xpInset, intimacyRc.getBottom() - 3, xpTrackW, 2);
                    if (xpFillW > 0)
                    {
                        g.setColour (moduleAccent (lv >= 9 ? juce::Colour (0xffffb830) : PinkXP::pink500, .50f + .44f * lvRatio));
                        g.fillRect (intimacyRc.getX() + xpInset, intimacyRc.getBottom() - 3, xpFillW, 2);
                    }
                }

                const int lvPadX = (curSkin == PinkXP::SkinId::flipPhone || curSkin == PinkXP::SkinId::airPop) ? 5 : 3;
                auto innerLv = intimacyRc.reduced (lvPadX, 1).withTrimmedBottom (2);
                const auto lvInk = PinkXP::readableInkOn (badgeFill);
                const int hx = innerLv.getRight() - 6;
                const int hy = innerLv.getCentreY() - 2;
                if (innerLv.getWidth() >= 18)
                {
                    if (lv >= 9)
                    {
                        drawMiniPixelCrown (g, hx, hy, moduleAccent (juce::Colour (0xffffcf33), .92f));
                    }
                    else
                    {
                        const auto heartCol = (badgeFill == PinkXP::sel) ? lvInk
                                            : (lv >= 7)                  ? juce::Colour (0xffffb830)
                                            : (lv >= 5)                  ? juce::Colour (0xffff2e88)
                                                                         : juce::Colour (0xffff4d94);
                        drawMiniPixelHeart (g, hx, hy, mapped ? PinkXP::Craft::readableAccentOn (trim.edge, badgeFill, 3.f) : heartCol);
                    }
                }

                auto lvTextRc = (innerLv.getWidth() >= 18) ? innerLv.withTrimmedRight (8) : innerLv;
                const auto lvFont = PinkXP::fitFontToHeight (PinkXP::getFont (7.6f, juce::Font::bold),
                                                             (float) juce::jmax (1, lvTextRc.getHeight()));
                g.setColour (lvInk);
                PinkXP::SymbolGlyphs::drawText (g, "Lv." + juce::String (lv),
                                                lvTextRc, juce::Justification::centred, lvFont);
            }

            auto drawMiniBtn = [&] (juce::Rectangle<int> rc, bool hovered, bool pressed,
                                    const juce::String& label, bool withHeart, bool menu = false)
            {
                if (rc.isEmpty())
                    return;
                const auto st = pressed ? PinkXP::ControlState::pressed
                              : hovered ? PinkXP::ControlState::hover
                                        : PinkXP::ControlState::normal;
                auto fill = (tokens.frameStyle == PinkXP::FrameStyle::crtPhosphor && (pressed || hovered))
                                    ? PinkXP::sel
                                : pressed ? PinkXP::pink100
                                : (hovered && ! smoothCtrl && ! craftCtrl) ? PinkXP::pink200
                                                                           : PinkXP::btnFace;
                if (mapped)
                    fill = PinkXP::btnFace.interpolatedWith (trim.edge, pressed ? .92f : hovered ? .64f : .14f);
                if (PinkXP::getCurrentSkin() == PinkXP::SkinId::pinkXP)
                    PinkXP::Desktop::drawControl (g, rc, fill, pressed, hovered);
                else
                    PinkXP::Craft::drawControlChrome (g, rc, fill, st);

                auto innerBtn = rc.reduced (3, 1);
                if (pressed)
                    innerBtn.translate (1, 1);
                if (menu && PinkXP::Millennium::enabled())
                {
                    const auto fg = PinkXP::readableInkOn (fill);
                    return PinkXP::Millennium::drawGlyph (g, innerBtn, PinkXP::Millennium::Glyph::more, fg, fg);
                }
                const auto btnFont = PinkXP::fitFontToHeight (PinkXP::getFont (8.0f, juce::Font::bold),
                                                              (float) juce::jmax (1, innerBtn.getHeight()));
                // Reuse the feed button's icon slot. The two status bars and
                // the hit targets keep exactly the same widths in every skin.
                if (withHeart && rc.getWidth() >= 34)
                {
                    if (PinkXP::getCurrentSkin() == PinkXP::SkinId::purikura && ! isMeterOnlyMode() && ! isBareMode()
                        && innerBtn.getWidth() >= 18 + PinkXP::SymbolGlyphs::getTextWidth (label, btnFont))
                        PinkXP::Purikura::draw (g, innerBtn.removeFromLeft (17), ModuleType::virtuPet);
                    else
                    {
                        const auto heartCol = (fill == PinkXP::sel) ? PinkXP::readableInkOn (fill)
                                                                    : juce::Colour (0xffff4d94);
                        drawMiniPixelHeart (g, innerBtn.getX() + 1, innerBtn.getCentreY() - 2,
                                            mapped ? PinkXP::Craft::readableAccentOn (trim.glint, fill, 3.f) : heartCol);
                        innerBtn.removeFromLeft (7);
                    }
                }
                g.setColour (PinkXP::readableInkOn (fill));
                PinkXP::SymbolGlyphs::drawText (g, label, innerBtn, juce::Justification::centred, btnFont);
            };

            const bool showMedBtn = needsMedicineCapsule();
            drawMiniBtn (hud.feedBtn, feedBtnHovered, feedBtnPressed,
                         showMedBtn ? y2k::tr ("MED") : y2k::tr ("FEED"), ! showMedBtn);

            const auto trickRc = hud.trickBtn;
            if (! trickRc.isEmpty())
                drawMiniBtn (trickRc, trickBtnHovered, trickBtnPressed,
                             y2k::tr (juce::String::fromUTF8 ("\xe2\x99\xaa Trick")), false);

            const auto scaleRc = hud.scaleBtn;
            if (! scaleRc.isEmpty())
                drawMiniBtn (scaleRc, scaleBtnHovered, scaleBtnPressed,
                             juce::String (getPetSpriteScale()) + "x", false);

            const auto minimiseRc = hud.minimiseBtn;
            if (! minimiseRc.isEmpty())
            {
                const auto st = minimiseBtnPressed ? PinkXP::ControlState::pressed
                              : minimiseBtnHovered ? PinkXP::ControlState::hover
                                               : PinkXP::ControlState::normal;
                auto fill = (tokens.frameStyle == PinkXP::FrameStyle::crtPhosphor && (minimiseBtnPressed || minimiseBtnHovered))
                                    ? PinkXP::sel
                                : minimiseBtnPressed ? PinkXP::pink100
                                : (minimiseBtnHovered && ! smoothCtrl && ! craftCtrl) ? PinkXP::pink200
                                                                                  : PinkXP::btnFace;
                if (mapped)
                    fill = PinkXP::btnFace.interpolatedWith (trim.edge, minimiseBtnPressed ? .92f : minimiseBtnHovered ? .64f : .14f);
                if (PinkXP::getCurrentSkin() == PinkXP::SkinId::pinkXP)
                    PinkXP::Desktop::drawControl (g, minimiseRc, fill, minimiseBtnPressed, minimiseBtnHovered);
                else
                    PinkXP::Craft::drawControlChrome (g, minimiseRc, fill, st);
                auto iconRc = minimiseRc.reduced (4, 3);
                if (minimiseBtnPressed)
                    iconRc.translate (1, 1);
                const auto fg = PinkXP::readableInkOn (fill);
                if (PinkXP::Millennium::enabled())
                    PinkXP::Millennium::drawGlyph (g, iconRc, PinkXP::Millennium::Glyph::minimise, fg, fg);
                else
                {
                    g.setColour (fg);
                    const int barW = juce::jmax (6, iconRc.getWidth() - 2);
                    const int barX = iconRc.getCentreX() - barW / 2;
                    const int barY = iconRc.getBottom() - 3;
                    g.fillRect (barX, barY, barW, 2);
                }
            }

            const auto menuRc = hud.menuBtn;
            if (! menuRc.isEmpty())
                drawMiniBtn (menuRc, menuBtnHovered, menuBtnPressed, "...", false, true);
        }
    }

    // 删除确认对话框已迁移到 VirtuPetConfirmOverlay（workspace/浮窗层级渲染），见 showConfirmOverlay()。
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
   #if defined(Y2K_PETJAM_INTEGRATED)
    if (shopVisible_) return;
    if (waitingForPointerMove_)
    {
        if (e.getScreenPosition().getDistanceFrom (releasedPointer_) < 4) return;
        waitingForPointerMove_ = false;
    }
   #endif
    if (motionMode == MotionMode::egg && ! eggHintShownOnHover_)
    {
        eggHintShownOnHover_ = true;
        if (interactiveBubbleTicks <= 0)
            triggerEggHatchHintBubble();
    }

    // Keep the menu visible while the pointer travels from the pet to a button.
    if (isFloating() || stageCallbacks_.moveWindowTopLeft != nullptr)
    {
        hoverGraceTicks_ = 16;
        if (! focused)
            setFocusVisual (true);
    }

    if (! focused)
    {
        setMouseCursor (juce::MouseCursor::NormalCursor);
        return;
    }

    const auto pos = e.getPosition();
    const bool hoveredFeed  = getFeedButtonBounds().contains (pos);
    const bool hoveredTrick = getTrickButtonBounds().contains (pos);
    const bool hoveredScale = getScaleButtonBounds().contains (pos);
    const bool hoveredMinimise = getMinimiseButtonBounds().contains (pos);
    const bool hoveredMenu  = getMenuButtonBounds().contains (pos);
    const bool hoveredLv    = getIntimacyBadgeBounds().contains (pos);

    bool changed = false;
   #if defined(Y2K_PETJAM_INTEGRATED)
    const auto jamHud = computeHoverPillLayout();
    const bool overPinball = jamHud.pinballBtn.contains (pos);
    if (overPinball != pinballHovered_) { pinballHovered_ = overPinball; changed = true; }
    const bool overShop = jamHud.shopBtn.contains (pos);
    if (overShop != shopHovered_) { shopHovered_ = overShop; changed = true; }
   #endif
    if (hoveredFeed  != feedBtnHovered)  { feedBtnHovered  = hoveredFeed;  changed = true; }
    if (hoveredTrick != trickBtnHovered) { trickBtnHovered = hoveredTrick; changed = true; }
    if (hoveredScale != scaleBtnHovered) { scaleBtnHovered = hoveredScale; changed = true; }
    if (hoveredMinimise != minimiseBtnHovered) { minimiseBtnHovered = hoveredMinimise; changed = true; }
    if (hoveredMenu  != menuBtnHovered)  { menuBtnHovered  = hoveredMenu;  changed = true; }
    if (hoveredLv    != lvBadgeHovered)  { lvBadgeHovered  = hoveredLv;    changed = true; }
    if (changed)
        repaintSelfAndParent (getFloatingHudPillBounds().expanded (2));

    // #6 右键一键开启的「拿零食逗宠」光标跟随模式：无需按住鼠标，晃动鼠标小宠就追着跑，左键丢下，右键/Esc 结束！
    if (snackBaitActive_ && snackBaitCursorFollowMode_)
    {
        const int minX = 12;
        const int maxX = juce::jmax (16, getWidth() - 12);
        const int minY = 16;
        const int maxY = juce::jmax (20, getHeight() - 14);
        if (pos.x <= minX)
            triggerPlayWallHit (PlayWallEdge::left,   (float) juce::jlimit (minY, maxY, pos.y), false);
        else if (pos.x >= maxX)
            triggerPlayWallHit (PlayWallEdge::right,  (float) juce::jlimit (minY, maxY, pos.y), false);
        if (pos.y <= minY)
            triggerPlayWallHit (PlayWallEdge::top,    (float) juce::jlimit (minX, maxX, pos.x), false);
        else if (pos.y >= maxY)
            triggerPlayWallHit (PlayWallEdge::bottom, (float) juce::jlimit (minX, maxX, pos.x), false);

        snackBaitLocalPos_ = { juce::jlimit (minX, maxX, pos.x),
                               juce::jlimit (minY, maxY, pos.y) };
        setMouseCursor (juce::MouseCursor::PointingHandCursor);
        repaintSelfAndParent();
        return;
    }

    if (hoveredFeed || hoveredTrick || hoveredScale || hoveredMinimise || hoveredMenu || hoveredLv
        || (activeToyKind_ != DesktopToyKind::none && getDesktopToyHitBounds().contains (pos)))
    {
        setMouseCursor (juce::MouseCursor::PointingHandCursor);
        return;
    }

    // #7 鼠标快速揉头手势：在宠物头顶上半区快速左右轻晃 3 次即触发害羞撒娇！
    if (! isInEggPhase() && motionMode != MotionMode::dead && dragMode == DragMode::none
        && ! snackBaitActive_ && ! toyDragging_)
    {
        const auto bodyRc = getPetBodyHitBounds();
        const auto headRc = bodyRc.withHeight (juce::jmax (16, (int) std::round ((float) bodyRc.getHeight() * 0.65f)));
        if (headRc.contains (pos))
        {
            const juce::int64 nowMs = juce::Time::currentTimeMillis();
            if (nowMs - headRubLastFlipMs_ > 500)
            {
                headRubReversals_ = 0;
                headRubLastDir_   = 0;
                headRubLastX_     = pos.x;
            }
            const int dx = pos.x - headRubLastX_;
            if (std::abs (dx) >= 4)
            {
                const int dir = (dx > 0) ? 1 : -1;
                if (headRubLastDir_ != 0 && dir != headRubLastDir_)
                {
                    ++headRubReversals_;
                    headRubLastFlipMs_ = nowMs;
                    if (headRubReversals_ >= 3 && headRubCooldownTicks_ == 0)
                    {
                        headRubReversals_ = 0;
                        triggerHeadRubJoyReaction();
                    }
                }
                else
                {
                    headRubLastFlipMs_ = nowMs;
                }
                headRubLastDir_ = dir;
                headRubLastX_   = pos.x;
            }
        }
    }

   #if defined(Y2K_PETJAM_INTEGRATED)
    if (overShop || overPinball)
        setMouseCursor (juce::MouseCursor::PointingHandCursor);
    else
   #endif
    if (getPetBodyHitBounds().contains (pos))
        setMouseCursor (juce::MouseCursor::DraggingHandCursor);
    else
        setMouseCursor (juce::MouseCursor::NormalCursor);
}

void VirtuPetModule::mouseExit (const juce::MouseEvent& e)
{
   #if defined(Y2K_PETJAM_INTEGRATED)
    shopHovered_ = pinballHovered_ = false;
   #endif
    juce::ignoreUnused (e);
    deleteBtnHovered = false;
    feedBtnHovered = false;
    trickBtnHovered = false;
    scaleBtnHovered = false;
    minimiseBtnHovered = false;
    menuBtnHovered  = false;
    lvBadgeHovered  = false;
    if (dragMode == DragMode::none && ! snackBaitActive_)
        setMouseCursor (juce::MouseCursor::NormalCursor);

    // 不在 mouseExit 瞬间收起浮签：改由 stepHoverHudGrace() 结合全局鼠标位置做 0.8s 宽限延迟，
    // 彻底杜绝鼠标从宠物移向头顶按钮时经过透明像素缝隙触发瞬隐导致点不到菜单的问题。
    if (focused)
    {
        if (hoverGraceTicks_ <= 0)
            hoverGraceTicks_ = 12;
        repaintSelfAndParent (getFloatingHudPillBounds().expanded (2));
    }
}

void VirtuPetModule::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel)
{
    // 防误触：仅按住 Ctrl（macOS 为 Cmd/Ctrl）+ 滚轮才缩放小宠体型，普通滚轮留给浏览器/DAW 滚动
    if (! e.mods.isCtrlDown() && ! e.mods.isCommandDown())
        return;

    if (std::abs (wheel.deltaY) < 0.02f)
        return;

    const int nextScale = juce::jlimit (1, 4, desktopScale_ + (wheel.deltaY > 0.0f ? 1 : -1));
    if (nextScale != desktopScale_)
        setDesktopScale (nextScale);
}

bool VirtuPetModule::keyPressed (const juce::KeyPress& key)
{
    if (key == juce::KeyPress::escapeKey && snackBaitActive_)
    {
        cancelSnackBaitTeaseMode();
        return true;
    }
    return false;
}

void VirtuPetModule::invalidateToyDirtyRect (juce::Rectangle<int> area)
{
    repaintSelfAndParent (area);
}

bool VirtuPetModule::toyAccepts (juce::Point<int> panelPos) const
{
    if (! ModulePanel::toyAccepts (panelPos))
        return false;
    if (! const_cast<VirtuPetModule*> (this)->hitTest (panelPos.x, panelPos.y))
        return false;
    if (snackBaitActive_)
        return false;
    if (activeToyKind_ != DesktopToyKind::none && getDesktopToyHitBounds().contains (panelPos))
        return false;
    if (! activePoops_.empty())
    {
        const int ps = juce::jmax (1, getPetSpriteScale());
        const int pr = 8 * ps + 6;
        for (const auto& pp : activePoops_)
        {
            const juce::Rectangle<int> rc ((int) std::round (pp.x) - pr,
                                           (int) std::round (pp.y) - pr * 2,
                                           pr * 2, pr * 2 + 4);
            if (rc.contains (panelPos))
                return false;
        }
    }
    if (focused)
    {
       #if defined(Y2K_PETJAM_INTEGRATED)
        const auto jamHud = computeHoverPillLayout();
        if (jamHud.shopBtn.contains (panelPos) || jamHud.pinballBtn.contains (panelPos)) return false;
       #endif
        if (getFeedButtonBounds().contains (panelPos)
            || getTrickButtonBounds().contains (panelPos)
            || getScaleButtonBounds().contains (panelPos)
            || getMinimiseButtonBounds().contains (panelPos)
            || getMenuButtonBounds().contains (panelPos)
            || getIntimacyBadgeBounds().contains (panelPos))
            return false;
    }
    return true;
}

bool VirtuPetModule::toyHitTest (juce::Point<int> panelPos, ToyHit& out) const
{
    if (! toyAccepts (panelPos))
        return false;
    out.kind = 0;
    out.rect = getLocalBounds().toFloat();
    out.pos  = panelPos.toFloat();
    return true;
}

void VirtuPetModule::toyPoke (const ToyHit& hit, ToyContext& ctx)
{
    const auto bounds = getLocalBounds();
    if (bounds.getWidth() < 16 || bounds.getHeight() < 16)
        return;

    const int ps = juce::jmax (1, getPetSpriteScale());
    const juce::Point<float> petCenter (
        juce::jlimit (8.0f, (float) bounds.getWidth() - 8.0f, petPos.x),
        juce::jlimit (8.0f, (float) bounds.getHeight() - 8.0f, petPos.y - (float) (14 * ps)));
    const int moodKind = isInEggPhase()
                             ? 2
                             : (isStudioAlertWaitingSoothe() ? 3 : (audioTelemetry_.rmsLevel01 > 0.12f ? 1 : 0));

    ctx.addModuleActorCapped (
        makeVirtuPetToyActor (hit.pos, petCenter, bounds, moodKind),
        6);
}

void VirtuPetModule::mouseDown (const juce::MouseEvent& e)
{
   #if defined(Y2K_PETJAM_INTEGRATED)
    if (shopVisible_) return;
    waitingForPointerMove_ = false;
    const auto jamHud = computeHoverPillLayout();
    if (focused && e.mods.isLeftButtonDown() && jamHud.pinballBtn.contains (e.getPosition()))
    {
        pinballPressed_ = true;
        repaintSelfAndParent (getFloatingHudPillBounds());
        return;
    }
    if (focused && e.mods.isLeftButtonDown()
        && jamHud.shopBtn.contains (e.getPosition()))
    {
        shopPressed_ = true;
        repaintSelfAndParent (getFloatingHudPillBounds());
        return;
    }
   #endif
    // 右键 → 若处于拿零食逗宠模式直接干净结束（不弹菜单）；否则打开 PinkXP 风格小宠菜单
    if (e.mods.isPopupMenu())
    {
        if (snackBaitActive_)
        {
            cancelSnackBaitTeaseMode();
            return;
        }
        showContextPopupMenu (e.getPosition());
        return;
    }

    // #6 光标逗宠模式下左键任意位置 → 严格在鼠标按下的精确位置生成并丢下当前那枚像素零食！
    //    按住 Shift + 左键可连续投放多颗零食而不退出逗宠模式。
    if (snackBaitActive_ && snackBaitCursorFollowMode_)
    {
        const auto dropPos = e.getPosition();
        const auto chosenKind = snackBaitKind_;
        const bool keepTeasing = e.mods.isShiftDown();
        dropSnackAtExactLocalPos (dropPos, chosenKind);
        if (keepTeasing)
        {
            snackBaitKind_ = static_cast<SnackKind> (nextSnackKindIdx % 5);
        }
        else
        {
            snackBaitActive_           = false;
            snackBaitCursorFollowMode_ = false;
        }
        repaintSelfAndParent();
        return;
    }

   #if defined(Y2K_PETJAM_INTEGRATED)
    if (! roomAttached_ && (! hasPinnedHud() || e.originalComponent != pinnedHud_.get()))
   #endif
    {
        toFront (false);
        if (onBroughtToFront) onBroughtToFront (*this);
    }
    hoverGraceTicks_ = 16;
    setFocusVisual (true);

    const auto pos = e.getPosition();

    // #4 优先命中空中节拍抛接音符（不干扰正常拖拽）
    if (beatCatchActive_ && tryCatchBeatItemAt (pos))
        return;

    // #5 点击像素便便 → 触发经典水波冲走过场！
    if (! activePoops_.empty())
    {
        const int ps = juce::jmax (1, getPetSpriteScale());
        const int pr = 8 * ps + 6;
        for (const auto& pp : activePoops_)
        {
            const juce::Rectangle<int> rc ((int) std::round (pp.x) - pr,
                                           (int) std::round (pp.y) - pr * 2,
                                           pr * 2, pr * 2 + 4);
            if (rc.contains (pos))
            {
                triggerPoopFlushWave();
                return;
            }
        }
    }

    // #8 点击任务栏像素玩具 → 迷你磁带点击立刻没收；弹力球单击没收（按住拖动 >= 8px 仍可甩球回弹）！
    if (activeToyKind_ != DesktopToyKind::none && getDesktopToyHitBounds().contains (pos))
    {
        if (activeToyKind_ == DesktopToyKind::miniCassette)
        {
            confiscateDesktopToy();
            return;
        }
        toyDragging_               = true;
        toyDraggedBeyondThreshold_ = false;
        toyDragStartPos_           = pos;
        toyLastDragPos_            = pos;
        toyVx_                     = 0.0f;
        toyVy_                     = 0.0f;
        toyIdleTicksLeft_          = 360;
        repaintSelfAndParent();
        return;
    }

    if (focused && getFeedButtonBounds().contains (pos))
    {
        feedBtnPressed    = true;
        feedPressStartMs_ = juce::Time::currentTimeMillis();
        snackBaitActive_  = false;
        snackBaitLocalPos_ = pos;
        snackBaitKind_    = static_cast<SnackKind> (nextSnackKindIdx % 5);
        repaintSelfAndParent (getFloatingHudPillBounds().expanded (2));
        return;
    }

    if (focused && getTrickButtonBounds().contains (pos))
    {
        trickBtnPressed = true;
        repaintSelfAndParent (getFloatingHudPillBounds().expanded (2));
        return;
    }

    if (focused && getScaleButtonBounds().contains (pos))
    {
        scaleBtnPressed = true;
        repaintSelfAndParent (getFloatingHudPillBounds().expanded (2));
        return;
    }

    if (focused && getMinimiseButtonBounds().contains (pos))
    {
        minimiseBtnPressed = true;
        repaintSelfAndParent (getFloatingHudPillBounds().expanded (2));
        return;
    }

    if (focused && getMenuButtonBounds().contains (pos))
    {
        menuBtnPressed = true;
        repaintSelfAndParent (getFloatingHudPillBounds().expanded (2));
        return;
    }

    if (focused && getIntimacyBadgeBounds().contains (pos))
    {
        lvBadgePressed = true;
        repaintSelfAndParent (getFloatingHudPillBounds().expanded (2));
        return;
    }

    dragMode = DragMode::move;
    dragMovedBeyondThreshold = false;
    grabBubbleShownForDrag_  = false;
    desktopFalling_          = false;
    perchedSurfaceTracked_   = false;
    tossVx_                  = 0.0f;
    tossVy_                  = 0.0f;
    dragStartScreenMouse_    = e.getScreenPosition();
    lastDragScreenMouse_     = dragStartScreenMouse_;
   #if JUCE_WINDOWS
    if (stageCallbacks_.moveWindowTopLeft && getPeer() != nullptr)
    {
        auto start = juce::Rectangle<int> (dragStartScreenMouse_.x, dragStartScreenMouse_.y, 1, 1);
        const auto& displays = juce::Desktop::getInstance().getDisplays();
        if (const auto* display = displays.getDisplayForScreenAnchor (this, start))
            lastDragScreenMouse_ = displays.logicalToPhysical (start.getPosition(), display);
    }
   #endif
    lastDragSampleMs_        = juce::Time::currentTimeMillis();
    if (stageCallbacks_.getWindowScreenBounds)
        dragStartWindowTopLeft_ = stageCallbacks_.getWindowScreenBounds().getPosition();
    else
        dragStartWindowTopLeft_ = getScreenPosition();
    dragStartMouse = e.getEventRelativeTo (getParentComponent()).getPosition();
    dragStartBounds = getBounds();

    repaintSelfAndParent();
}

void VirtuPetModule::mouseDrag (const juce::MouseEvent& e)
{
    // #8 拖拽像素弹力球并采样甩出力度（未拖超 8px 视为单击没收；拖超 8px 才进入拎球甩出并亮起围栏）
    if (toyDragging_)
    {
        const auto pos = e.getPosition();
        if (! toyDraggedBeyondThreshold_)
        {
            if (pos.getDistanceFrom (toyDragStartPos_) < 8)
                return;
            toyDraggedBeyondThreshold_ = true;
            toyLastDragPos_ = pos;
        }

        const float minX = 12.0f;
        const float maxX = (float) juce::jmax (16, getWidth() - 12);
        const float minY = 16.0f;
        const float maxY = (float) juce::jmax (20, getHeight() - 4);
        if ((float) pos.x <= minX)
            triggerPlayWallHit (PlayWallEdge::left,   juce::jlimit (minY, maxY, (float) pos.y), false);
        else if ((float) pos.x >= maxX)
            triggerPlayWallHit (PlayWallEdge::right,  juce::jlimit (minY, maxY, (float) pos.y), false);
        if ((float) pos.y <= minY)
            triggerPlayWallHit (PlayWallEdge::top,    juce::jlimit (minX, maxX, (float) pos.x), false);
        else if ((float) pos.y >= maxY)
            triggerPlayWallHit (PlayWallEdge::bottom, juce::jlimit (minX, maxX, (float) pos.x), false);

        toyVx_ = juce::jlimit (-14.0f, 14.0f, (float) (pos.x - toyLastDragPos_.x) * 0.65f);
        toyVy_ = juce::jlimit (-14.0f, 10.0f, (float) (pos.y - toyLastDragPos_.y) * 0.65f);
        toyX_  = juce::jlimit (minX, maxX, (float) pos.x);
        toyY_  = juce::jlimit (minY, maxY, (float) pos.y);
        toyLastDragPos_   = pos;
        toyIdleTicksLeft_ = 360;
        repaintSelfAndParent();
        return;
    }

    // #6 长按或从 [FEED] 按钮拖出 → 进入与「拿零食逗宠」完全一致的悬空拖拽逗宠手势（支持全任务栏牵引与松手精准落食！）
    if (feedBtnPressed && ! isInEggPhase() && ! needsMedicineCapsule())
    {
        auto pos = e.getPosition();
        const int minX = 12;
        const int maxX = juce::jmax (16, getWidth() - 12);
        const int minY = 16;
        const int maxY = juce::jmax (20, getHeight() - 14);
        const bool draggedOut = ! getFeedButtonBounds().expanded (4).contains (pos);
        const bool heldLong   = (juce::Time::currentTimeMillis() - feedPressStartMs_) >= 180;
        if (! snackBaitActive_ && (draggedOut || heldLong))
        {
            snackBaitActive_   = true;
            snackBaitLocalPos_ = { juce::jlimit (minX, maxX, pos.x), juce::jlimit (minY, maxY, pos.y) };
            edgeSittingTicks_  = 0;
            interactiveBubbleIsClipAlert_ = false;
            showInteractiveBubble (y2k::tr (juce::String::fromUTF8 ("Ooh!! Drop it!! \xe2\x98\x85")), 36);
        }
        if (snackBaitActive_)
        {
            hoverGraceTicks_ = 16;
            if (pos.x < minX || pos.x > maxX)
            {
                const float overflowX = (pos.x < minX) ? (float) (pos.x - minX) : (float) (pos.x - maxX);
                bool hitPanEdge = false;
                const bool panned = panDesktopWindowForSnackTease (juce::jlimit (-6.0f, 6.0f, overflowX * 0.45f), hitPanEdge);
                if (panned)
                    pos = getLocalPoint (nullptr, e.getScreenPosition());
                if (! panned || hitPanEdge || pos.x < minX || pos.x > maxX)
                {
                    const auto edge = (overflowX < 0.0f) ? PlayWallEdge::left : PlayWallEdge::right;
                    triggerPlayWallHit (edge, (float) juce::jlimit (minY, maxY, pos.y), false);
                }
            }
            if (pos.y <= minY)
                triggerPlayWallHit (PlayWallEdge::top,    (float) juce::jlimit (minX, maxX, pos.x), false);
            else if (pos.y >= maxY)
                triggerPlayWallHit (PlayWallEdge::bottom, (float) juce::jlimit (minX, maxX, pos.x), false);

            snackBaitLocalPos_ = { juce::jlimit (minX, maxX, pos.x), juce::jlimit (minY, maxY, pos.y) };
            repaintSelfAndParent();
        }
        return;
    }

    if (dragMode == DragMode::none)
        return;

    const auto curScreen = e.getScreenPosition();
    const auto screenDelta = curScreen - dragStartScreenMouse_;

    if (dragMode == DragMode::move)
    {
        constexpr float kCarriedTriggerDistPx = 4.0f;
        if (! dragMovedBeyondThreshold)
        {
            if (screenDelta.getDistanceFromOrigin() < kCarriedTriggerDistPx)
                return;

            dragMovedBeyondThreshold = true;
           #if defined(Y2K_PETJAM_INTEGRATED)
            setFocusVisual (false);
            roomSquashTicks_ = 0;
            clearPetJamAnchor();
           #endif
            feedPhase = FeedPhase::none;
            beatBounceOffsetY_ = 0.0f;
            beatBounceVy_      = 0.0f;
            setMouseCursor (juce::MouseCursor::DraggingHandCursor);
        }

        // 计算平滑甩抛速度（换算到 20Hz 每 tick 像素位移，供松手抛物线落回任务栏）
        const juce::int64 nowMs = juce::Time::currentTimeMillis();
        const float dtMs = (float) juce::jmax ((juce::int64) 8, nowMs - lastDragSampleMs_);
        auto sample = curScreen;
        auto carriedPosition = curScreen;
        const juce::Displays::Display* carriedDisplay = nullptr;
        float sampleScale = 1.0f;
       #if JUCE_WINDOWS
        // The two displays can have the same logical point at different
        // physical locations. Measure velocity before switching coordinate systems.
        if (stageCallbacks_.moveWindowTopLeft && getPeer() != nullptr)
        {
            const auto& displays = juce::Desktop::getInstance().getDisplays();
            auto point = juce::Rectangle<int> (curScreen.x, curScreen.y, 1, 1);
            carriedDisplay = displays.getDisplayForScreenAnchor (this, point);
            if (carriedDisplay != nullptr)
            {
                carriedPosition = point.getPosition();
                sample = displays.logicalToPhysical (carriedPosition, carriedDisplay);
                sampleScale = (float) carriedDisplay->scale;
            }
        }
       #endif
        const auto stepDelta = (sample - lastDragScreenMouse_).toFloat() / sampleScale;
        const float instVx = (float) stepDelta.x * (50.0f / dtMs);
        const float instVy = (float) stepDelta.y * (50.0f / dtMs);
        tossVx_ = tossVx_ * 0.55f + instVx * 0.45f;
        tossVy_ = tossVy_ * 0.55f + instVy * 0.45f;
        lastDragScreenMouse_ = sample;
        lastDragSampleMs_    = nowMs;

        if (motionMode != MotionMode::carried
            && motionMode != MotionMode::egg
            && motionMode != MotionMode::hatching)
        {
            carriedPetWsX = (float) dragStartBounds.getX() + petPos.x;
            carriedPetWsY = (float) dragStartBounds.getY() + petPos.y;
            carriedDragSuppressRepaint = (stageCallbacks_.moveWindowTopLeft == nullptr);
            switchMotionMode (MotionMode::carried);
            if (! grabBubbleShownForDrag_)
            {
                grabBubbleShownForDrag_ = true;
                static const char* const kGrabLines[] = {
                    "Whoa!! Too high!!",
                    "Hey! Put me down~",
                    "Weee! Flying pixels!!"
                };
                const int idx = juce::Random::getSystemRandom().nextInt (3);
                interactiveBubbleIsClipAlert_ = false;
                showInteractiveBubble (y2k::tr (kGrabLines[idx]), 44);
            }
        }

        if (stageCallbacks_.moveWindowTopLeft)
        {
            // 永久脱离态：直接拎起整个紧凑透明小窗到全屏任意空中位置（支持多屏，且限幅在最近显示器工作区内防止拖丢）
            auto newTopLeft = dragStartWindowTopLeft_ + (carriedPosition - dragStartScreenMouse_);
            const auto centerPt = newTopLeft + juce::Point<int> (getWidth() / 2, getHeight() / 2);
            if (const auto* disp = carriedDisplay != nullptr ? carriedDisplay
                    : juce::Desktop::getInstance().getDisplays().getDisplayForPoint (centerPt))
            {
                const auto area = ! disp->userArea.isEmpty() ? disp->userArea : disp->totalArea;
                if (! area.isEmpty())
                {
                    const int maxX = juce::jmax (area.getX(), area.getRight()  - getWidth());
                    const int maxY = juce::jmax (area.getY(), area.getBottom() - getHeight());
                    newTopLeft.x = juce::jlimit (area.getX(), maxX, newTopLeft.x);
                    newTopLeft.y = juce::jlimit (area.getY(), maxY, newTopLeft.y);
                }
            }
           #if JUCE_WINDOWS
            auto& properties = getTopLevelComponent()->getProperties();
            if (carriedDisplay != nullptr && ! properties.contains ("y2kAnchorMonitorPhysX")
                && ! properties.contains ("y2kAnchorMonitorPhysY"))
            {
                // The stage callback takes logical coordinates. Supply the
                // correct monitor only for this move, without locking the pet.
                properties.set ("y2kAnchorMonitorPhysX", carriedDisplay->topLeftPhysical.x);
                properties.set ("y2kAnchorMonitorPhysY", carriedDisplay->topLeftPhysical.y);
                stageCallbacks_.moveWindowTopLeft (newTopLeft);
                properties.remove ("y2kAnchorMonitorPhysX");
                properties.remove ("y2kAnchorMonitorPhysY");
            }
            else
           #endif
                stageCallbacks_.moveWindowTopLeft (newTopLeft);
            desktopWindowPosF_ = newTopLeft.toFloat();
            repaintSelfAndParent();
            return;
        }

        // 无宿主浮窗（离屏单元测试兜底）：退回组件内拖动
        const auto mouseInParent = e.getEventRelativeTo (getParentComponent()).getPosition();
        const auto delta = mouseInParent - dragStartMouse;
        auto newTopLeft = dragStartBounds.getTopLeft() + delta;
        if (auto* parent = getParentComponent())
        {
            const int maxX = juce::jmax (0, parent->getWidth()  - getWidth());
            const int maxY = juce::jmax (0, parent->getHeight() - getHeight());
            newTopLeft.x = juce::jlimit (0, maxX, newTopLeft.x);
            newTopLeft.y = juce::jlimit (0, maxY, newTopLeft.y);
        }
        setTopLeftPosition (newTopLeft);
    }

    if (onBoundsDragging)
        onBoundsDragging (*this);
}

void VirtuPetModule::mouseUp (const juce::MouseEvent& e)
{
   #if defined(Y2K_PETJAM_INTEGRATED)
    if (pinballPressed_)
    {
        pinballPressed_ = false;
        repaintSelfAndParent (getFloatingHudPillBounds());
        if (computeHoverPillLayout().pinballBtn.contains (e.getPosition()))
            if (auto open = onPetPinballOpen) open();
        return;
    }
    if (shopPressed_)
    {
        shopPressed_ = false;
        repaintSelfAndParent (getFloatingHudPillBounds());
        const auto hud = computeHoverPillLayout();
        if (hud.shopBtn.contains (e.getPosition()))
            if (auto open = onPetShopOpen) open();
        return;
    }
   #endif
    // #8 松开像素弹力球 → 单击直接没收并触发小宠吐槽；按住拖动甩出则飞向宠物互动！
    if (toyDragging_)
    {
        const bool wasClickConfiscate = ! toyDraggedBeyondThreshold_;
        toyDragging_               = false;
        toyDraggedBeyondThreshold_ = false;
        if (wasClickConfiscate)
        {
            confiscateDesktopToy();
            return;
        }
        if (std::abs (toyVx_) < 0.8f && std::abs (toyVy_) < 0.8f)
            toyVy_ = -5.0f;
        toyIdleTicksLeft_ = 360;
        repaintSelfAndParent();
        return;
    }

    if (feedBtnPressed || (snackBaitActive_ && ! snackBaitCursorFollowMode_))
    {
        feedBtnPressed = false;
        const auto pos = e.getPosition();
        if (snackBaitActive_)
        {
            const auto chosenKind = snackBaitKind_;
            const auto dropPos    = snackBaitLocalPos_;
            snackBaitActive_           = false;
            snackBaitCursorFollowMode_ = false;
            dropSnackAtExactLocalPos (dropPos, chosenKind);
            repaintSelfAndParent();
            return;
        }

        const bool stillOnFeed = getFeedButtonBounds().contains (pos);
        repaintSelfAndParent (getFloatingHudPillBounds().expanded (2));

        if (stillOnFeed)
        {
            if (needsMedicineCapsule())
                triggerMedicineCapsuleCure();
            else
                triggerInteractiveFeedOrPat (pos, true);
        }
        return;
    }

    if (trickBtnPressed)
    {
        trickBtnPressed = false;
        const bool stillOnTrick = getTrickButtonBounds().contains (e.getPosition());
        repaintSelfAndParent (getFloatingHudPillBounds().expanded (2));

        if (stillOnTrick)
            triggerBondSignatureAction (true);
        return;
    }

    if (scaleBtnPressed)
    {
        scaleBtnPressed = false;
        const bool stillOnScale = getScaleButtonBounds().contains (e.getPosition());
        repaintSelfAndParent (getFloatingHudPillBounds().expanded (2));

        if (stillOnScale)
            setDesktopScale ((desktopScale_ % 4) + 1);
        return;
    }

    if (minimiseBtnPressed)
    {
        minimiseBtnPressed = false;
        const bool stillOnMinimise = getMinimiseButtonBounds().contains (e.getPosition());
        repaintSelfAndParent (getFloatingHudPillBounds().expanded (2));

        if (stillOnMinimise)
            requestMinimise();
        return;
    }

    if (menuBtnPressed)
    {
        menuBtnPressed = false;
        const auto pos = e.getPosition();
        const bool stillOnMenu = getMenuButtonBounds().contains (pos);
        repaintSelfAndParent (getFloatingHudPillBounds().expanded (2));

        if (stillOnMenu)
            showContextPopupMenu ({ getMenuButtonBounds().getCentreX(), getMenuButtonBounds().getBottom() + 2 });
        return;
    }

    if (lvBadgePressed)
    {
        lvBadgePressed = false;
        const bool stillOnLv = getIntimacyBadgeBounds().contains (e.getPosition());
        repaintSelfAndParent (getFloatingHudPillBounds().expanded (2));

        if (stillOnLv)
            openPetProfileDialog (localAreaToGlobal (getIntimacyBadgeBounds()));
        return;
    }

    if (dragMode != DragMode::none)
    {
        const bool wasClickWithoutDrag = (dragMode == DragMode::move && ! dragMovedBeyondThreshold);
        const bool didTransformBounds  = dragMovedBeyondThreshold;
       #if defined(Y2K_PETJAM_INTEGRATED)
        const auto drop = petJamDragging()
                        ? onPetJamDrop : decltype (onPetJamDrop) {};
        const auto releaseScreen = e.getScreenPosition();
        // Resolve the destination while the hand still holds the stage.
        // Native throw/landing may snap the desktop window to a surface.
        if (drop && drop (releaseScreen, petJamFeetOnScreen()))
        {
            carriedDragSuppressRepaint = false;
            desktopFalling_ = perchedSurfaceTracked_ = false;
            dragMode = DragMode::none;
            resizeEdge = Edge::none;
            dragMovedBeyondThreshold = false;
            releasedPointer_ = releaseScreen;
            waitingForPointerMove_ = true;
            hoverGraceTicks_ = 0;
            setFocusVisual (false);
            setMouseCursor (juce::MouseCursor::NormalCursor);
            if (motionMode == MotionMode::carried) switchMotionMode (MotionMode::patrol);
            hasQueuedPetDirty = false;
            repaintSelfAndParent();
            return;
        }
       #endif

        // 拎起松手：蛋阶段松手后继续原地悬空（但确保位于显示器可视工作区内）；已孵化小宠则触发全屏高空自由落体 + 轻抛抛物线落回平台/任务栏！
        if (isInEggPhase() && didTransformBounds && stageCallbacks_.moveWindowTopLeft != nullptr)
        {
            if (stageCallbacks_.getWindowScreenBounds != nullptr)
            {
                const auto win = stageCallbacks_.getWindowScreenBounds();
                if (! win.isEmpty())
                {
                    const auto& displays = juce::Desktop::getInstance().getDisplays();
                    if (const auto* disp = getPeer() != nullptr ? displays.getDisplayForComponent (this)
                                                               : displays.getDisplayForRect (win))
                    {
                        const auto area = ! disp->userArea.isEmpty() ? disp->userArea : disp->totalArea;
                        if (! area.isEmpty())
                        {
                            const int clampedX = juce::jlimit (area.getX(),
                                                               juce::jmax (area.getX(), area.getRight() - win.getWidth()),
                                                               win.getX());
                            const int clampedY = juce::jlimit (area.getY(),
                                                               juce::jmax (area.getY(), area.getBottom() - win.getHeight()),
                                                               win.getY());
                            if (clampedX != win.getX() || clampedY != win.getY())
                            {
                                stageCallbacks_.moveWindowTopLeft ({ clampedX, clampedY });
                                desktopWindowPosF_ = { (float) clampedX, (float) clampedY };
                            }
                        }
                    }
                }
            }
            if (stageCallbacks_.onPersistentStateChanged)
                stageCallbacks_.onPersistentStateChanged();
        }
        else if (motionMode == MotionMode::carried || (didTransformBounds && stageCallbacks_.moveWindowTopLeft != nullptr))
        {
            carriedDragSuppressRepaint = false;

            if (stageCallbacks_.moveWindowTopLeft && stageCallbacks_.getWindowScreenBounds && stageCallbacks_.getMonitorWorkArea)
            {
                const auto win  = stageCallbacks_.getWindowScreenBounds();
                const auto work = stageCallbacks_.getMonitorWorkArea();
                const auto surfaces = getEffectiveLandingSurfaces();
                const int footOffset = getFootOffsetFromWinTop();
                const int footY      = win.getY() + footOffset;
                const float anchorX  = hasPetPosition ? petGroundAnchorX : ((float) win.getWidth() * 0.5f);
                const int footX      = win.getX() + (int) std::round (anchorX);

                // 1) 若用户轻手把宠物直接放到某个模块抬头 / 软件底栏 / 任务栏附近（±18px），直接稳妥停落
                const LandingSurface* nearSurface = nullptr;
                int bestDist = 19;
                if (std::abs (tossVx_) <= 2.4f && tossVy_ >= -2.5f)
                {
                    for (const auto& s : surfaces)
                    {
                        if (footX >= s.leftX - 10 && footX <= s.rightX + 10)
                        {
                            const int targetFootY = (s.kind == SurfaceKind::taskbar)
                                                        ? (s.surfaceY - win.getHeight() + footOffset)
                                                        : s.surfaceY;
                            const int dist = std::abs (footY - targetFootY);
                            if (dist < bestDist)
                            {
                                bestDist = dist;
                                nearSurface = &s;
                            }
                        }
                    }
                }

                if (nearSurface != nullptr)
                {
                    perchedSurfaceId_         = nearSurface->id;
                    perchedSurfaceKind_       = nearSurface->kind;
                    perchedLastSurfaceLeftX_  = nearSurface->leftX;
                    perchedLastSurfaceRightX_ = nearSurface->rightX;
                    perchedLastSurfaceY_      = nearSurface->surfaceY;
                    perchedSurfaceTracked_    = true;
                    desktopFalling_           = false;
                    desktopAirVx_             = 0.0f;
                    desktopAirVy_             = 0.0f;
                    landingSquashTicks_       = 4;
                    syncPerchedSurface (true);

                    const auto sz = getScaledFrameSize (getCurrentFrame());
                    spawnLandingDustParticles (petGroundAnchorX, getStageFloorYForHeight (sz.y) + (float) sz.y - 2.0f, 3, false);
                    switchMotionMode (MotionMode::landingFall);
                    if (stageCallbacks_.onPersistentStateChanged)
                        stageCallbacks_.onPersistentStateChanged();
                }
                else
                {
                    const int abovePx = work.getBottom() - win.getBottom();
                    if (abovePx > 2 || std::abs (tossVx_) > 2.2f || tossVy_ < -2.0f)
                    {
                        perchedSurfaceTracked_  = false;
                        desktopFalling_         = true;
                        desktopWindowPosF_      = win.getPosition().toFloat();
                        desktopAirVx_           = juce::jlimit (-18.0f, 18.0f, tossVx_ * 0.72f);
                        desktopAirVy_           = juce::jlimit (-14.0f, 10.0f, tossVy_ * 0.50f);
                        desktopFallStartHeight_ = (float) juce::jmax (0, abovePx);
                        switchMotionMode (MotionMode::falling);
                    }
                    else
                    {
                        snapToTaskbarNow();
                        switchMotionMode (MotionMode::patrol);
                        if (stageCallbacks_.onPersistentStateChanged)
                            stageCallbacks_.onPersistentStateChanged();
                    }
                }
            }
            else if (motionMode == MotionMode::carried)
            {
                const auto frozenPos = petPos;
                fallVelocityPxPerTick = 0.0f;
                switchMotionMode (MotionMode::falling);
                petPos = frozenPos;
                petGroundAnchorX = petPos.x + (float) getScaledFrameSize (getCurrentFrame()).x * 0.5f;
            }

            hasQueuedPetDirty = false;
            repaintSelfAndParent();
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
        cancelWindowAction();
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
        updateSimulationTimer();
    }
}

void VirtuPetModule::advanceOfflineTimeTo (double simTimeSeconds)
{
   #if defined(Y2K_PETJAM_INTEGRATED)
    if (stored_)
    {
        if (offlineDeterministicClock_)
        {
            offlineClockInitialized_ = true;
            offlineLastSimTimeSec_ = simTimeSeconds;
        }
        return;
    }
   #endif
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

void VirtuPetModule::setSimulationPaused (bool paused)
{
    if (simulationPaused_ == paused)
        return;
    simulationPaused_ = paused;
    updateSimulationTimer();
}

void VirtuPetModule::updateSimulationTimer()
{
    if (offlineDeterministicClock_ || simulationPaused_ || minimised_
       #if defined(Y2K_PETJAM_INTEGRATED)
        || stored_
       #endif
       )
        stopTimer();
    else
        startTimerHz (juce::jmax (1, currentVisualHz));
}

void VirtuPetModule::timerCallback()
{
   #if defined(Y2K_PETJAM_INTEGRATED)
    if (stored_) return;
   #endif
    if ((simulationPaused_ || minimised_) && ! offlineDeterministicClock_)
    {
        stopTimer();
        return;
    }

    if (! offlineDeterministicClock_)
    {
        const auto* top = getTopLevelComponent();
        const bool backgroundHidden = hiddenInTray_
                                   || (top != nullptr && top->isOnDesktop()
                                       && ! isFloating()
                                       && stageCallbacks_.moveWindowTopLeft == nullptr
                                       && ! isVisuallyActiveInWorkspace());
        const int targetHz = backgroundHidden ? 1 : getTargetVisualHzForMode (evaluateAutoMotionMode());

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
    stepHoverHudGrace();

    if (desktopFalling_)
        stepDesktopAirPhysics();
    else if (motionMode != MotionMode::carried)
        syncPerchedSurface (false);

    switchMotionMode (evaluateAutoMotionMode());

    stepAudioReactivity();
   #if defined(Y2K_PETJAM_INTEGRATED)
    // The room already drives the feet from its live signal. Keep native
    // audio feedback, but avoid a second bounce sliding off the needle.
    if (jamAnchored_)
    {
        beatBounceOffsetY_ = beatBounceVy_ = clipShakeOffsetX_ = 0.0f;
        beatSquashTicks_ = landingSquashTicks_ = 0;
    }
   #endif
    stepCompanionBondTime ((double) currentTickDtSec,
                           (signalLevel01 > 0.02f || audioTelemetry_.bassEnergy01 > 0.20f));
    stepMusicTasteProfile ((double) currentTickDtSec,
                           audioTelemetry_.bassEnergy01,
                           audioTelemetry_.midEnergy01,
                           audioTelemetry_.highEnergy01,
                           audioTelemetry_.rmsLevel01,
                           audioTelemetry_.truePeakDb);
    stepBeatCatchMiniGame();
    stepPoopAndFlushWave();
    stepDesktopToyPhysics();
    stepPlayWallHitFx();
    stepEggAndHatchOnboarding();
    stepAutonomousLivingBehavior();

    // 穿底模式防“以为卡死”提示：穿底期间鼠标在小宠身上停留 >= 1.5s 时，轻声弹出“已开启鼠标穿透 · 请从系统托盘恢复”
    if (clickThroughHintCooldownTicks_ > 0)
        --clickThroughHintCooldownTicks_;
    const bool stageShowing = isShowing()
       #if defined(Y2K_PETJAM_INTEGRATED)
        || (roomSurface_ && roomSurface_->isShowing())
       #endif
        ;
    if (taskbarClickThrough_ && ! offlineDeterministicClock_ && stageShowing)
    {
        const auto scr = juce::Desktop::getInstance().getMainMouseSource().getScreenPosition().roundToInt();
        const auto loc = getLocalPoint (nullptr, scr);
        if (getPetBodyHitBounds().contains (loc))
        {
            if (++clickThroughHoverTicks_ >= 30 && clickThroughHintCooldownTicks_ == 0)
            {
                clickThroughHoverTicks_        = 0;
                clickThroughHintCooldownTicks_ = 160;
                interactiveBubbleIsClipAlert_  = false;
                showInteractiveBubble (y2k::tr ("Click-through ON - Recall from Tray"), 64);
            }
        }
        else
        {
            clickThroughHoverTicks_ = 0;
        }
    }
    else
    {
        clickThroughHoverTicks_ = 0;
    }

    // #6 拿零食逗宠模式全局 Esc / 右键立刻退出（即使无焦点透明浮窗也能秒退！）
    if (snackBaitActive_ && ! offlineDeterministicClock_
        && juce::KeyPress::isKeyCurrentlyDown (juce::KeyPress::escapeKey))
    {
        cancelSnackBaitTeaseMode();
    }

    // #6 拿零食逗宠光标跟随模式：
    //   ① 地面无锚定道具时，鼠标移出左右边缘会平滑牵引桌宠沿整条任务栏/平台一路追跑，不再被 260px 空气墙卡死；
    //   ② 碰到屏幕/平台尽头、上下顶底边界或地面有道具锚定时，立即点亮硬边像素碰撞条与箭头提示！
    if (snackBaitActive_ && snackBaitCursorFollowMode_ && ! offlineDeterministicClock_ && stageShowing)
    {
        const auto scr = juce::Desktop::getInstance().getMainMouseSource().getScreenPosition().roundToInt();
        auto loc = getLocalPoint (nullptr, scr);
        const int minX = 12;
        const int maxX = juce::jmax (16, getWidth() - 12);
        const int minY = 16;
        const int maxY = juce::jmax (20, getHeight() - 14);

        if (loc.x < minX || loc.x > maxX)
        {
            const float overflowX = (loc.x < minX) ? (float) (loc.x - minX) : (float) (loc.x - maxX);
            bool hitPanEdge = false;
            const bool panned = panDesktopWindowForSnackTease (juce::jlimit (-6.0f, 6.0f, overflowX * 0.45f), hitPanEdge);
            if (panned)
                loc = getLocalPoint (nullptr, scr);
            if (! panned || hitPanEdge || loc.x < minX || loc.x > maxX)
            {
                const auto edge = (overflowX < 0.0f) ? PlayWallEdge::left : PlayWallEdge::right;
                triggerPlayWallHit (edge, (float) juce::jlimit (minY, maxY, loc.y), false);
            }
        }
        if (loc.y < minY)
            triggerPlayWallHit (PlayWallEdge::top,    (float) juce::jlimit (minX, maxX, loc.x), false);
        else if (loc.y > maxY)
            triggerPlayWallHit (PlayWallEdge::bottom, (float) juce::jlimit (minX, maxX, loc.x), false);

        snackBaitLocalPos_ = { juce::jlimit (minX, maxX, loc.x),
                               juce::jlimit (minY, maxY, loc.y) };

        const auto mods = juce::ModifierKeys::getCurrentModifiersRealtime();
        const bool leftDown  = mods.isLeftButtonDown();
        const bool rightDown = mods.isRightButtonDown();
        if (snackBaitWaitRelease_)
        {
            if (! leftDown && ! rightDown)
                snackBaitWaitRelease_ = false;
        }
        else if (rightDown)
        {
            cancelSnackBaitTeaseMode();
        }
        else if (! getLocalBounds().contains (loc) && leftDown)
        {
            const auto dropPos    = snackBaitLocalPos_;
            const auto chosenKind = snackBaitKind_;
            dropSnackAtExactLocalPos (dropPos, chosenKind);
            if (mods.isShiftDown())
            {
                snackBaitKind_        = static_cast<SnackKind> (nextSnackKindIdx % 5);
                snackBaitWaitRelease_ = true;
            }
            else
            {
                snackBaitActive_           = false;
                snackBaitCursorFollowMode_ = false;
            }
            repaintSelfAndParent();
        }
    }
    stepWander();
    stepInteractiveFeeding();

    ++poopVisualTick_;
    if (trackBanterCooldownTicks_ > 0) --trackBanterCooldownTicks_;
    if (headRubCooldownTicks_ > 0)     --headRubCooldownTicks_;
    if (medicineCureFxTicks_ > 0)      --medicineCureFxTicks_;
    if (landingSquashTicks_ > 0)
        --landingSquashTicks_;
   #if defined(Y2K_PETJAM_INTEGRATED)
    if (roomSquashTicks_ > 0) --roomSquashTicks_;
   #endif
    if (beatSquashTicks_ > 0)
        --beatSquashTicks_;

    // 严守老式拓麻歌子经典 1 FPS（每秒 1 帧）慢节奏像素帧切换，
    // 让移动、踩拍小跳、抛落和粒子保持 20Hz 丝滑灵动，但精灵本身的表情/动作帧绝不高频乱闪！
    frameAccumSec += currentTickDtSec;
    constexpr float animFrameIntervalSec = 1.0f;
    if (frameAccumSec >= animFrameIntervalSec)
    {
        frameAccumSec = std::fmod (frameAccumSec, animFrameIntervalSec);
        stepOneFrame();
    }

    if (isThemeExclusive() && !hiddenInTray_)
    {
        // Sound and affection have independent envelopes. Petting or feeding can
        // start the stage in silence, without manufacturing an audio event.
        const float dt = juce::jlimit (0.f, .10f, currentTickDtSec);
        auto ease = [dt](float& v, float target, float rise, float fall) {
            v += (target-v)*(1.f-std::exp(-dt / (std::abs(v)<std::abs(target) ? rise : fall)));
            if (std::abs(v)<.001f) v=0.f;
        };
        const float low = juce::jmax(signalLevel01,audioTelemetry_.bassEnergy01);
        const float air = audioTelemetry_.hasSpectrum ? audioTelemetry_.highEnergy01 : signalLevel01;
        ease (stageDrive_, juce::jlimit(0.f,1.f,low), .10f, .21f);
        ease (stageAir_, juce::jlimit(0.f,1.f,air), .14f, .23f);
        ease (stageBalance_, juce::jlimit(-1.f,1.f,audioTelemetry_.stereoBalance), .17f, .20f);
        const bool joy = headRubCooldownTicks_ > 60 || feedPhase == FeedPhase::munching;
        ease (stageJoy_, joy ? 1.f : 0.f, .16f, .26f);
        const float energy = juce::jmax(stageDrive_, stageAir_*.67f, stageJoy_);
        stagePhase_ = std::fmod(stagePhase_ + dt*energy*2.8f, juce::MathConstants<float>::twoPi);
        if (energy>0.f || stageActive_ || hasQueuedPetDirty) enqueuePetDirtyRepaint (getLocalBounds());
        stageActive_ = energy>0.f;
    }
    const auto nextInteractiveDirty = getInteractiveOverlayVisualBounds();
    if (hadInteractiveFx || hasActiveFeedInteraction() || ! nextInteractiveDirty.isEmpty())
    {
        enqueuePetDirtyRepaint (prevInteractiveDirty.getUnion (nextInteractiveDirty)
                                                    .getUnion (lastInteractiveDirtyBounds));
        lastInteractiveDirtyBounds = nextInteractiveDirty;
    }

    if (! hiddenInTray_)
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
                refreshStableRoleTopInset();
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
    auto single = normalizeSpriteFootBaseline (y2k::winwic::decodeFileSafe (selected));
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
    refreshStableRoleTopInset();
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
    y2k::ach::reportPetToyPlayed();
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
            handleEggHatchedToGround();
            // The dex ignores eggs. Register after the actual transition
            // to falling or patrol, including desktop and room residents.
            syncCurrentPetToDex();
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

void VirtuPetModule::handleEggHatchedToGround()
{
    // 播放破壳星屑。结束蛋阶段后再登记图鉴。
    y2k::ach::reportPetHatched();
    const auto sz = getScaledFrameSize (getCurrentFrame());
    spawnFeedParticles (petGroundAnchorX, petPos.y + (float) sz.y * 0.35f, 6, false, true);

    // 首次破壳启动 3 段轻量气泡新手引导（零弹窗打扰，自然教会揉头 / 右键 / 拖出投喂 / Ctrl+滚轮）
    if (! hatchOnboardingDone_)
    {
        hatchGuideActive_     = true;
        hatchGuideStage_      = 0;
        hatchGuideTimerTicks_ = 40; // 落地 ~2s 后先挥手自我介绍
    }

   #if defined(Y2K_PETJAM_INTEGRATED)
    // A release may still be waiting for the next host tick to retire the
    // native window. Ask the owner before starting any desktop physics.
    const bool inRoom = onPetJamHatch && onPetJamHatch();
    if (inRoom || petJamDragging())
    {
        desktopFalling_ = perchedSurfaceTracked_ = false;
        switchMotionMode (petJamDragging() ? MotionMode::carried : MotionMode::patrol);
        savePetStage();
        repaintSelfAndParent();
        return;
    }
   #endif

    if (stageCallbacks_.getWindowScreenBounds
        && stageCallbacks_.getMonitorWorkArea
        && stageCallbacks_.moveWindowTopLeft)
    {
        const auto win  = stageCallbacks_.getWindowScreenBounds();
        const auto work = stageCallbacks_.getMonitorWorkArea();
        const int abovePx = (! win.isEmpty() && ! work.isEmpty())
                                ? (work.getBottom() - win.getBottom())
                                : 0;

        if (! win.isEmpty() && ! work.isEmpty() && abovePx > 2)
        {
            perchedSurfaceTracked_  = false;
            desktopFalling_         = true;
            desktopWindowPosF_      = win.getPosition().toFloat();
            desktopAirVx_           = 0.0f;
            desktopAirVy_           = -3.0f; // 破壳轻跃一下，再自然自由落体落到模块抬头 / 控制栏 / 任务栏
            desktopFallStartHeight_ = (float) abovePx;
            switchMotionMode (MotionMode::falling);
            if (stageCallbacks_.onPersistentStateChanged)
                stageCallbacks_.onPersistentStateChanged();
            repaintSelfAndParent();
            return;
        }

        snapToTaskbarNow();
        switchMotionMode (MotionMode::patrol);
        if (stageCallbacks_.onPersistentStateChanged)
            stageCallbacks_.onPersistentStateChanged();
        repaintSelfAndParent();
        return;
    }

    switchMotionMode (MotionMode::patrol);
}

void VirtuPetModule::setSignalLevel01 (float level01) noexcept
{
   #if defined(Y2K_PETJAM_INTEGRATED)
    if (stored_) return;
   #endif
    signalLevel01 = juce::jlimit (0.0f, 1.0f, level01);
    audioTelemetry_.rmsLevel01 = signalLevel01;
}

void VirtuPetModule::setAudioTelemetry (const AudioTelemetry& telemetry) noexcept
{
   #if defined(Y2K_PETJAM_INTEGRATED)
    if (stored_) return;
   #endif
    const float clampedRms  = juce::jlimit (0.0f, 1.0f, telemetry.rmsLevel01);
    const float clampedBass = juce::jlimit (0.0f, 1.0f, telemetry.bassEnergy01);
    const float clampedMid  = juce::jlimit (0.0f, 1.0f, telemetry.midEnergy01);
    const float clampedHigh = juce::jlimit (0.0f, 1.0f, telemetry.highEnergy01);

    audioTelemetry_ = telemetry;
    audioTelemetry_.rmsLevel01   = clampedRms;
    audioTelemetry_.bassEnergy01 = clampedBass;
    audioTelemetry_.midEnergy01  = clampedMid;
    audioTelemetry_.highEnergy01 = clampedHigh;
    audioTelemetry_.stereoBalance = juce::jlimit (-1.0f, 1.0f, telemetry.stereoBalance);
    signalLevel01 = clampedRms;

    // 60Hz 峰值保持：PluginEditor 每 16ms 注入快照而桌宠步进为 20Hz(50ms)，
    // 若不保留 50ms 窗口内最高瞬态峰值，20ms 短促底鼓与单采样削波有 2/3 概率被覆盖吞掉！
    if (! hasPendingAudioPeak_)
    {
        hasPendingAudioPeak_   = true;
        pendingPeakRms_        = clampedRms;
        pendingPeakBass_       = clampedBass;
        pendingPeakMid_        = clampedMid;
        pendingPeakHigh_       = clampedHigh;
        pendingPeakTruePeakDb_ = telemetry.truePeakDb;
    }
    else
    {
        pendingPeakRms_        = juce::jmax (pendingPeakRms_, clampedRms);
        pendingPeakBass_       = juce::jmax (pendingPeakBass_, clampedBass);
        pendingPeakMid_        = juce::jmax (pendingPeakMid_, clampedMid);
        pendingPeakHigh_       = juce::jmax (pendingPeakHigh_, clampedHigh);
        pendingPeakTruePeakDb_ = juce::jmax (pendingPeakTruePeakDb_, telemetry.truePeakDb);
    }
}

void VirtuPetModule::beginMidAirDropForTest (float vx, float vy)
{
    if (stageCallbacks_.getWindowScreenBounds && stageCallbacks_.getMonitorWorkArea)
    {
        const auto win  = stageCallbacks_.getWindowScreenBounds();
        const auto work = stageCallbacks_.getMonitorWorkArea();
        desktopFalling_         = true;
        desktopWindowPosF_      = win.getPosition().toFloat();
        desktopAirVx_           = juce::jlimit (-18.0f, 18.0f, vx);
        desktopAirVy_           = juce::jlimit (-14.0f, 10.0f, vy);
        desktopFallStartHeight_ = (float) juce::jmax (0, work.getBottom() - win.getBottom());
        switchMotionMode (MotionMode::falling);
    }
}

void VirtuPetModule::stepDesktopAirPhysics()
{
    if (! desktopFalling_
        || ! stageCallbacks_.moveWindowTopLeft
        || ! stageCallbacks_.getMonitorWorkArea
        || ! stageCallbacks_.getWindowScreenBounds)
    {
        desktopFalling_ = false;
        return;
    }

    const auto work = stageCallbacks_.getMonitorWorkArea();
    const auto win  = stageCallbacks_.getWindowScreenBounds();
    if (work.isEmpty() || win.isEmpty())
    {
        desktopFalling_ = false;
        return;
    }

    const int winW = win.getWidth();
    const int winH = win.getHeight();
    const int footOffset = getFootOffsetFromWinTop();
    const float anchorX  = hasPetPosition ? petGroundAnchorX : ((float) winW * 0.5f);
    const float minX = (float) work.getX();
    const float maxX = (float) juce::jmax (work.getX(), work.getRight() - winW);
    const float minY = (float) work.getY();
    const float floorWinY = (float) (work.getBottom() - winH);

    const float prevFootY = desktopWindowPosF_.y + (float) footOffset;

    desktopAirVy_ = juce::jmin (36.0f, desktopAirVy_ + 1.35f);
    desktopAirVx_ *= 0.972f;
    desktopWindowPosF_.x += desktopAirVx_;
    desktopWindowPosF_.y += desktopAirVy_;

    // 撞屏幕左右边缘轻弹反弹 + 溅出 2 颗小星星
    if (desktopWindowPosF_.x < minX)
    {
        desktopWindowPosF_.x = minX;
        desktopAirVx_ = std::abs (desktopAirVx_) * 0.55f;
        spawnLandingDustParticles (petGroundAnchorX, petPos.y + (float) getScaledFrameSize (getCurrentFrame()).y * 0.5f, 2, true);
    }
    else if (desktopWindowPosF_.x > maxX)
    {
        desktopWindowPosF_.x = maxX;
        desktopAirVx_ = -std::abs (desktopAirVx_) * 0.55f;
        spawnLandingDustParticles (petGroundAnchorX, petPos.y + (float) getScaledFrameSize (getCurrentFrame()).y * 0.5f, 2, true);
    }

    if (desktopWindowPosF_.y < minY)
    {
        desktopWindowPosF_.y = minY;
        desktopAirVy_ = std::abs (desktopAirVy_) * 0.30f;
    }

    const float nextFootY = desktopWindowPosF_.y + (float) footOffset;
    const float footCenterX = desktopWindowPosF_.x + anchorX;

    // 向下落体时检测全部可落脚平台（模块抬头 / 软件底部控制区 / 任务栏），命中最高穿过的台面即稳妥着陆！
    const LandingSurface* landedSurf = nullptr;
    const auto surfaces = getEffectiveLandingSurfaces();
    if (desktopAirVy_ >= 0.0f)
    {
        int bestSurfaceY = std::numeric_limits<int>::max();
        for (const auto& s : surfaces)
        {
            if (s.kind == SurfaceKind::taskbar)
                continue;

            if (footCenterX >= (float) s.leftX - 8.0f && footCenterX <= (float) s.rightX + 8.0f)
            {
                if (prevFootY <= (float) s.surfaceY + 14.0f && nextFootY >= (float) s.surfaceY)
                {
                    if (s.surfaceY < bestSurfaceY)
                    {
                        bestSurfaceY = s.surfaceY;
                        landedSurf = &s;
                    }
                }
            }
        }
    }

    const bool hitTaskbarFloor = (landedSurf == nullptr && desktopWindowPosF_.y >= floorWinY);
    if (landedSurf != nullptr || hitTaskbarFloor)
    {
        LandingSurface finalSurf;
        if (landedSurf != nullptr)
        {
            finalSurf = *landedSurf;
        }
        else
        {
            finalSurf.id       = "taskbar";
            finalSurf.leftX    = work.getX();
            finalSurf.rightX   = work.getRight();
            finalSurf.surfaceY = work.getBottom();
            finalSurf.kind     = SurfaceKind::taskbar;
        }

        const auto sz = getScaledFrameSize (getCurrentFrame());
        const int footHalfW = juce::jmax (10, sz.x / 4);
        int landWinX = (int) std::round (desktopWindowPosF_.x);
        if (finalSurf.kind == SurfaceKind::taskbar)
        {
            landWinX = juce::jlimit (work.getX(), juce::jmax (work.getX(), work.getRight() - winW), landWinX);
        }
        else
        {
            const int minFootX = finalSurf.leftX + footHalfW;
            const int maxFootX = juce::jmax (minFootX, finalSurf.rightX - footHalfW);
            const int clampedFootX = juce::jlimit (minFootX, maxFootX, (int) std::round (footCenterX));
            landWinX = clampedFootX - (int) std::round (anchorX);
        }

        const int landWinY = computeWindowYForSurface (finalSurf, winH);
        desktopWindowPosF_ = { (float) landWinX, (float) landWinY };
        desktopFalling_ = false;
        desktopAirVx_   = 0.0f;
        desktopAirVy_   = 0.0f;
        landingSquashTicks_ = 6;

        perchedSurfaceId_         = finalSurf.id;
        perchedSurfaceKind_       = finalSurf.kind;
        perchedLastSurfaceLeftX_  = finalSurf.leftX;
        perchedLastSurfaceRightX_ = finalSurf.rightX;
        perchedLastSurfaceY_      = finalSurf.surfaceY;
        perchedSurfaceTracked_    = true;

        stageCallbacks_.moveWindowTopLeft ({ landWinX, landWinY });

        const bool highDrop = (desktopFallStartHeight_ >= 140.0f);
        spawnLandingDustParticles (petGroundAnchorX, getStageFloorYForHeight (sz.y) + (float) sz.y - 2.0f,
                                   highDrop ? 7 : 4, highDrop);

        switchMotionMode (MotionMode::landingFall);
        if (highDrop)
        {
            interactiveBubbleIsClipAlert_ = false;
            if (finalSurf.kind == SurfaceKind::moduleHeader)
            {
                static const char* const kHeaderLandLines[] = {
                    "Nice perch on the meter! *",
                    "King of the module header!! *",
                    "High ground secured~"
                };
                showInteractiveBubble (y2k::tr (kHeaderLandLines[juce::Random::getSystemRandom().nextInt (3)]), 54);
            }
            else if (finalSurf.kind == SurfaceKind::bottomControl)
            {
                static const char* const kDockLandLines[] = {
                    "10/10 control bar landing!! *",
                    "Standing guard on the deck~"
                };
                showInteractiveBubble (y2k::tr (kDockLandLines[juce::Random::getSystemRandom().nextInt (2)]), 54);
            }
            else
            {
                static const char* const kLandLines[] = {
                    "Whoa!! Almost flattened into 1px!",
                    "10/10 Taskbar landing!! *",
                    "Whew~ Safe on the taskbar!"
                };
                showInteractiveBubble (y2k::tr (kLandLines[juce::Random::getSystemRandom().nextInt (3)]), 54);
            }
        }
        if (stageCallbacks_.onPersistentStateChanged)
            stageCallbacks_.onPersistentStateChanged();
        repaintSelfAndParent();
        return;
    }

    stageCallbacks_.moveWindowTopLeft ({ (int) std::round (desktopWindowPosF_.x),
                                         (int) std::round (desktopWindowPosF_.y) });
    enqueuePetDirtyRepaint (getLocalBounds());
}

bool VirtuPetModule::tryShiftDesktopWindowX (float deltaPx, bool& hitEdgeOut)
{
    hitEdgeOut = false;
    // 地面存在静止道具（迷你磁带 / 弹力球 / 像素便便 / 待吃零食）时锚定桌面窗口在任务栏原地不动，
    // 让小宠在舞台内绕着静止的磁带/玩具自由走动，彻底避免地上的磁带/玩具跟着窗口一起滑走！
    if (desktopFalling_
        || stayPutMode_
        || motionMode == MotionMode::carried
        || activeToyKind_ != DesktopToyKind::none
        || beatCatchActive_
        || ! activePoops_.empty()
        || ! activeSnacks.empty()
        || ! stageCallbacks_.moveWindowTopLeft
        || ! stageCallbacks_.getMonitorWorkArea
        || ! stageCallbacks_.getWindowScreenBounds)
    {
        return false;
    }

    // 悬停即刹车：只要鼠标靠近宠物 / 悬浮菜单 / 右键菜单打开，立刻冻结桌面平移，确保菜单按钮稳如磐石一点即中！
    if (isDesktopMovementPaused())
    {
        desktopSubPixelMoveX_ = 0.0f;
        return true;
    }

    const auto work = stageCallbacks_.getMonitorWorkArea();
    const auto win  = stageCallbacks_.getWindowScreenBounds();
    if (work.isEmpty() || win.isEmpty())
        return false;

    desktopSubPixelMoveX_ += deltaPx;
    const int wholeDx = (int) std::trunc (desktopSubPixelMoveX_);
    if (wholeDx == 0)
        return true;

    desktopSubPixelMoveX_ -= (float) wholeDx;

    LandingSurface activeSurf;
    if (! findCurrentPerchedSurface (activeSurf))
    {
        activeSurf.id       = "taskbar";
        activeSurf.leftX    = work.getX();
        activeSurf.rightX   = work.getRight();
        activeSurf.surfaceY = work.getBottom();
        activeSurf.kind     = SurfaceKind::taskbar;
    }

    int minX = work.getX();
    int maxX = juce::jmax (minX, work.getRight() - win.getWidth());
    if (activeSurf.kind != SurfaceKind::taskbar)
    {
        const auto frame = getCurrentFrame();
        const int petW = frame.isNull() ? (40 * getPetSpriteScale()) : getScaledFrameSize (frame).x;
        const int footHalfW = juce::jmax (10, petW / 4);
        const float anchorX = hasPetPosition ? petGroundAnchorX : ((float) win.getWidth() * 0.5f);
        const int minFootX = activeSurf.leftX + footHalfW;
        const int maxFootX = juce::jmax (minFootX, activeSurf.rightX - footHalfW);
        minX = minFootX - (int) std::round (anchorX);
        maxX = maxFootX - (int) std::round (anchorX);
    }

    const int targetX = juce::jlimit (minX, maxX, win.getX() + wholeDx);
    const int floorY  = computeWindowYForSurface (activeSurf, win.getHeight());

    if ((wholeDx < 0 && targetX <= minX) || (wholeDx > 0 && targetX >= maxX))
        hitEdgeOut = true;

    stageCallbacks_.moveWindowTopLeft ({ targetX, floorY });
    desktopWindowPosF_ = { (float) targetX, (float) floorY };
    return true;
}

bool VirtuPetModule::panDesktopWindowForSnackTease (float deltaPx, bool& hitEdgeOut)
{
   #if defined(Y2K_PETJAM_INTEGRATED)
    if (jamAnchored_ || shopVisible_) { hitEdgeOut = false; return false; }
   #endif
    hitEdgeOut = false;
    // 地面已有静止道具（磁带/弹力球/便便/零食/节拍音符）时必须保持原地锚定，绝不带跑地面元素
    if (desktopFalling_
        || stayPutMode_
        || motionMode == MotionMode::carried
        || activeToyKind_ != DesktopToyKind::none
        || beatCatchActive_
        || ! activePoops_.empty()
        || ! activeSnacks.empty()
        || ! stageCallbacks_.moveWindowTopLeft
        || ! stageCallbacks_.getMonitorWorkArea
        || ! stageCallbacks_.getWindowScreenBounds)
    {
        return false;
    }

    const auto work = stageCallbacks_.getMonitorWorkArea();
    const auto win  = stageCallbacks_.getWindowScreenBounds();
    if (work.isEmpty() || win.isEmpty())
        return false;

    const int wholeDx = (int) std::round (deltaPx);
    if (wholeDx == 0)
        return true;

    LandingSurface activeSurf;
    if (! findCurrentPerchedSurface (activeSurf))
    {
        activeSurf.id       = "taskbar";
        activeSurf.leftX    = work.getX();
        activeSurf.rightX   = work.getRight();
        activeSurf.surfaceY = work.getBottom();
        activeSurf.kind     = SurfaceKind::taskbar;
    }

    int minX = work.getX();
    int maxX = juce::jmax (minX, work.getRight() - win.getWidth());
    if (activeSurf.kind != SurfaceKind::taskbar)
    {
        const auto frame = getCurrentFrame();
        const int petW = frame.isNull() ? (40 * getPetSpriteScale()) : getScaledFrameSize (frame).x;
        const int footHalfW = juce::jmax (10, petW / 4);
        const float anchorX = hasPetPosition ? petGroundAnchorX : ((float) win.getWidth() * 0.5f);
        const int minFootX = activeSurf.leftX + footHalfW;
        const int maxFootX = juce::jmax (minFootX, activeSurf.rightX - footHalfW);
        minX = minFootX - (int) std::round (anchorX);
        maxX = maxFootX - (int) std::round (anchorX);
    }

    const int targetX = juce::jlimit (minX, maxX, win.getX() + wholeDx);
    const int floorY  = computeWindowYForSurface (activeSurf, win.getHeight());
    if ((wholeDx < 0 && targetX <= minX) || (wholeDx > 0 && targetX >= maxX))
        hitEdgeOut = true;

    if (targetX != win.getX() || floorY != win.getY())
    {
        stageCallbacks_.moveWindowTopLeft ({ targetX, floorY });
        desktopWindowPosF_ = { (float) targetX, (float) floorY };
    }
    return true;
}

bool VirtuPetModule::panDesktopWindowForSnackTeaseForTest (float deltaPx, bool& hitEdgeOut)
{
    return panDesktopWindowForSnackTease (deltaPx, hitEdgeOut);
}

void VirtuPetModule::stepAudioReactivity()
{
    if (kickCooldownTicks_ > 0)      --kickCooldownTicks_;
    if (snareCooldownTicks_ > 0)     --snareCooldownTicks_;
    if (dropCooldownTicks_ > 0)      --dropCooldownTicks_;
    if (clipCooldownTicks_ > 0)      --clipCooldownTicks_;
    if (vocalNoteCooldownTicks_ > 0) --vocalNoteCooldownTicks_;
    if (vocalHopCooldownTicks_ > 0)      --vocalHopCooldownTicks_;
    if (beatLineCooldownTicks_ > 0)      --beatLineCooldownTicks_;
    if (audioAnimSwapCooldownTicks_ > 0) --audioAnimSwapCooldownTicks_;
    if (antiPhaseCooldownTicks_ > 0)     --antiPhaseCooldownTicks_;
    if (antiPhaseAlertTicks_ > 0)
    {
        --antiPhaseAlertTicks_;
        enqueuePetDirtyRepaint (getLocalBounds());
    }
    if (grooveActiveTicks_ > 0)          --grooveActiveTicks_;
    ticksSinceLastKick_ = juce::jmin (9999, ticksSinceLastKick_ + 1);

    // 踢鼓 / 军鼓自然克制的像素弹跳物理（2x 下 Kick 约 7–13px、Snare 约 4–7px、Drop 约 19px，上限 24px，活泼不浮夸）
    const int curScale = juce::jmax (1, getPetSpriteScale());
    const float bounceGrav = 1.6f * (float) curScale;
    const float maxBouncePx = (float) (40 * curScale) * 0.30f;
    if (beatBounceOffsetY_ < 0.0f || beatBounceVy_ < 0.0f)
    {
        beatBounceVy_ += bounceGrav;
        beatBounceOffsetY_ += beatBounceVy_;
        if (beatBounceOffsetY_ < -maxBouncePx)
        {
            beatBounceOffsetY_ = -maxBouncePx;
            if (beatBounceVy_ < 0.0f)
                beatBounceVy_ = 0.0f;
        }
        if (beatBounceOffsetY_ >= 0.0f)
        {
            beatBounceOffsetY_ = 0.0f;
            beatBounceVy_      = 0.0f;
            beatSquashTicks_   = 2;
        }
        enqueuePetDirtyRepaint (getLocalBounds());
    }

    // 削波微震衰减
    if (clipAlertTicks_ > 0)
    {
        --clipAlertTicks_;
        clipShakeOffsetX_ = (clipAlertTicks_ > 0)
                                ? (((clipAlertTicks_ % 2) == 0 ? 1.0f : -1.0f) * (float) juce::jmax (2, getPetSpriteScale()))
                                : 0.0f;
        enqueuePetDirtyRepaint (getLocalBounds());
    }
    else
    {
        clipShakeOffsetX_ = 0.0f;
    }

    // 取出并清空 60Hz 窗口内保持的最高峰值，杜绝漏拍
    const float rmsPeak  = hasPendingAudioPeak_ ? pendingPeakRms_        : audioTelemetry_.rmsLevel01;
    const float bassPeak = hasPendingAudioPeak_ ? pendingPeakBass_       : audioTelemetry_.bassEnergy01;
    const float midPeak  = hasPendingAudioPeak_ ? pendingPeakMid_        : audioTelemetry_.midEnergy01;
    const float highPeak = hasPendingAudioPeak_ ? pendingPeakHigh_       : audioTelemetry_.highEnergy01;
    const float tpDbPeak = hasPendingAudioPeak_ ? pendingPeakTruePeakDb_ : audioTelemetry_.truePeakDb;
    hasPendingAudioPeak_ = false;

    const float bass = audioTelemetry_.hasSpectrum ? bassPeak : (rmsPeak * 0.75f);
    const float mid  = audioTelemetry_.hasSpectrum ? midPeak  : (rmsPeak * 0.65f);
    const float high = audioTelemetry_.hasSpectrum ? highPeak : (rmsPeak * 0.50f);
    const float midHigh = mid * 0.55f + high * 0.45f;

    // 宠物蛋 / 破壳孵化期间严禁任何蹦迪弹跳、节拍晃动或火花，安静等待音频能量自然孵化
    if (isInEggPhase())
    {
        beatBounceOffsetY_  = 0.0f;
        beatBounceVy_       = 0.0f;
        beatSquashTicks_    = 0;
        grooveBeatStreak_   = 0;
        grooveActiveTicks_  = 0;
        clipAlertTicks_     = 0;
        clipShakeOffsetX_   = 0.0f;
        vocalSwayPhase_     = 0.0f;
        eggWobbleTicks      = 0;
        bassSlowEma_        = bassSlowEma_ * 0.86f + bass * 0.14f;
        prevBassTick_       = bass;
        midHighSlowEma_     = midHighSlowEma_ * 0.86f + midHigh * 0.14f;
        totalEnergySlowEma_ = totalEnergySlowEma_ * 0.90f + (bass + high) * 0.10f;
        return;
    }

    if ((!isThemeExclusive() && audioReactionMode_ == AudioReactionMode::silentCompanion)
        || motionMode == MotionMode::carried
        || motionMode == MotionMode::falling
        || motionMode == MotionMode::dead)
    {
        prevBassTick_ = bass;
        return;
    }

    const bool gentle = !isThemeExclusive() && audioReactionMode_ == AudioReactionMode::gentleListening;

    // 1) 自适应慢基准包络更新（dB 归一化 [0..1] 空间用加性差值）
    const float prevBassSlow    = bassSlowEma_;
    const float prevBassFrame   = prevBassTick_;
    const float prevMidHighSlow = midHighSlowEma_;
    const float prevTotalSlow   = totalEnergySlowEma_;
    bassSlowEma_        = bassSlowEma_ * 0.86f + bass * 0.14f;
    prevBassTick_       = bass;
    midHighSlowEma_     = midHighSlowEma_ * 0.86f + midHigh * 0.14f;
    totalEnergySlowEma_ = totalEnergySlowEma_ * 0.90f + (bass + high) * 0.10f;

    const auto sz = getScaledFrameSize (getCurrentFrame());
    const float footY = getStageFloorYForHeight (sz.y) + (float) sz.y;
    const float jumpScale = (float) juce::jmax (1, getPetSpriteScale()) * (gentle ? 0.55f : 1.0f);

    // 2) True Peak 削波警报（>= -0.1 dBTP，实时帮制作人盯峰值表；连续 3 次举起像素 CLIP 红灯牌）
    if (tpDbPeak >= -0.1f && clipCooldownTicks_ == 0)
    {
        clipCooldownTicks_    = 80; // 4s 冷却防刷屏
        clipAlertTicks_       = 14;
        ++clipAlertCount_;
        ++consecutiveClipCount_;
        if (hasAnimation ((int) PetAnim::shocked))
            forceAnimation ((int) PetAnim::shocked, true);
        else if (hasAnimation ((int) PetAnim::yell))
            forceAnimation ((int) PetAnim::yell, true);

        spawnClipAlertParticles (petGroundAnchorX, petPos.y + 2.0f);
        interactiveBubbleIsClipAlert_ = true;
        if (consecutiveClipCount_ >= 3)
            showInteractiveBubble (y2k::tr ("CLIP x3!! Tap me for limiter calm~"), 58);
        else if (tpDbPeak > 0.05f)
            showInteractiveBubble (y2k::trf ("CLIP!! +{0} dBTP!", juce::String (tpDbPeak, 1)), 46);
        else
            showInteractiveBubble (y2k::tr ("CLIP!! 0 dBTP!"), 46);
        return;
    }

    // 2b) #3 混音室单声道反相检测（phaseCorr < -0.30 持续 2 秒 → 左右青/红像素重影头晕警报）
    if (audioTelemetry_.hasPhase && rmsPeak >= 0.06f && audioTelemetry_.phaseCorr < -0.30f)
    {
        ++antiPhaseHoldTicks_;
        if (antiPhaseHoldTicks_ >= 40 && antiPhaseCooldownTicks_ == 0)
        {
            antiPhaseHoldTicks_     = 0;
            antiPhaseCooldownTicks_ = 200; // 10s 冷却防刷屏
            antiPhaseAlertTicks_    = 60;  // 3s 像素左右撕裂重影
            ++antiPhaseAlertCount_;
            if (hasAnimation ((int) PetAnim::shocked))
                forceAnimation ((int) PetAnim::shocked, true);
            spawnClipAlertParticles (petGroundAnchorX, petPos.y + 2.0f);
            interactiveBubbleIsClipAlert_ = true;
            showInteractiveBubble (y2k::tr (juce::String::fromUTF8 ("PHASE! Mono check! \xe2\x87\x84")), 60);
        }
    }
    else
    {
        antiPhaseHoldTicks_ = juce::jmax (0, antiPhaseHoldTicks_ - 2);
    }

    // 3) 重音乐专属低频 Kick 鼓点检测（47–94 Hz 真超低频 + 响度门限 + 人声抑制比 + 节拍连击锁定）：
    //    · 彻底过滤看视频人声/播客/轻柔背景音（人声中频远高于超低频，bass/mid 通常 < 0.38）
    //    · 仅当真实播放重鼓点/强低音音乐（EDM / Hip-Hop / 摇滚 / 金属 / 重节拍流行）才触发蹦迪
    const float bassRiseSlow        = bass - prevBassSlow;
    const float bassRiseFast        = bass - prevBassFrame;
    const bool  heavyLoudness       = (rmsPeak >= 0.16f);
    const bool  hasHeavySubBass     = (bass >= 0.46f);
    const bool  bassDominatesSpeech = (! audioTelemetry_.hasSpectrum || bass >= mid * 0.68f);
    const bool  kickTransient       = heavyLoudness && hasHeavySubBass && bassDominatesSpeech
                                      && (bassRiseSlow >= 0.065f || bassRiseFast >= 0.048f);
    const bool  heavyBassBeat       = (! gentle && heavyLoudness && bass >= 0.64f && bassDominatesSpeech
                                       && ticksSinceLastKick_ >= 9);
    if ((kickTransient || heavyBassBeat) && kickCooldownTicks_ == 0)
    {
        kickCooldownTicks_ = 3; // 150ms 防抖（最高支持 200 BPM）

        if (ticksSinceLastKick_ <= 26)
        {
            if (ticksSinceLastKick_ >= 5 && ticksSinceLastKick_ <= 24)
            {
                const float instBpm = 60.0f / ((float) ticksSinceLastKick_ * 0.05f);
                if (instBpm >= 60.0f && instBpm <= 220.0f)
                    estimatedLiveBpm_ = (estimatedLiveBpm_ > 1.0f)
                                            ? (estimatedLiveBpm_ * 0.72f + instBpm * 0.28f)
                                            : instBpm;
            }
            grooveBeatStreak_ = juce::jmin (96, grooveBeatStreak_ + 1);
        }
        else
            grooveBeatStreak_ = 1;
        ticksSinceLastKick_ = 0;

        // 节拍锁定防误触：至少连续命中 2 拍有规律的重鼓，或单次极强超低音猛击（bass>=0.72 & rms>=0.28）才真正起跳蹦迪
        const bool massiveSingleKick = (bass >= 0.72f && rmsPeak >= 0.28f && bassRiseSlow >= 0.095f);
        if (grooveBeatStreak_ >= 2 || massiveSingleKick)
        {
            ++kickHitCount_;

            // 唤醒打盹态，跟着重音乐开蹦
            if (motionMode == MotionMode::sleeping || motionMode == MotionMode::drowsy)
                switchMotionMode (MotionMode::patrol);

            const float punch01 = juce::jlimit (0.25f, 1.0f,
                                                juce::jmax (bassRiseSlow, bassRiseFast) * 5.0f + bass * 0.40f);
            const float targetH = (3.6f + punch01 * 3.0f) * jumpScale;
            beatBounceVy_ = -std::sqrt (2.0f * bounceGrav * targetH);
            beatBounceOffsetY_ = juce::jmin (beatBounceOffsetY_, -1.5f);

            spawnBeatSparkParticles (petGroundAnchorX, footY - 2.0f, gentle ? 2 : 4, true);

            // 连续命中 3 脚重 Kick → 切入 Groove 蹦迪态（仅节制换一次开心动作，8s 内不频繁换图，保留 1 FPS 拓麻歌子味）
            if (grooveBeatStreak_ >= 3)
            {
                grooveActiveTicks_ = 60; // 3.0s 持续节奏状态
                if ((motionMode == MotionMode::patrol || motionMode == MotionMode::eating)
                    && ! isBondSignatureAction (currentPatrolAction)
                    && feedPhase == FeedPhase::none)
                {
                    if (grooveBeatStreak_ >= 12 && (grooveBeatStreak_ % 12 == 0)
                        && getIntimacyLevel() >= 3 && ! gentle && motionMode == MotionMode::patrol)
                    {
                        audioAnimSwapCooldownTicks_ = 160;
                        triggerBondSignatureAction (false);
                    }
                    else if (grooveBeatStreak_ == 3 && audioAnimSwapCooldownTicks_ == 0)
                    {
                        audioAnimSwapCooldownTicks_ = 160; // 8s 冷却，杜绝每拍切图乱闪
                        const int grooveAnim = randomAnimFrom ({ (int) PetAnim::talkHappy,
                                                                 (int) PetAnim::talkHappier,
                                                                 (int) PetAnim::full });
                        if (motionMode == MotionMode::eating)
                        {
                            eatingCurrentAnimId      = grooveAnim;
                            eatingAnimTicksRemaining = juce::jmax (eatingAnimTicksRemaining, 40);
                        }
                        if (currentAnimId != grooveAnim)
                            forceAnimation (grooveAnim, false);
                    }
                }

                // 连踩 4 拍时偶尔喊出一句角色专属蹦迪台词（12s 冷却不刷屏）
                if (grooveBeatStreak_ == 4 && beatLineCooldownTicks_ == 0 && interactiveBubbleTicks <= 0 && ! focused)
                {
                    beatLineCooldownTicks_ = 240;
                    interactiveBubbleIsClipAlert_ = false;
                    showInteractiveBubble (pickSpeciesBeatLine(), 46);
                }
            }
        }
    }
    else if (ticksSinceLastKick_ > 28)
    {
        grooveBeatStreak_ = 0;
    }

    // 3b) 军鼓 / 拍手 / 踩镲小跳：严格限定在已锁定的重音乐 Groove 期（grooveActiveTicks_ > 0）才接力，
    //     彻底杜绝普通人声视频辅音/气音误触发小跳！
    const float mhRise = midHigh - prevMidHighSlow;
    if (! gentle
        && grooveActiveTicks_ > 0
        && rmsPeak >= 0.16f
        && bass >= 0.36f
        && snareCooldownTicks_ == 0
        && ticksSinceLastKick_ >= 4
        && (beatBounceVy_ >= 0.0f || beatBounceOffsetY_ >= -6.0f * (float) curScale)
        && midHigh >= 0.40f
        && mhRise >= 0.065f)
    {
        snareCooldownTicks_ = 4;
        ++snareHopCount_;
        const float accent01 = juce::jlimit (0.2f, 1.0f, mhRise * 6.5f);
        const float snareH = (2.0f + accent01 * 1.6f) * jumpScale;
        beatBounceVy_ = -std::sqrt (2.0f * bounceGrav * snareH);
        beatBounceOffsetY_ = juce::jmin (beatBounceOffsetY_, -1.0f);
        spawnBeatSparkParticles (petGroundAnchorX, footY - 2.0f, 2, true);
    }

    // 4) 重音乐副歌 Drop 欢呼跃起（强超低频 + 强高频同步猛升）
    const float totalRise = (bass + high) - prevTotalSlow;
    if (! gentle
        && rmsPeak >= 0.22f
        && bass >= 0.56f && high >= 0.36f
        && bassDominatesSpeech
        && (grooveBeatStreak_ >= 2 || bass >= 0.70f)
        && (totalRise >= 0.18f || (bass >= 0.68f && high >= 0.48f && totalRise >= 0.10f))
        && dropCooldownTicks_ == 0)
    {
        dropCooldownTicks_ = 140; // 7s 冷却
        grooveActiveTicks_ = 80;
        ++dropBurstCount_;
        const float dropH = 9.5f * jumpScale;
        beatBounceVy_ = -std::sqrt (2.0f * bounceGrav * dropH);
        beatBounceOffsetY_ = juce::jmin (beatBounceOffsetY_, -2.0f);
        spawnBeatSparkParticles (petGroundAnchorX, petPos.y + 4.0f, 8, true);
        if (getIntimacyLevel() >= 5 && motionMode == MotionMode::patrol && feedPhase == FeedPhase::none)
            triggerBondSignatureAction (false);
        if (interactiveBubbleTicks <= 0 && ! focused)
        {
            interactiveBubbleIsClipAlert_ = false;
            showInteractiveBubble (y2k::tr (juce::String::fromUTF8 ("DROP!! \xe2\x98\x85\xe2\x99\xaa")), 48);
        }
    }

    // 5) 立体声 L/R 声像跟随（仅重音乐播放期朝响度偏重的一侧看）
    if (feedPhase == FeedPhase::none
        && motionMode == MotionMode::patrol
        && ! isBondSignatureAction (currentPatrolAction)
        && (grooveActiveTicks_ > 0 || (heavyLoudness && hasHeavySubBass))
        && std::abs (audioTelemetry_.stereoBalance) > 0.30f)
    {
        const bool preferRight = (audioTelemetry_.stereoBalance > 0.0f);
        patrolMirrorX  = preferRight;
        patrolFaceLeft = ! preferRight;
    }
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
            drawKeyedPetBadge (g, labelArea, badgeFill, tokens, { moduleAccent (PinkXP::sel), moduleAccent (PinkXP::accent2, .46f) });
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

    if (getFullParamValue ("colorMap") > 0)
        fill = PinkXP::Craft::readableAccentOn (fill, troughFill, 3.f);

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
        drawKeyedPetTrough (g, area, troughFill, tokens, isDarkFace, { moduleAccent (PinkXP::sel), moduleAccent (PinkXP::accent2, .46f) });
    }
    else
    {
        PinkXP::Craft::drawPanelWell (g, area, troughFill, PinkXP::WellKind::trough);
    }

    const int inset = (smoothBar || area.getHeight() < 10) ? 1 : 2;
    const auto barSkin = PinkXP::getCurrentSkin();
    const int insetX = (barSkin == PinkXP::SkinId::flipPhone || barSkin == PinkXP::SkinId::airPop)
                           ? juce::jmin (4, juce::jmax (inset, area.getWidth() / 6))
                           : inset;
    auto inner = area.reduced (insetX, inset);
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
    // egg/hatching 启动流程：严格由真实音频信号驱动孵化（过滤微弱底噪 <= 0.02），孵化动画完整播完
    if (motionMode == MotionMode::egg)
        return signalLevel01 > 0.02f ? MotionMode::hatching : MotionMode::egg;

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

    // 需求状态优先级：死亡 > 互动投喂追食锁态 > 吃饭(含低信号保持) > 重病 > 生病 > 睡觉 > 困倦 > 极度饥饿 > 饥饿 > 巡逻
    if (health <= 0.0f)
        return MotionMode::dead;

    // 互动投喂追食 / 咀嚼 / 开心小跳期间锁定 patrol，彻底杜绝饥饿(<40)/生病(<50)/打盹态与 stepInteractiveFeeding() 20Hz 来回抢状态闪屏
    if (! activeSnacks.empty() || feedPhase != FeedPhase::none)
        return MotionMode::patrol;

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
            ? 0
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
    if (isFloating() || stageCallbacks_.moveWindowTopLeft != nullptr || desktopScaleExplicit_)
        return juce::jlimit (1, 4, desktopScale_);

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
    const float dpi = getActiveDpiScale();
    const int physMult = getPhysicalPixelMultiplierForDpi (s, dpi);
    const float logicalScale = (float) physMult / dpi;
    return { juce::jmax (1, (int) std::ceil ((float) frame.getWidth()  * logicalScale)),
             juce::jmax (1, (int) std::ceil ((float) frame.getHeight() * logicalScale)) };
}

juce::Rectangle<int> VirtuPetModule::getFrameOpaquePixelRect (const juce::Image& frame) const noexcept
{
    if (frame.isNull())
        return {};

    if (frame == cachedInsetFrameImage_ && ! cachedOpaqueRect_.isEmpty())
        return cachedOpaqueRect_;

    const juce::Image::BitmapData bd (frame, juce::Image::BitmapData::readOnly);
    const int w = frame.getWidth();
    const int h = frame.getHeight();
    int minX = w, minY = h, maxX = -1, maxY = -1;
    for (int y = 0; y < h; ++y)
    {
        for (int x = 0; x < w; ++x)
        {
            if (bd.getPixelColour (x, y).getAlpha() >= 16)
            {
                if (x < minX) minX = x;
                if (y < minY) minY = y;
                if (x > maxX) maxX = x;
                if (y > maxY) maxY = y;
            }
        }
    }

    cachedInsetFrameImage_ = frame;
    if (maxX < minX || maxY < minY)
    {
        cachedInsetTopRow_ = 0;
        cachedOpaqueRect_  = { 0, 0, w, h };
    }
    else
    {
        cachedInsetTopRow_ = minY;
        cachedOpaqueRect_  = { minX, minY, maxX - minX + 1, maxY - minY + 1 };
    }
    return cachedOpaqueRect_;
}

int VirtuPetModule::getFrameVisualTopInsetPx (const juce::Image& frame) const noexcept
{
    if (frame.isNull())
        return 0;

    const auto opaque = getFrameOpaquePixelRect (frame);
    const int s = getPetSpriteScale();
    const float dpi = getActiveDpiScale();
    const int physMult = getPhysicalPixelMultiplierForDpi (s, dpi);
    const float logicalScale = (float) physMult / dpi;
    return juce::jmax (0, (int) std::floor ((float) opaque.getY() * logicalScale));
}

void VirtuPetModule::refreshStableRoleTopInset() noexcept
{
    cachedInsetFrameImage_ = {};
    cachedInsetTopRow_     = 0;
    cachedOpaqueRect_      = {};

    // Only the clamped lower quartile is used. Count the 35 possible inset
    // values directly so this noexcept path never has to allocate or sort.
    std::array<int, 35> rowCounts {};
    int total = 0;
    const auto countRow = [&] (const juce::Image& img)
    {
        if (! img.isNull())
        {
            ++rowCounts[(size_t) juce::jlimit (0, 34, findTopOpaqueRow (img))];
            ++total;
        }
    };
    static constexpr int kStandingRefAnims[] = { 16, 18, 19, 28, 29 };
    for (int aid : kStandingRefAnims)
    {
        const auto& arr = animFrames[(size_t) (aid - 1)];
        for (const auto& img : arr)
            countRow (img);
    }

    if (total == 0)
    {
        for (const auto& arr : animFrames)
            for (const auto& img : arr)
                countRow (img);
    }

    int rank = total / 4;
    stableRoleTopInsetRow_ = 0;
    for (size_t row = 0; row < rowCounts.size(); ++row)
    {
        rank -= rowCounts[row];
        if (rank < 0)
        {
            stableRoleTopInsetRow_ = (int) row;
            break;
        }
    }
}

int VirtuPetModule::getStableVisualTopInsetPx() const noexcept
{
    if (isInEggPhase())
        return eggFrames.isEmpty() ? 0 : getFrameVisualTopInsetPx (eggFrames.getReference (0));

    if (availableAnimIds.isEmpty())
        return 0;

    const int s = getPetSpriteScale();
    const float dpi = getActiveDpiScale();
    const int physMult = getPhysicalPixelMultiplierForDpi (s, dpi);
    const float logicalScale = (float) physMult / dpi;
    return juce::jmax (0, (int) std::floor ((float) stableRoleTopInsetRow_ * logicalScale));
}

juce::Rectangle<int> VirtuPetModule::getPetOpaqueVisualBounds() const noexcept
{
    const auto frame = getCurrentFrame();
    if (frame.isNull())
        return {};

    const auto opaque = getFrameOpaquePixelRect (frame);
    const auto sz     = getScaledFrameSize (frame);
    const int  s      = getPetSpriteScale();
    const float dpi   = getActiveDpiScale();
    const int  physMult = getPhysicalPixelMultiplierForDpi (s, dpi);
    const float logicalScale = (float) physMult / dpi;

    const bool shouldMirrorPatrol = (motionMode == MotionMode::patrol)
                                 && patrolMirrorX
                                 && ! hasRightVariantFrames (currentAnimId);
    const bool shouldMirrorEating = (motionMode == MotionMode::eating)
                                 && eatingMirrorX
                                 && ! hasRightVariantFrames (currentAnimId);
    const bool shouldMirrorFeed   = (feedPhase == FeedPhase::chasing || feedPhase == FeedPhase::munching)
                                 && feedMirrorX
                                 && ! hasRightVariantFrames (currentAnimId);
    const bool mirrorNow = shouldMirrorPatrol || shouldMirrorEating || shouldMirrorFeed;

    const int relX = mirrorNow ? (frame.getWidth() - opaque.getRight()) : opaque.getX();
    const int drawX = (int) std::floor (petPos.x);
    const int drawY = (int) std::floor (petPos.y) + (int) std::round (beatBounceOffsetY_);
    const int ox = drawX + (int) std::floor ((float) relX * logicalScale);
    const int oy = drawY + (int) std::floor ((float) opaque.getY() * logicalScale);
    const int ow = juce::jmax (4, (int) std::ceil ((float) opaque.getWidth() * logicalScale));
    const int oh = juce::jmax (4, (int) std::ceil ((float) opaque.getHeight() * logicalScale));
    return { ox, oy, juce::jmin (sz.x, ow), juce::jmin (sz.y, oh) };
}

float VirtuPetModule::getStageFloorYForHeight (int drawnFrameHeight) const noexcept
{
    const int areaH = getHeight();
    if (areaH <= 0)
        return 0.0f;
    // 无框任务栏 / 模块抬头贴地模式：脚底紧贴落脚面（下留 3px 像素接地影空间），顶部留足气泡+悬浮微胶囊空间
    constexpr int kTaskbarFootMargin = 3;
    return (float) juce::jmax (0, areaH - drawnFrameHeight - kTaskbarFootMargin);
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
    const int beatDy = (int) std::round (beatBounceOffsetY_);
    const int clipDx = (clipAlertTicks_ > 0) ? (int) std::round (clipShakeOffsetX_) : 0;
    const int topY   = (int) std::floor (pos.y) + juce::jmin (0, beatDy);
    const int botY   = (int) std::floor (pos.y) + juce::jmax (0, beatDy) + sz.y;
    auto bounds = juce::Rectangle<int> ((int) std::floor (pos.x) + clipDx,
                                        topY,
                                        sz.x,
                                        juce::jmax (sz.y, botY - topY));
    if (landingSquashTicks_ > 0 || beatSquashTicks_ > 0)
        bounds = bounds.expanded (juce::jmax (2, getPetSpriteScale()), 2);
    if (std::abs (clipDx) > 0)
        bounds = bounds.expanded (std::abs (clipDx) + 1, 0);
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
        const auto bubbleSafe = y2k::petui::computeSafeContentInsets ({ 0, 0, juce::jmax (36, getWidth() - 6), 24 }, false);
        const int bubblePaddingX = juce::jmax (6, bubbleSafe.left);
        const int bubblePaddingY = juce::jmax (3, juce::jmin (5, bubbleSafe.top));
        const int bubbleMinW = juce::jmax (36, bubblePaddingX * 2 + 16);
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

        const auto pillRc = focused ? getFloatingHudPillBounds() : juce::Rectangle<int>{};
        const int headInsetPx = getStableVisualTopInsetPx();
        const int stableVisualHeadTopY = (int) std::floor (getStageFloorYForHeight (sz.y)) + headInsetPx;
        const int anchorTopY = (! pillRc.isEmpty())
                                   ? pillRc.getY()
                                   : juce::jmin ((int) std::floor (pos.y + beatBounceOffsetY_) + headInsetPx,
                                                 stableVisualHeadTopY);
        auto bubble = juce::Rectangle<int> ((int) std::floor (pos.x) + sz.x / 2 - bubbleW / 2,
                                            anchorTopY - bubbleH - 4,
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
    if (isThemeExclusive()) area = getLocalBounds();
    else area = area.expanded (1);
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
   #if defined(Y2K_PETJAM_INTEGRATED)
    if (hasPinnedHud()) pinnedHud_->repaint();
   #endif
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

    const auto dirty = (isFloating() || stageCallbacks_.moveWindowTopLeft != nullptr)
                           ? getLocalBounds()
                           : queuedPetDirtyBounds.getIntersection (getLocalBounds());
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

    const auto frame = getCurrentFrame();
    if (! frame.isNull())
        jumpFightBaseY = getStageFloorYForHeight (getScaledFrameSize (frame).y);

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
   #if defined(Y2K_PETJAM_INTEGRATED)
    // Native patrol includes jumps and bond actions even with walking
    // disabled. While visiting a room only its props animate.
    if (jamAnchored_ && ! petJamUsesNativeAction()) return;
   #endif

    // #6 悬空拿零食逗宠：小宠仰头锁定鼠标指针，左右小跑跟追 + 原地兴奋踮脚跳！
    if (snackBaitActive_)
    {
        ++snackBaitHopTick_;
        const float targetX = (float) snackBaitLocalPos_.x;
        const float dx = targetX - petGroundAnchorX;
        patrolFaceLeft = (dx < 0.0f);
        patrolMirrorX  = (dx > 0.0f);
        if (std::abs (dx) > 6.0f)
        {
            const float step = juce::jlimit (-2.2f, 2.2f, dx * 0.20f);
            petGroundAnchorX = juce::jlimit (20.0f, (float) juce::jmax (24, getWidth() - 20), petGroundAnchorX + step);
        }
        const auto frame = getCurrentFrame();
        if (! frame.isNull())
        {
            const auto sz = getScaledFrameSize (frame);
            const float floorY = getStageFloorYForHeight (sz.y);
            const float hop = std::abs (std::sin ((float) snackBaitHopTick_ * 0.35f)) * (float) (3 * juce::jmax (1, getPetSpriteScale()));
            petPos.x = petGroundAnchorX - (float) sz.x * 0.5f;
            petPos.y = floorY - hop;
        }
        enqueuePetDirtyRepaint (getLocalBounds());
        return;
    }

    // #9 边缘坐下晃脚状态：暂停横向移动，安静晃脚听歌（悬停 / 重音乐 / 投喂即刻起身）
    if (edgeSittingTicks_ > 0)
    {
        if (focused || grooveActiveTicks_ > 0 || ! activeSnacks.empty() || activeToyKind_ != DesktopToyKind::none)
        {
            edgeSittingTicks_ = 0;
        }
        else
        {
            --edgeSittingTicks_;
            ++edgeSitAnimTick_;
            if (signalLevel01 > 0.03f && (edgeSitAnimTick_ % 38 == 0) && activeParticles.size() < 8)
                spawnBeatSparkParticles (petGroundAnchorX, petPos.y + 4.0f, 1, true);
            enqueuePetDirtyRepaint (getLocalBounds());
            return;
        }
    }

    const bool allowMovement = ! isDesktopMovementPaused() && ! stayPutMode_;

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
        bool hitDesktopEdge = false;
        const float stepDx = allowMovement ? (patrolActionMoveDir * patrolActionSpeedPxPerTick) : 0.0f;
        bool shiftedDesktop = false;
        if (std::abs (stepDx) > 0.001f)
        {
            // 永久脱离态：优先平移整个透明小窗沿整块屏幕任务栏自由巡逻（无静止地面道具时）
            if (tryShiftDesktopWindowX (stepDx * (float) juce::jmax (1, getPetSpriteScale()) * 0.75f, hitDesktopEdge))
            {
                shiftedDesktop = true;
                const float midX = (float) getWidth() * 0.5f;
                petGroundAnchorX = petGroundAnchorX * 0.85f + midX * 0.15f;
            }
            else
            {
                petGroundAnchorX += stepDx;
            }
        }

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
            if (hitDesktopEdge)
            {
                // #9 到达屏幕/平台边缘时有概率乖乖坐下晃脚听歌 5–8 秒（零干扰、极治愈）
                if (! offlineDeterministicClock_ && edgeSitCooldownTicks_ == 0
                    && edgeSittingTicks_ <= 0 && ! focused && ! snackBaitActive_
                    && grooveActiveTicks_ <= 0 && activeSnacks.empty()
                    && juce::Random::getSystemRandom().nextFloat() < 0.38f)
                {
                    edgeSittingTicks_     = 100 + juce::Random::getSystemRandom().nextInt (61);
                    edgeSitCooldownTicks_ = 320;
                    edgeSitOnRight_       = (patrolActionMoveDir > 0.0f);
                    edgeSitAnimTick_      = 0;
                    patrolActionMoveDir   = 0.0f;
                    patrolActionSpeedPxPerTick = 0.0f;
                    forceAnimation ((int) PetAnim::lookAround, false);
                }
                finishCurrentAction();
                return;
            }

            if (! shiftedDesktop)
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

    // 永久脱离态：根据窗口在当前落脚平台（模块抬头 / 控制区 / 任务栏）的左右边界选方向（原地待命模式下禁止漫游行走）
    if (! stayPutMode_)
    {
        if (stageCallbacks_.getMonitorWorkArea && stageCallbacks_.getWindowScreenBounds)
        {
            const auto win = stageCallbacks_.getWindowScreenBounds();
            LandingSurface surf;
            if (! win.isEmpty() && findCurrentPerchedSurface (surf))
            {
                const float anchorX = hasPetPosition ? petGroundAnchorX : ((float) win.getWidth() * 0.5f);
                const int footX = win.getX() + (int) std::round (anchorX);
                const int margin = (surf.kind == SurfaceKind::taskbar) ? 64 : 26;
                const bool nearLeft  = (footX <= surf.leftX + margin);
                const bool nearRight = (footX >= surf.rightX - margin);
                if (! nearRight)
                {
                    candidates.add (PatrolAction::lookRightSlow);
                    candidates.add (PatrolAction::moveRightFast);
                }
                if (! nearLeft)
                {
                    candidates.add (PatrolAction::lookLeftSlow);
                    candidates.add (PatrolAction::moveLeftFast);
                }
            }
            else
            {
                candidates.add (PatrolAction::lookRightSlow);
                candidates.add (PatrolAction::lookLeftSlow);
            }
        }
        else if (petGroundAnchorX <= playCenterX)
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
            if (dir.getFileName().equalsIgnoreCase (savedRoleName.trim()))
            {
                if (loadRoleFramesFromDirectory (dir, mirrorRoot, animFrames, animFramesRight, availableAnimIds))
                {
                    roleName = dir.getFileName();
                    refreshStableRoleTopInset();
                    currentAnimId = 1;
                    currentFrameIdx = 0;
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
   #if defined(Y2K_PETJAM_INTEGRATED)
    st.setProperty ("petIdentity", petIdentity_, nullptr);
    st.setProperty ("petStored", stored_, nullptr);
    // The species is selected before the shell opens, so roleName alone
    // cannot tell a saved egg from a fully hatched pet of that species.
    if (isInEggPhase())
    {
        st.setProperty ("eggPhase", motionMode == MotionMode::egg ? 1 : 2, nullptr);
        st.setProperty ("eggStyleId", eggStyleId, nullptr);
        st.setProperty ("eggFrame", currentFrameIdx, nullptr);
        st.setProperty ("eggFrameTime", frameAccumSec, nullptr);
    }
   #endif
    st.setProperty ("intimacySchemaVersion",    2, nullptr);
    st.setProperty ("intimacyPoints",           intimacyPoints_, nullptr);
    st.setProperty ("intimacyLevel",            getIntimacyLevel(), nullptr);
    st.setProperty ("companionSeconds",         companionSeconds_, nullptr);
    st.setProperty ("musicCompanionSeconds",    musicCompanionSeconds_, nullptr);
    st.setProperty ("companionBondProgressSec", companionBondProgressSec_, nullptr);
    st.setProperty ("dailyBondDay",             dailyBondDay_, nullptr);
    st.setProperty ("dailyPatBondEarned",       dailyPatBondEarned_, nullptr);
    st.setProperty ("dailyFeedBondEarned",      dailyFeedBondEarned_, nullptr);
    st.setProperty ("dailyBeatCatchBondEarned", dailyBeatCatchBondEarned_, nullptr);
    st.setProperty ("desktopScale",             desktopScale_, nullptr);
    st.setProperty ("audioReactionMode",        (int) audioReactionMode_, nullptr);
    st.setProperty ("taskbarClickThrough",      taskbarClickThrough_, nullptr);
    st.setProperty ("stayPutMode",              stayPutMode_, nullptr);
    st.setProperty ("autoHideOnFullscreen",     autoHideOnFullscreen_, nullptr);
    st.setProperty ("hatchOnboardingDone",      hatchOnboardingDone_, nullptr);
    st.setProperty ("tasteTotalMusicSec",       tasteTotalMusicSec_, nullptr);
    st.setProperty ("tasteBassSec",             tasteBassSec_, nullptr);
    st.setProperty ("tasteHighSec",             tasteHighSec_, nullptr);
    st.setProperty ("tasteLateNightSec",        tasteLateNightSec_, nullptr);
    st.setProperty ("tasteLoudMixSec",          tasteLoudMixSec_, nullptr);
    if (favoriteTrackTitle_.isNotEmpty())
    {
        st.setProperty ("favoriteTrackTitle",   favoriteTrackTitle_.substring (0, 48), nullptr);
        st.setProperty ("favoriteTrackCount",   favoriteTrackCount_, nullptr);
    }
    if (roleName.isNotEmpty())
        st.setProperty ("roleName", roleName, nullptr);
    st.setProperty ("hunger", (double) hunger, nullptr);
    st.setProperty ("health", (double) health, nullptr);
    const auto dexTree = y2k::petdex::DexStore::getInstance().toValueTree();
    if (dexTree.isValid() && dexTree.getNumChildren() > 0)
        st.appendChild (dexTree, nullptr);
    return st;
}

void VirtuPetModule::restoreModuleSpecificState (const juce::ValueTree& state)
{
    if (! state.isValid())
    {
        intimacyPoints_ = 0;
        companionSeconds_ = 0.0;
        musicCompanionSeconds_ = 0.0;
        companionBondProgressSec_ = 0.0;
        dailyBondDay_ = getCurrentLocalYyyymmdd();
        dailyPatBondEarned_ = 0;
        dailyFeedBondEarned_ = 0;
        patBondCooldownSec_ = 0.0;
        patCapHintShownToday_ = false;
        hiddenInTray_ = false;
        repaintSelfAndParent (getHudBounds());
        return;
    }

    const int schemaVer = (int) state.getProperty ("intimacySchemaVersion", 1);
    int restoredPts = 0;
    if (schemaVer >= 2)
    {
        if (state.hasProperty ("intimacyPoints"))
            restoredPts = juce::jlimit (0, 9999, (int) state.getProperty ("intimacyPoints", 0));
        else if (state.hasProperty ("intimacyLevel"))
            restoredPts = getIntimacyThresholdForLevel ((int) state.getProperty ("intimacyLevel", 1));
    }
    else
    {
        // 兼容 v3.7.0 旧存档（原 0..45 曲线）：按原等级无损映射到新版陪伴时长曲线，不让老玩家掉级
        static constexpr int kLegacyThresholds[9] = { 0, 2, 5, 9, 14, 20, 27, 35, 45 };
        int legacyLvl = 1;
        if (state.hasProperty ("intimacyPoints"))
        {
            const int oldPts = juce::jlimit (0, 9999, (int) state.getProperty ("intimacyPoints", 0));
            for (int i = 8; i >= 0; --i)
            {
                if (oldPts >= kLegacyThresholds[i])
                {
                    legacyLvl = i + 1;
                    break;
                }
            }
        }
        else if (state.hasProperty ("intimacyLevel"))
        {
            legacyLvl = juce::jlimit (1, 9, (int) state.getProperty ("intimacyLevel", 1));
        }
        restoredPts = getIntimacyThresholdForLevel (legacyLvl);
    }

    companionSeconds_         = juce::jmax (0.0, (double) state.getProperty ("companionSeconds", 0.0));
    musicCompanionSeconds_    = juce::jmax (0.0, (double) state.getProperty ("musicCompanionSeconds", 0.0));
    companionBondProgressSec_ = juce::jlimit (0.0, kCompanionSecPerBondPoint * 2.0,
                                              (double) state.getProperty ("companionBondProgressSec", 0.0));
    dailyBondDay_             = (int) state.getProperty ("dailyBondDay", getCurrentLocalYyyymmdd());
    dailyPatBondEarned_       = juce::jlimit (0, kDailyPatBondCap,  (int) state.getProperty ("dailyPatBondEarned", 0));
    dailyFeedBondEarned_      = juce::jlimit (0, kDailyFeedBondCap, (int) state.getProperty ("dailyFeedBondEarned", 0));
    dailyBeatCatchBondEarned_ = juce::jlimit (0, kDailyBeatCatchBondCap, (int) state.getProperty ("dailyBeatCatchBondEarned", 0));
    tasteTotalMusicSec_       = juce::jmax (0.0, (double) state.getProperty ("tasteTotalMusicSec", 0.0));
    tasteBassSec_             = juce::jmax (0.0, (double) state.getProperty ("tasteBassSec", 0.0));
    tasteHighSec_             = juce::jmax (0.0, (double) state.getProperty ("tasteHighSec", 0.0));
    tasteLateNightSec_        = juce::jmax (0.0, (double) state.getProperty ("tasteLateNightSec", 0.0));
    tasteLoudMixSec_          = juce::jmax (0.0, (double) state.getProperty ("tasteLoudMixSec", 0.0));
    favoriteTrackTitle_       = state.getProperty ("favoriteTrackTitle").toString().substring (0, 48);
    favoriteTrackCount_       = juce::jmax (0, (int) state.getProperty ("favoriteTrackCount", 0));
    if (const auto dexChild = state.getChildWithName ("dex"); dexChild.isValid())
        y2k::petdex::DexStore::getInstance().mergeFromValueTree (dexChild, false);
    patBondCooldownSec_       = 0.0;
    patCapHintShownToday_     = false;
    ensureDailyBondDayCurrent();

    if (state.hasProperty ("desktopScale"))
    {
        desktopScale_ = juce::jlimit (1, 4, (int) state.getProperty ("desktopScale", 1));
        desktopScaleExplicit_ = true;
        const auto sz = computeStageSizeForScale (desktopScale_);
        setDefaultSize (sz.x, sz.y);
    }

    if (state.hasProperty ("audioReactionMode"))
    {
        const int modeInt = juce::jlimit (0, 2, (int) state.getProperty ("audioReactionMode", 0));
        audioReactionMode_ = static_cast<AudioReactionMode> (modeInt);
    }

    if (state.hasProperty ("taskbarClickThrough"))
    {
        const bool wantClickThrough = (bool) state.getProperty ("taskbarClickThrough", false);
        taskbarClickThrough_ = wantClickThrough && ! isRunningInsideDawPluginHost();
    }

    if (state.hasProperty ("stayPutMode"))
        stayPutMode_ = (bool) state.getProperty ("stayPutMode", false);

    if (state.hasProperty ("autoHideOnFullscreen"))
        autoHideOnFullscreen_ = (bool) state.getProperty ("autoHideOnFullscreen", true);

    // Legacy saves could strand an individual pet in the tray on startup.
    // Window visibility now belongs to the running desktop session only.
    hiddenInTray_ = false;

    if (state.hasProperty ("hatchOnboardingDone"))
        hatchOnboardingDone_ = (bool) state.getProperty ("hatchOnboardingDone", false);

    if (state.hasProperty ("roleName"))
    {
        const auto stRole = state.getProperty ("roleName").toString();
        const float stHng = (float) (double) state.getProperty ("hunger", (double) hunger);
        const float stHp  = (float) (double) state.getProperty ("health", (double) health);
        if (stRole.trim().isNotEmpty() && (! stRole.trim().equalsIgnoreCase (roleName) || isInEggPhase()))
        {
            restorePersistentState (stRole, stHng, stHp);
        }
        else
        {
            if (state.hasProperty ("hunger"))
                hunger = juce::jlimit (0.0f, 100.0f, stHng);
            if (state.hasProperty ("health"))
                health = juce::jlimit (0.0f, 100.0f, stHp);
        }
    }
    else
    {
        if (state.hasProperty ("hunger"))
            hunger = juce::jlimit (0.0f, 100.0f, (float) (double) state.getProperty ("hunger", (double) hunger));
        if (state.hasProperty ("health"))
            health = juce::jlimit (0.0f, 100.0f, (float) (double) state.getProperty ("health", (double) health));
    }

   #if defined(Y2K_PETJAM_INTEGRATED)
    const auto savedId = state.getProperty ("petIdentity").toString().trim();
    if (savedId.length() == 32 && savedId.containsOnly ("0123456789abcdefABCDEF")
        && ! juce::Uuid (savedId).isNull())
        petIdentity_ = savedId.toLowerCase();

    const auto phase = (int) state.getProperty ("eggPhase", 0);
    if ((phase == 1 || phase == 2)
        && loadRandomEggFrames (eggFrames, eggStyleId, (int) state.getProperty ("eggStyleId", 0)))
    {
        motionMode = phase == 1 ? MotionMode::egg : MotionMode::hatching;
        currentFrameIdx = phase == 1 ? 0 : juce::jlimit (0, 3, (int) state.getProperty ("eggFrame", 0));
        frameAccumSec = juce::jlimit (0.f, .999999f, (float) state.getProperty ("eggFrameTime", 0.0));
        hasPetPosition = false;
        desktopFalling_ = false;
    }
    setPetStored ((bool) state.getProperty ("petStored", false));
   #endif
    intimacyPoints_ = restoredPts;
    if (! isInEggPhase() && roleName.isNotEmpty())
        syncCurrentPetToDex();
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
            if (toiletTicksRemaining > 0)
            {
                --toiletTicksRemaining;
                // #5 如厕结束瞬间在脚边掉出一坨经典 1 FPS 冒热气像素便便，点击即可水波冲走！
                if (toiletTicksRemaining == 0)
                    spawnPixelPoopNow();
            }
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
            if (desktopFalling_)
            {
                petPos.y = floorY;
                break;
            }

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
            if (! isDesktopMovementPaused() && ! stayPutMode_)
            {
                bool hitDesktopEdge = false;
                if (tryShiftDesktopWindowX (eatingMoveDir * eatingSpeedByHealth * (float) juce::jmax (1, getPetSpriteScale()) * 0.65f, hitDesktopEdge))
                {
                    const float midX = (float) getWidth() * 0.5f;
                    petGroundAnchorX = petGroundAnchorX * 0.85f + midX * 0.15f;
                    if (hitDesktopEdge)
                    {
                        eatingMoveDir = -eatingMoveDir;
                        eatingMirrorX = (eatingMoveDir > 0.0f);
                    }
                }
                else
                {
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
                }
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
    const float minPlayY = juce::jmin ((float) playArea.getY(), floorY);
    petPos.x = juce::jlimit (minX, maxX, petGroundAnchorX - halfW);
    petPos.y = juce::jlimit (minPlayY, floorY, petPos.y);
   #if defined(Y2K_PETJAM_INTEGRATED)
    if (jamAnchored_ && ! petJamUsesNativeAction())
    {
        petGroundAnchorX = (float) (getWidth() / 2);
        petPos = { petGroundAnchorX - (float) (sz.x / 2), floorY };
    }
   #endif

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
    return getFloatingHudPillBounds();
}

juce::Rectangle<int> VirtuPetModule::getPetBodyHitBounds() const
{
    const auto frame = getCurrentFrame();
    const auto sz = frame.isNull()
                        ? juce::Point<int> { 40 * getPetSpriteScale(), 40 * getPetSpriteScale() }
                        : getScaledFrameSize (frame);
    const int headInsetPx = frame.isNull() ? 0 : getStableVisualTopInsetPx();
    const int px = (int) std::floor (petPos.x);
    const int py = (int) std::floor (petPos.y + beatBounceOffsetY_) + headInsetPx;
    const int bodyH = juce::jmax (16, sz.y - headInsetPx);
    return juce::Rectangle<int> (px, py, sz.x, bodyH).expanded (8, 8).getIntersection (getLocalBounds());
}

VirtuPetModule::HoverPillLayout VirtuPetModule::computeHoverPillLayout() const
{
    HoverPillLayout out;
    if (getWidth() < 80 || getHeight() < 64)
        return out;

    const auto frame = getCurrentFrame();
    const auto sz = frame.isNull()
                        ? juce::Point<int> { 40 * getPetSpriteScale(), 40 * getPetSpriteScale() }
                        : getScaledFrameSize (frame);
    const int headInsetPx = frame.isNull() ? 0 : getStableVisualTopInsetPx();

    constexpr int outerMarginY = 4;
    const int baseMaxPillW = juce::jmax (64, getWidth() - 8);
    const int maxPillH = juce::jmax (44, getHeight() - outerMarginY * 2);

    const bool hasTrick    = (! isInEggPhase() && getIntimacyLevel() >= 3);
    const bool hasMinimise = hasMinimiseButton();

    // 1. Evaluate 1-button-row layout inside exact safe rounded/beveled insets for current skin.
    const auto skin = PinkXP::getCurrentSkin();
    const int baseSingleRowH = (skin == PinkXP::SkinId::flipPhone) ? 48
                             : (skin == PinkXP::SkinId::airPop || skin == PinkXP::SkinId::purikura) ? 46
                             : 44;
    const auto singleProbeInsets = y2k::petui::computeSafeContentInsets ({ 0, 0, baseMaxPillW, baseSingleRowH }, true);
    const int singleRowH = juce::jlimit (44, 48, juce::jmax (baseSingleRowH, singleProbeInsets.top + singleProbeInsets.bottom + 35));
    const auto singleInsets = y2k::petui::computeSafeContentInsets ({ 0, 0, baseMaxPillW, singleRowH }, true);

    const int preferredInnerW = hasMinimise ? 192 : 172;
    const int preferredPillW  = preferredInnerW + singleInsets.left + singleInsets.right;
    // On large-radius skins (e.g. Flip Phone at 208px wide), allow 2px outer X margin so
    // the full button row ("FEED" + "♪ Trick" + "1x" + "-" + "...") fits with zero label clip.
    const int outerMarginX = (preferredPillW > baseMaxPillW && singleInsets.left >= 10 && getWidth() >= 180) ? 2 : 4;
    const int maxPillW = juce::jmax (64, getWidth() - outerMarginX * 2);
    const int pillW = juce::jlimit (juce::jmin (80, maxPillW), maxPillW, preferredPillW);

    const int singleInnerW = juce::jmax (24, pillW - singleInsets.left - singleInsets.right);
    const int minRightClusterW = 18 + (hasMinimise ? (18 + 2) : 0) + 24 + 2;
    const int minSingleInnerW  = 36 + (hasTrick ? (28 + 2) : 0) + minRightClusterW;

    const bool shouldWrap = (singleInnerW < minSingleInnerW) && (maxPillH >= 64);

    y2k::petui::SurfaceInsets activeInsets = singleInsets;
    int pillH = singleRowH;
    if (shouldWrap)
    {
        out.wrappedTwoButtonRows = true;
        const auto wrapProbe = y2k::petui::computeSafeContentInsets ({ 0, 0, pillW, 66 }, false);
        pillH = juce::jmin (maxPillH, wrapProbe.top + wrapProbe.bottom + 14 + 3 + 18 + 3 + 18);
        activeInsets = y2k::petui::computeSafeContentInsets ({ 0, 0, pillW, pillH }, false);
    }
    else
    {
        pillH = juce::jmin (maxPillH, singleRowH);
        activeInsets = y2k::petui::computeSafeContentInsets ({ 0, 0, pillW, pillH }, true);
    }

    const int cx = hasPetPosition ? ((int) std::floor (petPos.x) + sz.x / 2) : (getWidth() / 2);
    // 垂直锚定到精灵真实头顶（跳过 PNG 顶部透明空白），并稳态贴地不随 Kick 抖动
    const int stableVisualHeadTop = (int) std::floor (getStageFloorYForHeight (sz.y)) + headInsetPx;
    const int px = juce::jlimit (outerMarginX, juce::jmax (outerMarginX, getWidth() - pillW - outerMarginX), cx - pillW / 2);
    const int py = juce::jlimit (outerMarginY, juce::jmax (outerMarginY, getHeight() - pillH - outerMarginY), stableVisualHeadTop - pillH - 6);

    out.pillBounds = { px, py, pillW, pillH };
   #if defined(Y2K_PETJAM_INTEGRATED)
    if (hasPinnedHud()) out.pillBounds.setPosition (pinnedHud_->origin());
   #endif
    out.innerBounds = out.pillBounds
                          .withTrimmedLeft (activeInsets.left)
                          .withTrimmedRight (activeInsets.right)
                          .withTrimmedTop (activeInsets.top)
                          .withTrimmedBottom (activeInsets.bottom);

    if (out.innerBounds.getWidth() < 24 || out.innerBounds.getHeight() < 24)
        return out;

    auto rem = out.innerBounds;
    int topRowH = juce::jmin (out.wrappedTwoButtonRows ? 14 : 15, juce::jmax (10, rem.getHeight() / 3));
   #if defined(Y2K_PETJAM_INTEGRATED)
    if (hasShopControls()) topRowH = juce::jlimit (topRowH, 16, rem.getHeight() - (out.wrappedTwoButtonRows ? 35 : 19));
   #endif
    out.topRow = rem.removeFromTop (topRowH);
    rem.removeFromTop (juce::jmin (3, juce::jmax (1, rem.getHeight() - 14)));

    // Top row: HNG/HP bars + Lv.X intimacy badge
    {
        auto topSlice = out.topRow;
        const int maxBadgeW = juce::jmax (24, topSlice.getWidth() / 2);
        const int badgeW = juce::jmin (42, maxBadgeW);
        out.intimacyBadge = topSlice.removeFromRight (juce::jmin (badgeW, topSlice.getWidth()));
       #if defined(Y2K_PETJAM_INTEGRATED)
        if (hasShopControls() && onPetPinballOpen && topSlice.getWidth() >= 76)
        {
            topSlice.removeFromRight (3);
            out.pinballBtn = topSlice.removeFromRight (juce::jmin (56, topSlice.getWidth() - 25));
        }
       #endif
        if (topSlice.getWidth() > 20)
            out.barsArea = topSlice.withTrimmedRight (3);
    }

    if (! out.wrappedTwoButtonRows)
    {
        auto botRow = rem;
        const int totalW = botRow.getWidth();
        const int gap = ((hasTrick && hasMinimise) ? (totalW >= 186) : (totalW >= 150)) ? 3 : 2;
        int menuW        = 18;
        int minimiseBtnW = hasMinimise ? 18 : 0;
        int scaleW       = 24;

        // Ultra-compact guard if maxPillH prevented wrapping
        const int rightNeed = menuW + (hasMinimise ? (minimiseBtnW + gap) : 0) + scaleW + gap;
        if (rightNeed + 24 > totalW)
        {
            const float ratio = (float) juce::jmax (36, totalW - 24) / (float) juce::jmax (1, rightNeed);
            menuW        = juce::jmax (12, (int) std::floor ((float) menuW        * ratio));
            minimiseBtnW = hasMinimise ? juce::jmax (12, (int) std::floor ((float) minimiseBtnW * ratio)) : 0;
            scaleW       = juce::jmax (16, (int) std::floor ((float) scaleW       * ratio));
        }

        auto rightCut = botRow;
        out.menuBtn = rightCut.removeFromRight (juce::jmin (menuW, rightCut.getWidth()));
        rightCut.removeFromRight (juce::jmin (gap, rightCut.getWidth()));
        if (hasMinimise)
        {
            out.minimiseBtn = rightCut.removeFromRight (juce::jmin (minimiseBtnW, rightCut.getWidth()));
            rightCut.removeFromRight (juce::jmin (gap, rightCut.getWidth()));
        }
        out.scaleBtn = rightCut.removeFromRight (juce::jmin (scaleW, rightCut.getWidth()));
        rightCut.removeFromRight (juce::jmin (gap, rightCut.getWidth()));

        const int leftAvail = rightCut.getWidth();
        if (hasTrick && leftAvail >= 52)
        {
            // "♪ Trick" is wider than "FEED"; bias split ~45/55 when tight so "♪ TRICK" never clips.
            const int feedW = (leftAvail >= 114)
                                  ? juce::jmax (24, (leftAvail - gap) / 2)
                                  : juce::jlimit (24, juce::jmax (24, leftAvail - gap - 26),
                                                  (leftAvail - gap) * 45 / 100);
            const int trickW = leftAvail - feedW - gap;
            out.feedBtn  = { rightCut.getX(), rightCut.getY(), feedW, rightCut.getHeight() };
            out.trickBtn = { out.feedBtn.getRight() + gap, rightCut.getY(), trickW, rightCut.getHeight() };
        }
        else if (leftAvail >= 14)
        {
            out.feedBtn = rightCut;
        }
    }
    else
    {
        // Wrapped 2-button-row layout for narrow/compact VirtuPet sizes:
        //   Row 1: FEED (+ Trick when unlocked)
        //   Row 2: Scale (1x..4x) + Minimise (optional) + Menu (...)
        const int rowGap = 2;
        const int rowH = juce::jmax (12, (rem.getHeight() - rowGap) / 2);
        auto actionRow = rem.removeFromTop (rowH);
        rem.removeFromTop (juce::jmin (rowGap, rem.getHeight()));
        auto utilRow = rem;

        const int gap = 2;
        if (hasTrick && actionRow.getWidth() >= 52)
        {
            const int feedW = (actionRow.getWidth() - gap) / 2;
            const int trickW = actionRow.getWidth() - feedW - gap;
            out.feedBtn  = { actionRow.getX(), actionRow.getY(), feedW, actionRow.getHeight() };
            out.trickBtn = { out.feedBtn.getRight() + gap, actionRow.getY(), trickW, actionRow.getHeight() };
        }
        else if (! actionRow.isEmpty())
        {
            out.feedBtn = actionRow;
        }

        const int uw = utilRow.getWidth();
        int menuW        = 18;
        int minimiseBtnW = hasMinimise ? 18 : 0;
        int scaleW       = 24;
        const int numGaps = hasMinimise ? 2 : 1;
        const int sumNeed = scaleW + minimiseBtnW + menuW + numGaps * gap;
        if (sumNeed > uw && uw > 0)
        {
            const int availBtns = juce::jmax (12, uw - numGaps * gap);
            const float ratio = (float) availBtns / (float) juce::jmax (1, scaleW + minimiseBtnW + menuW);
            menuW        = juce::jmax (10, (int) std::floor ((float) menuW        * ratio));
            minimiseBtnW = hasMinimise ? juce::jmax (10, (int) std::floor ((float) minimiseBtnW * ratio)) : 0;
            scaleW       = juce::jmax (12, availBtns - menuW - minimiseBtnW);
        }
        const int totalUsed = scaleW + (hasMinimise ? (minimiseBtnW + gap) : 0) + menuW + gap;
        int ux = utilRow.getX() + juce::jmax (0, (uw - totalUsed) / 2);
        out.scaleBtn = { ux, utilRow.getY(), juce::jmin (scaleW, utilRow.getRight() - ux), utilRow.getHeight() };
        ux = out.scaleBtn.getRight() + gap;
        if (hasMinimise)
        {
            out.minimiseBtn = { ux, utilRow.getY(), juce::jmin (minimiseBtnW, utilRow.getRight() - ux), utilRow.getHeight() };
            ux = out.minimiseBtn.getRight() + gap;
        }
        out.menuBtn = { ux, utilRow.getY(), juce::jmin (menuW, utilRow.getRight() - ux), utilRow.getHeight() };
    }

   #if defined(Y2K_PETJAM_INTEGRATED)
    if (hasShopControls() && out.feedBtn.getWidth() >= 76)
    {
        out.shopBtn = out.feedBtn.removeFromRight (juce::jmin (66, out.feedBtn.getWidth() - 34));
        out.feedBtn.removeFromRight (3);
    }
   #endif
    return out;
}

juce::Rectangle<int> VirtuPetModule::computeSpeechBubbleBounds() const
{
    const auto frame = getCurrentFrame();
    if (frame.isNull())
        return {};

    const bool hasInteractiveSpeech = (interactiveBubbleTicks > 0 && interactiveBubbleText.isNotEmpty());
    const bool hasIdleSpeech = (! focused
                                && ! hasInteractiveSpeech
                                && motionMode == MotionMode::patrol
                                && showSpeechBubble
                                && currentSpeechText.isNotEmpty());
    if (! hasInteractiveSpeech && ! hasIdleSpeech)
        return {};

    const auto sz = getScaledFrameSize (frame);
    const float stageFloorYf = getStageFloorYForHeight (sz.y);
    const int wobbleDx = (eggWobbleTicks > 0) ? (((eggWobbleTicks / 2) % 2 == 0) ? -2 : 2) : 0;
    const int wobbleDy = (eggWobbleTicks > 6) ? -2 : 0;
    const int clipDx   = (clipAlertTicks_ > 0) ? (int) std::round (clipShakeOffsetX_) : 0;
    const int beatDy   = (int) std::round (beatBounceOffsetY_);
    const int drawX = (int) std::floor (petPos.x) + wobbleDx + clipDx;
    const int drawY = (int) std::floor (petPos.y) + wobbleDy + beatDy;
    const int drawW = sz.x;

    const juce::String shownSpeech = hasInteractiveSpeech ? interactiveBubbleText
                                                          : y2k::tr (currentSpeechText);
    const auto bubbleFont = PinkXP::getFont (8.5f, interactiveBubbleIsClipAlert_ ? juce::Font::bold : juce::Font::plain);
    const auto bubbleSafe = y2k::petui::computeSafeContentInsets ({ 0, 0, juce::jmax (36, getWidth() - 6), 24 }, false);
    const int bubblePaddingX = juce::jmax (6, bubbleSafe.left);
    const int bubblePaddingY = juce::jmax (3, juce::jmin (5, bubbleSafe.top));
    const int bubbleMinW = juce::jmax (36, bubblePaddingX * 2 + 16);
    const int bubbleMaxW = juce::jmax (bubbleMinW, getWidth() - 6);
    const int maxTextW = juce::jmax (16, bubbleMaxW - bubblePaddingX * 2);
    const int singleLineW = juce::jmax (16, (int) std::ceil (PinkXP::SymbolGlyphs::getTextWidth (shownSpeech, bubbleFont)) + 2);
    const int textW = juce::jlimit (16, maxTextW, singleLineW);

    juce::AttributedString bubbleText;
    bubbleText.setJustification (juce::Justification::centred);
    bubbleText.setWordWrap (juce::AttributedString::WordWrap::byWord);
    PinkXP::SymbolGlyphs::appendRuns (bubbleText, shownSpeech, bubbleFont, PinkXP::ink);

    juce::TextLayout textLayout;
    textLayout.createLayout (bubbleText, (float) textW);

    const int textH = juce::jmax ((int) std::ceil (bubbleFont.getHeight()), (int) std::ceil (textLayout.getHeight()));
    const int bubbleW = juce::jlimit (bubbleMinW, bubbleMaxW, textW + bubblePaddingX * 2);
    const int bubbleH = juce::jmax (14, textH + bubblePaddingY * 2);

    const auto pillRc = focused ? getFloatingHudPillBounds() : juce::Rectangle<int>{};
    const int headInsetPx = getStableVisualTopInsetPx();
    const int visualHeadTopY = drawY + headInsetPx;
    const int stableVisualHeadTopY = (int) std::floor (stageFloorYf) + headInsetPx;
    const int anchorTopY = (! pillRc.isEmpty())
                               ? pillRc.getY()
                               : juce::jmin (visualHeadTopY, stableVisualHeadTopY);
    auto bubble = juce::Rectangle<int> (drawX + drawW / 2 - bubbleW / 2,
                                        anchorTopY - bubbleH - 4,
                                        bubbleW,
                                        bubbleH);
    bubble = bubble.withX (juce::jlimit (2, juce::jmax (2, getWidth() - bubble.getWidth() - 2), bubble.getX()));
    bubble = bubble.withY (juce::jlimit (2, juce::jmax (2, getHeight() - bubble.getHeight() - 2), bubble.getY()));
   #if defined(Y2K_PETJAM_INTEGRATED)
    bubble = fitRoomSpeech (bubble, drawX, drawY, drawW);
   #endif
    return bubble;
}

juce::Rectangle<int> VirtuPetModule::getFloatingHudPillBounds() const
{
    return computeHoverPillLayout().pillBounds;
}

juce::Rectangle<int> VirtuPetModule::getHoverHudBridgeBounds() const
{
   #if defined(Y2K_PETJAM_INTEGRATED)
    if (hasPinnedHud()) return {};
   #endif
    if (! focused)
        return {};
    const auto pill = getFloatingHudPillBounds();
    const auto body = getPetBodyHitBounds();
    if (pill.isEmpty() || body.isEmpty())
        return {};

    // Start strictly at pill.getBottom() so the invisible 1/255 alpha hover bridge
    // NEVER paints over the bottom rounded corners of pillRc.
    const int topY = pill.getBottom();
    const int botY = juce::jmax (topY + 4, body.getY() + 12);
    const int leftX  = juce::jmin (pill.getX(), body.getX());
    const int rightX = juce::jmax (pill.getRight(), body.getRight());
    return juce::Rectangle<int> (leftX, topY, juce::jmax (1, rightX - leftX), juce::jmax (1, botY - topY))
        .getIntersection (getLocalBounds());
}

juce::Rectangle<int> VirtuPetModule::getDeleteButtonBounds() const
{
    return {};
}

juce::Rectangle<int> VirtuPetModule::getIntimacyBadgeBounds() const
{
    if (! focused)
        return {};
    return computeHoverPillLayout().intimacyBadge;
}

juce::Rectangle<int> VirtuPetModule::getFeedButtonBounds() const
{
    if (! focused)
        return {};
    return computeHoverPillLayout().feedBtn;
}

juce::Rectangle<int> VirtuPetModule::getTrickButtonBounds() const
{
    if (! focused || isInEggPhase() || getIntimacyLevel() < 3)
        return {};
    return computeHoverPillLayout().trickBtn;
}

juce::Rectangle<int> VirtuPetModule::getScaleButtonBounds() const
{
    if (! focused)
        return {};
    return computeHoverPillLayout().scaleBtn;
}

juce::Rectangle<int> VirtuPetModule::getMinimiseButtonBounds() const
{
    if (! focused || ! hasMinimiseButton())
        return {};
    return computeHoverPillLayout().minimiseBtn;
}

juce::Rectangle<int> VirtuPetModule::getMenuButtonBounds() const
{
    if (! focused)
        return {};
    return computeHoverPillLayout().menuBtn;
}

void VirtuPetModule::showContextPopupMenu (juce::Point<int> localPos)
{
    juce::PopupMenu menu;
    // Bug #1 修复：显式继承 PinkXPLookAndFeel（避免 JUCE 回退默认深灰原生菜单样式）
    menu.setLookAndFeel (&getLookAndFeel());

    if (onPopulateBackdropMenu)
        onPopulateBackdropMenu (menu);

    juce::String header = y2k::tr ("VirtuPet");
    if (roleName.isNotEmpty() && ! isInEggPhase())
    {
        header << juce::String::fromUTF8 (" \xc2\xb7 ")
               << y2k::tr (roleName)
               << " (Lv." << juce::String (getIntimacyLevel())
               << " " << getIntimacyTierTitle() << ")";
    }
    menu.addSectionHeader (header);

   #if defined(Y2K_PETJAM_INTEGRATED)
    if (hasShopControls())
    {
        if (onPetPinballOpen) menu.addItem (1202, juce::String::fromUTF8 ("弹珠台"));
        if (onRoomSpeechChange)
            menu.addItem (1203, y2k::i18n::getCurrentLanguageCode().startsWithIgnoreCase ("zh")
                                ? juce::String::fromUTF8 ("房间对话气泡") : juce::String ("Room speech bubbles"),
                          true, roomSpeechEnabled);
        menu.addItem (1201, juce::String::fromUTF8 ("商店 / 换装    ") + juce::String (jamCoins_)
                             + juce::String::fromUTF8 (" 金币"));
        menu.addSeparator();
    }
   #endif

    if (! isInEggPhase())
    {
        const auto personaTitle = getMusicTastePersonaTitle();
        if (personaTitle.isNotEmpty())
            menu.addItem (99, y2k::trf ("Music Taste: {0}", personaTitle), false, false);
    }

    // ---- 第一段：高频日常互动 ----
    if (needsMedicineCapsule())
        menu.addItem (5, y2k::tr ("Give Pixel Capsule (+HP Cure)"));
    if (! activePoops_.empty())
        menu.addItem (6, y2k::tr ("Flush Pixel Poop"));
    menu.addItem (1, y2k::tr ("Feed Pet"));
    if (! isInEggPhase())
        menu.addItem (7, snackBaitActive_
                             ? y2k::tr ("Cancel Snack Tease")
                             : y2k::tr ("Tease with Snack (Move Mouse, Click to Drop)"));

    if (! isInEggPhase())
    {
        juce::PopupMenu playMenu;
        playMenu.setLookAndFeel (&getLookAndFeel());
        playMenu.addItem (41, y2k::tr ("Toss Pixel Bouncy Ball"),
                          true, activeToyKind_ == DesktopToyKind::bouncyBall);
        playMenu.addItem (42, y2k::tr ("Drop Mini Cassette Tape"),
                          true, activeToyKind_ == DesktopToyKind::miniCassette);
        if (activeToyKind_ != DesktopToyKind::none)
            playMenu.addItem (43, y2k::tr ("Put Toy Away"));
        playMenu.addSeparator();
        playMenu.addItem (44, y2k::tr (juce::String::fromUTF8 ("Mini-Game: Beat Catch \xe2\x99\xaa")));
        menu.addSubMenu (y2k::tr ("Toys & Mini-Games"), playMenu);
    }

    if (! isInEggPhase() && getIntimacyLevel() >= 3)
        menu.addItem (4, y2k::tr (juce::String::fromUTF8 ("Perform Bond Trick \xe2\x99\xaa")));

    // ---- 第二段：档案与 20 种图鉴 ----
    menu.addSeparator();
    menu.addItem (51, y2k::tr ("Pet Profile & Stats..."));
    menu.addItem (50, y2k::trf ("Pixel Dex ({0}/{1})...",
                                juce::String (getUnlockedDexCount()),
                                juce::String (kTotalDexSpecies)));

    // ---- 第三段：桌宠设置二级子菜单（低频设置统一收纳，右键一级清爽一半）----
    {
        juce::PopupMenu settingsMenu;
        settingsMenu.setLookAndFeel (&getLookAndFeel());

        juce::PopupMenu sizeMenu;
        sizeMenu.setLookAndFeel (&getLookAndFeel());
        sizeMenu.addItem (11, y2k::tr ("1x Mini (40px)"),     true, desktopScale_ == 1);
        sizeMenu.addItem (12, y2k::tr ("2x Standard (80px)"), true, desktopScale_ == 2);
        sizeMenu.addItem (13, y2k::tr ("3x Large (120px)"),   true, desktopScale_ == 3);
        sizeMenu.addItem (14, y2k::tr ("4x Giant (160px)"),   true, desktopScale_ == 4);
        settingsMenu.addSubMenu (y2k::tr ("Pet Size"), sizeMenu);

        juce::PopupMenu audioMenu;
        audioMenu.setLookAndFeel (&getLookAndFeel());
        audioMenu.addItem (21, y2k::tr ("Full Beat Dance (Kick + Drop + Clip)"), true,
                           !isThemeExclusive() && audioReactionMode_ == AudioReactionMode::fullBeatDance);
        audioMenu.addItem (22, y2k::tr ("Gentle Listening"), true,
                           !isThemeExclusive() && audioReactionMode_ == AudioReactionMode::gentleListening);
        audioMenu.addItem (23, y2k::tr ("Silent Companion"), true,
                           !isThemeExclusive() && audioReactionMode_ == AudioReactionMode::silentCompanion);
        audioMenu.addItem (24, y2k::tr ("Theme exclusive"), true, isThemeExclusive());
        settingsMenu.addSubMenu (y2k::tr ("Audio Dance Mode"), audioMenu);
        addAccentMenu (settingsMenu);

        settingsMenu.addSeparator();
        settingsMenu.addItem (36, y2k::tr ("Toybox interaction"),         true, isToyInteractionEnabled());
        settingsMenu.addItem (33, y2k::tr ("Stay Here (Pause Wandering)"), true, stayPutMode_);
        settingsMenu.addItem (34, y2k::tr ("Auto-Hide on Fullscreen"),     true, autoHideOnFullscreen_);
        if (! isRunningInsideDawPluginHost() && isFloating())
            settingsMenu.addItem (31, y2k::tr ("Click-Through (Recall from Tray)"), true, taskbarClickThrough_);
        settingsMenu.addItem (32, y2k::tr ("Snap to Taskbar"));

        menu.addSubMenu (y2k::tr ("Pet Settings"), settingsMenu);
    }

   #if defined(_DEBUG) || (defined(JUCE_DEBUG) && JUCE_DEBUG) || (defined(Y2K_ENABLE_LOGGING) && Y2K_ENABLE_LOGGING)
    // 仅 Debug / RelWithDebInfo 开发构建可见的好感度测试工具（正式 Release / Steam 构建自动剔除）
    {
        juce::PopupMenu debugMenu;
        debugMenu.setLookAndFeel (&getLookAndFeel());
        const int curLv = getIntimacyLevel();
        for (int lv = 1; lv <= 9; ++lv)
        {
            const int pts = getIntimacyThresholdForLevel (lv);
            juce::String itemLabel = "Lv." + juce::String (lv) + " (" + juce::String (pts) + " pts)";
            if (lv == 3) itemLabel << " - Beat Dance";
            else if (lv == 5) itemLabel << " - Heart Zoomies";
            else if (lv == 7) itemLabel << " - Star Encore";
            else if (lv == 9) itemLabel << " - MAX Serenade";
            debugMenu.addItem (900 + lv, itemLabel, true, curLv == lv);
        }
        debugMenu.addSeparator();
        debugMenu.addItem (910, y2k::tr ("[Debug] Reset Daily Pat/Feed Quotas"));
        debugMenu.addItem (911, y2k::tr ("[Debug] +30m Music Companion (+12 pts)"));
        if (isInEggPhase())
            debugMenu.addItem (912, y2k::tr ("[Debug] Hatch Egg Immediately"));
        else
        {
            debugMenu.addItem (913, y2k::tr ("[Debug] Spawn Pixel Poop"));
            debugMenu.addItem (914, y2k::tr ("[Debug] Set Sick State (HP=35)"));
            debugMenu.addItem (915, y2k::tr ("[Debug] Trigger Anti-Phase Alert"));
            debugMenu.addItem (916, y2k::tr ("[Debug] Trigger Autonomous Platform Hop"));
        }
        menu.addSeparator();
        menu.addSubMenu (y2k::tr ("[Debug] Intimacy Tester"), debugMenu);
    }
   #endif

    const bool canMinimise = hasMinimiseButton();
    const bool canRemove = (bool) onCloseClicked;
    if (canMinimise || canRemove)
    {
        menu.addSeparator();
        if (canMinimise)
        {
           #if defined(Y2K_PETJAM_INTEGRATED)
            if (onPetStoreRequest)
                menu.addItem (35, y2k::i18n::getCurrentLanguageCode().startsWith ("zh")
                                     ? juce::String::fromUTF8 ("放回精灵仓") : juce::String ("Store this pet"));
            else
           #endif
                menu.addItem (35, y2k::tr ("Minimise Pet"));
        }
        if (canRemove)
            menu.addItem (3, y2k::tr ("Remove Pet..."));
    }

    const auto anchorScreenRect = localAreaToGlobal (juce::Rectangle<int> (localPos.x, localPos.y, 1, 1));
    juce::Component* menuTarget = this;
   #if defined(Y2K_PETJAM_INTEGRATED)
    if (roomSurface_) menuTarget = roomSurface_.getComponent();
   #endif
    auto opts = juce::PopupMenu::Options()
                    .withTargetComponent (menuTarget)
                    .withTargetScreenArea (anchorScreenRect);
    opts = PinkXP::withFullScreenMenuArea (opts, *menuTarget);

    popupMenuOpen_ = true;
    juce::Component::SafePointer<VirtuPetModule> safeThis (this);
    menu.showMenuAsync (opts, [safeThis, localPos, anchorScreenRect] (int result)
    {
        if (safeThis == nullptr)
            return;

        safeThis->popupMenuOpen_ = false;
        if (result <= 0)
            return;

       #if defined(Y2K_PETJAM_INTEGRATED)
        if (result == 1203 && safeThis->onRoomSpeechChange)
        {
            safeThis->roomSpeechEnabled = ! safeThis->roomSpeechEnabled;
            safeThis->onRoomSpeechChange();
            return;
        }
        if (result == 1202 && safeThis->hasShopControls())
        {
            if (auto open = safeThis->onPetPinballOpen) open();
            return;
        }
        if (result == 1201 && safeThis->hasShopControls())
        {
            if (auto open = safeThis->onPetShopOpen) open();
            return;
        }
       #endif

        if (result == 1)
            safeThis->triggerInteractiveFeedOrPat (localPos, true);
        else if (result == 3)
            safeThis->showConfirmOverlay();
        else if (result == 4)
            safeThis->triggerBondSignatureAction (true);
        else if (result == 5)
            safeThis->triggerMedicineCapsuleCure();
        else if (result == 6)
            safeThis->triggerPoopFlushWave();
        else if (result == 7)
        {
            if (safeThis->snackBaitActive_)
                safeThis->cancelSnackBaitTeaseMode();
            else
                safeThis->startSnackBaitTeaseMode();
        }
        else if (result >= 41 && result <= 44)
            safeThis->dispatchToysMiniGameMenuAction (result);
        else if (result == 50)
            safeThis->openPixelDexDialog (safeThis.getComponent(), anchorScreenRect);
        else if (result == 51)
            safeThis->openPetProfileDialog (anchorScreenRect);
        else if (result >= 11 && result <= 14)
            safeThis->setDesktopScale (result - 10);
        else if (result >= 21 && result <= 24)
        {
            if (safeThis->onWillChangeParamByUser) safeThis->onWillChangeParamByUser (*safeThis);
            if (result == 24)
            {
                safeThis->setThemeExclusive (true);
                if (safeThis->stageCallbacks_.onPersistentStateChanged)
                    safeThis->stageCallbacks_.onPersistentStateChanged();
            }
            else safeThis->setAudioReactionMode (static_cast<AudioReactionMode>(result-21));
            if (safeThis && safeThis->onParamChangedByUser) safeThis->onParamChangedByUser (*safeThis);
            if (safeThis && safeThis->onParamGestureEnded) safeThis->onParamGestureEnded (*safeThis);
        }
        else if (result == 31)
            safeThis->setTaskbarClickThroughEnabled (! safeThis->isTaskbarClickThroughEnabled());
        else if (result == 32)
            safeThis->snapToTaskbarNow();
        else if (result == 33)
            safeThis->setStayPutMode (! safeThis->isStayPutMode());
        else if (result == 34)
            safeThis->setAutoHideOnFullscreenEnabled (! safeThis->isAutoHideOnFullscreenEnabled());
        else if (result == 35)
            safeThis->requestMinimise();
        else if (result == 36)
        {
            safeThis->setToyInteractionEnabled (! safeThis->isToyInteractionEnabled());
            if (safeThis->stageCallbacks_.onPersistentStateChanged)
                safeThis->stageCallbacks_.onPersistentStateChanged();
        }
       #if defined(_DEBUG) || (defined(JUCE_DEBUG) && JUCE_DEBUG) || (defined(Y2K_ENABLE_LOGGING) && Y2K_ENABLE_LOGGING)
        else if (result >= 901 && result <= 909)
        {
            const int targetLv = result - 900;
            safeThis->intimacyPoints_ = getIntimacyThresholdForLevel (targetLv);
            safeThis->interactiveBubbleIsClipAlert_ = false;
            safeThis->showInteractiveBubble (y2k::trf ("[Debug] Intimacy set to Lv.{0}", juce::String (targetLv)), 48);
            if (safeThis->stageCallbacks_.onPersistentStateChanged)
                safeThis->stageCallbacks_.onPersistentStateChanged();
            safeThis->repaintSelfAndParent();
        }
        else if (result == 910)
        {
            safeThis->dailyPatBondEarned_   = 0;
            safeThis->dailyFeedBondEarned_  = 0;
            safeThis->patBondCooldownSec_   = 0.0;
            safeThis->patCapHintShownToday_ = false;
            safeThis->interactiveBubbleIsClipAlert_ = false;
            safeThis->showInteractiveBubble (y2k::tr ("[Debug] Daily bond quotas reset!"), 44);
            if (safeThis->stageCallbacks_.onPersistentStateChanged)
                safeThis->stageCallbacks_.onPersistentStateChanged();
            safeThis->repaintSelfAndParent();
        }
        else if (result == 911)
        {
            safeThis->stepCompanionBondTime (1800.0, true);
            safeThis->repaintSelfAndParent();
        }
        else if (result == 912 && safeThis->isInEggPhase())
        {
            safeThis->switchMotionMode (MotionMode::hatching);
            safeThis->repaintSelfAndParent();
        }
        else if (result == 913)
        {
            safeThis->spawnPixelPoopNow();
        }
        else if (result == 914)
        {
            safeThis->health = 35.0f;
            safeThis->switchMotionMode (MotionMode::sick);
            safeThis->repaintSelfAndParent();
        }
        else if (result == 915)
        {
            safeThis->antiPhaseAlertTicks_ = 60;
            safeThis->interactiveBubbleIsClipAlert_ = true;
            safeThis->showInteractiveBubble (y2k::tr (juce::String::fromUTF8 ("PHASE! Mono check! \xe2\x87\x84")), 60);
            safeThis->repaintSelfAndParent();
        }
        else if (result == 916)
        {
            safeThis->tryAutonomousPlatformHopNow (true);
        }
       #endif
    });
}

ModulePanel::HoverHelp VirtuPetModule::getHoverHelp (juce::Point<int> localPos) const
{
    HoverHelp h;
   #if defined(Y2K_PETJAM_INTEGRATED)
    if (shopVisible_) return h;
    if (focused && computeHoverPillLayout().pinballBtn.contains (localPos))
    {
        h.text = juce::String::fromUTF8 ("弹珠台 · 空格蓄力，左右方向键拨动挡板");
        return h;
    }
    if (focused && computeHoverPillLayout().shopBtn.contains (localPos))
    {
        h.text = juce::String::fromUTF8 ("商店 / 换装 · ") + juce::String (jamCoins_) + juce::String::fromUTF8 (" 金币");
        return h;
    }
   #endif

    if (focused && getFeedButtonBounds().contains (localPos))
    {
        h.text = y2k::help::make ("Feed pet",
                                  "Click to drop a pixel snack, or hold & drag out to tease your pet before dropping!");
        return h;
    }

    if (focused && getTrickButtonBounds().contains (localPos))
    {
        h.text = y2k::help::make ("Perform bond trick",
                                  "Play your unlocked Lv.3/5/7/9 bond signature dance on the taskbar!");
        return h;
    }

    if (focused && getScaleButtonBounds().contains (localPos))
    {
        h.text = y2k::help::make ("Pet size",
                                  "Click or hold Ctrl+Wheel to switch integer pixel size (1x / 2x / 3x / 4x).");
        return h;
    }

    if (focused && getMinimiseButtonBounds().contains (localPos))
    {
        h.text = y2k::help::make ("Minimise pet",
                                  "Minimise the pet window. Your pet and its progress are kept.");
        return h;
    }

    if (focused && getMenuButtonBounds().contains (localPos))
    {
        h.text = y2k::help::make ("Pet menu",
                                  "Open toys, snack tease, Pixel Dex, Stay Here, and fullscreen auto-hide settings.");
        return h;
    }

    if (focused && getIntimacyBadgeBounds().contains (localPos))
    {
        const int lv = getIntimacyLevel();
        const int totalMins = (int) std::floor (companionSeconds_ / 60.0);
        const juce::String timeStr = (totalMins >= 60)
                                         ? (juce::String (companionSeconds_ / 3600.0, 1) + "h")
                                         : (juce::String (totalMins) + "m");
        juce::String desc;
        if (lv >= 9)
        {
            desc = y2k::trf (juce::String::fromUTF8 ("Lv.{0} ({1}) \xe2\x80\x94 MAX bond! Together {2}. Favorite snack: {3} (2x \xe2\x99\xa5)."),
                             juce::String (lv),
                             getIntimacyTierTitle(),
                             timeStr,
                             getFavoriteSnackName());
        }
        else
        {
            const int nextPts = getIntimacyThresholdForLevel (lv + 1);
            desc = y2k::trf (juce::String::fromUTF8 ("Lv.{0} ({1}) \xe2\x80\x94 {2}/{3} pts | Together {4} | Today pat {5}/{6}, feed {7}/{8}. Listening to music grows bond 2x faster! Favorite: {9}."),
                             juce::String (lv),
                             getIntimacyTierTitle(),
                             juce::String (intimacyPoints_),
                             juce::String (nextPts),
                             timeStr,
                             juce::String (dailyPatBondEarned_),
                             juce::String (kDailyPatBondCap),
                             juce::String (dailyFeedBondEarned_),
                             juce::String (kDailyFeedBondCap),
                             getFavoriteSnackName());
        }
        h.text = y2k::help::make ("Intimacy Level", desc);
        return h;
    }

    h.text = y2k::help::moduleHelp (ModuleType::virtuPet);
    if (isInEggPhase())
        h.text << "\n\nStill an egg: play music or any audio to hatch it!";
    else
        h.text << "\n\nDrag up into the air to toss & drop; Ctrl+Wheel to resize (1x-4x); click Lv.X for profile or [...] / right-click for toys & settings.";
    h.contentZone = true;
    return h;
}

bool VirtuPetModule::hasActiveFeedInteraction() const noexcept
{
    return ! activeSnacks.empty()
        || ! activeParticles.empty()
        || ! activePoops_.empty()
        || flushWaveActive_
        || beatCatchActive_
        || snackBaitActive_
        || toyDragging_
        || hasActiveWallHitFx()
        || activeToyKind_ != DesktopToyKind::none
        || antiPhaseAlertTicks_ > 0
        || edgeSittingTicks_ > 0
        || feedPhase != FeedPhase::none
        || interactiveBubbleTicks > 0
        || eggWobbleTicks > 0;
}

void VirtuPetModule::triggerEggHatchHintBubble()
{
    showInteractiveBubble (y2k::tr (juce::String::fromUTF8 ("Play music or any audio to hatch me! \xe2\x99\xaa")), 4 * ticksPerSecond);
}

void VirtuPetModule::stepEggAndHatchOnboarding()
{
    // 1) 宠物蛋阶段：静音时周期温和提示用户播放音乐/音频孵蛋；刚检测到音频时开心提示即将破壳！
    if (motionMode == MotionMode::egg)
    {
        if (signalLevel01 > 0.02f)
        {
            if (! eggAudioCueShown_)
            {
                eggAudioCueShown_ = true;
                interactiveBubbleIsClipAlert_ = false;
                showInteractiveBubble (y2k::tr (juce::String::fromUTF8 ("Ooh! Music! Hatching soon... \xe2\x99\xaa")), 3 * ticksPerSecond);
            }
        }
        else if (! offlineDeterministicClock_)
        {
            if (eggSilentHintCooldownTicks_ > 0)
            {
                --eggSilentHintCooldownTicks_;
            }
            else if (interactiveBubbleTicks <= 0)
            {
                eggSilentHintCooldownTicks_ = 360; // 静音约 18s 温和再提示一次，避免新手干瞪蛋不知如何孵化
                triggerEggHatchHintBubble();
            }
        }
        return;
    }

    if (motionMode == MotionMode::hatching)
        return;

    // 2) 首次破壳落地后的 3 段自然气泡新手引导（不弹模态框、不打断用户当前操作）
    if (! hatchGuideActive_ || hatchOnboardingDone_)
        return;

    if (desktopFalling_ || motionMode == MotionMode::carried || motionMode == MotionMode::dead)
        return;

    if (hatchGuideTimerTicks_ > 0)
    {
        --hatchGuideTimerTicks_;
        return;
    }

    // 若当前正在显示其他互动气泡或用户在看悬停菜单，稍等 2 秒再温和提示
    if (interactiveBubbleTicks > 0 || snackBaitActive_ || popupMenuOpen_)
    {
        hatchGuideTimerTicks_ = 40;
        return;
    }

    interactiveBubbleIsClipAlert_ = false;
    if (hatchGuideStage_ == 0)
    {
        const auto nm = roleName.isNotEmpty() ? y2k::tr (roleName) : y2k::tr ("VirtuPet");
        showInteractiveBubble (y2k::trf (juce::String::fromUTF8 ("Hi! I'm {0}! Click to pat or rub my head \xe2\x99\xa5"), nm), 72);
        hatchGuideStage_      = 1;
        hatchGuideTimerTicks_ = 320; // ~16s 后给第 2 条
    }
    else if (hatchGuideStage_ == 1)
    {
        showInteractiveBubble (y2k::tr (juce::String::fromUTF8 ("Right-click or tap [...] for snack tease, toys & 20-pet Dex \xe2\x99\xaa")), 80);
        hatchGuideStage_      = 2;
        hatchGuideTimerTicks_ = 360; // ~18s 后给第 3 条
    }
    else
    {
        showInteractiveBubble (y2k::tr (juce::String::fromUTF8 ("Hold & drag [FEED] to tease, Ctrl+Wheel to resize \xe2\x98\x85")), 80);
        hatchGuideActive_    = false;
        hatchOnboardingDone_ = true;
        if (stageCallbacks_.onPersistentStateChanged)
            stageCallbacks_.onPersistentStateChanged();
    }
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
        updateSimulationTimer();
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

namespace
{
struct SpeciesPersonality
{
    const char* roleKey;
    const char* idle[3];
    const char* pat[2];
    const char* beat[2];
};

const SpeciesPersonality* findSpeciesPersonality (const juce::String& name) noexcept
{
    static constexpr SpeciesPersonality kProfiles[] = {
        {
            "Mametchi",
            {
                "Phase correlation looks textbook! Keep it clean.",
                "I finished calculating our optimal -14 LUFS target.",
                "Good posture and clean headroom make top-grade mixes!"
            },
            {
                "A+ headpat! My focus meter just hit 100%.",
                "Hehe, even honor students need praise breaks~"
            },
            {
                "Exact 128 BPM kick lock! Pure precision!",
                "Sub-bass transient detected -- jumping on the grid!"
            }
        },
        {
            "Mimitchi",
            {
                "My long ears caught a tiny sparkle at 12 kHz!",
                "Should we add a dreamy plate reverb or grab berry cake?",
                "Soft melodies feel like warm ribbons on my ears~"
            },
            {
                "Careful with my floppy ears -- right there feels so nice~",
                "Yay! Ear rubs boost my pitch accuracy!"
            },
            {
                "Bunny hop synced to the snare! Boing boing~",
                "These silky highs make my ears wiggle nonstop!"
            }
        },
        {
            "Kuchipatchi",
            {
                "Munch... does this bassline taste like warm rice balls?",
                "No rush, take a deep breath and snack with me~",
                "If I nap right beside the meter, will snacks rain down?"
            },
            {
                "Mmm~ patting me makes me hungry for onigiri!",
                "Soft squishes~ I am 90% marshmallow and 10% pixels."
            },
            {
                "Whoa! That kick bounced my belly up!",
                "Grooving burns calories so I can eat two snacks~"
            }
        },
        {
            "Ginjirotchi",
            {
                "Turn up the amp! Let's shake the whole desktop!",
                "Feeling fired up! Ready for a killer chorus anytime!",
                "True rock spirit never clips -- it roars cleanly!"
            },
            {
                "Alright!! Power-up fist bump received!",
                "Haha, that pat just cranked my energy to 11!"
            },
            {
                "YES!! Heavy kick drum!! Headbanging mode ON!",
                "Drop the chorus! I'm crowdsurfing across the toolbar!"
            }
        },
        {
            "Pochitchi",
            {
                "Woof! Guarding your taskbar and meters on duty!",
                "Tail wagging at 120 BPM waiting for your next track~",
                "I followed your mouse cursor all morning! Good boy?"
            },
            {
                "Arf!! Belly rubs and ear scratches are the BEST!",
                "*happy tail thump* Never leaving your desk, boss!"
            },
            {
                "Woof woof! Chasing every kick drum like a tennis ball!",
                "Bouncy beat!! Watch me do a happy puppy hop!"
            }
        },
        {
            "Tamatchi",
            {
                "Whoa, what does that glowing button do? Can I press it?",
                "Everything on this desktop looks huge and shiny!",
                "I just hatched and already love bouncing on waveforms!"
            },
            {
                "Hehe, tickles!! Do it again, do it again!",
                "Yay! Growing taller pixel by pixel~"
            },
            {
                "Boing! Why is the floor jumping with the drum?!",
                "Weee! This beat feels like a trampoline!"
            }
        },
        {
            "Marutchi",
            {
                "Rolling left, rolling right -- round life is chill life~",
                "Am I a virtual pet or a bouncing 808 sub sphere?",
                "Smooth sine waves remind me of my own round silhouette."
            },
            {
                "Squishy round bounce! *boing~*",
                "Patting a round buddy brings instant good luck!"
            },
            {
                "Boing! Boing! Pure rubber-ball kick physics!",
                "Rolling straight into the groove pocket!"
            }
        },
        {
            "Tonmarutchi",
            {
                "Bet I can jump across every module header in 3 seconds!",
                "Psst... don't look, I'm rearranging your taskbar dust.",
                "Sitting still is boring! Play something fast!"
            },
            {
                "Hey hey! Messing up my nonexistent hair~",
                "Hehe, fine, I'll behave for ten whole seconds!"
            },
            {
                "Fast tempo!! Turbo hop-scotch mode activated!",
                "Catch me if you can on the off-beat!!"
            }
        },
        {
            "Kuchitamatchi",
            {
                "La-la-la~ I'm humming along to the vocal melody!",
                "Got a catchy hook stuck in my head all afternoon~",
                "Wait, let me sing harmony on the second chorus!"
            },
            {
                "Chirpy thanks~ That warmed up my vocal cords!",
                "Hehe, pat me on beat one and I'll sing on beat two!"
            },
            {
                "Ooh!! Sing-along groove time! La-la-boom!",
                "Dancing and singing at the same time is my specialty!"
            }
        },
        {
            "Hashitamatchi",
            {
                "2001 called -- our CRT vibes and pixel chrome are spotless!",
                "Popping a fresh MiniDisc in my pocket player~",
                "Hard 2px borders and retro synths never go out of style."
            },
            {
                "Cool vibe check passed! Retro high-five~",
                "Keeping it Y2K fresh, thanks partner!"
            },
            {
                "Classic millennium bounce!! Pure cassette energy!",
                "This groove belongs on a translucent 2000s CD!"
            }
        },
        {
            "Hashizotchi",
            {
                "Late-night lo-fi, warm vinyl crackle, zero stress...",
                "Sunglasses indoors? Essential for midnight mixing.",
                "Slow head-nod mode engaged. Take your time~"
            },
            {
                "Chill vibes accepted... respect, my friend.",
                "Smooth pat. Almost made me drop my iced coffee~"
            },
            {
                "Mmm, dusty snare pocket... smooth bounce~",
                "Low-key vibing hard to that bass groove!"
            }
        },
        {
            "Kusatchi",
            {
                "Photosynthesizing gently under your monitor glow~",
                "Warm analog low-pass filters feel like spring sunshine.",
                "Every gentle note helps my little pixel leaves grow."
            },
            {
                "Rustle rustle~ Like a warm summer breeze!",
                "Thanks for watering my mood with kindness~"
            },
            {
                "Swaying like wildflowers in a bass breeze~",
                "Sprouting fresh notes on every sunny beat!"
            }
        },
        {
            "Nyorotchi",
            {
                "Swaying in an S-curve just like a silky stereo waveform~",
                "Watch closely -- my spine tracks sub-bass oscillations.",
                "Wiggle left, wiggle right, smooth as a gliding 808!"
            },
            {
                "Sss-super cozy~ Keep the smooth pats coming!",
                "Wiggling happily from head to tail!"
            },
            {
                "Slithering right inside the bassline pocket!",
                "Pure wavy groove!! Watch this sine-wave dance!"
            }
        },
        {
            "Takotchi",
            {
                "Eight tentacles ready: four on faders, four on drum pads!",
                "Glitch FX and acid arps are my favorite sea currents!",
                "Spinning two turntables at once? Easy with eight arms!"
            },
            {
                "Octo-hug incoming!! *bloop bloop*",
                "Whoa, patting my dome triggers turbo DJ mode!"
            },
            {
                "Tentacle drop!! Cue the laser synth!!",
                "DJ Takotchi on the taskbar -- jump everybody!!"
            }
        },
        {
            "Tarakotchi",
            {
                "Hmph... okay fine, that chord progression is actually pretty slick.",
                "Don't get cocky, I'm only watching your meters because I'm bored!",
                "Your mix sounds way better today... n-not that I'm impressed!"
            },
            {
                "H-hey! Don't just pat me out of nowhere! ...okay, once more.",
                "Tch, fine, you're not the worst desktop human around~"
            },
            {
                "Okay I admit it -- this kick slaps!! *hops*",
                "Don't stare! My feet are bouncing on their own!"
            }
        },
        {
            "Tongaritchi",
            {
                "Beep-boop! My pointy antenna just locked onto 16 kHz harmonics!",
                "Receiving mysterious synth transmissions from Planet Y2K...",
                "Scanning room acoustics: vibe level is off the charts!"
            },
            {
                "Boop! Careful, my antenna gets ticklish on top!",
                "Signal strength boosted to full bars! Beep~"
            },
            {
                "Frequency lock!! Antenna pulsing with every beat!",
                "Transmitting bass waves straight to orbit!!"
            }
        },
        {
            "Masukutchi",
            {
                "3 AM underground session? That's when the real classics drop.",
                "Behind this mask is a perfectionist beatmaker.",
                "Dark theme, crisp transients, zero distractions. Respect."
            },
            {
                "...Heh. Don't tell anyone I actually liked that pat.",
                "Mask stays on, but my mood meter just spiked."
            },
            {
                "Underground bass hits different after midnight!!",
                "Clean knock on that kick -- jumping in the shadows!"
            }
        },
        {
            "Zukitchi",
            {
                "Yo! Hood up, neck snapping to that boom-bap swing!",
                "Keep those drums dusty and knockin' on the taskbar!",
                "Street-certified rhythm check -- your pocket is tight!"
            },
            {
                "Ayy! Respect, homie! Fist bump locked in!",
                "Keepin' it real on the desktop, appreciate the love!"
            },
            {
                "BOOM-BAP!! That snare snap goes crazy!!",
                "Bounce check! Everybody jump on the one!!"
            }
        },
        {
            "Sekitoritchi",
            {
                "Dosukoi! Standing heavy like a 40 Hz sub-bass wall!",
                "Need heavy low-end support? I've got the whole taskbar covered!",
                "Training my stomp so every kick hits with sumo weight!"
            },
            {
                "Hahaha! Hearty pat accepted! Feel the power!",
                "Strong spirit, gentle heart -- thank you, champion!"
            },
            {
                "DOSUKOI!! Earth-shaking sub-bass stomp!!",
                "Heavyweight bounce!! Nothing moves this groove!"
            }
        },
        {
            "Oyajitchi",
            {
                "Back in '99 we bounced tracks to real tape and liked it!",
                "Ah, warm tubes, hot tea, and a good pun -- life's finest!",
                "Why did the kick drum get promoted? Outstanding impact! Haha!"
            },
            {
                "Ho-ho! Careful with my shiny bald spot, kiddo!",
                "Takes me back! Nothing beats good company and good music~"
            },
            {
                "Whoa-ho! Still got these vintage disco knees!!",
                "Now THAT'S a proper old-school floor shaker!"
            }
        }
    };

    if (name.isEmpty())
        return nullptr;

    for (const auto& p : kProfiles)
    {
        if (name.equalsIgnoreCase (p.roleKey))
            return &p;
    }
    return nullptr;
}
} // namespace

int VirtuPetModule::getIntimacyThresholdForLevel (int level) noexcept
{
    // 真实陪伴时长驱动的 9 阶曲线（最高 Lv.9 = 300 分，约需 12–15 小时陪伴听歌 + 日常互动）
    static constexpr int kThresholds[9] = { 0, 10, 25, 48, 80, 120, 170, 230, 300 };
    const int idx = juce::jlimit (1, 9, level) - 1;
    return kThresholds[idx];
}

int VirtuPetModule::computeIntimacyLevelFromPoints (int points) noexcept
{
    const int safePts = juce::jmax (0, points);
    for (int lv = 9; lv >= 1; --lv)
        if (safePts >= getIntimacyThresholdForLevel (lv))
            return lv;
    return 1;
}

int VirtuPetModule::getCurrentLocalYyyymmdd() noexcept
{
    const auto now = juce::Time::getCurrentTime();
    return now.getYear() * 10000 + (now.getMonth() + 1) * 100 + now.getDayOfMonth();
}

void VirtuPetModule::ensureDailyBondDayCurrent() noexcept
{
    const int today = getCurrentLocalYyyymmdd();
    if (dailyBondDay_ != today)
    {
        dailyBondDay_             = today;
        dailyPatBondEarned_       = 0;
        dailyFeedBondEarned_      = 0;
        dailyBeatCatchBondEarned_ = 0;
        patCapHintShownToday_     = false;
    }
}

void VirtuPetModule::resetDailyBondQuotasForTest (int yyyymmdd) noexcept
{
    dailyBondDay_             = yyyymmdd;
    dailyPatBondEarned_       = 0;
    dailyFeedBondEarned_      = 0;
    dailyBeatCatchBondEarned_ = 0;
    patBondCooldownSec_       = 0.0;
    patCapHintShownToday_     = false;
}

void VirtuPetModule::advanceCompanionTimeForTest (double seconds, bool withMusic)
{
    if (seconds > 0.0)
        stepCompanionBondTime (seconds, withMusic);
}

int VirtuPetModule::tryGrantPatBondPoint (bool& outHitDailyCap, bool& outOnCooldown) noexcept
{
    outHitDailyCap = false;
    outOnCooldown  = false;
    ensureDailyBondDayCurrent();

    if (dailyPatBondEarned_ >= kDailyPatBondCap)
    {
        outHitDailyCap = true;
        return 0;
    }

    if (patBondCooldownSec_ > 0.0)
    {
        outOnCooldown = true;
        return 0;
    }

    ++dailyPatBondEarned_;
    patBondCooldownSec_ = kPatBondCooldownSec;
    addIntimacyPoints (1);
    return 1;
}

int VirtuPetModule::tryGrantFeedBondPoints (int requestedPoints, bool& outHitDailyCap) noexcept
{
    outHitDailyCap = false;
    ensureDailyBondDayCurrent();

    const int remaining = kDailyFeedBondCap - dailyFeedBondEarned_;
    if (remaining <= 0)
    {
        outHitDailyCap = true;
        return 0;
    }

    const int granted = juce::jlimit (0, remaining, requestedPoints);
    if (granted > 0)
    {
        dailyFeedBondEarned_ += granted;
        addIntimacyPoints (granted);
    }
    return granted;
}

void VirtuPetModule::stepCompanionBondTime (double dtSec, bool musicActive)
{
   #if defined(Y2K_PETJAM_INTEGRATED)
    if (stored_) return;
   #endif
    if (dtSec <= 0.0)
        return;

    if (patBondCooldownSec_ > 0.0)
        patBondCooldownSec_ = juce::jmax (0.0, patBondCooldownSec_ - dtSec);

    if (isInEggPhase() || motionMode == MotionMode::dead || motionMode == MotionMode::sleeping)
        return;

    companionSeconds_ += dtSec;
    if (musicActive)
    {
        musicCompanionSeconds_    += dtSec;
        companionBondProgressSec_ += dtSec * 2.0; // 一起听歌/做歌陪伴 2x 成长速率
    }
    else
    {
        companionBondProgressSec_ += dtSec;       // 安静桌面陪伴 1x 稳定成长
    }

    bool anyLevelUp = false;
    int crossedMilestone = 0;
    while (companionBondProgressSec_ >= kCompanionSecPerBondPoint)
    {
        companionBondProgressSec_ -= kCompanionSecPerBondPoint;
        const int prevLv = getIntimacyLevel();
        if (addIntimacyPoints (1))
        {
            anyLevelUp = true;
            const int curLv = getIntimacyLevel();
            if (prevLv < 9 && curLv >= 9)      crossedMilestone = 9;
            else if (prevLv < 7 && curLv >= 7) crossedMilestone = juce::jmax (crossedMilestone, 7);
            else if (prevLv < 5 && curLv >= 5) crossedMilestone = juce::jmax (crossedMilestone, 5);
            else if (prevLv < 3 && curLv >= 3) crossedMilestone = juce::jmax (crossedMilestone, 3);
        }
    }

    companionPersistAccumSec_ += dtSec;
    if (anyLevelUp)
    {
        interactiveBubbleIsClipAlert_ = false;
        const auto mText = (crossedMilestone > 0) ? getMilestoneUnlockBubbleText (crossedMilestone) : juce::String {};
        if (mText.isNotEmpty())
        {
            triggerBondSignatureAction (false);
            showInteractiveBubble (mText, 64);
        }
        else
        {
            showInteractiveBubble (y2k::trf (juce::String::fromUTF8 ("Level Up!! Lv.{0} \xe2\x99\xa5"),
                                             juce::String (getIntimacyLevel())), 54);
        }
        companionPersistAccumSec_ = 0.0;
        if (stageCallbacks_.onPersistentStateChanged)
            stageCallbacks_.onPersistentStateChanged();
    }
    else if (companionPersistAccumSec_ >= 120.0)
    {
        companionPersistAccumSec_ = 0.0;
        if (stageCallbacks_.onPersistentStateChanged)
            stageCallbacks_.onPersistentStateChanged();
    }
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

juce::String VirtuPetModule::pickSpeciesBeatLine() const
{
    auto& rng = juce::Random::getSystemRandom();
    if (const auto* prof = findSpeciesPersonality (roleName))
        return y2k::tr (prof->beat[rng.nextInt (2)]);

    return y2k::tr (juce::String::fromUTF8 ("This beat hits right in my pixels \xe2\x99\xaa"));
}

juce::String VirtuPetModule::getSpeciesSampleIdleLineForTest() const
{
    if (const auto* prof = findSpeciesPersonality (roleName))
        return juce::String (prof->idle[0]);
    return {};
}

juce::String VirtuPetModule::pickExclusiveIdleLineForCurrentLevel() const
{
    auto& rng = juce::Random::getSystemRandom();
    const int tier = getIntimacyTier();
    const auto* prof = findSpeciesPersonality (roleName);

    // 优先展示每只精灵独一无二的专属个性台词（低阶 100% 展示角色专属，高阶 65% 角色专属 + 35% 满阶羁绊台词）
    if (prof != nullptr && (tier == 0 || rng.nextInt (100) < 65))
        return juce::String (prof->idle[rng.nextInt (3)]);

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
    const auto* prof = findSpeciesPersonality (roleName);

    if (prof != nullptr && (tier == 0 || rng.nextInt (100) < 65))
        return y2k::tr (prof->pat[rng.nextInt (2)]);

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
    const int newLvl = getIntimacyLevel();
    if (newLvl >= 3 && newLvl > prevLvl)
        y2k::ach::reportPetIntimacyLevel (newLvl);
    return newLvl > prevLvl;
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
        updateSimulationTimer();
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

    // 1) 蛋 / 孵化阶段：禁止点击孵蛋，必须由音频驱动破壳；点击时仅轻声提示播放音乐
    if (motionMode == MotionMode::egg || motionMode == MotionMode::hatching)
    {
        if (motionMode == MotionMode::egg)
            triggerEggHatchHintBubble();
        repaintSelfAndParent();
        return;
    }

    // 唤醒睡眠 / 犯困计时 & 起身结束边缘晃脚
    silentTicks = 0;
    edgeSittingTicks_ = 0;

    // 2) 若宠物已吃饱且直接点击在宠物身上（非点击 [FEED] 按钮、场上无待吃零食）→ 摸头撒娇互动！
    const juce::Rectangle<int> petHitBox ((int) std::floor (petPos.x) - 3,
                                          (int) std::floor (petPos.y) - 3,
                                          sz.x + 6,
                                          sz.y + 6);

    // #3 削波 / 反相警报急救安抚：点击受惊/举 CLIP 牌的小宠，立即安抚并送 1 句混音室冷笑话！
    if (! fromFeedButton && isStudioAlertWaitingSoothe() && petHitBox.contains (localPos))
    {
        sootheStudioAlertNow();
        return;
    }
    if (! fromFeedButton
        && activeSnacks.empty()
        && health > 60.0f
        && hunger >= 92.0f
        && petHitBox.contains (localPos))
    {
        hunger = juce::jmin (100.0f, hunger + 3.0f);
        health = juce::jmin (100.0f, health + 4.0f);
        const int prevLv = getIntimacyLevel();
        bool hitDailyPatCap = false;
        bool patOnCooldown  = false;
        const int grantedPts = tryGrantPatBondPoint (hitDailyPatCap, patOnCooldown);
        const int curLv = getIntimacyLevel();
        const bool leveledUp = (grantedPts > 0 && curLv > prevLv);
        if (grantedPts > 0 && stageCallbacks_.onPersistentStateChanged)
            stageCallbacks_.onPersistentStateChanged();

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

            interactiveBubbleIsClipAlert_ = false;
            if (leveledUp)
                showInteractiveBubble (y2k::trf (juce::String::fromUTF8 ("Level Up!! Lv.{0} \xe2\x99\xa5"), juce::String (curLv)), 50);
            else if (hitDailyPatCap && ! patCapHintShownToday_)
            {
                patCapHintShownToday_ = true;
                showInteractiveBubble (y2k::tr (juce::String::fromUTF8 ("Today's pat bond bonus is full \xe2\x80\x94 listen & hang out to grow closer! \xe2\x99\xa5")), 64);
            }
            else if (curLv >= 3)
                showInteractiveBubble (pickExclusivePatLineForCurrentLevel(), 48);
            else if (interactCombo >= 3 && ! patOnCooldown)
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
    const int   snackPxSz = 12 * juce::jmax (1, getPetSpriteScale());
    const float snackStageFloorY = juce::jmax (20.0f, stageFloorYf + (float) sz.y - (float) snackPxSz - 1.0f);
    if (fromFeedButton)
    {
        // 仅当直接单击顶部 [FEED] 按钮时，智能掉在宠物另一侧触发奔跑追食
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
        // 点击舞台任意位置时，严格从鼠标按下的精确 (x, y) 生成并自然下落！
        snack.x = juce::jlimit (minSnackX, maxSnackX, (float) localPos.x);
        const float maxDropY = juce::jmax (10.0f, snackStageFloorY);
        snack.y = juce::jlimit (6.0f, maxDropY, (float) localPos.y - (float) snackPxSz * 0.5f);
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

void VirtuPetModule::dropSnackAtExactLocalPos (juce::Point<int> localPos, SnackKind kind)
{
    if (isInEggPhase())
        return;

    const auto nowMs = juce::Time::getMillisecondCounter();
    if (nowMs - lastInteractMs <= 4200)
        interactCombo = juce::jmin (99, interactCombo + 1);
    else
        interactCombo = 1;
    lastInteractMs = nowMs;

    if (currentVisualHz < 20)
    {
        currentVisualHz = 20;
        currentTickDtSec = 1.0f / 20.0f;
        updateSimulationTimer();
    }

    silentTicks = 0;
    edgeSittingTicks_ = 0;

    if (activeSnacks.size() >= 4)
        activeSnacks.erase (activeSnacks.begin());

    const auto area  = getLocalBounds();
    const auto frame = getCurrentFrame();
    const auto sz    = frame.isNull() ? juce::Point<int> { 36 * getPetSpriteScale(), 36 * getPetSpriteScale() }
                                      : getScaledFrameSize (frame);
    const float stageFloorYf = getStageFloorYForHeight (sz.y);
    const int   snackPxSz    = 12 * juce::jmax (1, getPetSpriteScale());
    const float minSnackX    = (float) juce::jmax (8, snackPxSz / 2);
    const float maxSnackX    = (float) juce::jmax ((int) minSnackX + 2, area.getWidth() - snackPxSz / 2);
    const float maxDropY     = juce::jmax (8.0f, stageFloorYf + (float) sz.y - (float) snackPxSz - 1.0f);

    DroppedSnack snack;
    snack.kind     = kind;
    nextSnackKindIdx = ((int) kind + 1) % 5;
    snack.x        = juce::jlimit (minSnackX, maxSnackX, (float) localPos.x);
    snack.y        = juce::jlimit (6.0f, maxDropY, (float) localPos.y - (float) snackPxSz * 0.5f);
    snack.vy       = 0.6f;
    snack.bounced  = false;
    snack.landed   = false;
    snack.idleTick = 0;
    activeSnacks.push_back (snack);

    if (motionMode == MotionMode::dead)
    {
        health = juce::jmax (40.0f, health + 40.0f);
        hunger = juce::jmax (30.0f, hunger + 30.0f);
        switchMotionMode (MotionMode::patrol);
    }
    else if (motionMode != MotionMode::carried && motionMode != MotionMode::falling)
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
        {
            interactiveBubbleText.clear();
            interactiveBubbleIsClipAlert_ = false;
        }
    }

    // 1) 更新粒子上升与消散
    for (auto it = activeParticles.begin(); it != activeParticles.end();)
    {
        it->x += it->vx;
        it->y += it->vy;
        if (it->kind == ParticleKind::crumb || it->kind == ParticleKind::dust)
            it->vy += 0.18f;
        else
            it->vx *= 0.94f;

        if (--(it->ticksLeft) <= 0)
            it = activeParticles.erase (it);
        else
            ++it;
    }

    // 2) 更新掉落零食重力与弹跳（尺寸与落点同步按 spriteScale 整数倍放大）
    const auto area = getLocalBounds();
    const int spriteScaleForSnack = getPetSpriteScale();
    const int snackPxSize = 12 * spriteScaleForSnack;
    const auto frameForStage = getCurrentFrame();
    const int stageDrawnH = frameForStage.isNull() ? (40 * spriteScaleForSnack)
                                                   : getScaledFrameSize (frameForStage).y;
    const float stageFloorForSnacks = getStageFloorYForHeight (stageDrawnH);
    const float snackFloorY = juce::jmax (20.0f, stageFloorForSnacks + (float) stageDrawnH - (float) snackPxSize - 1.0f);
    const float snackMarginX = (float) juce::jmax (10, snackPxSize / 2 + 4);
    for (auto& snack : activeSnacks)
    {
        snack.x = juce::jlimit (snackMarginX, (float) juce::jmax ((int) snackMarginX + 1, area.getWidth() - (int) snackMarginX), snack.x);
        if (! snack.landed)
        {
            snack.vy += 0.58f * (float) juce::jmax (1, (spriteScaleForSnack + 1) / 2);
            snack.y += snack.vy;
            if (snack.y >= snackFloorY)
            {
                snack.y = snackFloorY;
                if (! snack.bounced && snack.vy > 1.8f)
                {
                    snack.bounced = true;
                    snack.vy = -2.2f * (float) juce::jmax (1, (spriteScaleForSnack + 1) / 2);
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
            const float minPlayY = juce::jmin ((float) playArea.getY(), floorY);
            petPos.y = juce::jlimit (minPlayY, floorY, floorY - hop * 6.5f);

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
            bool hitFeedDailyCap = false;
            const int grantedFeedPts = tryGrantFeedBondPoints (isFavorite ? 2 : 1, hitFeedDailyCap);
            const int curLv = getIntimacyLevel();
            const bool leveledUp = (grantedFeedPts > 0 && curLv > prevLv);
            if (grantedFeedPts > 0 && stageCallbacks_.onPersistentStateChanged)
                stageCallbacks_.onPersistentStateChanged();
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
        if (std::abs (petGroundAnchorX - targetAnchorX) <= (float) (8 * juce::jmax (1, spriteScale))
            && (target.landed || target.y >= snackFloorY - (float) (12 * spriteScale)))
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

    const int s = getPetSpriteScale();
    const int snackSpan = 14 * s;
    for (const auto& sn : activeSnacks)
        unite ({ (int) std::floor (sn.x - (float) snackSpan * 0.5f) - 4,
                 (int) std::floor (sn.y) - 4 * s,
                 snackSpan + 8,
                 snackSpan + 8 * s });

    const int partSpan = 10 * juce::jmax (1, (s + 1) / 2);
    for (const auto& p : activeParticles)
        unite ({ (int) std::floor (p.x) - partSpan,
                 (int) std::floor (p.y) - partSpan,
                 partSpan * 2 + 4,
                 partSpan * 2 + 4 });

    if (interactiveBubbleTicks > 0)
        unite (getCurrentPetVisualBounds());

    if (focused)
        unite (getFloatingHudPillBounds().expanded (4));

    if (snackBaitActive_ || toyDragging_ || hasActiveWallHitFx())
        unite (getLocalBounds());

    return total.getIntersection (getLocalBounds());
}

void VirtuPetModule::drawPixelSnack (juce::Graphics& g, SnackKind kind, int leftX, int topY, int pixelScale, float activeDpi)
{
    // Bug #2 + HiDPI 整数物理像素对齐：12x12 硬边像素美食与宠物共用同一整数物理像素网格，125%/150%/175% 下零失真
    const float safeDpi = juce::jmax (1.0f, activeDpi);
    const int physMult = getPhysicalPixelMultiplierForDpi (pixelScale, safeDpi);
    const float unit = (float) physMult / safeDpi;
    const float baseX = std::floor ((float) leftX * safeDpi + 0.5f) / safeDpi;
    const float baseY = std::floor ((float) topY  * safeDpi + 0.5f) / safeDpi;
    auto pxRect = [&] (int ox, int oy, int w, int h)
    {
        g.fillRect (baseX + (float) ox * unit, baseY + (float) oy * unit, (float) w * unit, (float) h * unit);
    };
    const auto outline = juce::Colour (0xff2b1628);

    switch (kind)
    {
        case SnackKind::onigiri:
        {
            g.setColour (outline);
            pxRect (4, 1, 4, 1);
            pxRect (3, 2, 6, 2);
            pxRect (2, 4, 8, 2);
            pxRect (1, 6, 10, 4);
            pxRect (2, 10, 8, 1);

            g.setColour (juce::Colour (0xfffffafc));
            pxRect (4, 2, 4, 2);
            pxRect (3, 4, 6, 2);
            pxRect (2, 6, 8, 4);

            g.setColour (juce::Colour (0xffff5c9e));
            pxRect (5, 4, 2, 2);

            g.setColour (juce::Colour (0xff26352c));
            pxRect (4, 7, 4, 3);
            break;
        }

        case SnackKind::cyberBurger:
        {
            g.setColour (outline);
            pxRect (2, 1, 8, 10);
            pxRect (1, 2, 10, 8);

            g.setColour (juce::Colour (0xfff2a23a));
            pxRect (2, 2, 8, 3);
            g.setColour (juce::Colour (0xffffefc2));
            pxRect (3, 2, 1, 1);
            pxRect (6, 3, 1, 1);
            pxRect (8, 2, 1, 1);

            g.setColour (juce::Colour (0xff4ce07a));
            pxRect (2, 5, 8, 1);
            g.setColour (juce::Colour (0xffffdc4a));
            pxRect (3, 6, 6, 1);

            g.setColour (juce::Colour (0xff8a3d2e));
            pxRect (2, 7, 8, 1);
            g.setColour (juce::Colour (0xffe89630));
            pxRect (2, 8, 8, 2);
            break;
        }

        case SnackKind::berryCake:
        {
            g.setColour (outline);
            pxRect (4, 1, 4, 3);
            pxRect (1, 4, 10, 7);

            g.setColour (juce::Colour (0xff4ce07a));
            pxRect (5, 1, 2, 1);
            g.setColour (juce::Colour (0xffff3868));
            pxRect (5, 2, 2, 2);

            g.setColour (juce::Colour (0xfffff7fa));
            pxRect (2, 5, 8, 2);
            g.setColour (juce::Colour (0xffff82b4));
            pxRect (2, 7, 8, 1);
            g.setColour (juce::Colour (0xffffd699));
            pxRect (2, 8, 8, 2);
            break;
        }

        case SnackKind::pixelSoda:
        {
            g.setColour (juce::Colour (0xffff4d94));
            pxRect (6, 0, 3, 1);
            pxRect (6, 1, 1, 2);

            g.setColour (outline);
            pxRect (3, 3, 6, 8);

            g.setColour (juce::Colour (0xff3de0ff));
            pxRect (4, 4, 4, 6);
            g.setColour (juce::Colour (0xffffffff));
            pxRect (4, 4, 1, 6);
            g.setColour (juce::Colour (0xffff4d94));
            pxRect (4, 6, 4, 2);
            break;
        }

        case SnackKind::starCookie:
        default:
        {
            g.setColour (outline);
            pxRect (5, 1, 2, 10);
            pxRect (1, 4, 10, 3);
            pxRect (3, 3, 6, 6);
            pxRect (2, 8, 3, 2);
            pxRect (7, 8, 3, 2);

            g.setColour (juce::Colour (0xffffcf4d));
            pxRect (5, 2, 2, 7);
            pxRect (2, 5, 8, 1);
            pxRect (3, 4, 6, 4);
            pxRect (3, 8, 2, 1);
            pxRect (7, 8, 2, 1);

            g.setColour (juce::Colour (0xfffff4b8));
            pxRect (5, 3, 1, 2);
            pxRect (4, 5, 2, 1);
            break;
        }
    }
}

void VirtuPetModule::drawFeedParticle (juce::Graphics& g, const FeedParticle& p, int pixelScale) const
{
    const float alpha = juce::jlimit (0.18f, 1.0f,
                                      (float) p.ticksLeft / (float) juce::jmax (1, p.maxTicks));
    const int px = (int) std::round (p.x);
    const int py = (int) std::round (p.y);
    const int ps = juce::jlimit (1, 3, (pixelScale + 1) / 2);
    auto pr = [&] (int ox, int oy, int w, int h)
    {
        g.fillRect (px + ox * ps, py + oy * ps, w * ps, h * ps);
    };

    // Clip alerts keep their warning colour. Decorative particles use the
    // active map at draw time, including particles already in flight.
    const float tint = p.kind == ParticleKind::heart ? .68f : p.kind == ParticleKind::note ? .45f :
                       p.kind == ParticleKind::star ? .93f : .56f;
    const auto ink = p.kind == ParticleKind::alert ? p.colour : moduleAccent (p.colour, tint);
    g.setColour (ink.withAlpha (alpha));
    switch (p.kind)
    {
        case ParticleKind::heart:
            pr (1, 0, 2, 1);
            pr (4, 0, 2, 1);
            pr (0, 1, 7, 2);
            pr (1, 3, 5, 1);
            pr (2, 4, 3, 1);
            pr (3, 5, 1, 1);
            break;

        case ParticleKind::star:
            pr (2, 0, 1, 5);
            pr (0, 2, 5, 1);
            g.setColour (juce::Colours::white.withAlpha (alpha));
            pr (2, 2, 1, 1);
            break;

        case ParticleKind::plus:
            pr (2, 0, 1, 5);
            pr (0, 2, 5, 1);
            break;

        case ParticleKind::note:
            // 6x7 像素八分音符 ♪
            pr (2, 0, 3, 1);
            pr (4, 1, 1, 1);
            pr (2, 1, 1, 4);
            pr (0, 4, 3, 2);
            break;

        case ParticleKind::dust:
            // 任务栏落地像素尘埃团
            pr (0, 1, 3, 2);
            pr (1, 0, 2, 1);
            break;

        case ParticleKind::alert:
            // True Peak 削波警报像素 '!'
            pr (1, 0, 2, 4);
            pr (1, 5, 2, 2);
            break;

        case ParticleKind::crumb:
        default:
            pr (0, 0, 2, 2);
            break;
    }
}

void VirtuPetModule::spawnBeatSparkParticles (float centerX, float footY, int count, bool includeNotes)
{
    auto& rng = juce::Random::getSystemRandom();
    const juce::Colour palette[] = {
        PinkXP::sel,
        juce::Colour (0xffff5c9e),
        juce::Colour (0xff3de0ff),
        juce::Colour (0xffffdf4d)
    };
    for (int i = 0; i < count; ++i)
    {
        if (activeParticles.size() >= 36)
            break;
        FeedParticle p;
        p.kind = (includeNotes && i == 0) ? ParticleKind::note : ParticleKind::star;
        p.x = centerX + (rng.nextFloat() * 2.0f - 1.0f) * (float) (10 * getPetSpriteScale());
        p.y = footY - (float) (4 * getPetSpriteScale());
        p.vx = (rng.nextFloat() * 2.0f - 1.0f) * 1.15f;
        p.vy = (p.kind == ParticleKind::note) ? -(1.05f + rng.nextFloat() * 0.65f)
                                              : -(1.35f + rng.nextFloat() * 0.90f);
        p.maxTicks  = (p.kind == ParticleKind::note) ? 26 : 16;
        p.ticksLeft = p.maxTicks;
        p.colour    = palette[rng.nextInt (4)];
        activeParticles.push_back (p);
    }
}

void VirtuPetModule::spawnLandingDustParticles (float centerX, float footY, int count, bool includeStars)
{
    auto& rng = juce::Random::getSystemRandom();
    for (int i = 0; i < count; ++i)
    {
        if (activeParticles.size() >= 36)
            break;
        FeedParticle p;
        const bool makeStar = includeStars && (i % 2 == 0);
        p.kind = makeStar ? ParticleKind::star : ParticleKind::dust;
        const float side = (i % 2 == 0) ? -1.0f : 1.0f;
        p.x = centerX + side * (4.0f + rng.nextFloat() * 10.0f);
        p.y = footY - 3.0f;
        p.vx = side * (1.2f + rng.nextFloat() * 1.6f);
        p.vy = -(1.0f + rng.nextFloat() * 1.4f);
        p.maxTicks  = makeStar ? 22 : 16;
        p.ticksLeft = p.maxTicks;
        p.colour    = makeStar ? juce::Colour (0xffffdf4d) : PinkXP::hl.withAlpha (0.85f);
        activeParticles.push_back (p);
    }
}

void VirtuPetModule::spawnClipAlertParticles (float centerX, float topY)
{
    for (int i = 0; i < 2; ++i)
    {
        if (activeParticles.size() >= 36)
            break;
        FeedParticle p;
        p.kind = ParticleKind::alert;
        const float side = (i == 0) ? -1.0f : 1.0f;
        p.x = centerX + side * (14.0f * (float) getPetSpriteScale());
        p.y = topY + 2.0f;
        p.vx = side * 0.65f;
        p.vy = -1.1f;
        p.maxTicks  = 24;
        p.ticksLeft = 24;
        p.colour    = juce::Colour (0xffff3868);
        activeParticles.push_back (p);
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
    const auto safe = y2k::petui::computeSafeContentInsets (dlgBounds, false);

    // Frameless floating VirtuPet: keep area outside the rounded/beveled dialog shell
    // 100% transparent (alpha == 0) so no dark rectangular box or corner color bleed appears.
    y2k::petui::drawDialogShell (g, dlgBounds, PinkXP::face, false);

    if (dlgBounds.getHeight() < 52) return;

    {
        juce::Graphics::ScopedSaveState clip (g);
        y2k::petui::clipDialogInterior (g, dlgBounds);

        // 标题栏：裁剪在圆角/切角壳内，绝不刺出四角外沿
        const int titleH = juce::jmin (20, dlgBounds.getHeight() - 32);
        const juce::Rectangle<int> titleRow (dlgBounds.getX() + 2, dlgBounds.getY() + 2,
                                             juce::jmax (1, dlgBounds.getWidth() - 4), titleH);
        y2k::petui::drawDialogTitleBar (g, dlgBounds, titleRow, "r u sure?", 10.0f);
        g.setColour (PinkXP::titleBarDividerColour());
        g.fillRect (titleRow.getX(), titleRow.getBottom(), titleRow.getWidth(), 1);

        auto cancelBounds  = getButtonBounds (0);
        auto confirmBounds = getButtonBounds (1);

        // 正文卡片槽（采用无圆角溢出的 drawDialogShell(..., true)）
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
        const int bodyInsetX = juce::jmax (6, safe.left);
        const int bodyTop = titleRow.getBottom() + 4;
        const int bodyH   = juce::jmax (1, cancelBounds.getY() - bodyTop - ((chromeDlg || glassDlg || neonDlg || crtDlg) ? 6 : 4));
        const juce::Rectangle<int> bodyArea (dlgBounds.getX() + bodyInsetX, bodyTop,
                                             juce::jmax (1, dlgBounds.getWidth() - bodyInsetX * 2), bodyH);
        if (bodyArea.getHeight() >= 14)
        {
            y2k::petui::drawDialogShell (g, bodyArea, cardFill, true);

            g.setColour (PinkXP::readableInkOn (cardFill));
            g.setFont (PinkXP::getFont (9.0f));
            g.drawFittedText (y2k::tr ("say bye to ur pet? :)\ncan't undo this~"),
                              bodyArea.reduced (4, 2),
                              juce::Justification::centred, 2);
        }

        if ((chromeDlg || glassDlg || neonDlg || crtDlg) && cancelBounds.getY() - bodyArea.getBottom() >= 4)
        {
            const int seamY = cancelBounds.getY() - 3;
            const int seamW = juce::jmax (1, dlgBounds.getWidth() - bodyInsetX * 2);
            if (chromeDlg)
            {
                g.setColour (PinkXP::dark.withAlpha (isDarkFace ? 0.72f : 0.48f));
                g.fillRect (dlgBounds.getX() + bodyInsetX, seamY, seamW, 1);
                g.setColour (PinkXP::hl.interpolatedWith (juce::Colours::white, 0.50f)
                                       .withAlpha (isDarkFace ? 0.26f : 0.74f));
                g.fillRect (dlgBounds.getX() + bodyInsetX, seamY + 1, seamW, 1);
            }
            else if (glassDlg)
            {
                g.setColour (PinkXP::dark.withAlpha (isDarkFace ? 0.28f : 0.16f));
                g.fillRect (dlgBounds.getX() + bodyInsetX, seamY, seamW, 1);
                g.setColour (juce::Colours::white.withAlpha (isDarkFace ? 0.16f : 0.65f));
                g.fillRect (dlgBounds.getX() + bodyInsetX, seamY + 1, seamW, 1);
            }
            else
            {
                g.setColour (PinkXP::sel.withAlpha (neonDlg ? 0.72f : 0.65f));
                g.fillRect (dlgBounds.getX() + bodyInsetX, seamY, seamW, 1);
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
                    const auto rf = r.toFloat();
                    const float rad = juce::jmin (tokens.controlRadius, rf.getHeight() * 0.45f);
                    fill = hovered ? PinkXP::sel.brighter (0.08f) : PinkXP::sel;
                    g.setColour (fill);
                    if (rad > 0.01f)
                    {
                        g.fillRoundedRectangle (rf, rad);
                        g.setColour (PinkXP::sel.darker (0.18f));
                        g.drawRoundedRectangle (rf.reduced (0.5f), rad, 1.0f);
                    }
                    else
                    {
                        g.fillRect (r);
                        g.setColour (PinkXP::sel.darker (0.18f));
                        g.drawRect (r, 1);
                    }
                }
                else
                {
                    fill = PinkXP::btnFace;
                    PinkXP::Craft::drawControlChrome (g, r, fill, state);
                }
            }
            else if (chromeDlg || glassDlg || neonDlg || crtDlg)
            {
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

    y2k::petui::drawDialogShellRimOverlay (g, dlgBounds, PinkXP::face, false);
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
    auto area = getBounds();
   #if defined(Y2K_PETJAM_INTEGRATED)
    if (roomSurface_)
    {
        ws = roomSurface_.getComponent();
        area = ws->getLocalBounds();
        setFocusVisual (false);
    }
   #endif
    if (ws == nullptr) return;

    confirmOverlay = std::make_unique<VirtuPetConfirmOverlay> (
        area,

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

   #if defined(Y2K_PETJAM_INTEGRATED)
    if (roomSurface_) confirmOverlay->getProperties().set ("petjam.roomInput", true);
   #endif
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

// ==========================================================
// #1 切歌吐槽 & 单曲循环彩蛋（SMTC / Winamp 联动）
// ==========================================================
void VirtuPetModule::setNowPlayingTrack (const juce::String& title,
                                         const juce::String& artist,
                                         bool isPlaying,
                                         bool trackRestarted)
{
   #if defined(Y2K_PETJAM_INTEGRATED)
    if (stored_) return;
   #endif
    if (! isPlaying || title.trim().isEmpty())
        return;

    const auto cleanTitle = title.trim().substring (0, 26);
    const auto cleanArtist = artist.trim().substring (0, 24);
    const auto key = (cleanArtist.isNotEmpty() ? (cleanTitle + " - " + cleanArtist) : cleanTitle);

    const bool isNewTrack = (key != currentTrackKey_);
    if (isNewTrack)
    {
        currentTrackKey_   = key;
        currentTrackTitle_ = cleanTitle;
        consecutiveSameTrackPlays_ = 1;
        if (trackPlayCounts_.size() >= 32 && trackPlayCounts_.find (cleanTitle) == trackPlayCounts_.end())
            trackPlayCounts_.erase (trackPlayCounts_.begin());
        const int totalPlays = ++trackPlayCounts_[cleanTitle];
        if (totalPlays > favoriteTrackCount_)
        {
            favoriteTrackCount_ = totalPlays;
            favoriteTrackTitle_ = cleanTitle;
        }
    }
    else if (trackRestarted)
    {
        ++consecutiveSameTrackPlays_;
        const int totalPlays = ++trackPlayCounts_[cleanTitle];
        if (totalPlays > favoriteTrackCount_)
        {
            favoriteTrackCount_ = totalPlays;
            favoriteTrackTitle_ = cleanTitle;
        }
    }
    else
    {
        return;
    }

    if (isInEggPhase() || motionMode == MotionMode::dead || focused)
        return;

    // 单曲循环 >= 3 遍彩蛋（优先触发，不受普通切歌 8s 冷却压制）
    if (trackRestarted && consecutiveSameTrackPlays_ >= 3)
    {
        trackBanterCooldownTicks_ = 160;
        interactiveBubbleIsClipAlert_ = false;
        showInteractiveBubble (y2k::trf (juce::String::fromUTF8 ("Loop #{0} of {1} — something on your mind? \xe2\x99\xa5"),
                                         juce::String (consecutiveSameTrackPlays_),
                                         cleanTitle),
                               64);
        return;
    }

    // 切到新歌时偶尔吐槽（带真实 BPM 或曲名，12s 冷却不刷屏）
    if (isNewTrack && key != lastAnnouncedTrackKey_ && trackBanterCooldownTicks_ == 0 && interactiveBubbleTicks <= 0)
    {
        lastAnnouncedTrackKey_    = key;
        trackBanterCooldownTicks_ = 240; // 12s 冷却
        const float activeBpm = (audioTelemetry_.bpm >= 60.0f) ? audioTelemetry_.bpm : estimatedLiveBpm_;
        interactiveBubbleIsClipAlert_ = false;
        if (activeBpm >= 118.0f)
        {
            showInteractiveBubble (y2k::trf (juce::String::fromUTF8 ("{0} ({1} BPM) — warming up! \xe2\x99\xaa"),
                                             cleanTitle,
                                             juce::String ((int) std::round (activeBpm))),
                                   56);
        }
        else
        {
            showInteractiveBubble (y2k::trf (juce::String::fromUTF8 ("Now spinning: {0} \xe2\x99\xaa"), cleanTitle), 52);
        }
    }
}

// ==========================================================
// #2 长期听歌口味画像（音频人格演化）
// ==========================================================
void VirtuPetModule::stepMusicTasteProfile (double dtSec,
                                            float bass,
                                            float mid,
                                            float high,
                                            float rms,
                                            float truePeakDb)
{
    if (isInEggPhase() || motionMode == MotionMode::dead || dtSec <= 0.0)
        return;

    if (rms <= 0.04f && bass <= 0.22f)
        return;

    tasteAccumSec_ += dtSec;
    if (tasteAccumSec_ < 1.0)
        return;

    const double stepSec = tasteAccumSec_;
    tasteAccumSec_ = 0.0;
    const int localHour = juce::Time::getCurrentTime().getHours();
    const bool isBassHeavy = (bass >= 0.45f && bass >= mid * 0.65f);
    recordMusicTasteSampleForTest (stepSec, isBassHeavy ? bass : 0.0f, high, rms, truePeakDb, localHour);
}

void VirtuPetModule::recordMusicTasteSampleForTest (double seconds,
                                                    float bass01,
                                                    float high01,
                                                    float rms01,
                                                    float truePeakDb,
                                                    int localHour)
{
    if (seconds <= 0.0)
        return;

    tasteTotalMusicSec_ += seconds;
    if (bass01 >= 0.45f)
        tasteBassSec_ += seconds;
    if (high01 >= 0.42f)
        tasteHighSec_ += seconds;
    if (localHour >= 23 || localHour < 5)
        tasteLateNightSec_ += seconds;
    if (rms01 >= 0.25f || truePeakDb >= -1.5f)
        tasteLoudMixSec_ += seconds;
}

VirtuPetModule::MusicTastePersona VirtuPetModule::getMusicTastePersona() const noexcept
{
    if (tasteTotalMusicSec_ < 180.0) // 累计听满 3 分钟解锁首批口味标签
        return MusicTastePersona::undiscovered;

    const double bassRatio  = tasteBassSec_      / tasteTotalMusicSec_;
    const double nightRatio = tasteLateNightSec_ / tasteTotalMusicSec_;
    const double highRatio  = tasteHighSec_      / tasteTotalMusicSec_;
    const double mixRatio   = tasteLoudMixSec_   / tasteTotalMusicSec_;

    if (nightRatio >= 0.45 && bassRatio < 0.45)
        return MusicTastePersona::nightLofi;
    if (bassRatio >= 0.42)
        return MusicTastePersona::bassHead;
    if (highRatio >= 0.40)
        return MusicTastePersona::cyberTreble;
    if (mixRatio >= 0.45)
        return MusicTastePersona::mixInspector;
    return MusicTastePersona::allRounder;
}

static juce::String formatMusicTastePersonaId (int personaInt)
{
    switch (static_cast<VirtuPetModule::MusicTastePersona> (juce::jlimit (0, 5, personaInt)))
    {
        case VirtuPetModule::MusicTastePersona::bassHead:     return y2k::tr ("Sub-Bass Addict");
        case VirtuPetModule::MusicTastePersona::nightLofi:    return y2k::tr ("Late-Night Lo-Fi");
        case VirtuPetModule::MusicTastePersona::cyberTreble:  return y2k::tr ("Cyber Hi-Hat Fanatic");
        case VirtuPetModule::MusicTastePersona::mixInspector: return y2k::tr ("Mix-Room Inspector");
        case VirtuPetModule::MusicTastePersona::allRounder:   return y2k::tr ("All-Genre Explorer");
        case VirtuPetModule::MusicTastePersona::undiscovered:
        default:                                              return y2k::tr ("Developing Taste...");
    }
}

juce::String VirtuPetModule::getMusicTastePersonaTitle() const
{
    return formatMusicTastePersonaId ((int) getMusicTastePersona());
}

// ==========================================================
// #3 混音室削波 / 反相互动急救安抚
// ==========================================================
bool VirtuPetModule::sootheStudioAlertNow()
{
    if (! isStudioAlertWaitingSoothe())
        return false;

    const bool wasPhase = (antiPhaseAlertTicks_ > 0);
    clipAlertTicks_       = 0;
    clipShakeOffsetX_     = 0.0f;
    consecutiveClipCount_ = 0;
    antiPhaseAlertTicks_  = 0;
    antiPhaseHoldTicks_   = 0;

    const auto sz = getScaledFrameSize (getCurrentFrame());
    spawnFeedParticles (petGroundAnchorX, petPos.y + 4.0f, 6, false, true);
    if (hasAnimation ((int) PetAnim::talkHappy))
        forceAnimation ((int) PetAnim::talkHappy, true);

    static const char* const kClipJokes[] = {
        "Limiter saved our ears! -0.1 dBTP ♥",
        "Gain staging +100! Thanks boss~",
        "Headroom restored! Zero red LEDs ♪"
    };
    static const char* const kPhaseJokes[] = {
        "Mono-checked! Phase crisis averted ♪",
        "Stereo width tamed! Ears feel crisp again ♥"
    };
    interactiveBubbleIsClipAlert_ = false;
    auto& rng = juce::Random::getSystemRandom();
    const char* line = wasPhase ? kPhaseJokes[rng.nextInt (2)] : kClipJokes[rng.nextInt (3)];
    showInteractiveBubble (y2k::tr (juce::String::fromUTF8 (line)), 56);
    repaintSelfAndParent();
    return true;
}

// ==========================================================
// #4 节拍抛接音符（轻度可忽略迷你互动）
// ==========================================================
void VirtuPetModule::spawnBeatCatchItemNow (bool forceForTest)
{
    if (isInEggPhase() || motionMode == MotionMode::dead)
        return;
    if (beatCatchActive_ && ! forceForTest)
        return;

    const int margin = juce::jmax (24, 14 * getPetSpriteScale());
    const int spanW  = juce::jmax (16, getWidth() - margin * 2);
    auto& rng = juce::Random::getSystemRandom();
    beatCatchActive_     = true;
    beatCatchIsCassette_ = (rng.nextInt (2) == 0);
    beatCatchX_          = (float) (margin + rng.nextInt (spanW));
    beatCatchY_          = (float) juce::jmax (14, 8 * getPetSpriteScale());
    beatCatchVy_         = 1.35f * (float) juce::jmax (1, getPetSpriteScale());
    beatCatchTicksLeft_  = 220; // 足够完整落到地面，绝不在半空提前超时消失！
    beatCatchCooldownTicks_ = 300; // 15s 冷却
    repaintSelfAndParent();
}

juce::Point<int> VirtuPetModule::getBeatCatchCenterForTest() const noexcept
{
    return { (int) std::round (beatCatchX_), (int) std::round (beatCatchY_) };
}

bool VirtuPetModule::tryCatchBeatItemAt (juce::Point<int> localPos)
{
    if (! beatCatchActive_)
        return false;

    const int r = 10 * juce::jmax (1, getPetSpriteScale()) + 10;
    const juce::Rectangle<int> rc ((int) std::round (beatCatchX_) - r,
                                   (int) std::round (beatCatchY_) - r,
                                   r * 2, r * 2);
    if (! rc.contains (localPos))
        return false;

    beatCatchActive_ = false;
    ++beatCatchCombo_;
    spawnFavoriteHeartCritBurst (beatCatchX_, beatCatchY_);
    spawnBeatSparkParticles (beatCatchX_, beatCatchY_, 8, true);

    ensureDailyBondDayCurrent();
    bool grantedBond = false;
    if (dailyBeatCatchBondEarned_ < kDailyBeatCatchBondCap)
    {
        ++dailyBeatCatchBondEarned_;
        addIntimacyPoints (1);
        grantedBond = true;
        syncCurrentPetToDex();
        if (stageCallbacks_.onPersistentStateChanged)
            stageCallbacks_.onPersistentStateChanged();
    }

    interactiveBubbleIsClipAlert_ = false;
    if (grantedBond)
        showInteractiveBubble (y2k::trf (juce::String::fromUTF8 ("BEAT CATCH x{0}! +1 \xe2\x99\xa5"),
                                         juce::String (beatCatchCombo_)), 50);
    else
        showInteractiveBubble (y2k::trf (juce::String::fromUTF8 ("BEAT CATCH x{0}! \xe2\x98\x85"),
                                         juce::String (beatCatchCombo_)), 46);
    y2k::ach::reportPetToyPlayed();
    repaintSelfAndParent();
    return true;
}

void VirtuPetModule::stepBeatCatchMiniGame()
{
    if (beatCatchCooldownTicks_ > 0)
        --beatCatchCooldownTicks_;

    if (isInEggPhase() || motionMode == MotionMode::dead)
    {
        beatCatchActive_ = false;
        return;
    }

    // 重音乐 Groove 期间偶尔在空中飘落一枚可接住的像素黑胶/磁带（15s 冷却）
    if (! beatCatchActive_ && ! offlineDeterministicClock_
        && grooveActiveTicks_ > 20 && beatCatchCooldownTicks_ == 0
        && ! focused && dragMode == DragMode::none && ! desktopFalling_)
    {
        if (juce::Random::getSystemRandom().nextInt (60) == 0)
            spawnBeatCatchItemNow (false);
    }

    if (! beatCatchActive_)
        return;

    --beatCatchTicksLeft_;
    beatCatchY_ += beatCatchVy_;
    beatCatchX_ += std::sin ((float) poopVisualTick_ * 0.16f) * 0.55f;

    const int vinylR = 5 * juce::jmax (1, getPetSpriteScale());
    const float bcMinX = (float) (vinylR + 4);
    const float bcMaxX = (float) juce::jmax ((int) bcMinX + 4, getWidth() - vinylR - 4);
    if (beatCatchX_ <= bcMinX)
    {
        beatCatchX_ = bcMinX;
        triggerPlayWallHit (PlayWallEdge::left, beatCatchY_, false);
    }
    else if (beatCatchX_ >= bcMaxX)
    {
        beatCatchX_ = bcMaxX;
        triggerPlayWallHit (PlayWallEdge::right, beatCatchY_, false);
    }

    // 严格按小精灵真实非透明像素包围盒碰撞判定（绝不碰到 40x40 PNG 顶部/两侧透明空白就提前销毁！）
    const auto petOpaque = getPetOpaqueVisualBounds();
    const juce::Rectangle<int> vinylRc ((int) std::round (beatCatchX_) - vinylR,
                                        (int) std::round (beatCatchY_) - vinylR,
                                        vinylR * 2,
                                        vinylR * 2);
    if (! petOpaque.isEmpty() && petOpaque.intersects (vinylRc))
    {
        tryCatchBeatItemAt ({ (int) std::round (beatCatchX_), (int) std::round (beatCatchY_) });
        return;
    }

    const auto sz = getScaledFrameSize (getCurrentFrame());
    const float floorY = getStageFloorYForHeight (sz.y) + (float) sz.y;
    if (beatCatchTicksLeft_ <= 0 || beatCatchY_ >= floorY)
    {
        beatCatchActive_ = false;
        beatCatchCombo_  = 0;
    }
    enqueuePetDirtyRepaint (getLocalBounds());
}

// ==========================================================
// #5 经典拓麻歌子拉便便 + 横向水波冲走 + 生病像素胶囊
// ==========================================================
void VirtuPetModule::spawnPixelPoopNow()
{
    if (isInEggPhase() || motionMode == MotionMode::dead)
        return;

    if (activePoops_.size() >= 3)
        activePoops_.erase (activePoops_.begin());

    const auto sz = getScaledFrameSize (getCurrentFrame());
    const float floorBottomY = getStageFloorYForHeight (sz.y) + (float) sz.y;
    const float offsetSign = (activePoops_.size() % 2 == 0) ? 1.0f : -1.0f;
    const float offsetPx   = (float) (sz.x / 2 + 12 * juce::jmax (1, getPetSpriteScale())) * offsetSign;
    PixelPoop pp;
    pp.x = juce::jlimit (16.0f, (float) juce::jmax (20, getWidth() - 16), petGroundAnchorX + offsetPx);
    pp.y = floorBottomY;
    pp.ageTicks = 0;
    activePoops_.push_back (pp);
    repaintSelfAndParent();
}

void VirtuPetModule::triggerPoopFlushWave()
{
    if (activePoops_.empty() && ! flushWaveActive_)
        return;

    flushWaveActive_     = true;
    flushWaveProgress01_ = 0.0f;
    repaintSelfAndParent();
}

void VirtuPetModule::stepPoopAndFlushWave()
{
    for (auto& pp : activePoops_)
        ++pp.ageTicks;

    if (! flushWaveActive_)
        return;

    flushWaveProgress01_ += 0.065f; // ~0.75s 横向水波扫屏
    const float waveX = flushWaveProgress01_ * (float) (getWidth() + 36) - 18.0f;

    bool washedAny = false;
    for (auto it = activePoops_.begin(); it != activePoops_.end(); )
    {
        if (it->x <= waveX + 8.0f)
        {
            spawnFeedParticles (it->x, it->y - 10.0f, 4, false, true);
            it = activePoops_.erase (it);
            washedAny = true;
        }
        else
        {
            ++it;
        }
    }

    if (washedAny)
    {
        health = juce::jmin (100.0f, health + 4.0f);
        if (hasAnimation ((int) PetAnim::talkHappy))
            forceAnimation ((int) PetAnim::talkHappy, true);
        interactiveBubbleIsClipAlert_ = false;
        showInteractiveBubble (y2k::tr (juce::String::fromUTF8 ("Sparkling clean!! \xe2\x98\x85")), 48);
        if (stageCallbacks_.onPersistentStateChanged)
            stageCallbacks_.onPersistentStateChanged();
    }

    if (flushWaveProgress01_ >= 1.0f)
    {
        flushWaveActive_     = false;
        flushWaveProgress01_ = 0.0f;
        activePoops_.clear();
    }
    enqueuePetDirtyRepaint (getLocalBounds());
}

bool VirtuPetModule::needsMedicineCapsule() const noexcept
{
    return ! isInEggPhase()
        && motionMode != MotionMode::dead
        && (motionMode == MotionMode::sick || motionMode == MotionMode::criticalSick || health < 50.0f);
}

bool VirtuPetModule::triggerMedicineCapsuleCure()
{
    if (isInEggPhase() || motionMode == MotionMode::dead)
        return false;

    health = juce::jmin (100.0f, juce::jmax (health + 34.0f, 82.0f));
    hunger = juce::jmax (hunger, 58.0f);
    medicineCureFxTicks_ = 36;
    if (motionMode == MotionMode::sick || motionMode == MotionMode::criticalSick)
        switchMotionMode (MotionMode::patrol);

    const auto sz = getScaledFrameSize (getCurrentFrame());
    spawnFeedParticles (petGroundAnchorX, petPos.y + 2.0f, 8, false, true);
    if (hasAnimation ((int) PetAnim::talkHappier))
        forceAnimation ((int) PetAnim::talkHappier, true);
    interactiveBubbleIsClipAlert_ = false;
    showInteractiveBubble (y2k::tr (juce::String::fromUTF8 ("All better!! Thanks for the capsule \xe2\x99\xa5")), 56);
    if (stageCallbacks_.onPersistentStateChanged)
        stageCallbacks_.onPersistentStateChanged();
    repaintSelfAndParent();
    return true;
}

// ==========================================================
// #6 悬空拿零食逗宠（测试辅助 + 交互封装）
// ==========================================================
void VirtuPetModule::beginSnackBaitAtForTest (juce::Point<int> localPos)
{
    if (isInEggPhase())
        return;
    snackBaitActive_           = true;
    snackBaitCursorFollowMode_ = false;
    snackBaitLocalPos_         = localPos;
    snackBaitKind_             = static_cast<SnackKind> (nextSnackKindIdx % 5);
    edgeSittingTicks_          = 0;
}

void VirtuPetModule::startSnackBaitTeaseMode()
{
    if (isInEggPhase() || motionMode == MotionMode::dead)
        return;

    snackBaitActive_           = true;
    snackBaitCursorFollowMode_ = true;
    snackBaitWaitRelease_      = true;
    snackBaitKind_             = static_cast<SnackKind> (nextSnackKindIdx % 5);
    snackBaitLocalPos_         = { getWidth() / 2, juce::jmax (24, getHeight() / 2 - 20) };
    edgeSittingTicks_          = 0;
    interactiveBubbleIsClipAlert_ = false;
    showInteractiveBubble (y2k::tr (juce::String::fromUTF8 ("Click to drop (Shift+Click multi-drop, Right-click/Esc exit) \xe2\x98\x85")), 80);
    repaintSelfAndParent();
}

void VirtuPetModule::cancelSnackBaitTeaseMode()
{
    feedBtnPressed             = false;
    snackBaitActive_           = false;
    snackBaitCursorFollowMode_ = false;
    snackBaitWaitRelease_      = false;
    repaintSelfAndParent();
}

void VirtuPetModule::moveSnackBaitToForTest (juce::Point<int> localPos)
{
    const int minX = 12;
    const int maxX = juce::jmax (16, getWidth() - 12);
    const int minY = 16;
    const int maxY = juce::jmax (20, getHeight() - 14);
    if (localPos.x <= minX)
        triggerPlayWallHit (PlayWallEdge::left,   (float) juce::jlimit (minY, maxY, localPos.y), false);
    else if (localPos.x >= maxX)
        triggerPlayWallHit (PlayWallEdge::right,  (float) juce::jlimit (minY, maxY, localPos.y), false);
    if (localPos.y <= minY)
        triggerPlayWallHit (PlayWallEdge::top,    (float) juce::jlimit (minX, maxX, localPos.x), false);
    else if (localPos.y >= maxY)
        triggerPlayWallHit (PlayWallEdge::bottom, (float) juce::jlimit (minX, maxX, localPos.x), false);

    snackBaitLocalPos_ = { juce::jlimit (minX, maxX, localPos.x),
                           juce::jlimit (minY, maxY, localPos.y) };
}

void VirtuPetModule::releaseSnackBaitForTest()
{
    if (! snackBaitActive_)
        return;
    const auto chosenKind = snackBaitKind_;
    feedBtnPressed             = false;
    snackBaitActive_           = false;
    snackBaitCursorFollowMode_ = false;
    dropSnackAtExactLocalPos (snackBaitLocalPos_, chosenKind);
}

void VirtuPetModule::simulateFeedHoldDragReleaseForTest (juce::Point<int> dragPos, int holdTicksBeforeRelease)
{
    if (isInEggPhase())
        return;
    setFocusVisual (true);
    feedBtnPressed             = true;
    snackBaitActive_           = true;
    snackBaitCursorFollowMode_ = false;
    snackBaitKind_             = static_cast<SnackKind> (nextSnackKindIdx % 5);
    moveSnackBaitToForTest (dragPos);
    // 模拟按住拖出 [FEED] 超过 0.8s 悬停宽限期（甚至意外失去焦点）后松手：零食必须干净落地，绝不卡在鼠标上！
    for (int i = 0; i < holdTicksBeforeRelease; ++i)
        stepHoverHudGrace();
    setFocusVisual (false);
    // 松手逻辑与 mouseUp 完全一致
    if (feedBtnPressed || (snackBaitActive_ && ! snackBaitCursorFollowMode_))
    {
        feedBtnPressed = false;
        const auto chosenKind = snackBaitKind_;
        const auto dropPos    = snackBaitLocalPos_;
        snackBaitActive_           = false;
        snackBaitCursorFollowMode_ = false;
        dropSnackAtExactLocalPos (dropPos, chosenKind);
    }
}

// ==========================================================
// #7 鼠标快速揉头手势（搓头挠痒痒）
// ==========================================================
void VirtuPetModule::triggerHeadRubJoyReaction()
{
    if (isInEggPhase() || motionMode == MotionMode::dead)
        return;

    headRubCooldownTicks_ = 80; // 4s 冷却
    ++headRubTriggerCount_;
    edgeSittingTicks_ = 0;

    bool hitCap = false, onCd = false;
    const int pts = tryGrantPatBondPoint (hitCap, onCd);
    if (pts > 0)
    {
        syncCurrentPetToDex();
        if (stageCallbacks_.onPersistentStateChanged)
            stageCallbacks_.onPersistentStateChanged();
    }

    const auto sz = getScaledFrameSize (getCurrentFrame());
    spawnFeedParticles (petGroundAnchorX, petPos.y + 2.0f, 7, false, false);
    forceAnimation (randomAnimFrom ({ (int) PetAnim::talkShy, (int) PetAnim::talkHappiest }), true);

    static const char* const kRubLines[] = {
        "Hehe~ right behind the ears! ♥",
        "Purr~ keep rubbing right there! ♥",
        "Ticklish!! Best head-rubs ever~ ♥"
    };
    interactiveBubbleIsClipAlert_ = false;
    showInteractiveBubble (y2k::tr (juce::String::fromUTF8 (kRubLines[juce::Random::getSystemRandom().nextInt (3)])), 52);
    repaintSelfAndParent();
}

void VirtuPetModule::simulateHeadRubGestureForTest()
{
    headRubCooldownTicks_ = 0;
    triggerHeadRubJoyReaction();
}

// ==========================================================
// #8 任务栏像素玩具（弹力球 / 迷你磁带）
// ==========================================================
void VirtuPetModule::spawnDesktopToy (DesktopToyKind kind)
{
    if (isInEggPhase() || motionMode == MotionMode::dead || kind == DesktopToyKind::none)
        return;

    const auto sz = getScaledFrameSize (getCurrentFrame());
    const float floorY = getStageFloorYForHeight (sz.y) + (float) sz.y;
    activeToyKind_    = kind;
    toyX_             = juce::jlimit (22.0f, (float) juce::jmax (26, getWidth() - 22),
                                      petGroundAnchorX + (float) (28 * juce::jmax (1, getPetSpriteScale())));
    toyY_             = (kind == DesktopToyKind::bouncyBall) ? juce::jmax (24.0f, floorY - 56.0f) : floorY;
    toyVx_            = (kind == DesktopToyKind::bouncyBall) ? -2.6f : 0.0f;
    toyVy_            = (kind == DesktopToyKind::bouncyBall) ? -3.5f : 0.0f;
    toyIdleTicksLeft_ = 360; // 18s 无互动自动收起
    toyAnimTick_      = 0;
    toyDragging_      = false;
    edgeSittingTicks_ = 0;
    interactiveBubbleIsClipAlert_ = false;
    showInteractiveBubble (kind == DesktopToyKind::bouncyBall
                               ? y2k::tr (juce::String::fromUTF8 ("Bouncy ball!! Let's play! \xe2\x98\x85"))
                               : y2k::tr (juce::String::fromUTF8 ("Retro cassette vibes~ \xe2\x99\xaa")),
                           46);
    y2k::ach::reportPetToyPlayed();
    repaintSelfAndParent();
}

juce::Rectangle<int> VirtuPetModule::getDesktopToyHitBounds() const
{
    if (activeToyKind_ == DesktopToyKind::none)
        return {};
    const int p  = juce::jmax (1, getPetSpriteScale());
    const int cx = (int) std::round (toyX_);
    const int by = (int) std::round (toyY_);
    if (activeToyKind_ == DesktopToyKind::miniCassette)
        return { cx - 8 * p - 6, by - 10 * p - 6, 16 * p + 12, 10 * p + 10 };
    return { cx - 7 * p - 6, by - 12 * p - 6, 14 * p + 12, 12 * p + 10 };
}

juce::Point<int> VirtuPetModule::getDesktopToyCenterForTest() const noexcept
{
    const auto rc = getDesktopToyHitBounds();
    return rc.isEmpty() ? juce::Point<int> {} : rc.getCentre();
}

void VirtuPetModule::dismissDesktopToy()
{
    activeToyKind_             = DesktopToyKind::none;
    toyDragging_               = false;
    toyDraggedBeyondThreshold_ = false;
    toyIdleTicksLeft_          = 0;
    repaintSelfAndParent();
}

bool VirtuPetModule::confiscateDesktopToy()
{
    if (activeToyKind_ == DesktopToyKind::none)
        return false;

    const auto takenKind = activeToyKind_;
    const float oldX = toyX_;
    const float oldY = toyY_;
    const int scale  = juce::jmax (1, getPetSpriteScale());

    dismissDesktopToy();

    // 没收瞬间爆出一小团复古“噗！”烟尘/惊叹像素粒子
    if (activeParticles.size() < 24)
    {
        auto& rng = juce::Random::getSystemRandom();
        for (int i = 0; i < 4; ++i)
        {
            FeedParticle p;
            p.kind      = (i == 0) ? ParticleKind::alert : ParticleKind::dust;
            p.x         = oldX + (rng.nextFloat() - 0.5f) * (float) (6 * scale);
            p.y         = oldY - (float) (5 * scale);
            p.vx        = (rng.nextFloat() - 0.5f) * 2.6f;
            p.vy        = -(1.0f + rng.nextFloat() * 1.8f);
            p.maxTicks  = 14 + rng.nextInt (6);
            p.ticksLeft = p.maxTicks;
            p.colour    = (i == 0) ? PinkXP::pink500 : juce::Colour (0xfffff5d6);
            activeParticles.push_back (p);
        }
    }

    if (! isInEggPhase() && motionMode != MotionMode::dead)
    {
        // 转头看向玩具消失的方向，露出气鼓鼓/委屈表情并弹出专属吐槽！
        const float dx = oldX - petGroundAnchorX;
        if (std::abs (dx) > 4.0f)
        {
            patrolFaceLeft = (dx < 0.0f);
            patrolMirrorX  = (dx > 0.0f);
        }
        forceAnimation (randomAnimFrom ({ (int) PetAnim::angry,
                                          (int) PetAnim::shocked,
                                          (int) PetAnim::talkNegative,
                                          (int) PetAnim::talkVeryNegative }), true);

        static const char* const kBallConfiscateLines[] = {
            "Hey!! Give my bouncy ball back!!",
            "Confiscated?! I was mid-combo!",
            "Meanie~ One more bounce, please?",
            "No fair! Who confiscates a pixel ball?!"
        };
        static const char* const kTapeConfiscateLines[] = {
            "Hey! Give back my mixtape!!",
            "Wait - my favorite B-side was playing!",
            "Confiscated?! That tape had rare lo-fi!",
            "Rude! You did not even rewind it first!"
        };
        const auto& pool = (takenKind == DesktopToyKind::miniCassette) ? kTapeConfiscateLines : kBallConfiscateLines;
        const auto line = y2k::tr (pool[juce::Random::getSystemRandom().nextInt (4)]);
        interactiveBubbleIsClipAlert_ = false;
        showInteractiveBubble (line, 64);
    }

    y2k::ach::reportPetToyPlayed();
    repaintSelfAndParent();
    return true;
}

bool VirtuPetModule::dispatchToysMiniGameMenuAction (int menuItemId)
{
    if (menuItemId == 41)
        spawnDesktopToy (DesktopToyKind::bouncyBall);
    else if (menuItemId == 42)
        spawnDesktopToy (DesktopToyKind::miniCassette);
    else if (menuItemId == 43)
        confiscateDesktopToy();
    else if (menuItemId == 44)
        spawnBeatCatchItemNow (true);
    else
        return false;

    y2k::ach::reportPetToyPlayed();
    return true;
}

bool VirtuPetModule::tryClickToyAtForTest (juce::Point<int> localPos)
{
    if (activeToyKind_ == DesktopToyKind::none)
        return false;
    if (! getDesktopToyHitBounds().contains (localPos))
        return false;
    return confiscateDesktopToy();
}

void VirtuPetModule::stepDesktopToyPhysics()
{
    if (activeToyKind_ == DesktopToyKind::none)
        return;

    if (isInEggPhase() || motionMode == MotionMode::dead)
    {
        dismissDesktopToy();
        return;
    }

    ++toyAnimTick_;
    if (toyKickCooldownTicks_ > 0)
        --toyKickCooldownTicks_;
    if (toyDragging_)
        return;

    const auto sz = getScaledFrameSize (getCurrentFrame());
    const float floorBottomY = getStageFloorYForHeight (sz.y) + (float) sz.y;
    const int scale = juce::jmax (1, getPetSpriteScale());
    const int ballR = 5 * scale;
    const float minX = (float) (ballR + 4);
    const float maxX = (float) juce::jmax ((int) minX + 4, getWidth() - ballR - 4);

    if (activeToyKind_ == DesktopToyKind::bouncyBall)
    {
        toyVy_ = juce::jmin (16.0f, toyVy_ + 0.78f);
        toyX_ += toyVx_;
        toyY_ += toyVy_;
        toyVx_ *= 0.985f;

        if (toyX_ <= minX)
        {
            toyX_  = minX;
            toyVx_ = std::abs (toyVx_) * 0.80f;
            triggerPlayWallHit (PlayWallEdge::left, toyY_ - (float) ballR, true);
        }
        else if (toyX_ >= maxX)
        {
            toyX_  = maxX;
            toyVx_ = -std::abs (toyVx_) * 0.80f;
            triggerPlayWallHit (PlayWallEdge::right, toyY_ - (float) ballR, true);
        }

        const float minTopY = (float) (ballR * 2 + 4);
        if (toyY_ <= minTopY)
        {
            toyY_  = minTopY;
            toyVy_ = std::abs (toyVy_) * 0.72f;
            triggerPlayWallHit (PlayWallEdge::top, toyX_, true);
        }

        if (toyY_ >= floorBottomY)
        {
            toyY_ = floorBottomY;
            if (std::abs (toyVy_) > 3.2f)
                triggerPlayWallHit (PlayWallEdge::bottom, toyX_, false);
            if (std::abs (toyVy_) > 1.8f)
                toyVy_ = -std::abs (toyVy_) * 0.76f;
            else
                toyVy_ = 0.0f;
        }

        // 严格按小精灵真实非透明像素包围盒（getPetOpaqueVisualBounds）判定顶球接触，
        // 彻底杜绝碰到 PNG 透明边距就提前弹飞或消失！
        const auto petOpaque = getPetOpaqueVisualBounds();
        const juce::Rectangle<int> ballRc ((int) std::round (toyX_) - ballR,
                                           (int) std::round (toyY_) - ballR * 2,
                                           ballR * 2,
                                           ballR * 2);
        if (motionMode == MotionMode::patrol && ! desktopFalling_ && activeSnacks.empty() && ! snackBaitActive_)
        {
            if (toyKickCooldownTicks_ == 0 && ! petOpaque.isEmpty() && petOpaque.intersects (ballRc))
            {
                const float kickDir = (toyX_ >= (float) petOpaque.getCentreX()) ? 1.0f : -1.0f;
                toyVx_ = kickDir * (3.2f + juce::Random::getSystemRandom().nextFloat() * 2.4f);
                toyVy_ = -(5.8f + juce::Random::getSystemRandom().nextFloat() * 2.6f);
                toyKickCooldownTicks_ = 8;
                toyIdleTicksLeft_     = 360; // 只要还在玩球就绝不中途消失！
                spawnBeatSparkParticles (toyX_, toyY_ - (float) ballR, 3, false);
            }
            else if (std::abs (toyX_ - petGroundAnchorX) > (float) juce::jmax (8, petOpaque.getWidth() / 2))
            {
                const float chase = juce::jlimit (-1.5f, 1.5f, (toyX_ - petGroundAnchorX) * 0.08f);
                petGroundAnchorX = juce::jlimit (20.0f, (float) juce::jmax (24, getWidth() - 20), petGroundAnchorX + chase);
                patrolFaceLeft = (chase < 0.0f);
                patrolMirrorX  = (chase > 0.0f);
            }
        }

        // 弹力球仍在空中弹跳时暂停自动收起倒计时，仅静置落地后才开始计时
        if (toyY_ < floorBottomY - 2.0f || std::abs (toyVx_) > 0.4f || std::abs (toyVy_) > 0.4f)
        {
            enqueuePetDirtyRepaint (getLocalBounds());
            return;
        }
    }
    else if (activeToyKind_ == DesktopToyKind::miniCassette)
    {
        toyY_ = floorBottomY;
        // 磁带在听歌时不会自动收起；静音倒计时结束后自动收起
        if (signalLevel01 > 0.03f)
            toyIdleTicksLeft_ = juce::jmax (toyIdleTicksLeft_, 180);
    }

    if (--toyIdleTicksLeft_ <= 0)
        dismissDesktopToy();
    else
        enqueuePetDirtyRepaint (getLocalBounds());
}

bool VirtuPetModule::hasActiveWallHitFx() const noexcept
{
    for (const auto& fx : wallHitFx_)
        if (fx.ticksLeft > 0)
            return true;
    return false;
}

int VirtuPetModule::getWallHitTicksForTest (int edgeIndex) const noexcept
{
    if (edgeIndex < 0 || edgeIndex >= 4)
        return 0;
    return wallHitFx_[(size_t) edgeIndex].ticksLeft;
}

bool VirtuPetModule::isPlayZoneFrameVisibleForTest() const noexcept
{
    return snackBaitActive_ || (toyDragging_ && toyDraggedBeyondThreshold_);
}

void VirtuPetModule::triggerPlayWallHit (PlayWallEdge edge, float contactCoord, bool spawnSparks)
{
    const size_t idx = (size_t) edge;
    if (idx >= wallHitFx_.size())
        return;

    const bool wasFreshHit = (wallHitFx_[idx].ticksLeft <= 6);
    wallHitFx_[idx].ticksLeft    = 12;
    wallHitFx_[idx].contactCoord = contactCoord;

    if (spawnSparks && wasFreshHit && activeParticles.size() < 24)
    {
        const float sx = (edge == PlayWallEdge::left)  ? 6.0f
                       : (edge == PlayWallEdge::right) ? (float) juce::jmax (10, getWidth() - 6)
                       : contactCoord;
        const float sy = (edge == PlayWallEdge::top)    ? 6.0f
                       : (edge == PlayWallEdge::bottom) ? (float) juce::jmax (10, getHeight() - 6)
                       : contactCoord;
        auto& rng = juce::Random::getSystemRandom();
        for (int i = 0; i < 3; ++i)
        {
            FeedParticle p;
            p.kind      = (i == 0) ? ParticleKind::star : ParticleKind::dust;
            p.x         = sx;
            p.y         = sy;
            p.vx        = (edge == PlayWallEdge::left)  ? (1.2f + rng.nextFloat() * 1.8f)
                        : (edge == PlayWallEdge::right) ? -(1.2f + rng.nextFloat() * 1.8f)
                        : ((rng.nextFloat() - 0.5f) * 2.8f);
            p.vy        = (edge == PlayWallEdge::top)    ? (0.9f + rng.nextFloat() * 1.5f)
                        : (edge == PlayWallEdge::bottom) ? -(1.2f + rng.nextFloat() * 1.6f)
                        : ((rng.nextFloat() - 0.5f) * 2.4f);
            p.maxTicks  = 11 + rng.nextInt (5);
            p.ticksLeft = p.maxTicks;
            p.colour    = (i == 0) ? juce::Colour (0xffffdf4d)
                                   : ((edge == PlayWallEdge::top || edge == PlayWallEdge::bottom)
                                          ? juce::Colour (0xff38d9ff)
                                          : PinkXP::pink500);
            activeParticles.push_back (p);
        }
    }

    enqueuePetDirtyRepaint (getLocalBounds());
}

void VirtuPetModule::stepPlayWallHitFx()
{
    for (auto& fx : wallHitFx_)
    {
        if (fx.ticksLeft > 0)
            --fx.ticksLeft;
    }
}

void VirtuPetModule::drawPlayAreaBoundaryOverlay (juce::Graphics& g, int stageBottomY, int spriteScale) const
{
    const bool showGuideFrame = (snackBaitActive_ || (toyDragging_ && toyDraggedBeyondThreshold_));
    int maxWallTicks = 0;
    for (const auto& w : wallHitFx_)
        maxWallTicks = juce::jmax (maxWallTicks, w.ticksLeft);

    if (! showGuideFrame && maxWallTicks <= 0)
        return;

    const int leftX   = 2;
    const int topY    = 2;
    const int rightX  = juce::jmax (leftX + 16, getWidth() - 3);
    const int bottomY = juce::jmax (topY + 16, juce::jmin (getHeight() - 2, stageBottomY));
    const int boxW    = rightX - leftX + 1;
    const int boxH    = bottomY - topY + 1;

    const auto darkOutline = juce::Colour (0xff2b1628);
    const auto accentPink  = moduleAccent (PinkXP::pink500, .75f);
    const auto accentCyan  = moduleAccent (juce::Colour (0xff38d9ff), .43f);

    // 1) 轻盈 Y2K 像素虚线围栏 + 四角硬边取景框（拿零食逗宠 / 拖弹力球期间常显；弹球撞墙瞬间淡影回显）
    const float frameAlpha = showGuideFrame ? 0.78f
                                            : juce::jlimit (0.0f, 0.42f, (float) maxWallTicks / 16.0f);
    if (frameAlpha > 0.04f)
    {
        if (showGuideFrame)
        {
            g.setColour (accentPink.withAlpha (0.48f));
            for (int x = leftX + 10; x < rightX - 10; x += 9)
            {
                const int seg = juce::jmin (4, rightX - 10 - x);
                if (seg > 0)
                {
                    g.fillRect (x, topY,    seg, 1);
                    g.fillRect (x, bottomY, seg, 1);
                }
            }
            for (int y = topY + 10; y < bottomY - 10; y += 9)
            {
                const int seg = juce::jmin (4, bottomY - 10 - y);
                if (seg > 0)
                {
                    g.fillRect (leftX,  y, 1, seg);
                    g.fillRect (rightX, y, 1, seg);
                }
            }
        }

        const int leg = juce::jmin (10, juce::jmin (boxW / 4, boxH / 4));
        auto drawCorner = [&] (int cx, int cy, int dx, int dy)
        {
            const int hx = (dx > 0) ? cx : (cx - leg + 1);
            const int vy = (dy > 0) ? cy : (cy - leg + 1);
            const int tx = (dx > 0) ? cx : (cx - 1);
            const int ty = (dy > 0) ? cy : (cy - 1);
            g.setColour (darkOutline.withAlpha (frameAlpha * 0.72f));
            g.fillRect (hx - 1, ty - 1, leg + 2, 4);
            g.fillRect (tx - 1, vy - 1, 4, leg + 2);
            g.setColour (accentPink.withAlpha (frameAlpha));
            g.fillRect (hx, ty, leg, 2);
            g.fillRect (tx, vy, 2, leg);
        };
        drawCorner (leftX,  topY,    +1, +1);
        drawCorner (rightX, topY,    -1, +1);
        drawCorner (leftX,  bottomY, +1, -1);
        drawCorner (rightX, bottomY, -1, -1);

        if (showGuideFrame)
        {
            const auto tagText = y2k::tr ("PLAY ZONE");
            const auto tagFont = PinkXP::getFont (7.5f, juce::Font::bold);
            const int tagW = juce::jlimit (44, juce::jmax (44, boxW - 24),
                                           (int) std::ceil (tagFont.getStringWidthFloat (tagText)) + 10);
            const juce::Rectangle<int> tagRc (leftX + 12, topY + 3, tagW, 13);
            g.setColour (PinkXP::face.withAlpha (0.92f));
            g.fillRect (tagRc);
            g.setColour (accentPink);
            g.drawRect (tagRc, 1);
            g.setColour (PinkXP::ink);
            PinkXP::SymbolGlyphs::drawText (g, tagText, tagRc.reduced (2, 0), juce::Justification::centred, tagFont);
        }
    }

    // 2) 街机像素能量碰撞条（任意元素触碰/反弹左/右/上/下边时，在精确触点亮起硬边弹射灯条 + 向内箭头！）
    const int barLen = juce::jlimit (24, 52, 26 * juce::jmax (1, spriteScale));
    for (int idx = 0; idx < 4; ++idx)
    {
        const auto& fx = wallHitFx_[(size_t) idx];
        if (fx.ticksLeft <= 0)
            continue;

        const float t = juce::jlimit (0.0f, 1.0f, (float) fx.ticksLeft / 12.0f);
        const bool hotCore = (fx.ticksLeft >= 6);
        const auto edge = static_cast<PlayWallEdge> (idx);
        const auto barCol = (edge == PlayWallEdge::top || edge == PlayWallEdge::bottom) ? accentCyan : accentPink;

        if (edge == PlayWallEdge::left || edge == PlayWallEdge::right)
        {
            const int cy = juce::jlimit (topY + barLen / 2 + 2,
                                         juce::jmax (topY + barLen / 2 + 2, bottomY - barLen / 2 - 2),
                                         (int) std::round (fx.contactCoord));
            const int by = cy - barLen / 2;
            const int bx = (edge == PlayWallEdge::left) ? leftX : (rightX - 1);

            g.setColour (darkOutline.withAlpha (0.72f * t));
            g.fillRect (bx - 1, by - 1, 4, barLen + 2);
            g.setColour (barCol.withAlpha (0.96f * t));
            g.fillRect (bx, by, 2, barLen);
            if (hotCore)
            {
                g.setColour (juce::Colours::white.withAlpha (t));
                g.fillRect (bx + ((edge == PlayWallEdge::left) ? 1 : 0), by + barLen / 4, 1, juce::jmax (4, barLen / 2));
                const int ax = (edge == PlayWallEdge::left) ? (leftX + 5) : (rightX - 7);
                const int dir = (edge == PlayWallEdge::left) ? 1 : -1;
                g.setColour (barCol.withAlpha (0.95f * t));
                g.fillRect (ax,           cy - 2, 1, 5);
                g.fillRect (ax + dir,     cy - 1, 1, 3);
                g.fillRect (ax + dir * 2, cy,     1, 1);
            }
        }
        else
        {
            const int cx = juce::jlimit (leftX + barLen / 2 + 2,
                                         juce::jmax (leftX + barLen / 2 + 2, rightX - barLen / 2 - 2),
                                         (int) std::round (fx.contactCoord));
            const int bx = cx - barLen / 2;
            const int by = (edge == PlayWallEdge::top) ? topY : (bottomY - 1);

            g.setColour (darkOutline.withAlpha (0.72f * t));
            g.fillRect (bx - 1, by - 1, barLen + 2, 4);
            g.setColour (barCol.withAlpha (0.96f * t));
            g.fillRect (bx, by, barLen, 2);
            if (hotCore)
            {
                g.setColour (juce::Colours::white.withAlpha (t));
                g.fillRect (bx + barLen / 4, by + ((edge == PlayWallEdge::top) ? 1 : 0), juce::jmax (4, barLen / 2), 1);
                const int ay = (edge == PlayWallEdge::top) ? (topY + 5) : (bottomY - 7);
                const int dir = (edge == PlayWallEdge::top) ? 1 : -1;
                g.setColour (barCol.withAlpha (0.95f * t));
                g.fillRect (cx - 2, ay,           5, 1);
                g.fillRect (cx - 1, ay + dir,     3, 1);
                g.fillRect (cx,     ay + dir * 2, 1, 1);
            }
        }
    }
}

// ==========================================================
// #9 自主跳上平台（任务栏 <-> 模块抬头 / 控制栏）& 边缘坐下晃脚
// ==========================================================
bool VirtuPetModule::tryAutonomousPlatformHopNow (bool forceForTest)
{
   #if defined(Y2K_PETJAM_INTEGRATED)
    if (jamAnchored_ || shopVisible_) return false;
   #endif
    if (isInEggPhase()
        || (motionMode != MotionMode::patrol && motionMode != MotionMode::eating)
        || desktopFalling_
        || dragMode != DragMode::none
        || snackBaitActive_)
        return false;

    if (! stageCallbacks_.getWindowScreenBounds
        || ! stageCallbacks_.getMonitorWorkArea
        || ! stageCallbacks_.moveWindowTopLeft)
        return false;

    const auto win  = stageCallbacks_.getWindowScreenBounds();
    const auto work = stageCallbacks_.getMonitorWorkArea();
    if (win.isEmpty() || work.isEmpty())
        return false;

    const int footOffset = getFootOffsetFromWinTop();
    const float anchorX  = hasPetPosition ? petGroundAnchorX : ((float) win.getWidth() * 0.5f);
    const int footX      = win.getX() + (int) std::round (anchorX);
    const int footY      = win.getY() + footOffset;
    const auto surfaces  = getEffectiveLandingSurfaces();

    if (perchedSurfaceKind_ == SurfaceKind::taskbar)
    {
        // 寻找正上方 180px 内水平覆盖脚底的模块抬头 / 底部控制栏，蓄力跃上去看波形！
        const LandingSurface* target = nullptr;
        int bestDeltaY = 181;
        for (const auto& s : surfaces)
        {
            if (s.kind == SurfaceKind::taskbar)
                continue;
            if (footX >= s.leftX + 12 && footX <= s.rightX - 12)
            {
                if (computeWindowYForSurface (s, win.getHeight()) < work.getY())
                    continue;
                const int dy = footY - s.surfaceY;
                if (dy >= 18 && dy < bestDeltaY)
                {
                    bestDeltaY = dy;
                    target = &s;
                }
            }
        }
        if (target == nullptr)
            return false;

        // 精准抛物线初速 vy = -sqrt(2 * g * (dy + 34))，最高点稳稳越过目标台面后落上去！
        constexpr float gAir = 1.35f;
        const float vy = -std::sqrt (2.0f * gAir * (float) (bestDeltaY + 34));
        perchedSurfaceTracked_  = false;
        desktopFalling_         = true;
        desktopWindowPosF_      = win.getPosition().toFloat();
        desktopAirVx_           = 0.0f;
        desktopAirVy_           = juce::jlimit (-24.0f, -6.0f, vy);
        desktopFallStartHeight_ = 0.0f;
        landingSquashTicks_     = 2;
        switchMotionMode (MotionMode::falling);
        if (! forceForTest && interactiveBubbleTicks <= 0 && ! focused)
        {
            interactiveBubbleIsClipAlert_ = false;
            showInteractiveBubble (y2k::tr (juce::String::fromUTF8 ("Hopping up to check the meters! \xe2\x99\xaa")), 48);
        }
        autoHopCooldownTicks_ = 1200; // ~60s 冷却
        repaintSelfAndParent();
        return true;
    }

    // 若已站在模块抬头/控制栏上，纵身一跃跳回下方任务栏
    perchedSurfaceId_       = "taskbar";
    perchedSurfaceKind_     = SurfaceKind::taskbar;
    perchedSurfaceTracked_  = false;
    desktopFalling_         = true;
    desktopWindowPosF_      = win.getPosition().toFloat();
    desktopAirVx_           = (juce::Random::getSystemRandom().nextBool() ? 2.2f : -2.2f);
    desktopAirVy_           = -4.5f;
    desktopFallStartHeight_ = (float) juce::jmax (0, work.getBottom() - win.getBottom());
    switchMotionMode (MotionMode::falling);
    autoHopCooldownTicks_ = 1400;
    repaintSelfAndParent();
    return true;
}

void VirtuPetModule::triggerEdgeSitForTest()
{
    if (isInEggPhase())
        return;
    edgeSittingTicks_ = 120;
    edgeSitAnimTick_  = 0;
    edgeSitOnRight_   = true;
}

void VirtuPetModule::stepAutonomousLivingBehavior()
{
    if (edgeSitCooldownTicks_ > 0)
        --edgeSitCooldownTicks_;

    if (offlineDeterministicClock_ || isInEggPhase() || stayPutMode_ || motionMode != MotionMode::patrol
        || focused || desktopFalling_ || grooveActiveTicks_ > 0 || snackBaitActive_
        || ! activeSnacks.empty() || activeToyKind_ != DesktopToyKind::none)
        return;

    if (autoHopCooldownTicks_ > 0)
    {
        --autoHopCooldownTicks_;
        return;
    }

    if (! tryAutonomousPlatformHopNow (false))
        autoHopCooldownTicks_ = 600; // 未检测到头顶平台则 30s 后再试
}

// ==========================================================
// #10 20 种精灵像素图鉴 & 换班领养新蛋
// ==========================================================
void VirtuPetModule::syncCurrentPetToDex()
{
    if (roleName.isEmpty() || isInEggPhase())
        return;

    y2k::petdex::DexEntry e;
    e.roleName              = roleName;
    e.unlocked              = true;
    e.maxIntimacyPoints     = intimacyPoints_;
    e.maxIntimacyLevel      = getIntimacyLevel();
    e.companionSeconds      = companionSeconds_;
    e.musicCompanionSeconds = musicCompanionSeconds_;
    e.tastePersona          = (int) getMusicTastePersona();
    e.favoriteTrackTitle    = favoriteTrackTitle_;
    e.lastHunger            = hunger;
    e.lastHealth            = health;
    y2k::petdex::DexStore::getInstance().upsertEntry (e, true);
}

int VirtuPetModule::getUnlockedDexCount()
{
    return y2k::petdex::DexStore::getInstance().getUnlockedCount();
}

bool VirtuPetModule::swapToSpeciesFromDex (const juce::String& targetRoleName)
{
    const auto canonicalTarget = y2k::petdex::canonicalizeSpeciesName (targetRoleName);
    if (canonicalTarget.isEmpty())
        return false;

    const auto entry = y2k::petdex::DexStore::getInstance().getEntry (canonicalTarget);
    if (! entry.unlocked)
        return false;

    // 先安全保存当前在岗宠物进图鉴，绝不丢失进度
    syncCurrentPetToDex();

    restorePersistentState (canonicalTarget, entry.lastHunger, entry.lastHealth);
    intimacyPoints_        = entry.maxIntimacyPoints;
    companionSeconds_      = entry.companionSeconds;
    musicCompanionSeconds_ = entry.musicCompanionSeconds;
    favoriteTrackTitle_    = entry.favoriteTrackTitle;
    activePoops_.clear();
    dismissDesktopToy();
    interactiveBubbleIsClipAlert_ = false;
    showInteractiveBubble (y2k::trf (juce::String::fromUTF8 ("{0} reporting for duty! \xe2\x99\xa5"),
                                     y2k::tr (canonicalTarget)), 54);
    if (stageCallbacks_.onPersistentStateChanged)
        stageCallbacks_.onPersistentStateChanged();
    repaintSelfAndParent();
    return true;
}

void VirtuPetModule::adoptNewFloatingEggFromDex (const juce::String& preferredRoleName)
{
    // 1) 把当前宠物的全部等级、陪伴时长与口味完整存入图鉴，随时可一键召回
    syncCurrentPetToDex();

    // 2) 优先挑选图鉴中尚未解锁的精灵作为新蛋目标！
    const auto canonicalPref = y2k::petdex::canonicalizeSpeciesName (preferredRoleName);
    const juce::String nextRole = canonicalPref.isNotEmpty()
                                      ? canonicalPref
                                      : y2k::petdex::DexStore::getInstance().pickNextAdoptSpeciesName (roleName);

    const auto root = findVirtuPetAssetsRoot();
    const auto mirrorRoot = findVirtuPetMirrorAssetsRoot();
    bool loaded = false;
    if (root.isDirectory())
    {
        auto dir = root.getChildFile (nextRole);
        if (! dir.isDirectory())
        {
            juce::Array<juce::File> roleDirs;
            root.findChildFiles (roleDirs, juce::File::findDirectories, false);
            for (const auto& candidate : roleDirs)
            {
                if (candidate.getFileName().equalsIgnoreCase (nextRole))
                {
                    dir = candidate;
                    break;
                }
            }
        }
        if (dir.isDirectory())
            loaded = loadRoleFramesFromDirectory (dir, mirrorRoot, animFrames, animFramesRight, availableAnimIds);
    }
    if (! loaded)
    {
        loadRandomRoleAnimations();
    }
    else
    {
        roleName = nextRole;
        refreshStableRoleTopInset();
        currentAnimId = 1;
        currentFrameIdx = 0;
    }

    loadRandomEggFrames (eggFrames, eggStyleId);
    hunger                    = 80.0f;
    health                    = 85.0f;
    intimacyPoints_           = 0;
    companionSeconds_         = 0.0;
    musicCompanionSeconds_    = 0.0;
    companionBondProgressSec_ = 0.0;
    activePoops_.clear();
    activeSnacks.clear();
    dismissDesktopToy();
    beatCatchActive_ = false;
    edgeSittingTicks_ = 0;
    desktopFalling_ = false;
    eggHintShownOnHover_ = false;
    motionMode = eggFrames.isEmpty() ? MotionMode::patrol : MotionMode::egg;
    hasPetPosition = false;

    // 把新蛋轻轻托举到空中悬浮（重温悬空音频孵蛋 + 破壳落地的完整仪式！）
    if (motionMode == MotionMode::egg && stageCallbacks_.getMonitorWorkArea && stageCallbacks_.getWindowScreenBounds && stageCallbacks_.moveWindowTopLeft)
    {
        const auto work = stageCallbacks_.getMonitorWorkArea();
        const auto win  = stageCallbacks_.getWindowScreenBounds();
        if (! work.isEmpty() && ! win.isEmpty())
        {
            const int floatX = juce::jlimit (work.getX() + 40,
                                             juce::jmax (work.getX() + 40, work.getRight() - win.getWidth() - 40),
                                             win.getX());
            const int floatY = juce::jlimit (work.getY() + 40,
                                             juce::jmax (work.getY() + 40, work.getBottom() - win.getHeight() - 160),
                                             work.getCentreY() - win.getHeight() / 2);
            stageCallbacks_.moveWindowTopLeft ({ floatX, floatY });
            desktopWindowPosF_ = { (float) floatX, (float) floatY };
        }
    }

    if (motionMode == MotionMode::egg)
        triggerEggHatchHintBubble();
    else
        syncCurrentPetToDex();

    if (stageCallbacks_.onPersistentStateChanged)
        stageCallbacks_.onPersistentStateChanged();
    repaintSelfAndParent();
}

juce::Image VirtuPetModule::loadSpeciesPortraitForDex (const juce::String& targetRoleName)
{
    const auto canonical = y2k::petdex::canonicalizeSpeciesName (targetRoleName);
    const auto lookupName = canonical.isNotEmpty() ? canonical : targetRoleName.trim();
    if (lookupName.isEmpty())
        return {};

    // 直接从 role_cut_by_xlsx_40x40/<RoleName>/ 读取单张 40x40 正面闲置帧（role/ 下是大张合集图，文件名不同）
    const auto cutRoot = findVirtuPetAssetsRoot();
    if (cutRoot.isDirectory())
    {
        auto roleDir = cutRoot.getChildFile (lookupName);
        if (! roleDir.isDirectory())
        {
            juce::Array<juce::File> roleDirs;
            cutRoot.findChildFiles (roleDirs, juce::File::findDirectories, false);
            for (const auto& candidate : roleDirs)
            {
                if (candidate.getFileName().equalsIgnoreCase (lookupName))
                {
                    roleDir = candidate;
                    break;
                }
            }
        }
        if (roleDir.isDirectory())
        {
            juce::Array<juce::File> pngs;
            roleDir.findChildFiles (pngs, juce::File::findFiles, false, "*.png");
            if (! pngs.isEmpty())
            {
                pngs.sort();
                // 优先选可爱正面表情帧（19_1 开心说话 / 18_1 普通说话 / 16_1 东张西望 / 14_1 吃饱）
                static const char* const kPreferredSuffixes[] = { "_19_1.png", "_18_1.png", "_16_1.png", "_14_1.png", "_1_1.png" };
                for (const char* suf : kPreferredSuffixes)
                {
                    for (const auto& f : pngs)
                    {
                        if (f.getFileName().endsWithIgnoreCase (suf))
                        {
                            auto img = normalizeSpriteFootBaseline (y2k::winwic::decodeFileSafe (f));
                            if (img.isValid())
                                return img;
                        }
                    }
                }
                for (const auto& f : pngs)
                {
                    auto img = normalizeSpriteFootBaseline (y2k::winwic::decodeFileSafe (f));
                    if (img.isValid())
                        return img;
                }
            }
        }
    }
    return {};
}

void VirtuPetModule::openPixelDexDialog (const juce::Component* source, juce::Rectangle<int> anchorScreenRect)
{
    syncCurrentPetToDex();

    if (pixelDexWindow_ != nullptr)
    {
        pixelDexWindow_->toFront (true);
        return;
    }

    juce::Component::SafePointer<VirtuPetModule> safeThis (this);
    y2k::petdex::DexWindowCallbacks cbs;
    cbs.loadThumbnail = [] (const juce::String& rn) -> juce::Image
    {
        return loadSpeciesPortraitForDex (rn);
    };
    cbs.formatTastePersona = [] (int p) { return formatMusicTastePersonaId (p); };
    cbs.onCloseRequested = [safeThis]()
    {
        juce::MessageManager::callAsync ([safeThis]()
        {
            if (auto* self = safeThis.getComponent())
                self->pixelDexWindow_.reset();
        });
    };

    if (source == nullptr)
        source = this;
    pixelDexWindow_ = y2k::petdex::createPixelDexWindow (
        roleName, std::move (cbs), *source, anchorScreenRect.isEmpty() ? source->getScreenBounds() : anchorScreenRect);
}

void VirtuPetModule::openPetProfileDialog (juce::Rectangle<int> anchorScreenRect)
{
    if (! isInEggPhase())
        syncCurrentPetToDex();

    if (profileCardWindow_ != nullptr)
    {
        profileCardWindow_->toFront (true);
        return;
    }

    const int lv = getIntimacyLevel();
    y2k::petdex::PetProfileSnapshot snap;
    snap.roleName              = roleName;
    snap.isEgg                 = isInEggPhase();
    snap.intimacyLevel         = lv;
    snap.tierTitle             = getIntimacyTierTitle();
    snap.intimacyPoints        = intimacyPoints_;
    snap.levelFloorPoints      = getIntimacyThresholdForLevel (lv);
    snap.nextLevelPoints       = (lv >= 9) ? snap.levelFloorPoints : getIntimacyThresholdForLevel (lv + 1);
    snap.dailyPatEarned        = dailyPatBondEarned_;
    snap.dailyPatCap           = kDailyPatBondCap;
    snap.dailyFeedEarned       = dailyFeedBondEarned_;
    snap.dailyFeedCap          = kDailyFeedBondCap;
    snap.dailyCatchEarned      = dailyBeatCatchBondEarned_;
    snap.dailyCatchCap         = kDailyBeatCatchBondCap;
    snap.companionSeconds      = companionSeconds_;
    snap.musicCompanionSeconds = musicCompanionSeconds_;
    snap.tastePersonaTitle     = getMusicTastePersonaTitle();
    snap.favoriteSnackIndex    = getFavoriteSnackIndex();
    snap.favoriteSnackName     = getFavoriteSnackName();
    snap.favoriteTrackTitle    = favoriteTrackTitle_;
    snap.unlockedDexCount      = getUnlockedDexCount();
    snap.portrait              = isInEggPhase() ? getCurrentFrame() : loadSpeciesPortraitForDex (roleName);

    juce::Component::SafePointer<VirtuPetModule> safeThis (this);
    y2k::petdex::PetProfileCallbacks cbs;
    cbs.onOpenDexRequested = [safeThis] (juce::Rectangle<int> dexButtonScreenRect)
    {
        juce::MessageManager::callAsync ([safeThis, dexButtonScreenRect]()
        {
            if (auto* self = safeThis.getComponent())
            {
                // Keep the profile peer available while mapping its button to the correct monitor.
                auto profile = std::move (self->profileCardWindow_);
                if (profile != nullptr)
                    self->openPixelDexDialog (profile.get(), dexButtonScreenRect);
            }
        });
    };
    cbs.onCloseRequested = [safeThis]()
    {
        juce::MessageManager::callAsync ([safeThis]()
        {
            if (auto* self = safeThis.getComponent())
                self->profileCardWindow_.reset();
        });
    };

    profileCardWindow_ = y2k::petdex::createPetProfileWindow (
        std::move (snap), std::move (cbs), *this, anchorScreenRect.isEmpty() ? getScreenBounds() : anchorScreenRect);
}

// ==========================================================
// 硬边像素精灵绘制（便便 / 胶囊 / 黑胶磁带 / 桌面玩具，0 圆角 0 渐变）
// ==========================================================
void VirtuPetModule::drawPixelPoop (juce::Graphics& g, int cx, int bottomY, int pixelScale, bool steamPhaseB)
{
    const int p = juce::jmax (1, pixelScale);
    const auto outline = juce::Colour (0xff2b1608);
    const auto body    = juce::Colour (0xff8c5228);
    const auto hi      = juce::Colour (0xffc4824b);
    const auto steam   = juce::Colour (0xffeef6ff).withAlpha (0.85f);

    // 经典三层盘旋拓麻歌子像素便便
    g.setColour (outline);
    g.fillRect (cx - 5 * p, bottomY - 3 * p, 10 * p, 3 * p);
    g.fillRect (cx - 4 * p, bottomY - 6 * p,  8 * p, 3 * p);
    g.fillRect (cx - 2 * p, bottomY - 9 * p,  4 * p, 3 * p);

    g.setColour (body);
    g.fillRect (cx - 4 * p, bottomY - 2 * p,  8 * p, 1 * p);
    g.fillRect (cx - 3 * p, bottomY - 5 * p,  6 * p, 2 * p);
    g.fillRect (cx - 1 * p, bottomY - 8 * p,  2 * p, 2 * p);

    g.setColour (hi);
    g.fillRect (cx - 3 * p, bottomY - 5 * p, 2 * p, 1 * p);
    g.fillRect (cx - 1 * p, bottomY - 8 * p, 1 * p, 1 * p);

    // 1 FPS 交替冒热气
    g.setColour (steam);
    const int sx1 = cx - 3 * p + (steamPhaseB ? p : 0);
    const int sx2 = cx + 2 * p + (steamPhaseB ? 0 : -p);
    g.fillRect (sx1, bottomY - 12 * p, p, 2 * p);
    g.fillRect (sx1 + (steamPhaseB ? -p : p), bottomY - 14 * p, p, 2 * p);
    g.fillRect (sx2, bottomY - 11 * p, p, 2 * p);
    g.fillRect (sx2 + (steamPhaseB ? p : -p), bottomY - 13 * p, p, 2 * p);
}

void VirtuPetModule::drawPixelCapsule (juce::Graphics& g, int leftX, int topY, int pixelScale)
{
    const int p = juce::jmax (1, pixelScale);
    g.setColour (juce::Colour (0xff241218));
    g.fillRect (leftX, topY, 10 * p, 5 * p);
    g.setColour (juce::Colour (0xffff3b5c));
    g.fillRect (leftX + p, topY + p, 4 * p, 3 * p);
    g.setColour (juce::Colours::white);
    g.fillRect (leftX + 5 * p, topY + p, 4 * p, 3 * p);
}

void VirtuPetModule::drawBeatCatchVinyl (juce::Graphics& g, int cx, int cy, int pixelScale, int animTick, bool isCassette)
{
    const int p = juce::jmax (1, pixelScale);
    const bool blink = ((animTick / 4) % 2) == 0;

    if (isCassette)
    {
        // 像素迷你磁带（黑壳 + 粉白标签 + 闪烁双卷轴）
        g.setColour (juce::Colour (0xff191522));
        g.fillRect (cx - 7 * p, cy - 5 * p, 14 * p, 10 * p);
        g.setColour (blink ? juce::Colour (0xffff4d94) : juce::Colour (0xff5ef2ff));
        g.drawRect (cx - 7 * p, cy - 5 * p, 14 * p, 10 * p, juce::jmax (1, p));
        g.setColour (juce::Colour (0xfffff3d6));
        g.fillRect (cx - 5 * p, cy - 3 * p, 10 * p, 3 * p);
        g.setColour (juce::Colour (0xff191522));
        g.fillRect (cx - 4 * p, cy + p, 2 * p, 2 * p);
        g.fillRect (cx + 2 * p, cy + p, 2 * p, 2 * p);
    }
    else
    {
        // 像素闪光黑胶唱片（外圈霓虹闪边 + 粉色中心标）
        g.setColour (juce::Colour (0xff181620));
        g.fillRect (cx - 5 * p, cy - 6 * p, 10 * p, 12 * p);
        g.fillRect (cx - 6 * p, cy - 5 * p, 12 * p, 10 * p);
        g.setColour (blink ? juce::Colour (0xffffdf4d) : juce::Colour (0xff5ef2ff));
        g.fillRect (cx - 4 * p, cy - 4 * p, 2 * p, p);
        g.fillRect (cx + 2 * p, cy + 3 * p, 2 * p, p);
        g.setColour (juce::Colour (0xffff4d94));
        g.fillRect (cx - 2 * p, cy - 2 * p, 4 * p, 4 * p);
        g.setColour (juce::Colours::white);
        g.fillRect (cx, cy, p, p);
    }
}

void VirtuPetModule::drawDesktopToySprite (juce::Graphics& g, DesktopToyKind kind, int cx, int bottomY, int pixelScale, int animTick) const
{
    const int p = juce::jmax (1, pixelScale);
    if (kind == DesktopToyKind::bouncyBall)
    {
        const int cy = bottomY - 5 * p;
        g.setColour (juce::Colour (0xff2b0815));
        g.fillRect (cx - 4 * p, cy - 5 * p, 8 * p, 10 * p);
        g.fillRect (cx - 5 * p, cy - 4 * p, 10 * p, 8 * p);
        g.setColour (moduleAccent (juce::Colour (0xffff4d94), .60f));
        g.fillRect (cx - 3 * p, cy - 4 * p, 6 * p, 8 * p);
        g.fillRect (cx - 4 * p, cy - 3 * p, 8 * p, 6 * p);
        // 像素高光 + 复古横带
        g.setColour (moduleAccent (juce::Colour (0xffffdf4d), .92f));
        g.fillRect (cx - 4 * p, cy, 8 * p, 2 * p);
        g.setColour (juce::Colours::white);
        g.fillRect (cx - 2 * p, cy - 3 * p, 2 * p, 2 * p);
    }
    else if (kind == DesktopToyKind::miniCassette)
    {
        const int topY = bottomY - 9 * p;
        const bool spinB = ((animTick / 20) % 2) != 0; // 经典 1 FPS 卷轴旋转
        g.setColour (juce::Colour (0xff241c30));
        g.fillRect (cx - 7 * p, topY, 14 * p, 9 * p);
        g.setColour (moduleAccent (juce::Colour (0xff5ef2ff), .46f));
        g.fillRect (cx - 6 * p, topY + p, 12 * p, 3 * p);
        g.setColour (juce::Colour (0xfffff5d6));
        g.fillRect (cx - 4 * p, topY + 5 * p, 2 * p, 2 * p);
        g.fillRect (cx + 2 * p, topY + 5 * p, 2 * p, 2 * p);
        g.setColour (moduleAccent (juce::Colour (0xffff4d94), .80f));
        g.fillRect (cx - 4 * p + (spinB ? p : 0), topY + 5 * p, p, p);
        g.fillRect (cx + 2 * p + (spinB ? 0 : p), topY + 6 * p, p, p);
    }
}
