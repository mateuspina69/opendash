// The improvements of opendash.ini (see game_improvements.hpp).
#include "app/game_improvements.hpp"

using Line = od::port::ImprovementLine;

void applyImprovements(const od::Config& cfg, bool freeAim) {
    od::port::Improvements on;
    on.movingFire = cfg.movingFire;
    on.shotCancel = cfg.shotCancel;
    on.steadyLockOn = cfg.steadyLockOn;
    on.quickExits = cfg.quickExits;
    on.quickDoorExits = cfg.quickDoorExits;
    on.darkDungeons = cfg.darkDungeons;
    on.freeAim = freeAim;
    od::port::setImprovements(on);
}

bool improvementInConfig(const od::Config& cfg, Line line) {
    switch (line) {
    case Line::ModernControls: return cfg.modernControls;
    case Line::MovingFire: return cfg.movingFire;
    case Line::ShotCancel: return cfg.shotCancel;
    case Line::SteadyLockOn: return cfg.steadyLockOn;
    case Line::QuickExits: return cfg.quickExits;
    case Line::QuickDoorExits: return cfg.quickDoorExits;
    case Line::Snow: return cfg.weather == "remaster";
    case Line::Water: return cfg.water == "remaster";
    case Line::Fog: return cfg.fog == "remaster";
    case Line::Sky3d: return cfg.sky3d;
    case Line::DarkDungeons: return cfg.darkDungeons;
    case Line::SeeThrough: return cfg.dissolve;
    case Line::Clearance: return cfg.clearance;
    case Line::SmoothAnimations: return cfg.smoothAnimations;
    case Line::SunShadows: return cfg.sunShadows;
    case Line::SunDisc: return cfg.sunDisc;
    case Line::EffectLights: return cfg.particleLights;
    case Line::Bloom: return cfg.bloom;
    case Line::Occlusion: return cfg.ambientOcclusion;
    case Line::Toon: return cfg.toon;
    case Line::Outline: return cfg.outline;
    case Line::RoundModels: return cfg.roundModels;
    case Line::HdText: return cfg.hdText;
    case Line::HdPanels: return cfg.hdPanels;
    case Line::ResponsiveMenu: return cfg.responsiveMenu;
    case Line::UnifiedMenus: return cfg.unifiedMenus;
    case Line::Ps1Music: return cfg.ps1Music;
    case Line::Haptics: return cfg.haptics > 0.0f;
    case Line::Count: break;
    }
    return false;
}

std::string improvementValue(Line line, bool on) {
    if (line == Line::Snow || line == Line::Water || line == Line::Fog) return on ? "remaster" : "classic";
    return on ? "1" : "0";
}
