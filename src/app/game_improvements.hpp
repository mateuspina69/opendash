// The improvements of opendash.ini (OpenDash's changes to the game, each with its switch; improvements=0 turns them all
// off) given to the game (game/improvements). At start, after the setup screen, on
// an F1 change, and in a world's process.
#pragma once

#include "engine/config.hpp"

void applyImprovements(const od::Config& cfg);
