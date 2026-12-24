// OpenDash's help banks of the status sub-screen (see menu_help.hpp).
#include "game/menu_help.hpp"

#include <algorithm>
#include <vector>

#include "game/language_pack.hpp"
#include "game/loaded_data.hpp"
#include "game/message_state.hpp"
#include "game/status_options.hpp"
#include "game/text_script.hpp"
#include "engine/jp_charset.hpp"
#include "engine/lang.hpp"
#include "engine/pack_charset.hpp"

namespace od::port {

void fitHelpWindows(uint32_t bank) {
    constexpr uint8_t kLineEnd = 0xfc, kEnd = 0xff, kOp = 0xfb, kGeometryOp = 0x06, kFirstWide = 0xd0;
    constexpr uint32_t kColumnsAt = 6;
    const uint32_t count = uint32_t(MessageBank(bank).message(0) - bank) / 2;
    for (uint32_t id = 0; id < count; ++id) {
        uint32_t p = MessageBank(bank).message(int32_t(id)) + 2, columns = 0; // (past the page header)
        int width = 0, widest = 0;
        while (textMapped(p, 1) && TextBytes(p).byte(0) != kEnd) {
            const TextBytes t(p);
            const uint8_t c = t.byte(0);
            if (c == kOp && t.byte(1) == kGeometryOp) columns = p + kColumnsAt;
            if (c < kFirstWide) widest = std::max(widest, width += ps1Advance(c));
            else if (c == kLineEnd) width = 0;
            // a glyph (two bytes from d0 on), an op (fb), a new line; the others (choices, ruby) are in no help
            const uint32_t length = c == kOp ? messageOpLength(t) : c < kFirstWide || c == kLineEnd ? 1u : c < kOp ? 2u : 0u;
            if (length == 0) break;
            p += length;
        }
        if (columns == 0) continue;
        const int fit = (widest + kFrameInsetX + 1 - kFrameExtra + 1) / 2; // (2 px units)
        TextBytes(columns).byte(0) = uint8_t(std::clamp(fit, int(TextBytes(columns).byte(0)), 0xff));
    }
}

void HelpWriter::copy(uint32_t bank, int id) {
    const TextBytes from(MessageBank(bank).message(id));
    uint32_t n = 0;
    while (n < 0x200 && from.mappedAt(n, 1)) {
        const uint8_t c = from.byte(n);
        out.byte(at + n) = c;
        ++n;
        if (c == 0xff) break;
        if (c == 0xfb || (c >= 0xd0 && c < 0xfb)) { // two-byte glyphs, codes: their argument bytes as they are
            const uint32_t len = c == 0xfb ? messageOpLength(TextBytes(from.at + n - 1)) : 2u;
            for (uint32_t k = 1; k < len; ++k, ++n) out.byte(at + n) = from.byte(n);
        }
    }
    at += n;
}

void HelpWriter::ps1Columns(uint32_t from, uint32_t to, bool fromSource) {
    if (jp_ || (fromSource && sourceHeaders_)) return;
    for (uint32_t q = from; q + 7 < to; ++q)
        if (out.byte(q) == 0xfb && out.byte(q + 1) == 0x06)
            out.byte(q + 6) = uint8_t(std::min<uint32_t>(out.byte(q + 6) * 6u, 0xffu));
}

void HelpWriter::header(uint32_t bank, int id) {
    const TextBytes p(MessageBank(bank).message(id));
    const uint32_t from = at;
    // (the first two: which of its lines have ruby, so are taller: OpenDash's texts have none)
    for (uint32_t k = 0; k < 10; ++k) out.byte(at++) = k < 2 ? uint8_t(0) : p.byte(k);
    ps1Columns(from, at, true);
}

void HelpWriter::wrapped(const char* text, uint32_t linesAt) {
    // the cols byte (already in the pack's 2 px units) to where the window clips its text: inside its frame's right side
    const int maxPx = int(out.byte(linesAt - 1)) * 2 + kFrameExtra - kFrameInsetX - 1;
    const std::vector<uint8_t> g = lang::ps1Encode(text);
    int x = 0, lines = 1;
    size_t i = 0;
    while (i < g.size()) {
        size_t j = i;
        int wpx = 0;
        while (j < g.size() && g[j] != 0x4c) wpx += ps1Advance(g[j++]);
        const int sp = x > 0 ? ps1Advance(0x4c) : 0;
        if (x > 0 && x + sp + wpx > maxPx) {
            out.byte(at++) = 0xfc;
            ++lines;
            x = 0;
        } else if (x > 0) {
            out.byte(at++) = 0x4c;
            x += sp;
        }
        for (size_t k = i; k < j; ++k) out.byte(at++) = g[k];
        x += wpx;
        i = j < g.size() ? j + 1 : j;
    }
    out.byte(linesAt) = uint8_t((out.byte(linesAt) & 0xf0) | std::max(out.byte(linesAt) & 0xf, lines));
}

void HelpWriter::glyphs(const uint16_t* codes, uint32_t count) {
    for (uint32_t k = 0; k < count; ++k) { // a glyph from 0xd0 on: its two bytes (d0 + high, low)
        if (codes[k] >= 0xd0) out.byte(at++) = uint8_t(0xd0 + (codes[k] >> 8));
        out.byte(at++) = uint8_t(codes[k]);
    }
}

void HelpWriter::wrappedGlyphs(const uint16_t* codes, uint32_t count, uint32_t linesAt) {
    // the help box holds 15 cells of 12 px (the PC's 16 columns, clipped inside the frame's right side; the PS1's header
    // is in 2 px units, its box the same)
    constexpr int kCell = 12, kBoxCells = 15;
    const int px = int(out.byte(linesAt - 1)) * kCell + kFrameExtra - kFrameInsetX - 1;
    const float room = float((sourceHeaders_ ? kBoxCells : std::max(px / kCell, 1)) * kCell);
    auto codepoint = [&](uint32_t i) {
        const uint32_t pack = lang::packCodepoint(codes[i]);
        return pack ? pack : lang::jpCodepoint(0, codes[i]);
    };
    auto space = [&](uint32_t i) { return codepoint(i) == 0x20 || codepoint(i) == 0x3000; };
    auto cjk = [&](uint32_t i) { // (kana and ideographs; their punctuation never starts a line)
        const uint32_t c = codepoint(i);
        return (c >= 0x3041 && c <= 0x30fa) || (c >= 0x4e00 && c <= 0x9fff);
    };
    int lines = 1;
    for (uint32_t i = 0; i < count;) {
        while (i < count && space(i)) ++i;
        uint32_t end = i + 1;
        while (end < count && glyphsWidth(codes + i, end + 1 - i) <= room) ++end;
        if (end < count && !space(end)) {
            uint32_t cut = end;
            while (cut > i && !space(cut)) --cut;
            if (cut == i)
                for (cut = end; cut > i + 1 && !cjk(cut); --cut) {}
            if (cut > i + 1) end = cut;
        }
        uint32_t last = end;
        while (last > i && space(last - 1)) --last;
        glyphs(codes + i, last - i);
        i = end;
        while (i < count && space(i)) ++i;
        if (i < count) {
            out.byte(at++) = 0xfc;
            ++lines;
        }
    }
    out.byte(linesAt) = uint8_t((out.byte(linesAt) & 0xf0) | std::max(out.byte(linesAt) & 0xf, lines));
}

void HelpWriter::setOffset(uint32_t table, uint32_t i, uint32_t value) {
    storeData(base_ + table + i * 2, uint16_t(value)); // a help bank's message offset
}

} // namespace od::port
