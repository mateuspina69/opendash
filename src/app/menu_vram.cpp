#include "app/menu_vram.hpp"

#include <SDL3/SDL.h>

#include <cstddef>
#include <cstring>
#include <exception>
#include <span>
#include <system_error>

#include "app/room_mesh.hpp"
#include "engine/dat.hpp"
#include "engine/data_source.hpp"
#include "game/status_screen.hpp"
#include "engine/lang.hpp"
#include "game/menu_art.hpp"
#include "game/status_options.hpp"
#include "game/status_title.hpp"

namespace od::app {

void MenuVram::reset() {
    vram = {};
    loaded.clear();
    titlePs1 = false;
    fontDat = "INIT.DAT";
    for (const char* f : {"INIT.DAT", "GAME.DAT"}) {
        try {
            applyDat(f, od::dataSource().gameFile(f));
        } catch (const std::exception& e) {
            SDL_Log("menu vram: %s: %s", f, e.what());
        }
    }
    ready = true;
}

void MenuVram::applyDat(const std::string& name, od::GameFile f) {
    vram.apply(f);
    // the disc's own TITLE art is the PS1 overlay's (its logo 544 x 240): the title draws with that geometry with or
    // without a pack's TITLE art over it
    if (od::dataSource().isPs1() && std::filesystem::path(name).stem() == "TITLE") titlePs1 = true;
    packArt(name);
    art();
    dirty.push_back({0, 0, od::Vram::kWidth, od::Vram::kHeight});
    std::erase_if(loaded, [&](const auto& e) { return e.first == name; }); // a reload replays at its new place
    loaded.emplace_back(name, std::move(f));
}

void MenuVram::setFieldBase(const od::Vram& field) {
    fieldBase = std::make_unique<od::Vram>(field);
    baseGen = g_roomVramGen;
    rebuild();
}

void MenuVram::rebuild() {
    auto l = std::move(loaded);
    vram = fieldBase ? *fieldBase : od::Vram{};
    titlePs1 = false;
    loaded.clear();
    for (auto& [n, f] : l) applyDat(n, std::move(f));
}

void MenuVram::setArtPack(std::shared_ptr<const od::lang::LangPack> pack, const od::lang::LangPack* labels) {
    labelPack = labels;
    if (pack == artPack) return;
    artPack = std::move(pack);
    auto l = std::move(loaded);
    vram = fieldBase ? *fieldBase : od::Vram{};
    titlePs1 = false;
    loaded.clear();
    for (auto& [n, f] : l) applyDat(n, std::move(f));
}

static std::string artPath(const std::string& dat) { return "art/" + std::filesystem::path(dat).stem().string() + ".bin"; }

bool MenuVram::packPictures(const od::lang::LangPack* pack, const std::string& dat) { return pack && pack->has(artPath(dat)); }

void MenuVram::packArt(const std::string& name) {
    if (!packPictures(artPack.get(), name)) return;
    const std::string path = artPath(name);
    try {
        const auto b = artPack->file(path);
        if (b.size() >= 8 && std::memcmp(b.data(), "ODVR", 4) == 0) { // raw VRAM rects {u16 x, y, w, h, w * h u16}
            uint32_t n = 0;
            std::memcpy(&n, b.data() + 4, 4);
            size_t o = 8;
            for (uint32_t i = 0; i < n && o + 8 <= b.size(); ++i) {
                uint16_t r4[4];
                std::memcpy(r4, b.data() + o, 8);
                o += 8;
                const size_t bytes = size_t(r4[2]) * r4[3] * 2;
                if (o + bytes > b.size()) break;
                vram.loadImage(r4[0], r4[1], r4[2], r4[3], std::span<const uint8_t>(b.data() + o, bytes));
                o += bytes;
            }
            if (std::filesystem::path(name).stem() == "TITLE") titlePs1 = true;
            return;
        }
        if (b.size() < 8 || std::memcmp(b.data(), "ODAR", 4) != 0) return;
        uint32_t n = 0;
        std::memcpy(&n, b.data() + 4, 4);
        size_t o = 8;
        for (uint32_t i = 0; i < n && o + 10 <= b.size(); ++i) {
            uint16_t h5[5];
            std::memcpy(h5, b.data() + o, 10);
            o += 10;
            const int tp = h5[0], u = h5[1], v = h5[2], w = h5[3], h = h5[4];
            if (o + size_t(w) * h > b.size()) break;
            const int px = (tp & 0xf) * 64, py = ((tp >> 4) & 1) * 256;
            // the special weapon caption's button is a glyph on the PC, its place in the picture empty; the PS1's picture
            // of the button and its figures 8 and 9 are there: they stay
            const bool button = od::dataSource().isPs1() && tp == 0x0d && u == 0xc0 && v == 0x60;
            for (int y = 0; y < h; ++y)
                for (int x = button ? 0x10 : 0; x < w; ++x) {
                    const int uu = u + x, hx = px + (uu >> 2), sh = (uu & 3) * 4;
                    uint16_t cur = vram.pixel(hx, py + v + y);
                    cur = uint16_t((cur & ~(0xf << sh)) | (b[o + size_t(y) * w + x] & 0xf) << sh);
                    const uint8_t le[2] = {uint8_t(cur), uint8_t(cur >> 8)};
                    vram.loadImage(hx, py + v + y, 1, 1, le);
                }
            o += size_t(w) * h;
        }
    } catch (const std::exception& e) {
        SDL_Log("menu art %s (%s): %s", path.c_str(), artPack->id().c_str(), e.what());
    }
}

bool MenuVram::languagePicture(const od::lang::LangPack* pack) { return !pack || pack->has("art/SUBSCN06.bin"); }

void MenuVram::art() {
    namespace ma = od::menuart;
    std::vector<ma::Glyph> g;
    auto ps1Font = [](const od::lang::LangPack* p) { return p && p->has("font.bin") && p->has("widths.bin"); };
    const od::lang::LangPack* fontPack = ps1Font(artPack.get()) ? artPack.get() : nullptr;
    if (!fontPack) { // Japanese, a pack in the PC's format: the captions of OpenDash's rows in the PC font, as the page's
        if (font.empty() && !fontDat.empty()) {
            try {
                const od::GameFile init = od::dataSource().gameFile(fontDat);
                for (const od::FilePart& p : init.parts)
                    if (p.kind == od::FilePart::Kind::PcFont && p.arg == 0) {
                        font = p.bytes;
                        break;
                    }
            } catch (const std::exception& e) {
                SDL_Log("menu art: %s", e.what());
            }
        }
        // (the PS1 disc has no PC font: its page is in English, OpenDash's captions in the labels' pack font)
        if (font.empty() && ps1Font(labelPack)) fontPack = labelPack;
        if (font.empty() && !fontPack) return;
    }
    if (!fontPack) {
        for (const uint32_t c : {0xbau, 0xadu, 0xbbu}) g.push_back(ma::pcGlyph(font, c)); // げんご
        ma::caption(vram, 7, ma::kCellLanguage.u, ma::kCellLanguage.v, ma::kCellWidth, g);
        g.clear();
        for (const uint16_t c : od::port::kTitleCaptionJp) g.push_back(ma::pcGlyph(font, c));
        ma::caption(vram, ma::kTitleCellTpage, ma::kCellTitle.u, ma::kCellTitle.v, ma::kCellWidth, g);
        return;
    }
    // a pack with the PS1 message font (the disc's, or an installed one): OpenDash's cells in its language
    try {
        const std::vector<uint8_t> page = fontPack->file("font.bin"), widths = fontPack->file("widths.bin");
        const int lang = od::port::optionsHost().language ? od::port::optionsHost().language() : 1;
        struct Text {
            ma::Cell cell;
            uint16_t tpage;
            const char* en;
            const char* pt;
            const char* word = nullptr; // the UI language's own (assets/ui/text)
        };
        constexpr uint16_t kOptionsTpage = 7;
        constexpr int kCellSpace = 5; // the message font's space is a whole cell (12): two words would not fit a caption
        static constexpr Text kTexts[] = {{ma::kCellKeys[0], kOptionsTpage, "Pad", "Pad", "cell.pad"},
                                          {ma::kCellKeys[1], kOptionsTpage, "Keys", "Teclas", "cell.keys"},
                                          {ma::kCellKeys[2], kOptionsTpage, "Mouse", "Mouse", "cell.mouse"},
                                          {ma::kCellTitle, ma::kTitleCellTpage, od::port::kTitleCaptionLatin[1],
                                           od::port::kTitleCaptionLatin[2]}};
        // the key configuration's devices are cells only where the source has no picture of them (game/status_options): the
        // PC's page has its d-pad there
        const bool keyCells = !od::dataSource().hasTable({od::TableId::StatusOptionsKeyConfigValues, 0});
        for (const Text& t : kTexts) {
            const bool key = t.word != nullptr;
            if (key && !keyCells) continue;
            g.clear();
            const char* own = key && od::port::optionsHost().uiWord ? od::port::optionsHost().uiWord(t.word) : nullptr;
            for (const uint8_t c : od::lang::ps1Encode(own ? own : lang == 2 ? t.pt : t.en)) {
                g.push_back(ma::ps1Glyph(page, widths, c));
                if (od::lang::ps1GlyphSpace(c)) g.back().advance = kCellSpace;
            }
            ma::caption(vram, t.tpage, t.cell.u, t.cell.v, ma::kCellWidth, g);
        }
    } catch (const std::exception& e) {
        SDL_Log("menu art (%s): %s", fontPack->id().c_str(), e.what());
    }
}

MenuVram* g_menuVram = nullptr;
void bindMenuVramIo() {
    od::port::setMenuVram([](const od::port::VramArea& a, std::span<uint8_t> px, bool toVram) {
        if (!g_menuVram) return;
        const int x = a.x, y = a.y, w = a.w, h = a.h;
        if (w <= 0 || h <= 0) return;
        if (toVram) {
            if (g_menuVram->vram.loadImage(x, y, w, h, px))
                g_menuVram->dirty.push_back({x, y, w, h});
        } else {
            g_menuVram->vram.readImage(x, y, w, h, px.data());
        }
    });
}

} // namespace od::app
