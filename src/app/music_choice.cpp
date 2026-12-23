#include "app/music_choice.hpp"

#include <fstream>
#include <iterator>
#include <system_error>
#include <vector>

#include <SDL3/SDL_log.h>

#include "engine/ps1_data_source.hpp"

namespace od::music_choice {

namespace {
Choice g_choice;

bool ps1MusicOf(const std::string& name, const GameFile& file, GameFile& storage) {
    const std::string path = ps1GameFilePath(*g_choice.disc, name);
    if (path.empty()) return false; // a file the disc does not have
    try {
        std::vector<FilePart> music = ps1MusicFor(file, ps1GameFile(name, g_choice.disc->file(path)));
        if (music.empty()) return false;
        storage.name = name;
        storage.parts = std::move(music);
        SDL_Log("music choice: %s: %zu from the PS1 disc", name.c_str(), storage.parts.size());
        return true;
    } catch (const std::exception& e) {
        SDL_Log("music choice: %s: %s (the PC's music kept)", path.c_str(), e.what());
        return false;
    }
}
} // namespace

void configure(Choice choice) { g_choice = std::move(choice); }

void setExtended(bool extended) { g_choice.extended = extended; }

bool extended() { return g_choice.extended; }

bool available() {
    std::error_code ec;
    const std::filesystem::path& dir = g_choice.originalsDir;
    return !dir.empty() && std::filesystem::is_directory(dir, ec) &&
           std::filesystem::directory_iterator(dir, ec) != std::filesystem::directory_iterator();
}

void setPs1(bool ps1) { g_choice.ps1 = ps1; }

bool ps1() { return g_choice.ps1 && ps1Available(); }

bool ps1Available() { return g_choice.disc != nullptr; }

const GameFile& musicOf(const std::string& name, const GameFile& file, GameFile& storage) {
    if (ps1() && ps1MusicOf(name, file, storage)) return storage;
    if (g_choice.extended || g_choice.originalsDir.empty()) return file;
    const std::filesystem::path p = g_choice.originalsDir / name;
    std::error_code ec;
    if (!std::filesystem::is_regular_file(p, ec)) return file;
    try {
        std::ifstream in(p, std::ios::binary);
        const std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        storage = pcGameFile(name, bytes);
        return storage;
    } catch (const std::exception& e) {
        SDL_Log("music choice: %s: %s (the extended music kept)", p.string().c_str(), e.what());
        return file;
    }
}

} // namespace od::music_choice
