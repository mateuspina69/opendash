// The setup screen (OpenDash's launcher, before the game's data loads): the player chooses the game's data -- the PC
// version (Japanese) or the US PS1 disc (English) -- with what each one gives and lacks, picks its files with the
// system's own file dialogs, and sets every key of opendash.ini, each one explained. Drawn on the game's canvas
// (render/ui_canvas) with OpenDash's fonts; mouse, keyboard and gamepad.
#pragma once

#include <SDL3/SDL.h>

#include "render/renderer.hpp"

namespace od::app {

// Runs the screen in `window` until the player plays (true: opendash.ini written) or quits (false).
// firstStart: no opendash.ini yet, or its game files are missing (the screen says so).
bool runSetup(SDL_Window* window, od::Renderer& renderer, bool firstStart);

} // namespace od::app
