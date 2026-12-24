// The PS1's reverb unit as the game sets it, for what the game sends to it: the disc's music (engine/ps1_music) and the
// sound effects of either data (audio/mixer).
#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>

namespace od {

// The game's actual reverb configuration: SLUS_011.40 sound reset 0x8001d6a0 selects
// record 1 at 0x800696bc (mode 3, output depth 0x4080). Mode 3 is Studio Medium;
// the 32 hardware registers at 0x80071928 + 3*68 + 4 match this preset.
// One stereo reverb unit runs at 22050 Hz, with the SPU's 39-tap input/output FIRs.
struct SpuReverb {
    static constexpr std::array<uint16_t, 32> regs{
        0x00b1, 0x007f, 0x70f0, 0x4fa8, 0xbce0, 0x4510, 0xbef0, 0xb4c0,
        0x5280, 0x4ec0, 0x0904, 0x076b, 0x0824, 0x065f, 0x07a2, 0x0616,
        0x076c, 0x05ed, 0x05ec, 0x042e, 0x050f, 0x0305, 0x0462, 0x02b7,
        0x042f, 0x0265, 0x0264, 0x01b2, 0x0100, 0x0080, 0x8000, 0x8000};
    static constexpr std::array<int, 39> fir{
        -1, 0, 2, 0, -10, 0, 35, 0, -103, 0, 266, 0, -616, 0, 1332, 0,
        -2960, 0, 10246, 16384, 10246, 0, -2960, 0, 1332, 0, -616, 0, 266, 0,
        -103, 0, 35, 0, -10, 0, 2, 0, -1};
    std::array<int16_t, 0x4840 / 2> memory{};
    std::array<std::array<float, 39>, 2> input{}, output{};
    size_t position = 0, firAt = 0;
    uint64_t frames = 0;
    bool used = false;
    static int clamp(int v) { return std::clamp(v, -32768, 32767); }
    static int mul(int v, int reg) { return int((int64_t(v) * int16_t(regs[size_t(reg)])) >> 15); }
    int read(int relative) const {
        const int n = int(memory.size());
        return memory[size_t((int(position) + relative % n + n) % n)];
    }
    void write(int relative, int v) {
        memory[(position + size_t(relative)) % memory.size()] = int16_t(clamp(v));
    }
    static int addr(int reg) { return int(regs[size_t(reg)]) * 4; } // address registers count 8-byte units
    std::array<float, 2> calculate(float left, float right) {
        const int lin = mul(clamp(int(left * 32768)), 30), rin = mul(clamp(int(right * 32768)), 31);
        auto reflection = [&](int inputLevel, int dest, int source) {
            const int previous = read(addr(dest) - 1);
            write(addr(dest), mul(inputLevel + mul(read(addr(source)), 7) - previous, 2) + previous);
        };
        reflection(lin, 10, 16); reflection(rin, 11, 17);
        reflection(lin, 18, 25); reflection(rin, 19, 24);
        std::array<float, 2> result{};
        for (int ch = 0; ch < 2; ++ch) {
            int v = mul(read(addr(12 + ch)), 3) + mul(read(addr(14 + ch)), 4) +
                    mul(read(addr(20 + ch)), 5) + mul(read(addr(22 + ch)), 6);
            for (int ap = 0; ap < 2; ++ap) {
                const int dest = addr(26 + ap * 2 + ch), delay = addr(ap), coef = 8 + ap;
                const int delayed = read(dest - delay);
                v = clamp(v - mul(delayed, coef)); write(dest, v);
                v = clamp(mul(v, coef) + delayed);
            }
            result[size_t(ch)] = float(v) / 32768;
        }
        position = (position + 1) % memory.size();
        return result;
    }
    std::array<float, 2> next(float l, float r) {
        if (l != 0 || r != 0) used = true;
        input[0][firAt] = l; input[1][firAt] = r;
        std::array<float, 2> wet{};
        if (!(frames & 1)) {
            std::array<float, 2> down{};
            for (size_t ch = 0; ch < 2; ++ch)
                for (size_t tap = 0; tap < fir.size(); ++tap)
                    if (fir[tap]) down[ch] += input[ch][(firAt + fir.size() - tap) % fir.size()] * float(fir[tap]) / 32768;
            wet = calculate(down[0], down[1]);
        }
        for (size_t ch = 0; ch < 2; ++ch) output[ch][firAt] = wet[ch];
        std::array<float, 2> result{};
        for (size_t ch = 0; ch < 2; ++ch)
            for (size_t tap = 0; tap < fir.size(); ++tap)
                if (fir[tap]) result[ch] += output[ch][(firAt + fir.size() - tap) % fir.size()] *
                                         float(fir[tap]) / 16384 * (float(0x4080) / 32768);
        firAt = (firAt + 1) % fir.size(); ++frames;
        return result;
    }
};

} // namespace od
