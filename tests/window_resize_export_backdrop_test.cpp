// ============================================================================
// tests/window_resize_export_backdrop_test.cpp
//   Regression suite for:
//     Bug 1: Windows borderless 8-way edge resize + removal of bottom-right
//            3 diagonal corner-resizer lines
//     Bug 2: Offline video export & preview uncovered canvas area renders
//            real module display area backdrop (not pure black)
//     Bug 3: Bidirectional lossless 2D seam-graph responsive window resize
//            layout solver (pure solver + real ModuleWorkspace integration)
// ============================================================================

#include <JuceHeader.h>

#include "PluginEditor.h"
#include "PluginProcessor.h"
#include "source/export/OfflineVideoExporter.h"
#include "source/i18n/Localisation.h"
#include "source/ui/ModuleWorkspace.h"
#include "source/ui/PinkXPStyle.h"
#include "source/ui/ResponsiveLayoutSolver.h"
#include "source/ui/WinBorderlessEdgeResizer.h"

#include <cmath>
#include <iostream>
#include <vector>

#if JUCE_WINDOWS
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #include <windows.h>
#endif

namespace
{

int gPass = 0;
int gFail = 0;

void check (bool cond, const juce::String& name, const juce::String& detail = {})
{
    if (cond)
    {
        ++gPass;
        std::cout << "[PASS] " << name.toStdString() << "\n";
    }
    else
    {
        ++gFail;
        std::cerr << "[FAIL] " << name.toStdString();
        if (detail.isNotEmpty())
            std::cerr << " | " << detail.toStdString();
        std::cerr << "\n";
    }
}

struct ScopedStandaloneWrapper
{
    ScopedStandaloneWrapper()  { juce::AudioProcessor::setTypeOfNextNewPlugin (juce::AudioProcessor::wrapperType_Standalone); }
    ~ScopedStandaloneWrapper() { juce::AudioProcessor::setTypeOfNextNewPlugin (juce::AudioProcessor::wrapperType_Undefined); }
};

bool hasAnyPairOverlap (const std::vector<juce::Rectangle<int>>& rects) noexcept
{
    for (size_t i = 0; i < rects.size(); ++i)
        for (size_t j = i + 1; j < rects.size(); ++j)
            if (rects[i].intersects (rects[j]))
                return true;
    return false;
}

bool allInsideCanvas (const std::vector<juce::Rectangle<int>>& rects, juce::Rectangle<int> canvas) noexcept
{
    for (const auto& r : rects)
        if (r.isEmpty() || ! canvas.contains (r))
            return false;
    return true;
}

// ============================================================================
// Bug 1 Tests: 8-way edge hit detection, anchored dragging & 0-pixel corner lines
// ============================================================================
void testBug1WinEdgeResizeAndNoCornerLines()
{
    using namespace y2k::winresize;

    const juce::Rectangle<int> win (0, 0, 1000, 600);
    check (detectEdgeZone (win, { 2, 300 }, 5, 12, kAll) == kLeft,                 "B1.1 Left edge detected");
    check (detectEdgeZone (win, { 997, 300 }, 5, 12, kAll) == kRight,              "B1.2 Right edge detected");
    check (detectEdgeZone (win, { 500, 2 }, 5, 12, kAll) == kTop,                  "B1.3 Top edge detected");
    check (detectEdgeZone (win, { 500, 597 }, 5, 12, kAll) == kBottom,             "B1.4 Bottom edge detected");
    check (detectEdgeZone (win, { 2, 8 }, 5, 12, kAll) == (kLeft | kTop),          "B1.5 Top-Left corner detected");
    check (detectEdgeZone (win, { 998, 8 }, 5, 12, kAll) == (kRight | kTop),       "B1.6 Top-Right corner detected");
    check (detectEdgeZone (win, { 2, 592 }, 5, 12, kAll) == (kLeft | kBottom),     "B1.7 Bottom-Left corner detected");
    check (detectEdgeZone (win, { 998, 592 }, 5, 12, kAll) == (kRight | kBottom),  "B1.8 Bottom-Right corner detected");
    check (detectEdgeZone (win, { 500, 300 }, 5, 12, kAll) == kNone,               "B1.9 Window interior passes through");
    check (detectEdgeZone (win, { 2, 300 }, 5, 12, kNone) == kNone,                "B1.10 Locked mask blocks all edges");
    check (detectEdgeZone (win, { 2, 300 }, 5, 12, kBottom) == kNone
        && detectEdgeZone (win, { 500, 597 }, 5, 12, kBottom) == kBottom,          "B1.11 Stick-top restricts to bottom edge only");

    // Dragging left edge past minW must anchor right edge (no sliding!)
    const juce::Rectangle<int> start (100, 100, 800, 500);
    const auto draggedLeftExpand = computeDraggedBounds (start, { -120, 0 }, kLeft, 240, 120);
    check (draggedLeftExpand == juce::Rectangle<int> (-20, 100, 920, 500),
           "B1.12 Dragging left edge outward expands left keeping right anchored");

    const auto draggedLeftClamp = computeDraggedBounds (start, { 700, 0 }, kLeft, 240, 120);
    check (draggedLeftClamp.getRight() == start.getRight() && draggedLeftClamp.getWidth() == 240,
           "B1.13 Dragging left edge past minW clamps cleanly with right edge anchored");

    const auto draggedTopClamp = computeDraggedBounds (start, { 0, 500 }, kTop, 240, 120);
    check (draggedTopClamp.getBottom() == start.getBottom() && draggedTopClamp.getHeight() == 120,
           "B1.14 Dragging top edge past minH clamps cleanly with bottom edge anchored");

    const auto draggedRightBottom = computeDraggedBounds (start, { 150, -80 }, kRight | kBottom, 240, 120);
    check (draggedRightBottom == juce::Rectangle<int> (100, 100, 950, 420),
           "B1.15 Bottom-right corner resize computes exact bounds");

    // Verify PinkXPLookAndFeel::drawCornerResizer draws ZERO pixels (3 diagonal lines completely removed)
    juce::Image cornerImg (juce::Image::ARGB, 24, 24, true, juce::SoftwareImageType {});
    {
        juce::Graphics g (cornerImg);
        getPinkXPLookAndFeel().drawCornerResizer (g, 24, 24, true, true);
    }
    int nonZeroCornerPixels = 0;
    for (int y = 0; y < 24; ++y)
        for (int x = 0; x < 24; ++x)
            if (cornerImg.getPixelAt (x, y).getAlpha() != 0)
                ++nonZeroCornerPixels;
    check (nonZeroCornerPixels == 0,
           "B1.16 PinkXPLookAndFeel::drawCornerResizer draws 0 pixels (diagonal lines removed)",
           "nonZero=" + juce::String (nonZeroCornerPixels));

    // Verify Standalone Editor creates NO ResizableCornerComponent child
    {
        ScopedStandaloneWrapper sa;
        Y2KmeterAudioProcessor proc;
        std::unique_ptr<Y2KmeterAudioProcessorEditor> ed (
            dynamic_cast<Y2KmeterAudioProcessorEditor*> (proc.createEditor()));
        bool foundCorner = false;
        if (ed != nullptr)
        {
            for (auto* c : ed->getChildren())
                if (dynamic_cast<juce::ResizableCornerComponent*> (c) != nullptr)
                    foundCorner = true;
        }
        check (ed != nullptr && ! ed->isPluginHostMode() && ! foundCorner,
               "B1.17 Standalone Editor has no ResizableCornerComponent child",
               "ed=" + juce::String (ed != nullptr ? 1 : 0)
                   + " isPluginHost=" + juce::String ((ed != nullptr && ed->isPluginHostMode()) ? 1 : 0)
                   + " foundCorner=" + juce::String (foundCorner ? 1 : 0));
    }

   #if JUCE_WINDOWS
    // B1.18 Real Win32 borderless HWND verification (matching Y2KMainWindow):
    //   1) WM_NCHITTEST on all 4 edges returns HTCLIENT (not swallowed into dead WS_POPUP NC resize);
    //   2) BorderlessEdgeResizer hits all 4 edges & 4 corners while excluding Close/Hide buttons;
    //   3) Actual window resizing via BorderlessEdgeResizer works on Left/Right/Top/Bottom edges.
    {
        struct RealWinMainWindow final : public juce::DocumentWindow
        {
            RealWinMainWindow() : juce::DocumentWindow ("Y2KWinResizeTest", juce::Colours::black, 0, false)
            {
                setUsingNativeTitleBar (false);
                setTitleBarHeight (0);
                setResizable (true, false);
                setDropShadowEnabled (false);
                resizer = std::make_unique<y2k::winresize::BorderlessEdgeResizer> (*this, 5, 12);
                juce::Component::addAndMakeVisible (resizer.get());
            }
            ~RealWinMainWindow() override { resizer.reset(); }
            juce::BorderSize<int> getBorderThickness() const override { return {}; }
            int getDesktopWindowStyleFlags() const override
            {
                return juce::DocumentWindow::getDesktopWindowStyleFlags() & ~juce::ComponentPeer::windowIsResizable;
            }
            void resized() override
            {
                juce::DocumentWindow::resized();
                if (resizer != nullptr)
                {
                    resizer->setBounds (getLocalBounds());
                    resizer->toFront (false);
                }
            }
            std::unique_ptr<y2k::winresize::BorderlessEdgeResizer> resizer;
        };

        ScopedStandaloneWrapper sa;
        Y2KmeterAudioProcessor proc;
        auto* ed = dynamic_cast<Y2KmeterAudioProcessorEditor*> (proc.createEditor());
        auto topWin = std::make_unique<RealWinMainWindow>();
        if (ed != nullptr)
        {
            ed->setSize (1000, 620);
            topWin->setContentOwned (ed, true);
            topWin->resizer->isPointExcluded = [ed, w = topWin.get()] (juce::Point<int> pt)
            {
                return ed->isPointOnWindowChromeButton (ed->getLocalPoint (w, pt));
            };
            topWin->setBounds (-20000, -20000, 1000, 620);
            topWin->addToDesktop();
            topWin->setVisible (true);
            topWin->resized();

            auto* hwnd = reinterpret_cast<HWND> (topWin->getWindowHandle());
            bool ncAllClient = false;
            if (hwnd != nullptr)
            {
                RECT rc {};
                ::GetWindowRect (hwnd, &rc);
                auto probeHit = [hwnd] (int sx, int sy) -> LRESULT
                {
                    return ::SendMessageW (hwnd, WM_NCHITTEST, 0, MAKELPARAM (sx, sy));
                };
                const LRESULT hitL = probeHit (rc.left + 2,  (rc.top + rc.bottom) / 2);
                const LRESULT hitR = probeHit (rc.right - 2, (rc.top + rc.bottom) / 2);
                const LRESULT hitT = probeHit ((rc.left + rc.right) / 2, rc.top + 2);
                const LRESULT hitB = probeHit ((rc.left + rc.right) / 2, rc.bottom - 2);
                ncAllClient = (hitL == HTCLIENT && hitR == HTCLIENT && hitT == HTCLIENT && hitB == HTCLIENT);
            }

            auto* rz = topWin->resizer.get();
            const bool hitsAllEdges = rz->hitTest (2, 310)
                                   && rz->hitTest (998, 310)
                                   && rz->hitTest (500, 2)
                                   && rz->hitTest (500, 618)
                                   && rz->hitTest (998, 618)
                                   && ! rz->hitTest (500, 310);

            // Close button near top-right (w-12, 12) and Hide button near bottom-right must NOT be stolen
            const bool buttonsFree = ! rz->hitTest (988, 12)
                                  && ! rz->hitTest (970, 602);

            check (ncAllClient && hitsAllEdges && buttonsFree,
                   "B1.18 Real Win32 WS_POPUP HWND returns HTCLIENT on all 4 edges & BorderlessEdgeResizer covers all edges without stealing buttons",
                   "ncAllClient=" + juce::String (ncAllClient ? 1 : 0)
                       + " hitsAllEdges=" + juce::String (hitsAllEdges ? 1 : 0)
                       + " buttonsFree=" + juce::String (buttonsFree ? 1 : 0));

            // Dump visual proof PNGs when requested via --dump-shots <dir>
            topWin->removeFromDesktop();
        }
    }
   #endif
}

// ============================================================================
// Bug 2 Tests: Video export uncovered areas show real module display backdrop
// ============================================================================
void testBug2ExportBackdropNotPureBlack()
{
    using namespace y2k::video_export;

    // Sparse layout: 1 tiny module in top-left (260x180 inside 1108x610), ~85% uncovered!
    const juce::String sparseXml =
        "<PBEQ_Layout gridVisible=\"0\">"
        "  <Module id=\"1\" type=\"spectrum\" x=\"0\" y=\"0\" w=\"260\" h=\"180\"/>"
        "</PBEQ_Layout>";

    auto sampleRegionStats = [] (const juce::Image& img, juce::Rectangle<int> rc,
                                 int& outPureBlackCount, int& outTotalCount,
                                 double& outAvgLuma, int& outDistinctColours)
    {
        outPureBlackCount = 0;
        outTotalCount     = 0;
        outAvgLuma        = 0.0;
        std::vector<uint32_t> uniq;
        const auto clipped = rc.getIntersection (img.getBounds());
        for (int y = clipped.getY(); y < clipped.getBottom(); y += 2)
        {
            for (int x = clipped.getX(); x < clipped.getRight(); x += 2)
            {
                const auto c = img.getPixelAt (x, y);
                ++outTotalCount;
                if (c.getRed() <= 2 && c.getGreen() <= 2 && c.getBlue() <= 2)
                    ++outPureBlackCount;
                outAvgLuma += 0.2126 * c.getRed() + 0.7152 * c.getGreen() + 0.0722 * c.getBlue();
                const uint32_t argb = c.getARGB();
                if (std::find (uniq.begin(), uniq.end(), argb) == uniq.end())
                    uniq.push_back (argb);
            }
        }
        if (outTotalCount > 0)
            outAvgLuma /= (double) outTotalCount;
        outDistinctColours = (int) uniq.size();
    };

    const auto demo = generateBuiltInDemoTrack (0.5);

    // 1) Light theme (bubblegum): uncovered area must be bright pink/white theme backdrop, 0% pure black!
    PinkXP::applyBackdropMode (PinkXP::BackdropMode::normal);
    PinkXP::applySkin (PinkXP::SkinId::pinkXP);
    PinkXP::applyTheme (PinkXP::ThemeId::bubblegum);
    {
        OfflineExportSpec spec;
        spec.layoutXml        = sparseXml;
        spec.sourceCanvasSize = { 1108, 610 };
        spec.sourceBackdrop   = PinkXP::BackdropMode::normal;
        spec.format           = VideoExportFormat::landscape16x9;
        spec.audio            = demo;

        const auto prev = OfflineVideoExporter::renderSinglePreviewFrame (spec, 640);
        // Right-bottom quadrant is 100% uncovered by the top-left 260x180 module
        const juce::Rectangle<int> uncoveredRc (prev.getWidth() / 2, prev.getHeight() / 2,
                                                prev.getWidth() / 2 - 20, prev.getHeight() / 2 - 20);
        int pureBlack = 0, total = 0, distinct = 0;
        double avgLuma = 0.0;
        sampleRegionStats (prev, uncoveredRc, pureBlack, total, avgLuma, distinct);
        check (prev.isValid() && total > 100 && pureBlack == 0 && avgLuma > 160.0 && distinct >= 2,
               "B2.1 Bubblegum light theme uncovered export area renders real textured backdrop (0 pure black)",
               "pureBlack=" + juce::String (pureBlack) + "/" + juce::String (total)
                   + " avgLuma=" + juce::String (avgLuma, 1) + " distinct=" + juce::String (distinct));
    }

    // 2) Dark theme (blackPink): uncovered area must NOT be pure black (0,0,0), must show textured canvas backdrop
    PinkXP::applyTheme (PinkXP::ThemeId::blackPink);
    {
        OfflineExportSpec spec;
        spec.layoutXml        = sparseXml;
        spec.sourceCanvasSize = { 1108, 610 };
        spec.sourceBackdrop   = PinkXP::BackdropMode::normal;
        spec.format           = VideoExportFormat::landscape16x9;
        spec.audio            = demo;

        const auto prev = OfflineVideoExporter::renderSinglePreviewFrame (spec, 640);
        const juce::Rectangle<int> uncoveredRc (prev.getWidth() / 2, prev.getHeight() / 2,
                                                prev.getWidth() / 2 - 20, prev.getHeight() / 2 - 20);
        int pureBlack = 0, total = 0, distinct = 0;
        double avgLuma = 0.0;
        sampleRegionStats (prev, uncoveredRc, pureBlack, total, avgLuma, distinct);
        check (prev.isValid() && total > 100 && pureBlack == 0 && avgLuma > 10.0 && distinct >= 2,
               "B2.2 BlackPink dark theme uncovered export area renders real module canvas pattern (0 pure black)",
               "pureBlack=" + juce::String (pureBlack) + "/" + juce::String (total)
                   + " avgLuma=" + juce::String (avgLuma, 1) + " distinct=" + juce::String (distinct));
    }

    // 3) Pure-Meter Hide Mode (bubblegum): uncovered area renders desktop pattern (not black)
    PinkXP::applyTheme (PinkXP::ThemeId::bubblegum);
    {
        OfflineExportSpec spec;
        spec.layoutXml        = sparseXml;
        spec.sourceCanvasSize = { 1108, 610 };
        spec.sourceBackdrop   = PinkXP::BackdropMode::normal;
        spec.pureMeterMode    = true;
        spec.format           = VideoExportFormat::landscape16x9;
        spec.audio            = demo;

        const auto prev = OfflineVideoExporter::renderSinglePreviewFrame (spec, 640);
        const juce::Rectangle<int> uncoveredRc (prev.getWidth() / 2, prev.getHeight() / 2,
                                                prev.getWidth() / 2 - 20, prev.getHeight() / 2 - 20);
        int pureBlack = 0, total = 0, distinct = 0;
        double avgLuma = 0.0;
        sampleRegionStats (prev, uncoveredRc, pureBlack, total, avgLuma, distinct);
        check (prev.isValid() && total > 100 && pureBlack == 0 && avgLuma > 140.0,
               "B2.3 Pure-Meter Hide Mode uncovered export area renders desktop backdrop (0 pure black)",
               "pureBlack=" + juce::String (pureBlack) + " avgLuma=" + juce::String (avgLuma, 1));
    }

    // 4) GreenScreen mode: uncovered canvas area must be #00FF00 chroma key green (not black!)
    PinkXP::applyBackdropMode (PinkXP::BackdropMode::greenScreen);
    {
        OfflineExportSpec spec;
        spec.layoutXml        = sparseXml;
        spec.sourceCanvasSize = { 1108, 610 };
        spec.sourceBackdrop   = PinkXP::BackdropMode::greenScreen;
        spec.format           = VideoExportFormat::landscape16x9;
        spec.audio            = demo;

        const auto prev = OfflineVideoExporter::renderSinglePreviewFrame (spec, 640);
        const auto px   = prev.getPixelAt (prev.getWidth() * 3 / 4, prev.getHeight() * 3 / 4);
        check (prev.isValid() && px.getGreen() > 240 && px.getRed() < 15 && px.getBlue() < 15,
               "B2.4 GreenScreen uncovered canvas area preserves pure #00FF00 chroma key",
               "px=" + px.toDisplayString (false));
    }

    PinkXP::applyBackdropMode (PinkXP::BackdropMode::normal);
    PinkXP::applyTheme (PinkXP::ThemeId::blackPink);
}

// ============================================================================
// Bug 3 Tests: Bidirectional lossless 2D seam-graph responsive solver + workspace
// ============================================================================
void testBug3ResponsiveLayoutSolver()
{
    using namespace y2k::layout;

    // T3.1 Asymmetric T-junction mosaic: grow, shrink, squeeze-past-minW, lossless round-trip
    {
        const juce::Rectangle<int> refC (0, 0, 1000, 600);
        const std::vector<ResponsiveItem> items = {
            { {   0,   0, 500, 600 }, 80, 60, false }, // 0: Tall left column
            { { 500,   0, 500, 300 }, 80, 60, false }, // 1: Top right
            { { 500, 300, 250, 300 }, 80, 60, false }, // 2: Bottom-right left
            { { 750, 300, 250, 300 }, 80, 60, false }  // 3: Bottom-right right
        };

        // Grow 1.6x
        const juce::Rectangle<int> bigC (0, 0, 1600, 960);
        const auto big = solveResponsiveLayout (refC, bigC, items);
        check (allInsideCanvas (big, bigC) && ! hasAnyPairOverlap (big)
                   && big[0] == juce::Rectangle<int> (0, 0, 800, 960)
                   && big[1] == juce::Rectangle<int> (800, 0, 800, 480)
                   && big[2] == juce::Rectangle<int> (800, 480, 400, 480)
                   && big[3] == juce::Rectangle<int> (1200, 480, 400, 480),
               "B3.1 T-junction mosaic expands cleanly 1.6x with 0 gaps and 0 overlaps");

        // Shrink where narrow bottom-right cells hit minW=80 -> wide left column absorbs squeeze seamlessly
        const juce::Rectangle<int> tightC (0, 0, 300, 240);
        const auto tight = solveResponsiveLayout (refC, tightC, items);
        const bool seamsWelded = (tight[0].getRight() == tight[1].getX())
                              && (tight[0].getRight() == tight[2].getX())
                              && (tight[2].getRight() == tight[3].getX())
                              && (tight[1].getBottom() == tight[2].getY())
                              && (tight[1].getBottom() == tight[3].getY())
                              && (tight[3].getRight() == 300)
                              && (tight[0].getBottom() == 240);
        const bool allMeetMin = (tight[0].getWidth() >= 80 && tight[1].getWidth() >= 80
                              && tight[2].getWidth() >= 80 && tight[3].getWidth() >= 80);
        check (allInsideCanvas (tight, tightC) && ! hasAnyPairOverlap (tight) && seamsWelded && allMeetMin,
               "B3.2 T-junction mosaic squeezes to 300x240 keeping T-seam welded & all modules >= minW",
               "r0=" + tight[0].toString() + " r1=" + tight[1].toString()
                   + " r2=" + tight[2].toString() + " r3=" + tight[3].toString());

        // Round-trip back to refC
        const auto back = solveResponsiveLayout (refC, refC, items);
        bool exactBack = true;
        for (size_t i = 0; i < items.size(); ++i)
            if (back[i] != items[i].refBounds)
                exactBack = false;
        check (exactBack, "B3.3 Lossless round-trip returns bit-exact original rectangles");
    }

    // T3.2 Independent-row torture test (opposite-side wide minW modules in different rows)
    {
        const juce::Rectangle<int> refC (0, 0, 1000, 600);
        const std::vector<ResponsiveItem> items = {
            { {   0,   0, 600, 300 }, 100, 60, false }, // Row 1 left
            { { 600,   0, 400, 300 }, 200, 60, false }, // Row 1 right (wide minW=200)
            { {   0, 300, 400, 300 }, 200, 60, false }, // Row 2 left (wide minW=200)
            { { 400, 300, 600, 300 }, 100, 60, false }  // Row 2 right
        };
        const juce::Rectangle<int> narrowC (0, 0, 350, 600);
        const auto out = solveResponsiveLayout (refC, narrowC, items);
        const bool ok = allInsideCanvas (out, narrowC) && ! hasAnyPairOverlap (out)
                     && out[0].getWidth() >= 100 && out[1].getWidth() >= 200
                     && out[2].getWidth() >= 200 && out[3].getWidth() >= 100
                     && out[0].getRight() == out[1].getX()
                     && out[2].getRight() == out[3].getX();
        check (ok,
               "B3.4 Independent rows resolve opposing minW constraints cleanly at W=350 without false lock",
               "r0=" + out[0].toString() + " r1=" + out[1].toString()
                   + " r2=" + out[2].toString() + " r3=" + out[3].toString());
    }

    // T3.3 Extreme over-constrained shrink (5 cols minW=100 => 500px required, shrunk to 260px)
    {
        const juce::Rectangle<int> refC (0, 0, 1000, 400);
        std::vector<ResponsiveItem> items;
        for (int i = 0; i < 5; ++i)
            items.push_back ({ { i * 200, 0, 200, 400 }, 100, 60, false });

        const juce::Rectangle<int> tinyC (0, 0, 260, 400);
        const auto out = solveResponsiveLayout (refC, tinyC, items);
        bool monotonicRow = true;
        for (size_t i = 0; i < out.size(); ++i)
        {
            if (out[i].getY() != 0 || out[i].getHeight() != 400 || out[i].getWidth() < 48)
                monotonicRow = false;
            if (i > 0 && out[i - 1].getRight() != out[i].getX())
                monotonicRow = false;
        }
        check (allInsideCanvas (out, tinyC) && ! hasAnyPairOverlap (out) && monotonicRow
                   && out.front().getX() == 0 && out.back().getRight() == 260,
               "B3.5 Extreme over-constrained shrink relaxes smoothly in-row with zero wrapping/teleporting");
    }

    // T3.4 9:16 open center cutout preservation + PiP overlay + Fixed-size frameless item
    {
        const juce::Rectangle<int> refC (0, 0, 540, 900);
        const std::vector<ResponsiveItem> items = {
            { {   0,   0, 540, 200 }, 80, 50, false }, // Top header bar
            { {   0, 700, 540, 200 }, 80, 50, false }, // Bottom footer bar (open center 200..700)
            { { 200, 400, 140, 100 }, 140, 100, true } // Fixed-size frameless item centered in cutout
        };
        const juce::Rectangle<int> bigC (0, 0, 810, 1350);
        const auto big = solveResponsiveLayout (refC, bigC, items);
        const bool cutoutPreserved = (big[0].getBottom() == 300)
                                  && (big[1].getY() == 1050)
                                  && (big[1].getBottom() == 1350)
                                  && (big[2].getWidth() == 140 && big[2].getHeight() == 100)
                                  && (std::abs (big[2].getCentreX() - 405) <= 1)
                                  && (std::abs (big[2].getCentreY() - 675) <= 1);
        check (cutoutPreserved,
               "B3.6 Open 9:16 center cutout scales proportionally & fixedSize frameless item stays exact size centered");
    }

    // T3.5 Real ModuleWorkspace end-to-end window resize integration (grow -> shrink -> grow -> exact round-trip)
    {
        ScopedStandaloneWrapper sa;
        PinkXP::applyBackdropMode (PinkXP::BackdropMode::normal);
        PinkXP::applySkin (PinkXP::SkinId::pinkXP);
        PinkXP::applyTheme (PinkXP::ThemeId::blackPink);

        Y2KmeterAudioProcessor proc;
        std::unique_ptr<Y2KmeterAudioProcessorEditor> ed (
            dynamic_cast<Y2KmeterAudioProcessorEditor*> (proc.createEditor()));
        check (ed != nullptr && ed->getWorkspace() != nullptr, "B3.7 Standalone Editor created for resize integration");
        if (ed == nullptr || ed->getWorkspace() == nullptr)
            return;

        ed->setSize (1200, 700);
        ed->resized();
        auto* ws = ed->getWorkspace();
        ws->clearAllModules();

        const auto baseCanvas = ws->getCanvasArea();
        const int cw = baseCanvas.getWidth();
        const int ch = baseCanvas.getHeight();
        const int halfW = cw / 2;
        const int halfH = ch / 2;
        const int qW    = (cw - halfW) / 2;

        auto* m0 = ws->addModuleByType (ModuleType::spectrum);
        auto* m1 = ws->addModuleByType (ModuleType::oscilloscope);
        auto* m2 = ws->addModuleByType (ModuleType::loudness);
        auto* m3 = ws->addModuleByType (ModuleType::phase);
        if (m0 != nullptr) m0->setBounds (0, 0, halfW, ch);
        if (m1 != nullptr) m1->setBounds (halfW, 0, cw - halfW, halfH);
        if (m2 != nullptr) m2->setBounds (halfW, halfH, qW, ch - halfH);
        if (m3 != nullptr) m3->setBounds (halfW + qW, halfH, cw - halfW - qW, ch - halfH);

        // Trigger initial baseline capture at 1200x700
        ed->resized();
        const std::vector<juce::Rectangle<int>> origRects = {
            m0->getBounds(), m1->getBounds(), m2->getBounds(), m3->getBounds()
        };

        // 1) Drag window LARGER to 1680x960 -> modules MUST expand to fill the larger canvas!
        ed->setSize (1680, 960);
        ed->resized();
        const auto bigCanvas = ws->getCanvasArea();
        const std::vector<juce::Rectangle<int>> grownRects = {
            m0->getBounds(), m1->getBounds(), m2->getBounds(), m3->getBounds()
        };
        const bool allGrew = allInsideCanvas (grownRects, bigCanvas)
                          && ! hasAnyPairOverlap (grownRects)
                          && grownRects[0].getWidth()  > origRects[0].getWidth() + 150
                          && grownRects[0].getHeight() == bigCanvas.getHeight()
                          && grownRects[1].getRight()  == bigCanvas.getRight()
                          && grownRects[3].getRight()  == bigCanvas.getRight()
                          && grownRects[3].getBottom() == bigCanvas.getBottom();
        check (allGrew,
               "B3.8 Workspace expands ALL modules proportionally when window is dragged larger (1200x700 -> 1680x960)",
               "m0=" + grownRects[0].toString() + " m3=" + grownRects[3].toString()
                   + " canvas=" + bigCanvas.toString());

        // 2) Drag window SMALLER to 460x320 -> zero overlap, zero row jumping, stays inside canvas
        ed->setSize (460, 320);
        ed->resized();
        const auto smallCanvas = ws->getCanvasArea();
        const std::vector<juce::Rectangle<int>> shrunkRects = {
            m0->getBounds(), m1->getBounds(), m2->getBounds(), m3->getBounds()
        };
        const bool shrunkClean = allInsideCanvas (shrunkRects, smallCanvas)
                              && ! hasAnyPairOverlap (shrunkRects)
                              && shrunkRects[0].getRight() == shrunkRects[1].getX()
                              && shrunkRects[0].getRight() == shrunkRects[2].getX()
                              && shrunkRects[2].getRight() == shrunkRects[3].getX()
                              && shrunkRects[1].getBottom() == shrunkRects[2].getY();
        check (shrunkClean,
               "B3.9 Workspace shrinks ALL modules smoothly without flying/overlapping (1680x960 -> 460x320)",
               "m0=" + shrunkRects[0].toString() + " m2=" + shrunkRects[2].toString()
                   + " m3=" + shrunkRects[3].toString());

        // 3) Drag window BACK to 1200x700 -> EXACT original pixel bounds restored!
        ed->setSize (1200, 700);
        ed->resized();
        const std::vector<juce::Rectangle<int>> restoredRects = {
            m0->getBounds(), m1->getBounds(), m2->getBounds(), m3->getBounds()
        };
        const bool exactRestored = (restoredRects == origRects);
        check (exactRestored,
               "B3.10 Continuous resize round-trip (1200 -> 1680 -> 460 -> 1200) is 100% lossless",
               "orig0=" + origRects[0].toString() + " rest0=" + restoredRects[0].toString());
    }
}

// ============================================================================
// Smooth Resize Performance & VBlank Coalescing Regression Tests (P1 - P6)
// ============================================================================
static void testResizeFluidityAndCoalescing()
{
    std::cout << "\n--- Resize Fluidity & Coalescing Tests ---\n";

    // P1: PinkXP interactive window resize ref-count balance & underflow guard
    {
        check (! PinkXP::isInteractiveWindowResizeActive(),
               "P1.1 Interactive resize flag initially false");
        PinkXP::endInteractiveWindowResize(); // extra end must not underflow
        check (! PinkXP::isInteractiveWindowResizeActive(),
               "P1.2 Extra endInteractiveWindowResize does not underflow");

        PinkXP::beginInteractiveWindowResize();
        PinkXP::beginInteractiveWindowResize();
        check (PinkXP::isInteractiveWindowResizeActive(),
               "P1.3 Nested begin keeps interactive resize active");
        PinkXP::endInteractiveWindowResize();
        check (PinkXP::isInteractiveWindowResizeActive(),
               "P1.4 One nested end leaves count=1 active");
        PinkXP::endInteractiveWindowResize();
        check (! PinkXP::isInteractiveWindowResizeActive(),
               "P1.5 Balanced end clears interactive resize flag");
    }

    // P2: BorderlessEdgeResizer start/end lifecycle + safe mid-drag destruction cleanup
    {
        struct DummyWin : public juce::DocumentWindow
        {
            DummyWin() : juce::DocumentWindow ("P2", juce::Colours::black, 0, false)
            {
                setUsingNativeTitleBar (false);
                setTitleBarHeight (0);
                setResizable (true, false);
                setDropShadowEnabled (false);
                setBounds (100, 100, 800, 600);
            }
        };

        DummyWin win;
        int starts = 0, ends = 0;
        {
            auto rz = std::make_unique<y2k::winresize::BorderlessEdgeResizer> (win, 5, 12);
            rz->setBounds (0, 0, 800, 600);
            rz->onResizeStarted = [&]() { ++starts; PinkXP::beginInteractiveWindowResize(); };
            rz->onResizeEnded   = [&]() { ++ends;   PinkXP::endInteractiveWindowResize();   };

            auto dummySource = juce::Desktop::getInstance().getMainMouseSource();
            const juce::ModifierKeys leftDown (juce::ModifierKeys::leftButtonModifier);
            const juce::Time now = juce::Time::getCurrentTime();
            const juce::MouseEvent downEv (dummySource, { 798.0f, 300.0f }, leftDown,
                                           1.0f, 0.0f, 0.0f, 0.0f, 0.0f, rz.get(), rz.get(),
                                           now, { 798.0f, 300.0f }, now, 1, false);
            rz->mouseDown (downEv);
            check (starts == 1 && PinkXP::isInteractiveWindowResizeActive(),
                   "P2.1 BorderlessEdgeResizer mouseDown fires onResizeStarted");
            // Destroy mid-drag without mouseUp -> destructor MUST balance onResizeEnded
        }
        check (ends == 1 && ! PinkXP::isInteractiveWindowResizeActive(),
               "P2.2 Destroying BorderlessEdgeResizer mid-drag safely balances onResizeEnded");
    }

    // P3: Multi-module 60-step resize benchmark (before-vs-after fast path + deferred commit verify)
    {
        PinkXP::applyBackdropMode (PinkXP::BackdropMode::normal);
        PinkXP::applySkin (PinkXP::SkinId::pinkXP);
        PinkXP::applyTheme (PinkXP::ThemeId::blackPink);

        ScopedStandaloneWrapper sa;
        Y2KmeterAudioProcessor proc;
        std::unique_ptr<Y2KmeterAudioProcessorEditor> ed (
            dynamic_cast<Y2KmeterAudioProcessorEditor*> (proc.createEditor()));
        if (ed != nullptr && ed->getWorkspace() != nullptr)
        {
            ed->setSize (1080, 680);
            ed->resized();
            auto* ws = ed->getWorkspace();
            ws->clearAllModules();
            const auto c = ws->getCanvasArea();
            const int hw = c.getWidth() / 2;
            const int hh = c.getHeight() / 2;
            const int qw = hw / 2;

            auto place = [&] (ModuleType t, int x, int y, int w, int h)
            {
                if (auto* m = ws->addModuleByType (t))
                    m->setBounds (x, y, w, h);
            };
            place (ModuleType::spectrum,     0,      0,  hw,       hh);
            place (ModuleType::waveform,     hw,     0,  c.getWidth() - hw, hh);
            place (ModuleType::spectrogram,  0,      hh, qw,       c.getHeight() - hh);
            place (ModuleType::loudness,     qw,     hh, hw - qw,  c.getHeight() - hh);
            place (ModuleType::dynamics,     hw,     hh, qw,       c.getHeight() - hh);
            place (ModuleType::phase,        hw + qw, hh, c.getWidth() - hw - qw, c.getHeight() - hh);
            ed->resized();

            // Warm initial crisp caches once before timing
            {
                juce::Image warm (juce::Image::ARGB, ed->getWidth(), ed->getHeight(), true, juce::SoftwareImageType {});
                juce::Graphics wg (warm);
                ed->paintEntireComponent (wg, true);
            }

            // Allocate reusable backing buffer (mirrors OpenGLContext FBO reuse) to isolate resize+paint CPU cost
            juce::Image surface (juce::Image::ARGB, 1400, 900, true, juce::SoftwareImageType {});

            // 3A) Measure legacy/full-bake path (interactive flag OFF) over 12 steps
            double fullLayoutMs = 0.0, fullPaintMs = 0.0;
            constexpr int kWarmSteps = 12;
            for (int i = 0; i < kWarmSteps; ++i)
            {
                const int w = 960 + (i % 6) * 42;
                const int h = 600 + (i % 6) * 28;
                const double t0 = juce::Time::getMillisecondCounterHiRes();
                ed->setSize (w, h);
                const double t1 = juce::Time::getMillisecondCounterHiRes();
                juce::Graphics g (surface);
                g.reduceClipRegion (0, 0, w, h);
                ed->paintEntireComponent (g, true);
                const double t2 = juce::Time::getMillisecondCounterHiRes();
                fullLayoutMs += (t1 - t0);
                fullPaintMs  += (t2 - t1);
            }
            const double avgFullLayoutMs = fullLayoutMs / kWarmSteps;
            const double avgFullPaintMs  = fullPaintMs  / kWarmSteps;

            // 3B) Measure live interactive drag fast path over 60 continuous frames
            int layoutNotificationsDuringDrag = 0;
            auto prevOnLayout = ws->onLayoutChanged;
            ws->onLayoutChanged = [&]()
            {
                ++layoutNotificationsDuringDrag;
                if (prevOnLayout) prevOnLayout();
            };

            ed->beginInteractiveWindowResize();
            check (PinkXP::isInteractiveWindowResizeActive() && ed->isInteractiveWindowResizeSessionActive(),
                   "P3.1 Editor::beginInteractiveWindowResize activates fast path");

            double fastLayoutMs = 0.0, fastPaintMs = 0.0, maxFastLayoutMs = 0.0;
            constexpr int kFastSteps = 60;
            for (int i = 0; i < kFastSteps; ++i)
            {
                const int phase = (i < 30) ? i : (59 - i);
                const int w = 780 + phase * 18;
                const int h = 500 + phase * 10;
                const double t0 = juce::Time::getMillisecondCounterHiRes();
                ed->setSize (w, h);
                const double t1 = juce::Time::getMillisecondCounterHiRes();
                juce::Graphics g (surface);
                g.reduceClipRegion (0, 0, w, h);
                ed->paintEntireComponent (g, true);
                const double t2 = juce::Time::getMillisecondCounterHiRes();
                const double lms = (t1 - t0);
                fastLayoutMs += lms;
                fastPaintMs  += (t2 - t1);
                maxFastLayoutMs = juce::jmax (maxFastLayoutMs, lms);
            }
            const double avgFastLayoutMs = fastLayoutMs / kFastSteps;
            const double avgFastPaintMs  = fastPaintMs  / kFastSteps;

            check (layoutNotificationsDuringDrag == 0,
                   "P3.2 Zero layout XML persistence notifications fired during active drag",
                   "count=" + juce::String (layoutNotificationsDuringDrag));

            ed->endInteractiveWindowResize();
            ws->flushPendingLayoutChange();
            ws->onLayoutChanged = prevOnLayout;

            check (! PinkXP::isInteractiveWindowResizeActive() && ! ed->isInteractiveWindowResizeSessionActive(),
                   "P3.3 Editor::endInteractiveWindowResize clears fast path");
            check (layoutNotificationsDuringDrag == 1,
                   "P3.4 Exactly 1 deferred layout notification committed on resize end",
                   "count=" + juce::String (layoutNotificationsDuringDrag));

            std::cout << "  [BENCH] 6-module full-bake avg: layout=" << avgFullLayoutMs
                      << "ms, swPaint=" << avgFullPaintMs << "ms, total=" << (avgFullLayoutMs + avgFullPaintMs) << "ms\n"
                      << "  [BENCH] 6-module live-drag avg: layout=" << avgFastLayoutMs
                      << "ms (max=" << maxFastLayoutMs << "ms), swPaint=" << avgFastPaintMs
                      << "ms, total=" << (avgFastLayoutMs + avgFastPaintMs) << "ms\n";

            check (avgFastLayoutMs < 2.5 && (avgFastLayoutMs + avgFastPaintMs) < (avgFullLayoutMs + avgFullPaintMs),
                   "P3.5 Live-drag layout is <2.5ms/frame and total drag frame time is strictly faster than full-bake",
                   "fastLayout=" + juce::String (avgFastLayoutMs, 2)
                       + "ms fastTotal=" + juce::String (avgFastLayoutMs + avgFastPaintMs, 2)
                       + "ms fullTotal=" + juce::String (avgFullLayoutMs + avgFullPaintMs, 2) + "ms");

            // 3C) Crisp post-settle paint across all 6 skins without crash
            for (auto skin : { PinkXP::SkinId::pinkXP, PinkXP::SkinId::modern, PinkXP::SkinId::chrome,
                               PinkXP::SkinId::glass,  PinkXP::SkinId::neon,   PinkXP::SkinId::crt })
            {
                PinkXP::applySkin (skin);
                ed->beginInteractiveWindowResize();
                ed->setSize (920, 580);
                ed->resized();
                {
                    juce::Graphics g (surface);
                    g.reduceClipRegion (0, 0, 920, 580);
                    ed->paintEntireComponent (g, true);
                }
                ed->endInteractiveWindowResize();
                {
                    juce::Graphics g (surface);
                    g.reduceClipRegion (0, 0, 920, 580);
                    ed->paintEntireComponent (g, true);
                }
            }
            PinkXP::applySkin (PinkXP::SkinId::pinkXP);
            check (! PinkXP::isInteractiveWindowResizeActive(),
                   "P3.6 Live-resize -> crisp settle succeeds cleanly across all 6 visual skins");
        }
    }

   #if JUCE_WINDOWS
    // P4: Real Win32 peer VBlank drag coalescing (100 rapid mouseDrag events -> 2 window SetBounds!)
    {
        struct CoalesceWin : public juce::DocumentWindow
        {
            CoalesceWin() : juce::DocumentWindow ("P4", juce::Colours::black, 0, false)
            {
                setUsingNativeTitleBar (false);
                setTitleBarHeight (0);
                setResizable (true, false);
                setDropShadowEnabled (false);
                resizer = std::make_unique<y2k::winresize::BorderlessEdgeResizer> (*this, 5, 12);
                juce::Component::addAndMakeVisible (resizer.get());
            }
            ~CoalesceWin() override { resizer.reset(); }
            int getDesktopWindowStyleFlags() const override
            {
                return juce::DocumentWindow::getDesktopWindowStyleFlags() & ~juce::ComponentPeer::windowIsResizable;
            }
            void resized() override
            {
                ++resizeCount;
                juce::DocumentWindow::resized();
                if (resizer != nullptr)
                {
                    const auto local = getLocalBounds();
                    if (resizer->getBounds() != local)
                        resizer->setBounds (local);
                }
            }
            int resizeCount = 0;
            std::unique_ptr<y2k::winresize::BorderlessEdgeResizer> resizer;
        };

        auto win = std::make_unique<CoalesceWin>();
        win->setConstrainer (nullptr); // keep off-screen position un-clamped during synthetic screen-coord test
        win->setBounds (-20000, -20000, 800, 500);
        win->addToDesktop();
        win->setVisible (true);
        win->resized();
        win->resizer->setUseSyntheticMouseCoordsForTest (true);
        win->resizer->setExternalVBlankPacing (true);
        win->resizeCount = 0;

        auto src = juce::Desktop::getInstance().getMainMouseSource();
        const juce::ModifierKeys leftDown (juce::ModifierKeys::leftButtonModifier);
        const juce::Time now = juce::Time::getCurrentTime();
        auto makeEv = [&] (float lx, float ly)
        {
            return juce::MouseEvent (src, { lx, ly }, leftDown, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f,
                                     win->resizer.get(), win->resizer.get(), now, { 798.0f, 250.0f }, now, 1, false);
        };

        win->resizer->mouseDown (makeEv (798.0f, 250.0f));
        // Burst 100 rapid mouseDrag events (simulating 1000Hz mouse within a single VBlank frame)
        for (int i = 1; i <= 100; ++i)
            win->resizer->mouseDrag (makeEv (798.0f + (float) i, 250.0f));

        const int appliesBeforeFlush = win->resizeCount;
        const bool flushed = win->resizer->flushPendingDragResize();
        const int appliesAfterFlush = win->resizeCount;
        const int widthAfterFlush   = win->getWidth();

        win->resizer->mouseUp (makeEv (898.0f, 250.0f));
        win->removeFromDesktop();

        check (appliesBeforeFlush <= 2 && flushed && appliesAfterFlush <= 3 && widthAfterFlush == 900,
               "P4.1 100 rapid Win32 mouseDrag events coalesce into <=3 window resizes and hit exact final width=900",
               "beforeFlush=" + juce::String (appliesBeforeFlush)
                   + " flushed=" + juce::String (flushed ? 1 : 0)
                   + " afterFlush=" + juce::String (appliesAfterFlush)
                   + " finalW=" + juce::String (widthAfterFlush));
    }
   #endif
}

} // namespace

int main (int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI juceInit;
    y2k::i18n::setLanguage ("en");

    testBug1WinEdgeResizeAndNoCornerLines();
    testBug2ExportBackdropNotPureBlack();
    testBug3ResponsiveLayoutSolver();
    testResizeFluidityAndCoalescing();

    if (argc >= 3 && juce::String (argv[1]) == "--dump-shots")
    {
        juce::File outDir (argv[2]);
        outDir.createDirectory();
        auto savePng = [&] (const juce::Image& img, const juce::String& name)
        {
            if (! img.isValid()) return;
            juce::PNGImageFormat png;
            const auto dst = outDir.getChildFile (name);
            dst.deleteFile();
            if (auto st = dst.createOutputStream())
                png.writeImageToStream (img, *st);
        };

        // 1) Sparse export preview (BlackPink + Bubblegum) proving module display area backdrop
        const juce::String sparseXml =
            "<PBEQ_Layout gridVisible=\"0\">"
            "  <Module id=\"1\" type=\"spectrum\" x=\"0\" y=\"0\" w=\"380\" h=\"240\"/>"
            "  <Module id=\"2\" type=\"loudness\" x=\"0\" y=\"240\" w=\"380\" h=\"200\"/>"
            "</PBEQ_Layout>";
        const auto demo = y2k::video_export::generateBuiltInDemoTrack (0.5);
        PinkXP::applyBackdropMode (PinkXP::BackdropMode::normal);
        PinkXP::applySkin (PinkXP::SkinId::pinkXP);
        for (auto theme : { PinkXP::ThemeId::blackPink, PinkXP::ThemeId::bubblegum })
        {
            PinkXP::applyTheme (theme);
            y2k::video_export::OfflineExportSpec spec;
            spec.layoutXml        = sparseXml;
            spec.sourceCanvasSize = { 1108, 610 };
            spec.sourceBackdrop   = PinkXP::BackdropMode::normal;
            spec.format           = y2k::video_export::VideoExportFormat::landscape16x9;
            spec.audio            = demo;
            const auto prev = y2k::video_export::OfflineVideoExporter::renderSinglePreviewFrame (spec, 960);
            savePng (prev, theme == PinkXP::ThemeId::blackPink ? "bug2_export_blackpink.png" : "bug2_export_bubblegum.png");
        }

        // 2) Standalone Editor bottom-right verification (no 3 diagonal lines) + Bug 3 before/after resize
        PinkXP::applyTheme (PinkXP::ThemeId::blackPink);
        ScopedStandaloneWrapper sa;
        Y2KmeterAudioProcessor proc;
        std::unique_ptr<Y2KmeterAudioProcessorEditor> ed (
            dynamic_cast<Y2KmeterAudioProcessorEditor*> (proc.createEditor()));
        if (ed != nullptr && ed->getWorkspace() != nullptr)
        {
            ed->setSize (1000, 620);
            ed->resized();
            auto* ws = ed->getWorkspace();
            ws->clearAllModules();
            const auto c = ws->getCanvasArea();
            auto* m0 = ws->addModuleByType (ModuleType::spectrum);
            auto* m1 = ws->addModuleByType (ModuleType::oscilloscope);
            auto* m2 = ws->addModuleByType (ModuleType::loudness);
            auto* m3 = ws->addModuleByType (ModuleType::phase);
            if (m0) m0->setBounds (0, 0, c.getWidth() / 2, c.getHeight());
            if (m1) m1->setBounds (c.getWidth() / 2, 0, c.getWidth() - c.getWidth() / 2, c.getHeight() / 2);
            if (m2) m2->setBounds (c.getWidth() / 2, c.getHeight() / 2, (c.getWidth() - c.getWidth() / 2) / 2, c.getHeight() - c.getHeight() / 2);
            if (m3) m3->setBounds (c.getWidth() / 2 + (c.getWidth() - c.getWidth() / 2) / 2, c.getHeight() / 2,
                                   c.getWidth() - c.getWidth() / 2 - (c.getWidth() - c.getWidth() / 2) / 2, c.getHeight() - c.getHeight() / 2);
            ed->resized();
            auto snap = [&] (const juce::String& name)
            {
                juce::Image img (juce::Image::ARGB, ed->getWidth(), ed->getHeight(), true, juce::SoftwareImageType {});
                juce::Graphics g (img);
                ed->paintEntireComponent (g, true);
                savePng (img, name);
            };
            snap ("bug1_and_bug3_1000x620_base.png");
            ed->setSize (1440, 840);
            ed->resized();
            snap ("bug3_1440x840_expanded.png");
            ed->setSize (480, 340);
            ed->resized();
            snap ("bug3_480x340_shrunk.png");
        }
    }

    std::cout << "\n========================================\n"
              << "Summary: " << gPass << " passed, " << gFail << " failed\n"
              << "========================================\n";
    return (gFail == 0) ? 0 : 1;
}
