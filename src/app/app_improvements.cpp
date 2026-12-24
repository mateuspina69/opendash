// The running game's side of OpenDash's changes to the game (game/improvements ImprovementLine): each line's switch as the
// options page's list, F1 and the start set it.
#include "app/app.hpp"
#include "app/game_improvements.hpp"
#include "app/music_choice.hpp"
#include "game/camera_drive.hpp"
#include "game/modern_aim.hpp"
#include "game/player/player_input.hpp"
#include "game/player/player_state.hpp"
#include "game/player/precise_pose.hpp"

namespace od::app {

using Line = od::port::ImprovementLine;

namespace {
constexpr int kRoundModelsLevel = 3;      // the subdivision the line turns on (F1 picks others)
} // namespace

bool App::improvementOn(Line line) const {
    switch (line) {
    case Line::ModernControls: return !classicControls;
    case Line::Snow: return weatherRemaster;
    case Line::Water: return waterRemaster;
    case Line::Fog: return fogMode == od::FogMode::Remaster;
    case Line::Sky3d: return skyDome;
    case Line::SeeThrough: return dissolve;
    case Line::Clearance: return clearance;
    case Line::SmoothAnimations: return od::precise::enabled();
    case Line::SunShadows: return sunOn;
    case Line::SunDisc: return sunDiscOn;
    case Line::EffectLights: return particleLights;
    case Line::Bloom: return bloomOn;
    case Line::Occlusion: return occlusionOn;
    case Line::Toon: return toonOn;
    case Line::Outline: return outlineOn;
    case Line::RoundModels: return modelSubdivisionLevel > 1;
    case Line::HdText: return messageUi.hdText;
    case Line::HdPanels: return hdArtArg;
    case Line::ResponsiveMenu: return od::port::menuSnappy();
    case Line::UnifiedMenus: return od::port::menuUnified();
    case Line::Ps1Music: return od::music_choice::ps1();
    case Line::Haptics: return playerView.hapticGain > 0.0f;
    default: return improvementInConfig(cfg, line); // the gameplay's
    }
}

bool App::improvementOffered(Line line) const {
    switch (line) {
    case Line::SunShadows:
    case Line::Toon: return renderer->sunShadowsSupported(); // (the bands are the sun's light)
    case Line::Occlusion: return renderer->rayTracingSupported();
    case Line::Ps1Music: return od::music_choice::ps1Available();
    case Line::Haptics: return playerView.mixer != nullptr;
    default: return true;
    }
}

void App::switchImprovement(Line line, bool on) {
    switch (line) {
    case Line::ModernControls:
        classicControls = !on;
        if (playerView.modern && !on && playerView.play) { // the game's camera back from ours: levelled by the game itself
            od::port::cameraSetDrive({});
            od::port::modernAimSetRay({});
            od::port::player().recentreAim = 1;
        }
        playerView.modern = on;
        break;
    case Line::MovingFire: cfg.movingFire = on; break;
    case Line::ShotCancel: cfg.shotCancel = on; break;
    case Line::SteadyLockOn: cfg.steadyLockOn = on; break;
    case Line::QuickExits: cfg.quickExits = on; break;
    case Line::QuickDoorExits: cfg.quickDoorExits = on; break;
    case Line::DarkDungeons: cfg.darkDungeons = on; break;
    case Line::Snow: weatherRemaster = on; break;
    case Line::Water: waterRemaster = on; break;
    case Line::Fog: fogMode = on ? od::FogMode::Remaster : od::FogMode::Classic; break;
    case Line::Sky3d: skyDome = on; break;
    case Line::SeeThrough: dissolve = on; break;
    case Line::Clearance: clearance = on; break;
    case Line::SmoothAnimations: od::precise::setEnabled(on); break;
    case Line::SunShadows: sunOn = on; break;
    case Line::SunDisc: sunDiscOn = on; break;
    case Line::EffectLights: particleLights = on; break;
    case Line::Bloom: bloomOn = on; break;
    case Line::Occlusion: occlusionOn = on; break;
    case Line::Toon: toonOn = on; break;
    case Line::Outline: outlineOn = on; break;
    case Line::RoundModels:
        if (on != (modelSubdivisionLevel > 1)) modelSubdivisionLevel = on ? kRoundModelsLevel : 1;
        break;
    case Line::HdText: messageUi.hdText = on; break;
    case Line::HdPanels: hdArtArg = on; break;
    case Line::ResponsiveMenu: od::port::setMenuSnappy(on); break;
    case Line::UnifiedMenus: od::port::setMenuUnified(on); break;
    case Line::Ps1Music: od::music_choice::setPs1(on); break; // (the next music load plays it)
    case Line::Haptics:
        if (on != (playerView.hapticGain > 0.0f)) { // (off keeps the strength for the next time it is on)
            if (!on) od::saveConfigValue("haptics_strength", std::to_string(cfg.hapticsStrength = playerView.hapticGain));
            playerView.hapticGain = on ? cfg.hapticsStrength : 0.0f;
        }
        if (auto& mixer = playerView.mixer) {
            mixer->setHapticGain(playerView.hapticGain);
            if (on && !mixer->hasHaptics() && mixer->hasDevice()) mixer->openHaptics();
        }
        break;
    case Line::Count: break;
    }
}

void App::setImprovement(Line line, bool on) {
    switchImprovement(line, on);
    applyImprovements(cfg, !classicControls);
    if (line == Line::Fog || line == Line::DarkDungeons) renderer->setFog(fogFor(current, fogMode, fogDistance, fogSource));
    od::saveConfigValue(od::port::kImprovementInfo[size_t(line)].key,
                        line == Line::Haptics ? std::to_string(playerView.hapticGain) : improvementValue(line, on));
}

void App::startImprovements() {
    for (int k = 0; k < int(Line::Count); ++k) {
        const Line line = Line(k);
        const auto arg = improvementArgs.find(line);
        switchImprovement(line, arg != improvementArgs.end() ? arg->second : improvementInConfig(cfg, line));
    }
    applyImprovements(cfg, !classicControls);
}

} // namespace od::app
