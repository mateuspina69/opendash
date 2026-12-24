#include "audio/music_reverb.hpp"

#include <algorithm>
#include <iterator>

#include "audio/music_loops.hpp"

namespace od::audio {
namespace {

// Measured on the disc's own sequences (engine/ps1_music): the reverb of the instruments the PS1 sends to it over that
// of all of them, by the MP3's FNV-1a 64. The loops' table (music_loops) holds the other tunes: 1 (0.95 and up)
struct Level {
    uint64_t hash;
    float level;
};
constexpr Level kLevels[] = {
    {0x0dd9a17da275b435ull, 0.85f}, // ST25T
    {0x0fb9aa96969e72faull, 0.93f}, // ST26T
    {0x0fffeb9dc9f00065ull, 0.72f}, // ST2801
    {0x2a514b27cc6cd150ull, 0.70f}, // ST1201
    {0x3e5ae42884745797ull, 1.00f}, // G_OVER01
    {0x3f5fbe147f6c099aull, 1.00f}, // G_OVER00, G_OVER02
    {0x880a70d720193d3aull, 0.92f}, // ST2F01
    {0xa41be695d6dfcc13ull, 0.92f}, // ST26T
    {0xa4541e90182e0194ull, 0.89f}, // ST1ET
    {0xbd82f85a6c5ac33eull, 0.81f}, // ST4BT
    {0xbd84a7b568d944c4ull, 0.57f}, // TITLE
    {0xc1f77f1307ecb13cull, 1.00f}, // ST03T
    {0xcb01d4857cfc74bdull, 0.72f}, // ST21T
    {0xd3ee1d80c3ecebd8ull, 0.78f}, // ST1701
    {0xeebbaf01b16c0406ull, 0.93f}, // ST1ET
};

} // namespace

float musicReverbLevel(std::span<const uint8_t> mp3) {
    uint64_t hash = 0xcbf29ce484222325ull;
    for (const uint8_t b : mp3) hash = (hash ^ b) * 0x100000001b3ull;
    const auto it = std::find_if(std::begin(kLevels), std::end(kLevels), [&](const Level& l) { return l.hash == hash; });
    if (it != std::end(kLevels)) return it->level;
    return findMusicLoop(mp3) ? 1.0f : 0.0f;
}

} // namespace od::audio
