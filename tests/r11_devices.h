#pragma once
#include "source/ui/ModuleStickyBackup.h"
#include "source/ui/modules/LiquidChromeModule.h"
#include "source/ui/modules/MilkdropModule.h"
#include "source/ui/modules/RecorderModule.h"
#include "source/ui/modules/SystemMonitorModule.h"
#include "source/ui/modules/TempoKeyModule.h"
#include "source/ui/modules/TrackCardModule.h"
#include "source/ui/modules/UtilityModule.h"
#include "source/ui/modules/VisualStageModule.h"
#include "source/ui/modules/WinampModule.h"
#include <memory>

// Use the same isolation as hover previews. The caller owns the analyser
// and paints into a software image, without giving these panels a peer.
inline std::unique_ptr<ModulePanel> makeDeviceRoom (ModuleType type, AnalyserHub& hub)
{
    y2k::ui::ModuleStickyBackup::ScopedSuppress noStickyProfiles;
    switch (type)
    {
        case ModuleType::tempoKey:      return std::make_unique<TempoKeyModule> (hub);
        case ModuleType::recorder:      return std::make_unique<RecorderModule> (hub);
        case ModuleType::systemMonitor: return std::make_unique<SystemMonitorModule>();
        case ModuleType::utility:       return std::make_unique<UtilityModule>();
        case ModuleType::trackCard:     return std::make_unique<TrackCardModule> (hub);
        case ModuleType::visualStage:   return std::make_unique<VisualStageModule> (hub);
        case ModuleType::liquidChrome:  return std::make_unique<LiquidChromeModule> (hub);
        case ModuleType::milkdrop:      return std::make_unique<MilkdropModule> (&hub, nullptr);
        case ModuleType::winampPlayer:
        {
            WinampModule::ScopedPreviewMode noAudioOrAutoplay;
            return std::make_unique<WinampModule>();
        }
        default: return nullptr;
    }
}
