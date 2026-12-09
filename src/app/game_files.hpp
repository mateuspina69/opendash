// The player's copy of the game (PC install or USA PS1 disc): where opendash.ini / the environment / the default install
// path say; the setup screen (app/setup_screen) lets the player choose it and saves it to opendash.ini.
#pragma once

#include <filesystem>
#include <string>

#include "engine/config.hpp"

namespace od::app {

// The selected source's files: PC dat/INIT.DAT, snd/ and dash2.exe; data=disc: a readable USA .cue and its tracks.
bool gameFilesFound(const od::Config& cfg);

// what the PC install at dat / exe lacks ("" = it has the files)
std::string pcFilesProblem(const std::filesystem::path& dat, const std::filesystem::path& exe);
// what makes `cue` unusable as the USA PS1 disc ("" = usable)
std::string discFilesProblem(const std::filesystem::path& cue);

// a folder the player picked: the game's (with dat/, snd/ and dash2.exe) or its dat/; false when neither has the files
bool gameFilesAt(const std::filesystem::path& folder, od::Config& cfg);

} // namespace od::app
