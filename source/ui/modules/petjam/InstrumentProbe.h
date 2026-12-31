#pragma once

#if defined(Y2K_PETJAM_INTEGRATED)
#include "PetRoomScene.h"
#include "../SpectrumModule.h"
#include "../Spectrogram3DModule.h"
#include "../LoudnessModule.h"
#include "../PhaseModule.h"
#include "../OscilloscopeModule.h"
#include "../WaveformModule.h"
#include "../WovenScopeModule.h"
#include "../StereoFieldModule.h"
#include "../StereoMapModule.h"
#include "../DynamicsModule.h"
#include "../HarmonicRollModule.h"
#include "source/ui/SkinCraft.h"
#include <cmath>

namespace y2k::petjam
{
void scopeRoomContours (const std::vector<float>&, const std::vector<float>&, double, double,
                        juce::Rectangle<int>, int, float, float, bool,
                        std::array<std::vector<juce::Point<float>>, 2>&);

// Read only the displayed module's message-thread state. Never rebuild a
// renderer, ask the audio thread for another frame or read a GL surface.
struct InstrumentProbe
{
    RoomCue& cue;
    juce::Point<float> feet;
    float reach;
    float best = -1.0f;

    // Prefer a nearby crest to a distant loud one. A dial, the only lit key
    // or the first populated column can still be useful outside walking range.
    void consider (juce::Point<float> point, float value, float bias = 0.0f, int variant = 0)
    {
        if (! cue.bounds.toFloat().contains (point) || ! std::isfinite (value) || ! std::isfinite (bias))
            return;

        const float dx = std::abs (point.x - feet.x) / reach;
        value = juce::jlimit (0.f, 1.f, value);
        const float score = dx <= 1.f ? 1.f + value - dx * .2f : (.4f + .3f * value) / dx;
        if (score <= best)
            return;

        best = score;
        cue.value = value;
        cue.bias = juce::jlimit (-1.f, 1.f, bias);
        cue.variant = variant;
        cue.aim (point);
    }

    #include "SpectrumSurface.h"
    #include "ScopeSurface.h"

    static void readSurface (ModulePanel& panel, RoomCue& result, juce::Point<float> feet, int scale, TraceSurface& out)
    {
        const bool peak = result.play == Play::towers;
        out.begin (result.bounds, scale, peak);
        if (peak)
        {
            if (const auto* m = dynamic_cast<SpectrumModule*> (&panel))
            {
                result.style = spectrumStyle (*m);
                const bool wall = m->direction != y2k::PlotOrientation::up;
                if (result.active) spectrumSurface (*m, out, wall ? &result : nullptr, feet);
                if (wall)
                {
                    result.active = result.active && result.anchored;
                    return;
                }
            }
            out.findSummits();
        }
        else if (const auto* m = dynamic_cast<OscilloscopeModule*> (&panel))
        {
            result.hold = m->isHoldActive() && m->isHoldFreezeEnabled();
            if (result.active && ! result.hold) scopeSurface (*m, out);
        }
        const auto chosen = out.choose (feet);
        result.active = result.active && chosen.lane >= 0;
        if (result.active)
        {
            result.aim (chosen.p);
            result.variant = chosen.lane;
        }
    }

    void sample (const Spectrogram3DModule& m)
    {
        cue.style = (int) m.getStyleMode();
        // Row zero is the live edge. CPU rendering builds the same projection
        // in an image-local canvas, while GL uses panel-local coordinates.
        const auto canvas = m.getToyCanvasBounds();
        if (m.gridV_.empty() || m.stageFloorCanvas_.getWidth() != canvas.getWidth()
                             || m.stageFloorCanvas_.getHeight() != canvas.getHeight())
            return;

        const auto offset = (canvas.getPosition() - m.stageFloorCanvas_.getPosition()).toFloat();
        const auto cols = m.gridSX_.size() / m.gridV_.size();
        cue.detail = canvas.toFloat();
        if (cols == 0 || cols > m.gridSY_.size() || cols > m.gridH01_.size()) return;
        for (size_t i = 0; i < cols; ++i)
        {
            const auto h = m.gridH01_[i];
            if (! std::isfinite (h)) continue;
            consider ({ m.gridSX_[i] + offset.x, m.gridSY_[i] + offset.y }, h,
                      2.f * (float) i / (float) juce::jmax (size_t (1), cols - 1) - 1.f, (int) i);
        }
        // Freeze the sampled edge's own dye and footprint for this haul.
        if (cue.anchored)
        {
            const size_t k = (size_t) cue.variant;
            if (k < m.gridColIdx_.size() && m.gridColIdx_[k] < m.basePalette_.size())
                cue.ink = m.basePalette_[m.gridColIdx_[k]].getARGB();
            for (size_t j = 0; j < cue.pattern.size(); ++j)
            {
                const float level = m.gridH01_[std::clamp (k + j, size_t (6), cols + 5) - 6];
                if (std::isfinite (level))
                    cue.pattern[j] = (unsigned char) juce::roundToInt (8 * juce::jlimit (0.f, 1.f, level));
            }
        }
    }

    void sample (const LoudnessModule& m)
    {
        if (! m.barAreas.empty())
        {
            // Choose the physical column before looking at its illumination.
            // An unlit RMS channel must not throw the pet across to M.
            float nearest = std::numeric_limits<float>::max();
            for (size_t i = 0; i < m.barAreas.size(); ++i)
            {
                const auto area = m.barAreas[i].toFloat();
                const auto distance = area.getConstrainedPoint (feet).getDistanceFrom (feet);
                if (distance >= nearest || area.isEmpty()) continue;
                nearest = distance;
                cue.region = area;
                const auto* meter = m.slots[i].bar;
                cue.zone = meter == &m.barM ? 1 : meter == &m.barS ? 2 : meter == &m.barI ? 3
                         : meter == &m.barTpL ? 4 : meter == &m.barTpR ? 5 : meter == &m.barRmsL ? 6 : 7;
                int pitch = 0;
                const auto lit = m.petJamLitCells (i, pitch).toFloat();
                cue.detail = lit;
                cue.value = m.valueToNorm (meter->smoothed);
                cue.variant = pitch;
                cue.anchored = false;
                if (lit.isEmpty()) continue;
                const float grip = juce::jmin (lit.getWidth() * .5f, reach * (14.f / 45.f));
                const float x = juce::jlimit (lit.getX() + grip, lit.getRight() - grip, feet.x);
                cue.aim ({ x, lit.getY() });
            }
            return;
        }

        // A numeric card dispenses a single slip. Capture the signed
        // tenths, including positive true peaks, before normalising the bar.
        // RoomPlay locks the snapshot at the first feed of the printer.
        cue.style = m.isThemeExclusive() ? 2 : 1;
        float nearest = std::numeric_limits<float>::max();
        const float s = reach / 45.f;
        for (const auto& [i, row] : m.readoutRects)
        {
            if (row.isEmpty()) continue;
            const auto area = row.toFloat();
            const float distance = area.getConstrainedPoint (feet).getDistanceFrom (feet);
            if (distance >= nearest) continue;
            nearest = distance;
            cue.region = area;
            cue.zone = 10 + i;
            const auto db = m.rdValue[i];
            cue.anchored = false;
            cue.detail = {};
            if (! std::isfinite (db) || db <= (cue.style == 2 ? -140.f : -60.f)) continue;
            cue.variant = juce::roundToInt (std::min (99.9f, db) * 10.f);
            cue.value = m.valueToNorm (db);
            cue.pattern[0] = i == m.rTp && db >= 0.f ? 1 : 0;
            // Leave the numerical column free. Compact cards put their
            // values on the right, unlike the full-size cards. A primary
            // themed dial has a large numeric footer. Work at its edge.
            const bool compact = row.getHeight() < 44;
            const float width = area.getWidth(), height = area.getHeight();
            const float margin = std::min (width * .5f, 21.f * s);
            const float lane = cue.style == 2
                ? (height > width ? width - margin : margin)
                : compact ? width * .37f
                : juce::jlimit (std::min (96.f, width * .56f), std::max (width * .56f, width - 68.f),
                                feet.x - area.getX());
            const float x = area.getX() + juce::jlimit (margin, width - margin, lane);
            const float rail = area.getBottom() - std::min (height * .5f, compact ? 3.f : 10.f);
            // The tall primary dial prints above its large number. Stand
            // on the divider next to the number rather than over its sign.
            const bool besideDial = cue.style == 2 && height > width
                                    && cue.bounds.getRight() - area.getRight() >= 44.f * s;
            const float clearance = (besideDial ? 73.f : 42.f) * s;
            const float y = std::min (rail, std::max (area.getY() + 3.f * s, cue.bounds.getBottom() - clearance));
            // Eject toward clear space above the numeric footer.
            const bool flip = (besideDial || y + 65.f * s > cue.bounds.getBottom())
                              && y - cue.bounds.getY() >= 29.f * s;
            cue.pattern[1] = flip ? 1 : 0;
            cue.pattern[2] = besideDial ? 1 : 0;
            if (besideDial) cue.region = area.withRight (area.getRight() + 30.f * s);
            cue.aim ({ besideDial ? area.getRight() - 6.f * s : x, y });
            cue.detail = { x - margin, y - 2.f * s, 2.f * margin, 4.f * s };
        }
        cue.active = cue.active && cue.anchored;
    }

    void sample (const WaveformModule& m)
    {
        cue.style = m.scrollDirection + (m.dualChannel ? 4 : 0) + (m.symmetric ? 8 : 0);
        cue.hold = m.isHoldActive();
        const auto axes = m.plot (m.getToyCanvasBounds());
        const auto inner = axes.logicalBounds().reduced (4);
        if (inner.isEmpty())
            return;

        WaveformModule::Lane lanes[2];
        const int count = m.computeLanes (inner, lanes);
        if (count < 1) return;
        const float row = axes.toLogical (feet).y;
        const auto& lane = lanes[count > 1 && row >= lanes[1].y ? 1 : 0];
        cue.zone = count == 1 ? 0 : lane.chanB ? 2 : 1;
        cue.region = { axes.toScreen ({ (float) inner.getX(), (float) lane.y }),
                       axes.toScreen ({ (float) inner.getRight(), (float) lane.y + lane.h }) };
        cue.ink = lane.chanB ? 0xffff60ad : 0xff5fffe0;
        const float gain = std::pow (10.f, m.gainDb * .05f);
        for (int i = 0; i <= 96; ++i)
        {
            const float x = (float) inner.getX() + (float) (inner.getWidth() - 1) * (float) i / 96.f;
            if (const auto* col = m.columnAt (x, inner))
            {
                const float hi = lane.chanB ? col->maxV2 : col->maxV;
                const float lo = lane.chanB ? col->minV2 : col->minV;
                const float peak = juce::jmax (std::abs (hi), std::abs (lo));
                const float y = juce::jlimit (-1.f, 1.f, gain * (m.symmetric ? peak : hi));
                consider (axes.toScreen ({ x, (float) lane.cy - .48f * (float) lane.h * y }), gain * peak, y,
                          juce::roundToInt (x));
            }
        }
        // Wind only the local sample lifted by the arm. This keeps the
        // envelope on the cassette faithful to the selected stereo lane.
        if (cue.anchored)
            for (int j = 0; j < 12; ++j)
            {
                const float x = (float) std::clamp (cue.variant + (j - 6) * 2, inner.getX(), inner.getRight() - 1);
                if (const auto* col = m.columnAt (x, inner))
                {
                    const float top = std::abs (lane.chanB ? col->maxV2 : col->maxV);
                    const float low = std::abs (lane.chanB ? col->minV2 : col->minV);
                    cue.pattern[(size_t) j] = (unsigned char) juce::roundToInt (
                        8.f * juce::jlimit (0.f, 1.f, std::max (top, low) * gain));
                }
            }
    }

    void sample (const WovenScopeModule& m)
    {
        cue.style = (int) m.getStylePreset() + (m.mirror ? 8 : 0);
        cue.hold = m.isHoldActive();
        const auto& ir = m.renderIR_;
        const auto& shape = ir.geom;
        if (! shape.valid) { cue.active = false; return; }
        const float split = shape.splitX;
        const bool history = (feet.x < split) != m.mirror;
        const auto inkOf = [] (juce::Colour ink) { return ink.withAlpha (1.f).getARGB(); };
        // Use the same hit strip as the grab handle in isOverSeam.
        if (std::abs (feet.x - split) <= 8.f)
        {
            cue.zone = 3;
            cue.variant = (int) m.getSeamStyle();
            cue.region = { split - 15, shape.inner.getY(), 30.f, shape.inner.getHeight() };
            cue.value = ir.seam.energy;
            cue.ink = inkOf (ir.seam.coreColour);
            cue.aim ({ split, shape.midY });
            return;
        }
        cue.region = history ? shape.historyRect : shape.scopeRect;
        if (history)
        {
            const bool bars = m.getHistoryStyle() == WovenScopeModule::HistoryStyle::bars;
            cue.zone = bars ? 2 : 1;
            const int historyKind = m.symmetric ? (m.showRms ? 1 : 0) : 2;
            cue.variant = historyKind;
            // Roll up a tiny twelve-column print of the exact waveform
            // under the cursor. The peak and bottom edges are independent.
            const float span = std::min (reach * 1.8f, cue.region.getWidth());
            const float begin = std::clamp (feet.x - span * .5f, cue.region.getX(),
                                             std::max (cue.region.getX(), cue.region.getRight() - span));
            const auto column = [&] (float x, const auto& col)
            {
                if (x < begin || x >= begin + span || col.alpha <= 0.f) return;
                const auto j = (size_t) std::clamp ((int) (12.f * (x - begin) / std::max (1.f, span)), 0, 11);
                const float k = 7.f / std::max (1.f, shape.halfH);
                const int hi = std::clamp (juce::roundToInt ((shape.midY - col.topY) * k), 0, 5);
                const int lo = std::clamp (juce::roundToInt ((col.botY - shape.midY) * k), 0, 5);
                auto& bits = cue.pattern[j];
                bits = (unsigned char) (hi * 16 + lo);
                float previous = best;
                consider ({ x, col.botY }, col.energy, m.mirror ? 1.f : -1.f, historyKind);
                if (best > previous) cue.ink = inkOf (col.baseColour);
            };
            for (const auto& col : ir.solidCols) if (col.active) column (col.x, col);
            for (const auto& bar : ir.bars) column (bar.x + bar.w * .5f, bar);
            return;
        }

        // Select the nearest live thread, including vertically stacked
        // layers. Keep its dye and the picked point throughout the stitch.
        cue.zone = 4;
        cue.variant = std::min (3, ir.activeStrands);
        float cost = std::numeric_limits<float>::max();
        for (int j = 0; j < ir.activeStrands; ++j)
        {
            const auto& strand = ir.strands[(size_t) j];
            const auto& pts = strand.pts;
            for (size_t i = 0; i < pts.size(); i += std::max (size_t (1), pts.size() / 80))
            {
                const auto& p = pts[i];
                if (p.a < .14f || ! shape.scopeRect.contains (p.x, p.y)) continue;
                const float dx = p.x - feet.x, dy = p.y - feet.y;
                const float score = dx * dx + .15f * dy * dy;
                if (score >= cost) continue;
                cost = score;
                cue.aim ({ p.x, p.y });
                cue.value = p.energy;
                cue.ink = inkOf (strand.lowColour.interpolatedWith (strand.highColour, .65f));
            }
        }
    }

    void sample (const PhaseModule& m)
    {
        cue.style = m.items.gonio ? (int) m.gonioStyle : 2 + (int) m.barStyle;
        cue.value = .5f * (1.f + juce::jlimit (-1.f, 1.f, m.smoothedCorr));
        cue.bias = juce::jlimit (-1.f, 1.f, m.smoothedBalance);
        const juce::Rectangle<int> areas[] { m.areaGonio, m.areaDial, m.areaWidth, m.areaBalance };
        float nearest = 1.e20f;
        for (int i = 0; i < 4; ++i)
        {
            const auto rect = areas[i].toFloat();
            if (rect.isEmpty()) continue;
            const auto distance = rect.getConstrainedPoint (feet).getDistanceSquaredFrom (feet);
            if (distance >= nearest) continue;
            cue.zone = i + 1;
            cue.region = rect;
            nearest = distance;
        }
        if (! cue.zone) return;
        if (cue.zone == 3) cue.value = juce::jlimit (0.f, 1.f, m.smoothedWidth);
        if (cue.zone >= 3) cue.variant = (int) m.barStyle;
        cue.aim (m.roomMarker (cue.zone));
    }

    void sample (const DynamicsModule& m)
    {
        cue.style = (int) m.readoutStyle;
        cue.zone = m.petJamZone (feet, cue.region, cue.value);
        if (! cue.region.isEmpty())
        {
            const auto r = cue.region;
            const float x = juce::jlimit (r.getX(), r.getRight() - 1.f, feet.x);
            if (cue.zone == 8 || cue.zone == 9)
            {
                // Tear off a small piece of the actual rolling graph. The
                // crest history ring may not have filled its whole span yet.
                const int count = juce::jlimit (8, m.crestHistLen, juce::roundToInt (m.histSpanSec * m.kHistRate));
                const float span = std::min (r.getWidth(), .9f * reach);
                const float begin = std::clamp (x - .5f * span, r.getX(), std::max (r.getX(), r.getRight() - span));
                for (int j = 0; j < 12; ++j)
                {
                    const float t = (begin + (j + .5f) * span / 12.f - r.getX()) / r.getWidth();
                    const auto offset = m.crestHistTotal - count + juce::roundToInt (t * (count - 1));
                    if (offset < 0 || m.crestHist.empty()) continue;
                    const float v = m.crestHist[(size_t) (offset % m.crestHistLen)] / m.histMaxDb;
                    if (std::isfinite (v)) cue.pattern[(size_t) j] = (unsigned char) juce::roundToInt (11.f * std::clamp (v, 0.f, 1.f));
                }
            }
            const bool col = cue.zone <= 4;
            const bool reading = cue.zone >= 5 && cue.zone <= 7;
            cue.aim ({ col ? r.getCentreX() : x, reading ? r.getBottom() - 2.f
                           : r.getBottom() - 1.f - cue.value * (r.getHeight() - 1.f) });
        }
        cue.bias = juce::jlimit (-1.f, 1.f, (m.smoothedShortDR - m.smoothedIntegDR) / 12.f);
    }

    void sample (const StereoFieldModule& m)
    {
        cue.style = m.isThemeExclusive() ? 0 : m.dotShape;
        cue.zone = feet.x < cue.bounds.getCentreX() - cue.bounds.getWidth() * .15f ? 1
                 : feet.x > cue.bounds.getCentreX() + cue.bounds.getWidth() * .15f ? 2 : 0;
        const auto plot = m.getContentBounds().reduced (6);
        const int count = juce::jmin (m.snapshotL.size(), m.snapshotR.size());
        if (plot.isEmpty() || count < 2)
            return;

        const auto radar = m.computeRadarGeometry (plot);
        cue.detail = { (float) (radar.cx - radar.radius), (float) (radar.baseY - radar.radius),
                       (float) (2 * radar.radius), (float) radar.radius };
        for (int i = 0; i < count; i += juce::jmax (1, count / 96))
        {
            const float l = std::abs (m.snapshotL[i]);
            const float r = std::abs (m.snapshotR[i]);
            if (l + r < .0001f)
                continue;

            const float pan = (r - l) / (r + l);
            if ((cue.zone == 1 && pan > 0.f) || (cue.zone == 2 && pan < 0.f)) continue;
            const float theta = pan * juce::MathConstants<float>::halfPi;
            const float level = juce::jmin (1.f, juce::jmax (l, r) * m.autoGainFactor);
            const float radius = level * (float) radar.radius;
            consider ({ (float) radar.cx + radius * std::sin (theta),
                        (float) radar.baseY - radius * std::cos (theta) }, level, pan);
        }
    }

    void sample (const StereoMapModule& m)
    {
        const auto plot = m.getPlotBounds (m.canvasBounds());
        const bool pan = m.mode == StereoMapModule::Mode::pan;
        cue.style = (pan ? 0 : 3) + (int) m.visualStyle;
        cue.zone = feet.y < plot.getCentreY() ? 1 : 2;
        const float band = std::clamp ((feet.x - plot.getX()) / std::max (1, plot.getWidth()), 0.f, .999f);
        const int bank = int (band * 3.f);
        cue.region = { plot.getX() + bank * plot.getWidth() / 3.f, (float) plot.getY(),
                       plot.getWidth() / 3.f, (float) plot.getHeight() };
        cue.detail = plot.toFloat();
        cue.pattern[0] = (unsigned char) bank;
        const auto& data = pan ? m.panByBand : m.cancelByBand;
        if (plot.isEmpty() || data.size() < 2 || data.size() != m.strengthByBand.size())
            return;

        // Select an active bin near the release in the preferred channel
        // (top L, bottom R). A one-sided mix can only offer the other end.
        bool preferred = false;
        for (size_t i = 0; i < data.size(); i += juce::jmax (size_t (1), data.size() / 128))
        {
            if (m.strengthByBand[i] <= .02f)
                continue;
            const float fraction = (float) i / (float) (data.size() - 1);
            const float x = (float) plot.getX() + fraction * (float) plot.getWidth();
            if (x < cue.region.getX() || x > cue.region.getRight()) continue;
            const bool inReach = std::abs (x - feet.x) <= reach;
            const bool chosen = inReach && (pan ? (cue.zone == 1 ? data[i] >= .01f : data[i] <= -.01f)
                                            : (cue.zone == 1 ? data[i] < .2f : data[i] >= .2f));
            if (preferred && ! chosen) continue;
            if (chosen && ! preferred) { best = -1.f; preferred = true; }
            const float y = pan ? (float) plot.getCentreY() - data[i] * (float) (plot.getHeight() / 2)
                                : (float) plot.getY() + 1.f + m.cancelToDisplay (data[i]) * (float) (plot.getHeight() - 1);
            // This plot uses positive=left. Pet facing uses positive=right.
            consider ({ x, y }, m.strengthByBand[i], pan ? -data[i] : data[i], pan ? 0 : 1);
        }
    }

    void sample (const HarmonicRollModule& m)
    {
        cue.style = m.showRoll ? 0 : m.showWheel ? 1 : 2;
        cue.hold = m.isHoldFreezeActive();
        const auto panes = m.computePaneRects (m.canvasBounds());
        using Roll = HarmonicRollModule;
        float bestPane = 1.e20f;
        const auto select = [&] (int zone, juce::Rectangle<int> pane)
        {
            if (pane.isEmpty()) return;
            const auto rect = pane.toFloat();
            const auto distance = rect.getConstrainedPoint (feet).getDistanceSquaredFrom (feet);
            if (distance >= bestPane) return;
            bestPane = distance;
            cue.zone = zone;
            cue.region = rect;
        };
        select (2, panes.roll);
        select (3, panes.wheel);
        select (4, panes.tuner);
        if (cue.zone == 0) return;
        juce::Rectangle<float> key;
        if (cue.zone == 2 && m.hitTestPianoKey ({ panes.roll.getX() + 1, panes.roll.getCentreY() }, &key) >= 0
            && feet.x <= key.getRight()) cue.zone = 1;

        int lo = 0, hi = 0;
        m.getVisibleMidiBounds (lo, hi);
        int midi = m.getPressedKeyMidi();
        float level = 1.f;
        if (midi < lo || midi > hi)
        {
            level = .01f;
            midi = -1;
            for (int note = lo; note <= hi; ++note)
            {
                const auto i = (size_t) (note - HarmonicRollModule::kMinMidi);
                const float lit = juce::jmax (m.noteSmooth[i], m.keyPressFlash[i]);
                if (lit > level)
                {
                    midi = note;
                    level = lit;
                }
            }
        }
        const bool tapped = midi >= lo && (m.getPressedKeyMidi() == midi
                          || m.keyPressFlash[(size_t) (midi - Roll::kMinMidi)] > 0.f);
        cue.active |= tapped || level >= .14f;
        if (cue.zone == 3)
        {
            int spoke = 0;
            float power = -1.f;
            for (int i = 0; i < 12; ++i)
            {
                const auto pc = (size_t) (i * 7 % 12);
                const float glow = tapped && midi % 12 == (int) pc ? 1.5f : m.chroma[pc] + .2f * m.chromaTrail[pc];
                if (glow > power) { power = glow; spoke = i; }
            }
            const float angle = (spoke - 3) * juce::MathConstants<float>::pi / 6.f;
            const float radius = juce::jmin (cue.region.getWidth(), cue.region.getHeight()) * .44f * (m.isThemeExclusive() ? .685f : .74f);
            cue.pattern[0] = (unsigned char) spoke;
            cue.variant = 60 + spoke * 7 % 12;
            cue.value = juce::jmin (1.f, power);
            if (power > .01f)
                cue.aim (cue.region.getCentre().translated (radius * std::cos (angle), radius * std::sin (angle)));
            return;
        }
        if (cue.zone == 4)
        {
            const auto rect = cue.region;
            const float pad = juce::jlimit (4.f, 10.f, rect.getHeight() * .06f);
            const float w = rect.getWidth() - 2 * pad, h = rect.getHeight() - 2 * pad;
            const float gap = w > 180 ? 2.f : 1.f;
            const float led = (w - 20 * gap) / 21.f;
            cue.variant = m.tunerValid ? m.tunerMidi : 0;
            cue.pattern[0] = (unsigned char) (m.tunerValid ? 1 : 0);
            cue.bias = m.tunerValid ? juce::jlimit (-1.f, 1.f, m.tunerSmoothCent * .02f) : 0.f;
            if (m.tunerValid && led > 0)
                cue.aim ({ rect.getX() + pad + led * .5f + (led + gap) * juce::roundToInt (10 + cue.bias * 10),
                           rect.getY() + pad + h * (h < 140 ? .34f : .40f) + .5f * juce::jlimit (10.f, 24.f, h * (h < 140 ? .18f : .14f)) });
            return;
        }
        if (key.isEmpty()) return;
        float x = key.getCentreX();
        if (cue.zone == 2 && ! tapped && ! m.rollCols.empty())
        {
            const float left = key.getRight() + 2.f;
            const float w = juce::jmax (10.f, cue.region.getRight() - left) / Roll::kHistoryCols;
            const int centre = juce::jlimit (0, Roll::kHistoryCols - 1, (int) ((feet.x - left) / w));
            float bestNote = .035f;
            for (int c = juce::jmax (0, centre - 5); c <= juce::jmin (Roll::kHistoryCols - 1, centre + 5); ++c)
            {
                const int col = (m.rollWriteCol - 1 - c + Roll::kHistoryCols) % Roll::kHistoryCols;
                for (int n = lo; n <= hi; ++n)
                {
                    const float e = m.rollCols[(size_t) (col * Roll::kNumSemitones + n - Roll::kMinMidi)] / 255.f;
                    const float score = e - .015f * std::abs (c - centre);
                    if (score <= bestNote) continue;
                    bestNote = score;
                    level = e;
                    midi = n;
                    x = left + (c + m.rollColAccum + .5f) * w;
                }
            }
        }
        if (midi < 0) return;
        cue.variant = midi;
        cue.value = level;
        if (cue.zone == 2 && ! m.rollCols.empty())
        {
            // Eight adjacent note-on columns drive the hole punch. Store
            // onset bits, not a copy of the notes or the recording.
            const int centre = juce::jlimit (0, Roll::kHistoryCols - 1, (int)
                ((x - key.getRight() - 2.f) * Roll::kHistoryCols / std::max (10.f, cue.region.getRight() - key.getRight() - 2.f)));
            for (int j = 0; j < 8; ++j)
            {
                const int col = (m.rollWriteCol - 1 - juce::jlimit (0, Roll::kHistoryCols - 1, centre + j - 3) + Roll::kHistoryCols) % Roll::kHistoryCols;
                for (int k = 0; k < 3; ++k)
                {
                    const int n = juce::jlimit (lo, hi, midi + 1 - k) - Roll::kMinMidi;
                    if (m.rollCols[(size_t) (col * Roll::kNumSemitones + n)] > 20)
                        cue.pattern[(size_t) j] |= (unsigned char) (1 << k);
                }
            }
            // A key can be tapped before the next history column arrives.
            if (tapped || level > .035f) cue.pattern[3] |= 2;
        }
        cue.bias = 2.f * (midi - lo) / juce::jmax (1, hi - lo) - 1.f;
        const float y = cue.region.getBottom() - (midi - lo + .5f) * key.getHeight();
        cue.aim ({ juce::jmin (cue.region.getRight() - 1, x), y });
    }

    template <typename Instrument>
    void read (const ModulePanel& panel)
    {
        if (const auto* instrument = dynamic_cast<const Instrument*> (&panel))
            sample (*instrument);
    }
};

inline void sampleInstrument (ModulePanel& panel, RoomCue& cue, juce::Point<float> feet, int scale)
{
    InstrumentProbe probe { cue, feet, 45.f * (float) juce::jmax (1, scale) };
    switch (cue.play)
    {
        case Play::ski:     probe.read<Spectrogram3DModule> (panel); break;
        case Play::lift:    probe.read<LoudnessModule> (panel); break;
        case Play::mirror:  probe.read<PhaseModule> (panel); break;
        case Play::cart:    probe.read<WaveformModule> (panel); break;
        case Play::scarf:   probe.read<WovenScopeModule> (panel); break;
        case Play::beam:    probe.read<StereoFieldModule> (panel); break;
        case Play::cable:   probe.read<StereoMapModule> (panel); break;
        case Play::spring:  probe.read<DynamicsModule> (panel); break;
        case Play::keys:    probe.read<HarmonicRollModule> (panel); break;
        default: break;
    }
}
}
#endif
