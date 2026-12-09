// The player's copy of the game (see game_files.hpp).
#include "app/game_files.hpp"

#include <SDL3/SDL.h>

#include <cstring>
#include <exception>
#include <string>

#include "engine/dat.hpp"
#include "engine/disc_image.hpp"

namespace od::app {

namespace {

bool isFile(const std::filesystem::path& p) {
    std::error_code ec;
    return std::filesystem::is_regular_file(p, ec);
}

bool isDir(const std::filesystem::path& p) {
    std::error_code ec;
    return std::filesystem::is_directory(p, ec);
}

} // namespace

// the install's files: dat/INIT.DAT, dash2.exe and snd/ next to dat/ (the voice clips: the scripts that wait on one,
// as the attract's first step, never go on without them)
std::string pcFilesProblem(const std::filesystem::path& dat, const std::filesystem::path& exe) {
    if (!isFile(dat / "INIT.DAT")) return "no dat/INIT.DAT";
    if (!isFile(exe)) return "no dash2.exe";
    if (!isDir(dat.parent_path() / "snd")) return "no snd folder next to dat";
    return {};
}

std::string discFilesProblem(const std::filesystem::path& cue) {
    if (cue.empty()) return "no disc image chosen";
    if (!isFile(cue)) return "the .cue file is not there";
    try {
        const od::DiscImage disc(cue); // also checks that the cue's track files can be opened
        const auto cnf = disc.file("SYSTEM.CNF");
        if (std::string(cnf.begin(), cnf.end()).find("SLUS_011.40") == std::string::npos)
            return "not the US disc (SLUS-01140)";
        const auto exe = disc.file("SLUS_011.40");
        if (exe.size() < 0x800 || std::memcmp(exe.data(), "PS-X EXE", 8) != 0 ||
            uint64_t(0x800) + od::rd32(exe.data() + 0x1c) > exe.size())
            return "the disc's executable is damaged";
        // Directory entries can survive a truncated track. Read the required startup payloads before accepting it.
        if (disc.file("COMMON/INIT.BIN").empty()) return "the disc image is incomplete";
        return {};
    } catch (const std::exception& e) {
        SDL_Log("game files: unusable PS1 disc: %s", e.what());
        return "the image or its .bin tracks cannot be read";
    }
}

bool gameFilesFound(const od::Config& cfg) {
    return cfg.data == "disc" ? discFilesProblem(cfg.disc).empty() : pcFilesProblem(cfg.datDir, cfg.exePath).empty();
}

bool gameFilesAt(const std::filesystem::path& folder, od::Config& cfg) {
    for (const auto& [dat, exe] : {std::pair{folder / "dat", folder / "dash2.exe"},
                                   std::pair{folder, folder.parent_path() / "dash2.exe"}}) {
        if (pcFilesProblem(dat, exe).empty()) {
            cfg.datDir = dat;
            cfg.exePath = exe;
            return true;
        }
    }
    return false;
}

} // namespace od::app
