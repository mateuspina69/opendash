// OpenDash's changes to the game (game/improvements ImprovementLine) as opendash.ini has them. The running game's side --
// each line's switch, live and written back -- is App's (app/app_improvements).
#pragma once

#include <string>

#include "engine/config.hpp"
#include "game/improvements.hpp"

// the gameplay's ones given to the game: at start, after the setup screen, on a change, and in a world's process.
// freeAim: the mouse controls' aim; a world's process always has it (each player's game sends its own ray or none)
void applyImprovements(const od::Config& cfg, bool freeAim = true);

// a line's switch in the settings, and the value opendash.ini takes for it
bool improvementInConfig(const od::Config& cfg, od::port::ImprovementLine line);
std::string improvementValue(od::port::ImprovementLine line, bool on);
