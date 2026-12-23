// OpenDash (an improvement, game/improvements movingFire; not the exe): moving never cancels the buster's shot.
//
// The exe cancels the arm whenever Megaman starts to move, turns his run or stops (exe 0x5721e0: the arm flags cleared,
// incl. the "may fire" bits, and the upper body snapped to the body's animation; exe 0x57a150, the back run, clears it
// too) -- the animation cancel players use to fire faster by tapping a direction. "May fire" only comes back (exe
// 0x572230) once the run's start / stop animation ends, so a held fire button stopped shooting on every direction
// change. BUSTER ONLY (the Fire button, the buster's arm kArmBuster): with it held or its arm up none of those cancels
// runs, and every tick in a movement sub-state the buster is raised again while held. The special weapons (the Special
// button, kArmSpecial: charge, fire on release, stop to use ...) keep the exe's behaviour untouched.
//
// The cancel itself stays where it makes the next shot come sooner (improvements shotCancel): a run forward starting or
// ending, once the shot has left the arm. The next shot then waits for the exe's own "may fire", so a tapped forward
// fires as fast as in the exe. The other directions, whose cancel only loses shots, never cut it.
#pragma once

#include "game/improvements.hpp"
#include "game/player/player_state.hpp"
#include "game/player/player_weapons.hpp"

namespace od::port {

// the buster is in use: its arm up, or its button held with no special weapon in use (its arm up, its button held, a
// queued special shot / refire, a carry). Not the kick: the town's buster (weapon mode town / special, its kick
// animation) cancels the walk as in the exe.
inline bool busterFiring(const Player& p) {
    if (!improvements().movingFire || p.activeBuster == kTownBuster) return false; // the exe's gameplay: no change
    const uint16_t f = p.armFlags;
    if (f & kArmBuster) return true;
    if ((f & (kArmSpecialRefire | kArmSpecialQueued | kArmSpecial)) || p.holds(PlayerButton::Special) ||
        p.carryFlags != 0)
        return false;
    return p.holds(PlayerButton::Fire);
}
// the buster's button held with the arm down
inline bool fireHeld(const Player& p) { return !(p.armFlags & kArmUp) && busterFiring(p); }

// exe 0x5721e0 on a run start / turn / stop: skipped while the buster fires
inline void cancelArmUnlessFiring(Player& p) {
    if (busterFiring(p)) return;
    putArmDown(p);
}

// ... on a run forward's start / end: the shot's recovery is cut (improvements shotCancel), the arm's wait for its fire
// frame (steps 0 / 1) not
inline void cancelShotRecovery(Player& p) {
    if (busterFiring(p) && !(improvements().shotCancel && (p.armFlags & kArmBuster) && p.armStep >= 2)) return;
    putArmDown(p);
}

// exe 0x57a150 (the back run's start) puts the arm off: skipped while the buster fires
inline void clearArmForBackRun(Player& p) {
    if (busterFiring(p)) return;
    p.armFlags &= kArmOffMask;
}

// exe 0x5794c0 skips its input during the run's stop animation and the back run re-arms only on a fresh press: the
// buster raised again there while held
inline void rearmWhileFiring(Player& p) {
    if (fireHeld(p)) fireButtons(p, FireContext::Moving);
}

// After the sub-state handlers, every tick: on the ground in a movement sub-state (idle, walk, run, quick turn, side
// step) with the buster held and the arm down, firing enabled again (exe 0x572230) and the arm raised (exe 0x57ac60,
// which also takes the queued refire). Where a shot cancel can be (forward, standing) the exe's own enabling is waited
// for
inline void keepFiringWhileMoving(Player& p) {
    const PlayerSub sub = p.sub();
    if (p.playerState() != PlayerState::Playing ||
        !(sub == PlayerSub::Idle || sub == PlayerSub::Walk || sub == PlayerSub::Run || sub == PlayerSub::QuickTurn ||
          sub == PlayerSub::SideStep))
        return;
    if (p.airborne != 0 || p.charge != 0 || !fireHeld(p)) return;
    const bool forward = sub == PlayerSub::Idle || (sub == PlayerSub::Run && p.moveDir() == MoveDir::Forward);
    if (improvements().shotCancel && forward && !(p.armFlags & kArmReady)) return;
    enableFiring(p);
    fireButtons(p, sub == PlayerSub::Run ? FireContext::Moving : FireContext::Standing);
}

} // namespace od::port
