// The music choices (OpenDash's own, PC data); each takes effect at the next music load (the next room / the title
// screen):
//   - extended_music= 0|1 in opendash.ini: dat_dir's music (the extended versions made for this install) or the
//     originals'. The originals are full .DAT files of the same names in a folder next to dat_dir
//     (<dat_dir>/../musicas-originais); only their music parts are used, the rest of each file is still dat_dir's;
//   - ps1_music= 0|1: the PS1 disc's music (disc=) in place of either, played by the sampler data=disc uses.
#pragma once

#include <filesystem>
#include <memory>
#include <string>

#include "engine/disc_image.hpp"
#include "engine/game_file.hpp"

namespace od::music_choice {

struct Choice {
    bool extended = true;
    std::filesystem::path originalsDir;
    bool ps1 = false;
    std::shared_ptr<const DiscImage> disc; // null: no PS1 music to choose
};
void configure(Choice choice);
void setExtended(bool extended);
bool extended();
// whether there is an original to switch to (the folder holds files)
bool available();
void setPs1(bool ps1);
bool ps1(); // chosen, and there is a disc
bool ps1Available();
// the file whose music parts to load for `name`: `storage` made the PS1 disc's or the original's as chosen, when they
// have the file, else `file` itself (the caller's copy from the data source)
const GameFile& musicOf(const std::string& name, const GameFile& file, GameFile& storage);

} // namespace od::music_choice
