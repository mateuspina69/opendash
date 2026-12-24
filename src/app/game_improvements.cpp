// The improvements of opendash.ini given to the game (see game_improvements.hpp).
#include "app/game_improvements.hpp"

#include "game/improvements.hpp"

void applyImprovements(const od::Config& cfg) {
    od::port::Improvements on; // the free aim is the modern controls': not one of the list
    on.movingFire = cfg.improvements && cfg.movingFire;
    on.shotCancel = cfg.improvements && cfg.shotCancel;
    on.steadyLockOn = cfg.improvements && cfg.steadyLockOn;
    on.quickExits = cfg.improvements && cfg.quickExits;
    on.quickDoorExits = cfg.improvements && cfg.quickDoorExits;
    on.darkDungeons = cfg.improvements && cfg.darkDungeons;
    od::port::setImprovements(on);
}
