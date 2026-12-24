// The improvements of opendash.ini (OpenDash's changes to the game, each with its switch; improvements=0 turns them all
// off) given to the game (game/improvements). At start, after the setup screen, on
// an F1 change, and in a world's process.
#pragma once

#include "engine/config.hpp"
#include "game/improvements.hpp"

void applyImprovements(const od::Config& cfg);

// a line's switch in the settings, and a change of it: given to the game and written to opendash.ini
bool improvementSwitch(const od::Config& cfg, od::port::ImprovementLine line);
void setImprovementSwitch(od::Config& cfg, od::port::ImprovementLine line, bool on);
