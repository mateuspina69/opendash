// The first opening's popup (OpenDash): the mouse's camera or the original's controls. Open while opendash.ini has no
// modern_controls= (a new player, or one from a version without the key), over the title; the options' improvements list
// changes it later. In the game's language; mouse, keyboard and gamepad.
#pragma once

#include <SDL3/SDL.h>

#include <optional>
#include <string>
#include <vector>

#include "app/ui/vector_ui.hpp"
#include "render/renderer.hpp"
#include "render/ui_canvas.hpp"

namespace od::app {

class ControlsQuestion {
public:
    bool open = false;
    // an event while it is open: true = its own, not the game's
    bool event(const SDL_Event& e, SDL_Window* window);
    // the player's answer, once: true = the modern controls. It closes the popup
    std::optional<bool> takeAnswer();
    void draw(od::Renderer& r, ui::Canvas& cv, VectorUi& ui);

private:
    int row_ = 0; // of kRows
    bool accepted_ = false;
    float stickY_ = 0.0f;
    float s_ = 1.0f; // the last frame's window pixels per unit of the 320 x 240 screen, and that screen's corner
    ui::Vec2 o_{};

    ui::Vec2 at(float x, float y) const { return {o_.x + x * s_, o_.y + y * s_}; }
    int rowAt(float x, float y, SDL_Window* window) const; // under a point of the window, -1 = none
    void move(int by);
    void key(SDL_Keycode k);
};

} // namespace od::app
