// OpenDash: the sub-screen's captions in a language its pictures are not in. The game's captions are pictures (the PC's
// Japanese, the PS1's English); a language pack may bring its own (art/<DAT>.bin). Without them, in the original look,
// each labelled picture (ScreenPrim::label) is replaced by its box in the palette's colours and its word
// (assets/ui/text), the pieces that are no letters (rings, buttons, arrows) kept from the picture.
#pragma once

#include <cstdint>
#include <vector>

#include "engine/screen_prim.hpp"

namespace od::port::menu_draw {

// the pictures of the DAT in VRAM are the PS1's own (a pack's art/<DAT>.bin is laid out as the PC's, over the disc's too)
bool ps1Pictures(const char* dat);
// a box's letters as a text's colour: white, thinner than the pictures' letters; the palette's own, lighter for the same
// reason, in a dimmed one
uint32_t boxLetters(uint16_t clut, bool dimmed);

// the labels from here on are written as words (ScreenPrim::words; off after the flush)
void labelWords(bool on);
bool labelWords();
// the label's primitives into `out`; false: the label has no word (its picture stays)
bool wordDraw(const ScreenPrim& label, std::vector<ScreenPrim>& out);

} // namespace od::port::menu_draw
