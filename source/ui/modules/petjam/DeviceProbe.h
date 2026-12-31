#pragma once

#if defined(Y2K_PETJAM_INTEGRATED)
#include "PetRoomScene.h"
#include "../LiquidChromeModule.h"
#include "../MilkdropModule.h"
#include "../RecorderModule.h"
#include "../SystemMonitorModule.h"
#include "../TempoKeyModule.h"
#include "../TrackCardModule.h"
#include "../UtilityModule.h"
#include "../VisualStageModule.h"
#include "../WinampModule.h"
#include <algorithm>
#include <cmath>

namespace y2k::petjam
{
// Message thread only. Read the panel's current display state without
// subscribing another analyser, polling the OS, or reading rendered pixels.
struct DeviceProbe
{
    // A floating MilkDrop owns a native child surface. Its sibling would be
    // behind the GL window, so compose the resident in the GL component.
    static juce::Component* overlayParent (ModulePanel* panel)
    {
        if (panel && panel->paintsToyOverlayInChildView())
            if (auto* milk = dynamic_cast<MilkdropModule*> (panel))
                if (milk->glView != nullptr) return milk->glView.get();
        return panel;
    }

    static void aimAt (RoomCue& cue, juce::Rectangle<int> rect)
    {
        rect = rect.getIntersection (cue.bounds);
        if (! rect.isEmpty())
        {
            cue.detail = rect.toFloat();
            cue.aim (cue.detail.getCentre());
        }
    }

    // Use the same hit rectangles as the controls. A drop in the space
    // between labels belongs to the nearest edge, not the largest card.
    static float gap (juce::Rectangle<float> r, juce::Point<float> p)
    {
        const auto dx = p.x - std::clamp (p.x, r.getX(), r.getRight());
        const auto dy = p.y - std::clamp (p.y, r.getY(), r.getBottom());
        return dx * dx + dy * dy;
    }

    static bool choose (RoomCue& cue, juce::Point<float> p, int zone, juce::Rectangle<float> r)
    {
        r = r.getIntersection (cue.bounds.toFloat());
        if (r.isEmpty() || (! cue.region.isEmpty() && gap (cue.region, p) <= gap (r, p)))
            return false;
        cue.zone = zone;
        cue.region = cue.detail = r;
        cue.aim (r.getCentre());
        return true;
    }

    static void monitor (const SystemMonitorModule& panel, RoomCue& cue, juce::Point<float> feet)
    {
        using Monitor = SystemMonitorModule;
        using Metric = y2k::sys::Metric;
        cue.active = false;
        cue.value = cue.bias = 0.f;
        for (const auto& [item, rect] : panel.hitTiles)
        {
            Metric metric;
            switch (item)
            {
                case Monitor::itemCpu:  metric = Metric::cpu; break;
                case Monitor::itemCpuTemp: metric = Metric::cpuTemp; break;
                case Monitor::itemGpu:  metric = Metric::gpu; break;
                case Monitor::itemGpuTemp: metric = Metric::gpuTemp; break;
                case Monitor::itemRam:  metric = Metric::ram; break;
                case Monitor::itemVram: metric = Metric::vram; break;
                case Monitor::itemDisk: metric = Metric::disk; break;
                case Monitor::itemNet: metric = Metric::netDown; break;
                case Monitor::itemBattery: metric = Metric::battery; break;
                default: continue;
            }
            if (! choose (cue, feet, 1 + static_cast<int> (item), rect.toFloat())) continue;
            const bool network = metric == Metric::netDown;
            const auto down = panel.snap.metricValue (metric);
            const auto up = network ? panel.snap.metricValue (Metric::netUp) : -1.f;
            if (network && std::isfinite (up) && (! std::isfinite (down) || up > down))
                metric = Metric::netUp;
            const auto load = metric == Metric::netUp ? up : down;
            const bool sensor = metric == Metric::cpuTemp || metric == Metric::gpuTemp;
            const bool reading = sensor ? y2k::sys::Snapshot::hasTemp (load) : std::isfinite (load) && load >= 0.f;
            // A missing sensor is an unplugged lead, never an idle 0% reading.
            cue.active = true;
            cue.value = ! reading ? 0.f : network ? load / std::max (1.f, panel.netScale) : load * .01f;
            cue.bias = metric == Metric::battery && panel.snap.charging ? 1.f : 0.f;
            cue.variant = static_cast<int> (reading ? metric : Metric::numMetrics);
            cue.style = static_cast<int> (panel.style);

            // Emit parts from the edge of the tile the player actually touched.
            // Bottom rows feed upwards so the sprite cannot hide the hatch.
            const auto r = cue.region;
            const float inset = std::min (13.f, r.getWidth() * .5f);
            const float x = std::clamp (feet.x, r.getX() + inset, r.getRight() - inset);
            const bool bottom = r.getBottom() > cue.bounds.getBottom() - 42;
            cue.aim ({ x, bottom ? r.getY() + 1.f : r.getBottom() - 2.f });
        }
    }

    static void tape (const WinampModule& panel, RoomCue& cue, juce::Point<float> feet)
    {
        using namespace y2k::winamp;
        auto state = panel.engine_.getPlayState();
        auto pos = panel.engine_.getNormalizedPosition();
        const auto& media = panel.cachedSysMediaSnap_;
        if (panel.isActivelyFollowingSystemMedia() && media.active && media.title.isNotEmpty())
        {
            state = media.playing ? PlayState::playing : PlayState::paused;
            const auto now = juce::Time::getMillisecondCounterHiRes() * .001;
            const auto seconds = y2k::media::computeInterpolatedPositionSec (media, now);
            pos = media.durationSec > 0. ? seconds / media.durationSec : 0.;
        }
        // Empty/paused transports have their own quiet choreography. Keep
        // the transport enum intact so stopping retires a playing prop.
        cue.active = true;
        cue.pattern[0] = state == PlayState::playing ? 0 : state == PlayState::paused ? 1 : 2;
        cue.variant = static_cast<int> (state);
        cue.value = std::clamp (static_cast<float> (panel.isDraggingSeek_ ? panel.seekDragNorm_ : pos), 0.f, 1.f);
        cue.bias = 0.f;

        // The .wsz and built-in decks share the 275px coordinate system.
        // Freeform skins define their own controls and have no fixed rail.
        const auto& layout = panel.getDockLayout();
        if (panel.isUsingWmpFreeformSkin())
        {
            cue.style = 2;
            cue.zone = 1;
            cue.aim ({ cue.bounds.getX() + (.25f + .5f * cue.value) * cue.bounds.getWidth(),
                       cue.bounds.getY() + .25f * cue.bounds.getHeight() });
            return;
        }
        const float scale = panel.getRenderScale();
        if (scale <= 0.f) return;
        const auto logical = feet / scale;
        const auto hit = layout.hitTestDeck (logical);
        for (auto id : { DeckId::main, DeckId::eq, DeckId::playlist, DeckId::cover })
            if (layout.isDeckVisible (id) && (hit == DeckId::none || id == hit))
                choose (cue, feet, deckIndex (id) + 1, layout.getDeckBounds (id).toFloat() * scale);
        if (cue.zone == 0) return;
        const auto deck = static_cast<DeckId> (cue.zone - 1);
        const auto origin = layout.getDeckBounds (deck).getPosition().toFloat();
        const bool shade = layout.isDeckShaded (deck);
        cue.style = shade ? 1 : 0;
        // A collapsed deck has only a title strip, never a fader bank.
        cue.pattern[1] = shade ? 1 : 0;
        if (deck == DeckId::eq)
        {
            if (shade) return;
            const float localX = logical.x - origin.x;
            const int band = std::clamp (juce::roundToInt ((localX - 85.f) / 18.f), 0, kEqBandCount - 1);
            const bool preamp = localX < 56.f;
            const float db = preamp ? panel.engine_.getPreampDb() : panel.engine_.getEqBandDb (band);
            const float x = preamp ? 28.f : 85.f + band * 18.f;
            cue.pattern[2] = (unsigned char) (preamp ? 0 : band + 1);
            cue.value = .5f + db / 24.f;
            cue.aim ((origin + juce::Point<float> (x, 5.5f + WinampVectorRenderer::eqThumbYFromDb (db))) * scale);
            return;
        }
        if (deck == DeckId::playlist)
        {
            const int total = panel.engine_.getTrackCount();
            // Use exactly the same line spacing as playlist clicks (the
            // native deck clamps its text to 13 px; skins scale uniformly).
            const bool native = panel.isDeckUsingBuiltInVector (deck);
            const float top = (origin.y + kPlTitleHeight) * scale + (native ? 2.f : 0.f);
            const float rowH = native ? std::max (13.f, std::round (kPlRowHeight * scale)) : kPlRowHeight * scale;
            const int visible = std::max (1, panel.currentPlaylistVisibleRows());
            const int slot = std::clamp ((int) std::floor ((feet.y - top) / rowH), 0,
                std::max (0, std::min (visible, total - panel.plScrollRow_) - 1));
            const int row = panel.plScrollRow_ + slot;
            if (! shade)
                cue.aim (cue.region.getConstrainedPoint ({ feet.x, top + (slot + .5f) * rowH }));
            cue.pattern[2] = total == 0 ? 0 : (unsigned char) (1 + row % 99);
            cue.value = total <= 1 ? 0.f : (float) std::max (0, row) / (total - 1);
            cue.bias = total == 0 ? -1.f : 1.f;
            return;
        }
        if (deck == DeckId::cover) return;
        const float thumb = panel.skin_ ? 29.f : 26.f;
        const float x = shade ? 227.5f + cue.value * 14.f
                              : 16.f + thumb * .5f + cue.value * (248.f - thumb);
        const auto point = (origin + juce::Point<float> (x, shade ? 7.5f : 77.f)) * panel.getRenderScale();
        if (cue.bounds.toFloat().contains (point)) cue.aim (point);
    }

    static void sample (ModulePanel& panel, RoomCue& cue, juce::Point<float> feet)
    {
        switch (cue.play)
        {
            case Play::metronome:
                if (const auto* p = dynamic_cast<TempoKeyModule*> (&panel))
                {
                    const auto& r = p->latest;
                    cue.active = r.status != music::Status::idle && r.status != music::Status::noSignal;
                    cue.variant = cue.active && r.bpmValid && std::isfinite (r.bpm) ? juce::roundToInt (r.bpm) : 0;
                    cue.style = ! p->showBpm ? 2 : ! p->showKey ? 1 : 0;
                    cue.value = cue.variant / 240.f;
                    cue.bias = r.keyValid ? r.keyRoot / 5.5f - 1.f : 0.f;
                    const auto layout = p->computeLayout (p->getContentBounds());
                    if (p->showBpm) choose (cue, feet, 1, layout.bpmCol.toFloat());
                    if (p->showKey) choose (cue, feet, 2, layout.keyCol.toFloat());
                    cue.pattern[0] = (unsigned char) (r.keyValid && r.keyRoot >= 0 ? 1 + r.keyRoot % 12 : 0);
                    cue.pattern[1] = music::isMinorMode (r.keyMode) ? 1 : 0;
                    if (cue.anchored)
                        cue.aim ({ cue.region.getCentreX(), cue.region.getBottom() - 2.f });
                }
                break;
            case Play::record:
                if (const auto* p = dynamic_cast<RecorderModule*> (&panel))
                {
                    const bool taking = p->recorder.isTaking();
                    cue.active = true;
                    cue.pattern[0] = taking ? 0 : 1;
                    cue.style = static_cast<int> (p->activeDisplay());
                    cue.bias = p->meterLive ? std::max (p->monitor.channels[0].peak, p->monitor.channels[1].peak) : 0.f;
                    const double seconds = taking ? p->recorder.getTakeSeconds() : 0.;
                    cue.variant = static_cast<int> (seconds);
                    cue.value = static_cast<float> (std::min (1., seconds / 60.));
                    const auto rects = p->computeRects (p->getContentBounds());
                    const int bank = taking ? 10 : 0;
                    choose (cue, feet, bank + 1, rects.instrument.toFloat());
                    choose (cue, feet, bank + 2, rects.transport.toFloat());
                    if (cue.zone == bank + 2 && ! rects.dot.isEmpty()) aimAt (cue, rects.dot);
                    else if (cue.anchored)
                        cue.aim ({ cue.region.getConstrainedPoint (feet).x, cue.region.getBottom() - 2.f });
                }
                break;
            case Play::fan:
                if (const auto* p = dynamic_cast<SystemMonitorModule*> (&panel)) monitor (*p, cue, feet);
                break;
            case Play::gadget:
                if (const auto* p = dynamic_cast<UtilityModule*> (&panel))
                {
                    cue.active = true;
                    cue.value = cue.bias = 0.f;
                    const auto tool = p->getCurrentTool();
                    cue.variant = static_cast<int> (tool);
                    cue.style = cue.variant;
                    const auto tab = p->getToolTabBounds (tool).getIntersection (cue.bounds);
                    const auto area = cue.bounds.toFloat();
                    cue.zone = feet.x < area.getCentreX() ? 1 : 2;
                    if (! tab.isEmpty()) aimAt (cue, tab);
                    else cue.aim ({ area.getConstrainedPoint (feet).x, area.getY() + 3.f });
                    // Never inspect a user's notes or evaluate the calculator.
                    // Only the visible page and the selected side matter.
                    cue.pattern[0] = cue.zone == 1 ? 1 : 0;
                    if (tool == y2k::util::ToolKind::clock)
                    {
                        const bool analogue = p->getParamValue ("clkStyle") >= .5;
                        cue.style += analogue ? 8 : 0;
                        cue.pattern[1] = analogue ? 1 : 0;
                    }
                    if (tool == y2k::util::ToolKind::colourPicker)
                        cue.pattern[1] = (unsigned char) std::clamp ((int) p->getParamValue ("pickFormat"), 0, 2);
                }
                break;
            case Play::tape:
                if (const auto* p = dynamic_cast<WinampModule*> (&panel)) tape (*p, cue, feet);
                break;
            case Play::stamp:
                if (const auto* p = dynamic_cast<TrackCardModule*> (&panel))
                {
                    const auto& media = p->latestMediaSnap_;
                    const bool follow = ! p->isPluginHost_ && p->followSystem_ && media.active && media.title.isNotEmpty();
                    using Field = TrackCardModule::InlineEditField;
                    const auto& title = follow ? media.title : p->inlineField_ == Field::title
                                      ? p->inlineOriginalText_ : p->trackTitle_;
                    const auto& artist = follow && media.artist.isNotEmpty() ? media.artist
                                       : p->inlineField_ == Field::producer ? p->inlineOriginalText_ : p->producerCredit_;
                    const auto& bpm = p->inlineField_ == Field::bpm ? p->inlineOriginalText_ : p->customBpm_;
                    const auto& key = p->inlineField_ == Field::key ? p->inlineOriginalText_ : p->customKey_;
                    // Follow transport only when there is a real media session / DAW head.
                    // A manually filled card can still perform while listening externally.
                    const auto& head = p->lastPolledPlayheadKey_;
                    const bool pause = follow ? ! media.playing : p->isPluginHost_ && head.valid && ! head.isPlaying;
                    cue.active = ! pause && (title.isNotEmpty() || p->hasCustomCoverImage() || artist.isNotEmpty()
                                             || bpm.isNotEmpty() || key.isNotEmpty());
                    const auto cover = p->getCoverHitBounds();
                    const bool hasCover = p->isShowCoverSlotEnabled() && ! cover.isEmpty();
                    cue.style = hasCover ? static_cast<int> (p->getCoverStyle()) : 6;
                    // Fingerprint committed song + layout, never elapsed time, cursor or signal.
                    auto id = (juce::uint32) title.hashCode() * 31u + (juce::uint32) artist.hashCode();
                    id = 31u * id + (juce::uint32) p->getStyle();
                    choose (cue, feet, 4, p->getBpmHitBounds().toFloat());
                    choose (cue, feet, 5, p->getKeyHitBounds().toFloat());
                    choose (cue, feet, 2, p->getTitleHitBounds().toFloat());
                    choose (cue, feet, 3, p->getProducerHitBounds().toFloat());
                    if (hasCover) choose (cue, feet, 1, cover.toFloat());
                    cue.bias = 0.f;
                    if (cue.zone == 2 || cue.zone == 3)
                    {
                        // The actual printed line accounts for compact fallback, the
                        // album-poster centre alignment and themed layout overrides.
                        const auto ink = (cue.zone == 2 ? p->titleLabel_ : p->creditLabel_).ink()
                                             .getIntersection (cue.region);
                        if (! ink.isEmpty()) cue.detail = ink;
                        cue.aim ({ cue.detail.getCentreX(), cue.detail.getBottom() });
                    }
                    else if (cue.zone == 4)
                    {
                        cue.pattern[0] = (unsigned char) std::clamp (bpm.isEmpty() ? head.roundedBpm : bpm.getIntValue(), 0, 255);
                        id = id * 31u + cue.pattern[0];
                    }
                    else if (cue.zone == 5)
                    {
                        const auto root = key.isEmpty() ? -1 : juce::String ("CDEFGAB").indexOfChar (
                            juce::CharacterFunctions::toUpperCase (key[0]));
                        cue.pattern[0] = (unsigned char) std::max (0, root);
                        cue.pattern[1] = (unsigned char) (key.containsChar ('#') || key.containsChar ('b'));
                        id = id * 31u + (juce::uint32) key.hashCode();
                    }
                    cue.variant = (int) (id & 0x7fffffffu);
                }
                break;
            case Play::orbit:
                if (const auto* p = dynamic_cast<VisualStageModule*> (&panel))
                {
                    cue.active = cue.active || p->isInteractiveDragging();
                    cue.variant = p->interactionMode();
                    cue.style = cue.variant;
                    cue.value = std::max (p->bassEnergy, p->bassPulse);
                    using Mode = VisualStageModule::Mode;
                    const auto mode = static_cast<Mode> (cue.variant);
                    const auto angle = mode == Mode::sonicSonar ? p->sonarAngle : p->phaseAngle;
                    cue.bias = static_cast<float> (std::sin (angle));
                    const auto canvas = p->canvasBounds().toFloat();
                    if (canvas.isEmpty()) break;
                    cue.detail = canvas;
                    const auto where = feet - canvas.getCentre();
                    cue.zone = 1 + (where.x >= 0 ? 1 : 0) + (where.y >= 0 ? 2 : 0);
                    cue.pattern[0] = (unsigned char) std::clamp (p->foldsIdx, 0, 2);
                    cue.pattern[1] = (unsigned char) std::clamp (p->wireShape, 0, 3);
                    if (mode == Mode::gravityNebula && p->attractorStrength <= .02f)
                    {
                        float best = std::numeric_limits<float>::max();
                        const auto radius = std::min (canvas.getWidth(), canvas.getHeight()) * .45f;
                        // The first 36 particles are drawn at every quality.
                        for (size_t i = 0; i < 36; ++i)
                        {
                            const auto& dot = p->particles[i];
                            const auto at = canvas.getCentre() + juce::Point<float> (std::cos (dot.angle),
                                std::sin (dot.angle)) * (radius * dot.radius01);
                            const auto gapPx = at.getDistanceFrom (feet);
                            if (gapPx < best) { best = gapPx; cue.aim (at); }
                        }
                        break;
                    }
                    if (mode == Mode::gravityNebula && p->attractorStrength > .02f)
                    {
                        cue.aim ({ canvas.getX() + p->attractorNorm.x * canvas.getWidth(),
                                   canvas.getY() + p->attractorNorm.y * canvas.getHeight() });
                        break;
                    }
                    if (mode == Mode::wireframe3D || mode == Mode::vortexTunnel || mode == Mode::prismKaleido)
                    {
                        cue.aim (canvas.getCentre());
                        if (mode == Mode::wireframe3D) cue.bias = static_cast<float> (std::sin (p->rotY));
                        break;
                    }
                    const auto radius = std::min (canvas.getWidth(), canvas.getHeight()) * .45f
                                      * (mode == Mode::sonicSonar ? .88f : .40f + p->bassPulse * .045f);
                    const auto direction = mode == Mode::sonicSonar || where.getDistanceFromOrigin() < 3.f
                        ? juce::Point<float> (cue.bias, static_cast<float> (-std::cos (angle)))
                        : where / where.getDistanceFromOrigin();
                    cue.aim (canvas.getCentre() + direction * radius);
                }
                break;
            case Play::chrome:
                if (const auto* p = dynamic_cast<LiquidChromeModule*> (&panel))
                {
                    const auto& drive = p->drive();
                    cue.value = std::max (drive.hit, drive.level);
                    cue.active = cue.value > .001f || p->wantsIdleFrames();
                    cue.bias = drive.balance;
                    juce::Point<float> drop;
                    if (p->closestPetDrop (feet, drop)) cue.aim (drop);
                }
                break;
            case Play::prism:
                if (const auto* p = dynamic_cast<MilkdropModule*> (&panel))
                {
                    cue.variant = -1;
                    cue.style = p->isAutoModeActive() ? 1 + static_cast<int> (p->getAutoTriggerMode()) : 0;
                    if (const auto* view = p->glView.get())
                    {
                        // The standalone catalog lookup can scan the filesystem
                        // and take a mutex. Read the local renderer's atomic
                        // directly. The embedded editor exposes its own atomic.
                        const bool local = p->usesLocalFloatingGl() || view->IsGLAttached()
                                        || ! p->editor_ || view->test_catalog_override_;
                        cue.variant = local ? view->local_current_preset_.load (std::memory_order_relaxed)
                                            : view->GetCurrentPresetIndex();
                        aimAt (cue, view->getBounds());
                        if (cue.anchored)
                        {
                            const auto pos = cue.detail.getConstrainedPoint (feet);
                            cue.zone = pos.x < cue.anchor.x ? 1 : 2;
                            cue.aim (cue.anchor + (pos - cue.anchor) * .32f);
                        }
                    }
                    cue.active = cue.active || cue.variant >= 0;
                }
                break;
            default: break;
        }
    }
};

inline void sampleDevice (ModulePanel& panel, RoomCue& cue, juce::Point<float> feet, int /*scale*/)
{
    DeviceProbe::sample (panel, cue, feet);
}
}
#endif
