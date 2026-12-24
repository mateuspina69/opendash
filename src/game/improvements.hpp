// OpenDash's changes to the game, each with its own switch (opendash.ini, the options page, the setup screen, F1;
// engine/config has their defaults; two are the PS1's game, taken away when off: the shot cancel, the dark dungeons).
// ImprovementLine lists every one of them; Improvements holds the ones the gameplay reads:
//   - moving fire: moving never cancels the buster's shot while its button is held (game/player/moving_fire);
//   - shot cancel: running forward still cuts the shot's recovery, as in the exe, which has it without moving fire too;
//   - quick exits / quick door exits: an area's exits, and the doors, leave without the original's wipe and fades
//     (game/fade quickExit);
//   - steady lock-on: no new target through a wall, a target out of reach let go, a target without a lock-on point
//     kept a moment (game/lock_on_targets selectLockOnTargets) and kept through a knock-back (game/player/player_update
//     updateLockOn);
//   - dark dungeons: the dungeons' rooms get dark with distance, as on the PS1 (app/room_mesh fogFor);
//   - free aim: the shots go to the crosshair's point (game/modern_aim), the fast ones hit along their whole move
//     (game/shots/shot_common submitShotSweep). Part of the mouse controls (ModernControls), no line of its own.
// None of them: the exe's gameplay, which the actor goldens hold (test_actors).
#pragma once

#include <cstddef>
#include <cstdint>

namespace od::port {

struct Improvements {
    bool movingFire = false;
    bool shotCancel = false;
    bool steadyLockOn = false;
    bool quickExits = false;
    bool quickDoorExits = false;
    bool darkDungeons = false;
    bool freeAim = true;
    bool operator==(const Improvements&) const = default;
    static constexpr Improvements none() { return {false, false, false, false, false, false, false}; }
};

// the lines of the improvements' lists, one per change, in the order they are shown
enum class ImprovementLine : uint8_t {
    ModernControls,
    MovingFire, ShotCancel, SteadyLockOn, QuickExits, QuickDoorExits,
    Snow, Water, Fog, Sky3d, DarkDungeons, SeeThrough, Clearance, SmoothAnimations,
    SunShadows, SunDisc, EffectLights, Bloom, Occlusion, Toon, Outline, RoundModels,
    HdText, HdPanels, ResponsiveMenu, UnifiedMenus,
    Ps1Music, Haptics,
    Count
};
enum class ImprovementGroup : uint8_t { Controls, Play, Scenery, Light, Screen, Sound };
struct ImprovementInfo {
    const char* key; // opendash.ini's; its words are improvement.<key> / improvement.help.<key> (assets/ui/text)
    ImprovementGroup group;
};
inline constexpr ImprovementInfo kImprovementInfo[size_t(ImprovementLine::Count)] = {
    {"modern_controls", ImprovementGroup::Controls},
    {"moving_fire", ImprovementGroup::Play},
    {"shot_cancel", ImprovementGroup::Play},
    {"steady_lock_on", ImprovementGroup::Play},
    {"quick_exits", ImprovementGroup::Play},
    {"quick_door_exits", ImprovementGroup::Play},
    {"weather", ImprovementGroup::Scenery},
    {"water", ImprovementGroup::Scenery},
    {"fog", ImprovementGroup::Scenery},
    {"sky_3d", ImprovementGroup::Scenery},
    {"dark_dungeons", ImprovementGroup::Scenery},
    {"dissolve", ImprovementGroup::Scenery},
    {"clearance", ImprovementGroup::Scenery},
    {"smooth_animations", ImprovementGroup::Scenery},
    {"sun_shadows", ImprovementGroup::Light},
    {"sun_disc", ImprovementGroup::Light},
    {"particle_lights", ImprovementGroup::Light},
    {"bloom", ImprovementGroup::Light},
    {"ambient_occlusion", ImprovementGroup::Light},
    {"toon", ImprovementGroup::Light},
    {"outline", ImprovementGroup::Light},
    {"round_models", ImprovementGroup::Light},
    {"hd_text", ImprovementGroup::Screen},
    {"hd_panels", ImprovementGroup::Screen},
    {"responsive_menu", ImprovementGroup::Screen},
    {"unified_menus", ImprovementGroup::Screen},
    {"ps1_music", ImprovementGroup::Sound},
    {"haptics", ImprovementGroup::Sound},
};

const Improvements& improvements();
void setImprovements(const Improvements& on);

// one bit each, in the order above: what the host tells its worlds' processes (app/world_link)
uint8_t improvementBits(const Improvements& on);
Improvements improvementsFromBits(uint8_t bits);

} // namespace od::port
