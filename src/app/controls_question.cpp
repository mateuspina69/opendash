#include "app/controls_question.hpp"

#include <algorithm>
#include <cmath>
#include <iterator>

namespace od::app {
namespace {

// on the menus' 320 x 240 screen
constexpr float kScreenW = 320.0f, kScreenH = 240.0f;
constexpr float kPanelX = 24.0f, kPanelY = 38.0f, kPanelW = 272.0f, kPanelH = 164.0f;
constexpr float kTitleY = 60.0f, kTitleSize = 15.0f;
constexpr float kRowY = 72.0f, kRowH = 48.0f, kRowGap = 4.0f, kRowPad = 10.0f;
constexpr float kNameY = 15.0f, kNameSize = 13.0f;
constexpr float kHelpY = 28.0f, kHelpSize = 9.0f, kHelpLine = 11.0f;
constexpr float kNoteY = 191.0f, kNoteSize = 8.5f;
constexpr size_t kHelpLines = 2;

// the improvements list's colours (app/ui/message_ui's rows)
constexpr ui::Color kShade = ui::rgba(0, 0, 0, 110), // over the game
                    kPanel = ui::rgba(0, 0, 0, 215), kTitle = ui::rgba(0x70, 0xc8, 0xe0), kText = ui::rgba(0xf0, 0xf0, 0xe8),
                    kDim = ui::rgba(0xa8, 0xa8, 0xb0), kChosen = ui::rgba(0x78, 0x10, 0x10, 230);

struct Row {
    bool modern;
    const char* name;
    const char* help;
};
constexpr Row kRows[] = {{true, "controls.modern", "controls.help.modern"},
                         {false, "controls.original", "controls.help.original"}};
constexpr int kRowCount = int(std::size(kRows));

float rowTop(int i) { return kRowY + float(i) * (kRowH + kRowGap); }

const std::string& word(const VectorUi& ui, const char* k) {
    static const std::string kNone;
    const std::string* t = ui.word(k);
    return t ? *t : kNone;
}

// `t` in lines of at most maxW window pixels at em `px`, broken at its spaces
std::vector<std::string> wrap(od::Renderer& r, VectorUi& ui, const std::string& t, float px, float maxW) {
    std::vector<std::string> lines(1);
    for (size_t i = 0; i < t.size();) {
        const size_t end = std::min(t.find(' ', i), t.size());
        const std::string part = t.substr(i, end - i), longer = lines.back().empty() ? part : lines.back() + " " + part;
        if (!lines.back().empty() && ui.textWidth(r, longer, px) > maxW) lines.push_back(part);
        else lines.back() = longer;
        i = end + 1;
    }
    return lines;
}

} // namespace

int ControlsQuestion::rowAt(float x, float y, SDL_Window* window) const {
    const float d = SDL_GetWindowPixelDensity(window);
    const float ux = (x * d - o_.x) / s_, uy = (y * d - o_.y) / s_;
    if (ux < kPanelX || ux >= kPanelX + kPanelW) return -1;
    for (int i = 0; i < kRowCount; ++i)
        if (uy >= rowTop(i) && uy < rowTop(i) + kRowH) return i;
    return -1;
}

void ControlsQuestion::move(int by) { row_ = std::clamp(row_ + by, 0, kRowCount - 1); }

void ControlsQuestion::key(SDL_Keycode k) {
    switch (k) {
    case SDLK_UP: case SDLK_W: move(-1); break;
    case SDLK_DOWN: case SDLK_S: move(1); break;
    case SDLK_RETURN: case SDLK_KP_ENTER: case SDLK_SPACE: case SDLK_E: accepted_ = true; break;
    default: break;
    }
}

bool ControlsQuestion::event(const SDL_Event& e, SDL_Window* window) {
    if (!open) return false;
    switch (e.type) {
    case SDL_EVENT_KEY_DOWN:
        if (!e.key.repeat) key(e.key.key);
        return true;
    case SDL_EVENT_MOUSE_MOTION:
        if (const int i = rowAt(e.motion.x, e.motion.y, window); i >= 0) row_ = i;
        return true;
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
        if (const int i = rowAt(e.button.x, e.button.y, window); i >= 0 && e.button.button == SDL_BUTTON_LEFT) {
            row_ = i;
            accepted_ = true;
        }
        return true;
    case SDL_EVENT_MOUSE_WHEEL: return true;
    case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
        if (e.gbutton.button == SDL_GAMEPAD_BUTTON_DPAD_UP) move(-1);
        if (e.gbutton.button == SDL_GAMEPAD_BUTTON_DPAD_DOWN) move(1);
        if (e.gbutton.button == SDL_GAMEPAD_BUTTON_SOUTH || e.gbutton.button == SDL_GAMEPAD_BUTTON_START) accepted_ = true;
        return true;
    case SDL_EVENT_GAMEPAD_AXIS_MOTION: // the left stick: one step per push
        if (e.gaxis.axis == SDL_GAMEPAD_AXIS_LEFTY) {
            const float v = float(e.gaxis.value) / 32767.0f;
            if (std::abs(v) > 0.6f && std::abs(stickY_) <= 0.6f) move(v < 0.0f ? -1 : 1);
            stickY_ = v;
        }
        return true;
    default: return false;
    }
}

std::optional<bool> ControlsQuestion::takeAnswer() {
    if (!open || !accepted_) return std::nullopt;
    open = accepted_ = false;
    return kRows[row_].modern;
}

void ControlsQuestion::draw(od::Renderer& r, ui::Canvas& cv, VectorUi& ui) {
    if (!open) return;
    s_ = std::max(0.1f, std::min(cv.width() / kScreenW, cv.height() / kScreenH));
    o_ = {(cv.width() - kScreenW * s_) * 0.5f, (cv.height() - kScreenH * s_) * 0.5f};
    const float textX = kPanelX + kRowPad, textW = (kPanelW - 2.0f * kRowPad) * s_;
    const auto centred = [&](const std::string& t, float y, float size, ui::Color c) {
        const float w = std::min(textW, ui.textWidth(r, t, size * s_));
        ui.textLeft(r, cv, t, (cv.width() - w) * 0.5f, at(0.0f, y).y, size * s_, c, textW);
    };
    cv.rectFilled({0.0f, 0.0f}, {cv.width(), cv.height()}, kShade);
    cv.rectFilled(at(kPanelX, kPanelY), at(kPanelX + kPanelW, kPanelY + kPanelH), kPanel);
    centred(word(ui, "controls.title"), kTitleY, kTitleSize, kTitle);
    float size = kHelpSize; // both rows' help at one size, small enough for the longer one
    for (const Row& row : kRows)
        while (size > kHelpSize * 0.6f && wrap(r, ui, word(ui, row.help), size * s_, textW).size() > kHelpLines) size -= 0.25f;
    for (int i = 0; i < kRowCount; ++i) {
        const float y = rowTop(i);
        if (i == row_) cv.rectFilled(at(kPanelX + 4.0f, y), at(kPanelX + kPanelW - 4.0f, y + kRowH), kChosen);
        const ui::Vec2 name = at(textX, y + kNameY);
        ui.textLeft(r, cv, word(ui, kRows[i].name), name.x, name.y, kNameSize * s_, kText, textW, true);
        float ly = y + kHelpY;
        for (const std::string& l : wrap(r, ui, word(ui, kRows[i].help), size * s_, textW)) {
            const ui::Vec2 p = at(textX, ly);
            ui.textLeft(r, cv, l, p.x, p.y, size * s_, i == row_ ? kText : kDim, textW);
            ly += kHelpLine;
        }
    }
    centred(word(ui, "controls.note"), kNoteY, kNoteSize, kDim);
}

} // namespace od::app
