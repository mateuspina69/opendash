#include "game/menu_words.hpp"

#include <algorithm>
#include <cstdio>
#include <map>
#include <string>
#include <utility>

#include "engine/data_source.hpp"
#include "engine/lang.hpp"
#include "engine/pack_charset.hpp"
#include "game/language_pack.hpp"
#include "game/menu_draw.hpp"
#include "game/status_options.hpp"
#include "game/status_screen.hpp"

namespace od::port::menu_draw {

namespace {

bool gWords = false;

// the captions' palette entries: a box's fill and its letters, the weapon caption's strip, the barrier badge's
constexpr int kBoxFill = 3, kBoxLetters = 6, kStripFill = 2, kBadgeFill = 0xd, kBadgeLetters = 6;
constexpr uint32_t kWhite = 0x808080; // a text's colour: 0x80 = 1.0
constexpr int kLineHeight = 0x10;

// columns of a picture: from (its first texel), w
struct Columns {
    int from, w;
};
constexpr int kRing = 8, kRingPlace = 14; // a title's rings, at both ends of its word
constexpr int kStatusRing = 4, kPcRing[4] = {8, 5, 8, 4}, kPs1Ring[4] = {12, 5, 2, 4}; // the left one in each picture
constexpr Columns kTabButton[2] = {{0, 19}, {45, 19}};    // the L / R tabs' button
constexpr Columns kPcBar[4] = {{4, 5}, {9, 20}, {55, 12}, {120, 7}};     // "<", enter, esc, ">"
constexpr Columns kPs1Bar[4] = {{20, 5}, {28, 10}, {76, 10}, {118, 7}}; // "<", cross, triangle, ">"
constexpr uint32_t kPs1BarCentre = 0xa0;
constexpr int kBarGap = 2, kBarWord = 60, kTitleWord = 96; // a bar's or a tab's word / a title at most this wide

const char* word(const std::string& key) { return optionsHost().uiWord ? optionsHost().uiWord(key.c_str()) : nullptr; }

// the word's glyphs in the PC's font of a pack in its format, 0-terminated (kept by pack, each has its own glyph
// codes: the primitives point at them)
const std::vector<uint16_t>& packGlyphs(const std::string& text) {
    static std::map<std::pair<uint32_t, std::string>, std::vector<uint16_t>> kept;
    static const std::vector<uint16_t> kNone;
    if (!lang::packGlyphsActive()) return kNone;
    auto [it, made] = kept.try_emplace({lang::packGlyphsRevision(), text});
    if (made) {
        it->second = lang::pcEncode(text);
        if (!it->second.empty()) it->second.push_back(0);
    }
    return it->second;
}
int wordWidth(const char* text) {
    if (const auto& g = packGlyphs(text); !g.empty()) return int(glyphsWidth(g.data(), g.size() - 1) + 0.5f);
    int w = 0;
    for (const uint8_t g : lang::ps1Encode(text)) w += ps1Advance(g);
    return w;
}

struct Writer {
    const ScreenPrim& label;
    std::vector<ScreenPrim>& out;

    ScreenPrim& put(ScreenPrim::Kind kind, int x, int y, int w, int h) {
        ScreenPrim p = label;
        p.kind = kind;
        p.label = p.labelArg = 0;
        p.labelRef = 0;
        p.row = -1;
        p.hdOnly = p.words = false;
        p.x = int16_t(x);
        p.y = int16_t(y);
        p.w = int16_t(w);
        p.h = int16_t(h);
        out.push_back(p);
        return out.back();
    }
    // the picture's columns at x (from the label's left)
    void piece(Columns c, int x) { put(ScreenPrim::Sprite, x, label.y, c.w, label.h).u = uint8_t(label.u + c.from); }
    void piece(Columns c) { piece(c, label.x + c.from); }
    void fill(int x, int y, int w, int h, int colour) {
        uint32_t c = menuClutColour(label.clut, colour), lit = 0;
        for (int s = 0; s < 24; s += 8) lit |= std::min<uint32_t>((c >> s & 0xff) * (label.colour >> s & 0xff) / 0x80, 0xff) << s;
        put(ScreenPrim::Flat, x, y, w, h).colour = lit;
    }
    // the word centred in w px at x, no wider, its line's middle at `middle`
    void text(const char* t, int x, int middle, int w, uint32_t colour) {
        ScreenPrim& p = put(ScreenPrim::Text, x, middle - kLineHeight / 2, w, kLineHeight);
        p.ax = p.x;
        p.bank = 0;
        p.label = kLblOptText;
        p.colour = colour;
        const auto& g = packGlyphs(t);
        p.pc = g.empty() ? nullptr : g.data();
        p.utf8 = g.empty() ? t : nullptr;
    }
    // a row's / a value's box and its word
    void box(const char* t, bool dimmed) {
        fill(label.x + 1, label.y + 1, label.w - 2, label.h - 2, kBoxFill);
        text(t, label.x, label.y + label.h / 2, label.w, boxLetters(label.clut, dimmed));
    }
};

// "< button confirm  button cancel >", centred on the picture's middle
bool barDraw(Writer& d) {
    const ScreenPrim& p = d.label;
    if (p.labelArg != 0) return false; // the sound test's
    const char* const words[2] = {word("bar.confirm"), word("bar.cancel")};
    if (!words[0] || !words[1]) return false;
    const bool ps1 = p.hdOnly; // (the PS1's own picture)
    const Columns* c = ps1 ? kPs1Bar : kPcBar;
    int w[2], total = kBarGap * 5;
    for (int k = 0; k < 2; ++k) w[k] = std::min(wordWidth(words[k]) + 4, kBarWord), total += w[k];
    for (int k = 0; k < 4; ++k) total += c[k].w;
    int x = (ps1 ? int(kPs1BarCentre) : p.x + p.w / 2) - total / 2;
    auto piece = [&](int k) { d.piece(c[k], x), x += c[k].w + kBarGap; };
    piece(0);
    for (int k = 0; k < 2; ++k) {
        piece(1 + k);
        d.text(words[k], x - kBarGap, p.y + p.h / 2 + 1, w[k], kWhite);
        x += w[k];
    }
    piece(3);
    return true;
}

bool titleDraw(Writer& d, const char* t, int ring) {
    const ScreenPrim& p = d.label;
    if (!t) return false;
    int w = p.w - kRingPlace * 2;
    if (!p.hdOnly) w = std::clamp(wordWidth(t) + 4, w, kTitleWord);
    const int x = p.x + (p.w - w) / 2;
    if (!p.hdOnly) // (the PS1's panel has its rings in its tile map)
        for (const int at : {x - kRing - 2, x + w + 2}) d.piece({ring, kRing}, at);
    d.text(t, x, p.y + p.h / 2, w, kWhite);
    return true;
}

// the special weapon caption, "weapon <-> lifter" on its strip: the strip's places of the words filled, the words
bool weaponDraw(Writer& d, bool lifter) {
    const ScreenPrim& p = d.label;
    const char* t = word(lifter ? "status.lifter" : "status.weapon");
    if (!t) return false;
    // PC: the button's place, the word, half the arrow | half the arrow, the word, the strip's end
    // PS1 (its strip is in its tile map): the words' places alone
    const Columns place = p.hdOnly ? (lifter ? Columns{18, 26} : Columns{18, 48}) : lifter ? Columns{8, 38} : Columns{16, 43};
    if (!p.hdOnly) {
        d.piece({0, place.from});
        d.piece({place.from + place.w, p.w - place.from - place.w});
    }
    // (inside the strip: the PC's is its rows 1 .. 14, the PS1's 2 .. 15)
    const int top = p.hdOnly ? 3 : 1;
    d.fill(p.x + place.from, p.y + top, place.w, p.hdOnly ? 12 : 14, kStripFill);
    d.text(t, p.x + place.from, p.y + p.h / 2, place.w, p.colour);
    return true;
}

// the L / R tabs: the button's picture, the page's name beside it (the pages 3 map .. 6 options wrap)
bool tabDraw(Writer& d) {
    constexpr int kTabMiddle = 6, kFirstPage = 3, kLastPage = 6;
    const ScreenPrim& p = d.label;
    const int page = p.labelArg >> 8;
    const bool right = (p.labelArg & 1) != 0;
    const int other = right ? (page >= kLastPage ? kFirstPage : page + 1) : (page <= kFirstPage ? kLastPage : page - 1);
    const char* t = word("pagename." + std::to_string(other));
    if (!t) return false;
    const Columns button = kTabButton[right];
    d.piece(button);
    const int w = std::min(wordWidth(t) + 4, kBarWord);
    d.text(t, p.x + (right ? button.from - w : button.from + button.w), p.y + kTabMiddle, w, kWhite);
    return true;
}

// a barrier's badge: its words in two lines on its fill
bool badgeDraw(Writer& d) {
    const ScreenPrim& p = d.label;
    const char* t = word("barrier." + std::to_string(p.labelArg & 1));
    if (!t) return false;
    d.piece({0, p.w});
    d.fill(p.x + 4, p.y + 8, 24, 16, kBadgeFill);
    static std::map<std::string, std::string> kept; // the lines (the primitives point at them)
    const std::string words = t;
    const size_t space = words.find(' ');
    auto line = [&](const std::string& s, int middle) {
        d.text(kept.try_emplace(s, s).first->second.c_str(), p.x + 2, p.y + middle, 28, menuClutColour(p.clut, kBadgeLetters) >> 1 & 0x7f7f7f);
    };
    if (space == std::string::npos) line(words, 16);
    else line(words.substr(0, space), 12), line(words.substr(space + 1), 20);
    return true;
}

bool draw(Writer& d) {
    const ScreenPrim& p = d.label;
    switch (p.label) {
    case kLblStatusTitle: return titleDraw(d, word("status.title"), kStatusRing);
    case kLblPageTitle:
        return titleDraw(d, word("page." + std::to_string(p.labelArg) + ".title"),
                         (dataSource().isPs1() ? kPs1Ring : kPcRing)[p.labelArg & 3]);
    case kLblStatusLocation: {
        const char* t = word("status.location");
        if (t) d.text(t, p.x - 0x10, p.y + p.h / 2 - 2, p.w + 0x20, kWhite); // (clear of the box under it)
        return t != nullptr;
    }
    case kLblStatusRow: {
        const char* t = word("status.row." + std::to_string(p.labelArg & 0xf));
        if (t) d.box(t, false);
        return t != nullptr;
    }
    case kLblPageRow: {
        constexpr int kOtherRowOnDeeperLevel = 3;
        if (p.kind != ScreenPrim::Sprite || p.w <= 1) return false; // a row whose caption is text already
        char key[32];
        std::snprintf(key, sizeof key, "row.%u.%04x", unsigned(p.labelRef >> 16), unsigned(p.labelRef & 0xffff));
        const char* t = word(key);
        if (t) d.box(t, p.labelArg >> 8 == kOtherRowOnDeeperLevel);
        return t != nullptr;
    }
    case kLblOptValue: {
        char key[32];
        std::snprintf(key, sizeof key, "opt.%04x", unsigned(p.labelRef & 0xffff));
        const char* t = word(key);
        if (t) d.box(t, p.labelArg == 0);
        return t != nullptr;
    }
    case kLblWeaponSwap: return weaponDraw(d, false);
    case kLblWeaponLifter: return weaponDraw(d, true);
    case kLblMenuBar: return barDraw(d);
    case kLblPageTab: return tabDraw(d);
    case kLblBarrier: return badgeDraw(d);
    default: return false;
    }
}

} // namespace

bool ps1Pictures(const char* dat) {
    return dataSource().isPs1() && !(optionsHost().packPictures && optionsHost().packPictures(dat));
}
uint32_t boxLetters(uint16_t clut, bool dimmed) {
    if (!dimmed) return kWhite;
    const uint32_t c = menuClutColour(clut, kBoxLetters);
    return ((c >> 1 & 0x7f7f7f) + kWhite) >> 1 & 0x7f7f7f;
}

void labelWords(bool on) { gWords = on; }
bool labelWords() { return gWords; }

bool wordDraw(const ScreenPrim& label, std::vector<ScreenPrim>& out) {
    if (!label.words || label.label == kLblNone) return false;
    Writer d{label, out};
    if (!draw(d)) return false;
    if (label.row >= 0) { // the mouse's target
        ScreenPrim& hit = d.put(ScreenPrim::Flat, label.x, label.y, label.w, label.h);
        hit.row = label.row;
        hit.hitOnly = true;
    }
    return true;
}

} // namespace od::port::menu_draw
