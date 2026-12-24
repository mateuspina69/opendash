// OpenDash's changes to the exe's gameplay, each with its own switch (opendash.ini, the setup screen, F1):
//   - moving fire: moving never cancels the buster's shot while its button is held (game/player/moving_fire);
//   - shot cancel: running forward still cuts the shot's recovery, as in the exe, which has it without moving fire too;
//   - quick exits / quick door exits: an area's exits, and the doors, leave without the original's wipe and fades
//     (game/fade quickExit);
//   - steady lock-on: no new target through a wall, a target out of reach let go, a target without a lock-on point
//     kept a moment (game/lock_on_targets selectLockOnTargets) and kept through a knock-back (game/player/player_update
//     updateLockOn);
//   - dark dungeons: the dungeons' rooms get dark with distance, as on the PS1 (app/room_mesh fogFor). Off by default;
//   - free aim: the shots go to the crosshair's point (game/modern_aim), the fast ones hit along their whole move
//     (game/shots/shot_common submitShotSweep). Part of the modern controls, with no switch of its own.
// None of them: the exe's gameplay, which the actor goldens hold (test_actors).
#pragma once

#include <cstdint>

namespace od::port {

struct Improvements {
    bool movingFire = true;
    bool shotCancel = true;
    bool steadyLockOn = true;
    bool quickExits = true;
    bool quickDoorExits = false;
    bool darkDungeons = false;
    bool freeAim = true;
    bool operator==(const Improvements&) const = default;
    static constexpr Improvements none() { return {false, false, false, false, false, false, false}; }
};

// the lines of the improvements' lists (the options page, F1): all of them at once, then each one's switch
enum class ImprovementLine : uint8_t { All, MovingFire, ShotCancel, SteadyLockOn, QuickExits, QuickDoorExits, DarkDungeons, Count };

const Improvements& improvements();
void setImprovements(const Improvements& on);

// one bit each, in the order above: what the host tells its worlds' processes (app/world_link)
uint8_t improvementBits(const Improvements& on);
Improvements improvementsFromBits(uint8_t bits);

} // namespace od::port
