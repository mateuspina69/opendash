// The improvements of opendash.ini given to the game (see game_improvements.hpp).
#include "app/game_improvements.hpp"

namespace {
struct Switch {
    const char* key; // opendash.ini's
    bool od::Config::*on;
};
constexpr Switch kSwitches[size_t(od::port::ImprovementLine::Count)] = {
    {"improvements", &od::Config::improvements},      {"moving_fire", &od::Config::movingFire},
    {"shot_cancel", &od::Config::shotCancel},         {"steady_lock_on", &od::Config::steadyLockOn},
    {"quick_exits", &od::Config::quickExits},         {"quick_door_exits", &od::Config::quickDoorExits},
    {"dark_dungeons", &od::Config::darkDungeons}};
} // namespace

bool improvementSwitch(const od::Config& cfg, od::port::ImprovementLine line) { return cfg.*kSwitches[size_t(line)].on; }

void setImprovementSwitch(od::Config& cfg, od::port::ImprovementLine line, bool on) {
    cfg.*kSwitches[size_t(line)].on = on;
    applyImprovements(cfg);
    od::saveConfigValue(kSwitches[size_t(line)].key, on ? "1" : "0");
}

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
