// The vector UI (OpenDash, F1 "UI vetorial" / --hd-art 0 = the pixel art): what the 2D screens' pixel art shows,
// redrawn as vector art at the window's resolution -- the containers' pictures (ScreenPrim::vec: assets/ui/*.svg,
// redrawn from the pixel art in the 320 x 240 screen's coordinates), the captions as text in the language's words
// (assets/ui/text/<language>.txt), the button glyphs as prompts of the device in use (app/ui/prompts), the gauges as
// shapes (ScreenPrim::label). What it cannot draw (no picture, no words for the language) stays the pixel art.
#pragma once

#include <filesystem>
#include <map>
#include <memory>
#include <set>
#include <string>

#include "app/ui/ui_text.hpp"
#include "engine/screen_prim.hpp"
#include "render/renderer.hpp"
#include "render/ui_canvas.hpp"
#include "render/ui_svg.hpp"

namespace od::app {

// assets/ next to the executable (the build copies opendash/assets there)
std::filesystem::path assetsDir();
// the file of a font of the packs in the PC's format (Hong Kong: Noto Sans HK when installed, else the Simplified one,
// which has the Traditional characters too)
std::filesystem::path packFontPath(const std::string& name);

struct VectorUi {
    bool enabled = true;
    float textScale = 1.0f; // the text size (MessageUi::textScale): the captions this much smaller
    // this frame's language ("ptbr", "en", "jp"); its captions are loaded on a change
    void setLanguage(const std::string& code);

    // picture `vec` in the rect x y w h of the 320 x 240 screen (its primitives' bounds; scale s, origin o): the
    // SVG pictures at (x, y), the frames at the rect's size; false = none
    // tint: the sprite's grey level (0x80 = as drawn; the dimmed items' 0x60)
    bool draw(od::Renderer& r, ui::Canvas& cv, uint16_t vec, float x, float y, float w, float h, float s, ui::Vec2 o,
              uint32_t tint = 0x80);
    // primitive p's label (ScreenPrim::label); false = the caller draws the primitive
    bool label(od::Renderer& r, ui::Canvas& cv, const od::port::ScreenPrim& p, float s, ui::Vec2 o);
    // uploads the glyphs this frame's labels rasterized (before the canvas is drawn)
    void flush(od::Renderer& r);
    // OpenDash: a line of text in the UI's font, centred on cx, its baseline at y (screen px), `px` the font's size
    void text(od::Renderer& r, ui::Canvas& cv, const std::string& t, float cx, float y, float px, ui::Color c);
    // the same, its left at x, shrunk to maxW (window px) when wider; bold: the ExtraBold face
    void textLeft(od::Renderer& r, ui::Canvas& cv, const std::string& t, float x, float y, float px, ui::Color c,
                  float maxW, bool bold = false);
    // that line's width (window px)
    float textWidth(od::Renderer& r, const std::string& t, float px, bool bold = false);
    // the caption `key` in this language; null = none (the pixel art stays)
    const std::string* word(const std::string& key) const;
    // OpenDash: pad button `code` (input padButtonDown 1..12, 100 the d-pad) in the options' button style, its left at
    // x, centred on y, h px high; returns its width (0: no font yet)
    float padButton(od::Renderer& r, ui::Canvas& cv, int code, float x, float y, float h);
    // OpenDash: a word of the title menu's own rows in the menu's face (OpenDash Menu Bold; a script it lacks: the UI's
    // bold face), centred on (cx, cy), its capitals cap px high (shrunk to maxW when wider), fill over an outline
    // edge px wide, that over a rim rim px wider still
    void menuWord(od::Renderer& r, ui::Canvas& cv, const std::string& t, float cx, float cy, float cap, float maxW,
                  ui::Color fill, ui::Color edgeCol, float edge, ui::Color rimCol, float rim);

private:
    struct Picture {
        std::unique_ptr<ui::Svg> svg;
        bool tried = false;
        od::TextureHandle tex = 0;
        float scale = 0.0f;
        int w = 0, h = 0;
    };
    std::map<uint16_t, Picture> pics_;
    std::map<int, Picture> flags_; // the languages' flags (kLblFlag), by language base
    UiText bold_, regular_;
    UiText menu_; // the title menu's face (assets/fonts/OpenDashMenu-Bold.ttf)
    std::string fontSet_; // the script bold_ / regular_ were loaded for ("jp" the full M+, "ko" / "zh" Noto CJK, "" Latin)
    std::string lang_;
    std::map<std::string, std::string> words_;
    mutable std::set<std::string> missing_;
    std::set<std::string> missingAt_;
    bool fonts(od::Renderer& r);
    // OpenDash: picture `vec` rasterized at scale s (cached); null = none
    Picture* raster(od::Renderer& r, uint16_t vec, float s);
    // OpenDash (Herbert's picture): the key configuration's DualShock, assets/ui/dualshock.png, scaled down on the CPU
    // (area average) to the size it is drawn at; false = none (the SVG stays)
    struct Bitmap {
        bool tried = false;
        std::vector<uint8_t> px; // RGBA
        int w = 0, h = 0;
        od::TextureHandle tex = 0;
        int tw = 0, th = 0;
    };
    Bitmap pads_[4]; // by button style (prompts buttonStyle): dualshock / xbox / steamdeck / switch .png
    bool padPicture(od::Renderer& r, ui::Canvas& cv, float s, ui::Vec2 o);
    // OpenDash: the sub-screens' backdrop in HD (Doni Arts' tile, assets/ui/backdrop_tile.png, at 45 degrees, scrolling
    // down-right as the pixel art's); false = no tile (the pixel art)
    Bitmap backdrop_;
    bool backdrop(od::Renderer& r, ui::Canvas& cv, float s, ui::Vec2 o, float extra);
    // the text drawn on picture `vec` (the letters of its static art)
    void pictureText(ui::Canvas& cv, uint16_t vec, float s, ui::Vec2 o);
    // the 9-slice frames (kVecFrame0..2): an SVG at the call's size (frameSvg), cached by style and size
    struct Frame {
        std::unique_ptr<ui::Svg> svg;
        bool tried = false;
        od::TextureHandle tex = 0;
        float scale = 0.0f;
        int w = 0, h = 0;
    };
    std::map<std::string, Frame> frames_;
    static std::string frameSvg(int style, float w, float h); // empty = a style not drawn yet
    // (tint: the brightness as draw's, 0x80 full; styles 3 / 4 the status screen's panels, statusSvgBody)
    bool frame(od::Renderer& r, ui::Canvas& cv, int style, float x, float y, float w, float h, float s, ui::Vec2 o,
               uint32_t tint = 0x80);
    static constexpr float kStatusW = 320.0f, kStatusH = 240.0f; // the status panels' screen
};

} // namespace od::app
