// OpenDash's changes to the exe's gameplay (see improvements.hpp).
#include "game/improvements.hpp"

namespace od::port {

namespace {

Improvements g_improvements;

} // namespace

const Improvements& improvements() { return g_improvements; }

void setImprovements(const Improvements& on) { g_improvements = on; }

} // namespace od::port
