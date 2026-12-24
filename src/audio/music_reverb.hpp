// The reverb of the PC's music (OpenDash): its MP3s are dry recordings of the tunes the PS1 plays with its reverb on. In
// most tunes every instrument goes to it, so the recording sent whole gives the PS1's sound; in a few some instruments
// stay out of it, and the recording is sent at the level the PS1's reverb has in that tune. The staff roll's song is no
// tune of the PS1's instruments: the disc streams it with its reverb off (0x8001c180), so it stays dry.
#pragma once

#include <cstdint>
#include <span>

namespace od::audio {

// how much of the music `mp3` (a .DAT's segment) goes to the reverb: 1 = whole, 0 = none (any other sound or music)
float musicReverbLevel(std::span<const uint8_t> mp3);

} // namespace od::audio
