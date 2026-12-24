// OpenDash's changes to the exe's gameplay (see improvements.hpp).
#include "game/improvements.hpp"

namespace od::port {

namespace {

Improvements g_improvements;

} // namespace

const Improvements& improvements() { return g_improvements; }

void setImprovements(const Improvements& on) { g_improvements = on; }

uint8_t improvementBits(const Improvements& on) {
    return uint8_t(int(on.movingFire) | on.shotCancel << 1 | on.steadyLockOn << 2 | on.quickExits << 3 |
                   on.quickDoorExits << 4 | on.darkDungeons << 5 | on.freeAim << 6);
}

Improvements improvementsFromBits(uint8_t bits) {
    return {(bits & 1) != 0,  (bits & 2) != 0,    (bits & 4) != 0,   (bits & 8) != 0,
            (bits & 0x10) != 0, (bits & 0x20) != 0, (bits & 0x40) != 0};
}

} // namespace od::port
