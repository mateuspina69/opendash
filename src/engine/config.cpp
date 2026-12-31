#include "config.hpp"

#include <cstdlib>
#include <fstream>
#include <map>
#include <string>
#include <vector>

namespace od {

namespace {
#ifdef _WIN32
constexpr const char* kDefaultDatDir = "C:/Program Files (x86)/Capcom/Dash2/dat";
#endif
constexpr const char* kDefaultLangDir = ""; // empty: lang/ next to the executable (the app resolves it from the exe)

std::string trim(std::string s) {
    const auto b = s.find_first_not_of(" \t\r\n");
    const auto e = s.find_last_not_of(" \t\r\n");
    return b == std::string::npos ? std::string{} : s.substr(b, e - b + 1);
}

std::filesystem::path pathValue(std::string value) {
    value = trim(std::move(value));
    if (value.size() >= 2 && ((value.front() == '"' && value.back() == '"') ||
                              (value.front() == '\'' && value.back() == '\'')))
        value = value.substr(1, value.size() - 2);
    return std::filesystem::path(std::u8string(value.begin(), value.end()));
}
std::filesystem::path g_iniPath = "opendash.ini";

// the default install path: Windows's, or the same path in the default Wine prefix
std::filesystem::path defaultDatDir() {
#ifdef _WIN32
    return kDefaultDatDir;
#else
    return std::filesystem::path(envValue("HOME")) / ".wine/drive_c/Program Files (x86)/Capcom/Dash2/dat";
#endif
}
} // namespace

std::string envValue(const char* name) {
#ifdef _WIN32
    char* env = nullptr;
    size_t len = 0;
    std::string value;
    if (_dupenv_s(&env, &len, name) == 0 && env) {
        value = env;
        free(env);
    }
    return value;
#else
    const char* env = std::getenv(name);
    return env ? env : "";
#endif
}

void setConfigDir(const std::filesystem::path& dir) {
    // an opendash.ini in the working directory keeps winning (the setups made before it moved next to the exe)
    std::error_code ec;
    g_iniPath = std::filesystem::exists("opendash.ini", ec) ? std::filesystem::path("opendash.ini") : dir / "opendash.ini";
}

const std::filesystem::path& configPath() { return g_iniPath; }

std::map<std::string, std::string> readConfigValues() {
    std::map<std::string, std::string> values;
    if (std::ifstream ini(g_iniPath); ini) {
        for (std::string line; std::getline(ini, line);) {
            const auto eq = line.find('=');
            if (eq == std::string::npos) continue;
            values[trim(line.substr(0, eq))] = trim(line.substr(eq + 1)); // a later line wins
        }
    }
    return values;
}

std::string unquoted(const std::string& value) {
    const auto p = pathValue(value).u8string();
    return std::string(p.begin(), p.end());
}

Config configFromValues(const std::map<std::string, std::string>& values) {
    Config cfg;
    bool languageSpecified = false;
    cfg.datDir = defaultDatDir();
    cfg.langDir = kDefaultLangDir;
    for (const auto& [key, value] : values) {
        if (key == "dat_dir") cfg.datDir = pathValue(value);
        if (key == "exe") cfg.exePath = pathValue(value);
        if (key == "aa") cfg.aa = trim(value);
        if (key == "aa_quality") cfg.aaQuality = trim(value);
        if (key == "lang_dir") cfg.langDir = pathValue(value);
        if (key == "lang") { cfg.lang = trim(value); languageSpecified = true; }
        if (key == "voice_lang") cfg.voiceLang = trim(value);
        if (key == "disc") cfg.disc = pathValue(value);
        if (key == "data") cfg.data = trim(value);
        if (key == "texture_pack") cfg.texturePack = pathValue(value);
        if (key == "texture_dump") cfg.textureDump = pathValue(value);
        if (key == "coop_gate") cfg.coopGate = trim(value);
        if (key == "extended_music") cfg.extendedMusic = trim(value) != "0";
        if (key == "ps1_music") cfg.ps1Music = trim(value) != "0";
        if (key == "credits_music") cfg.creditsMusicUs = trim(value) == "us";
        if (key == "button_style") {
            const std::string v = trim(value);
            cfg.buttonStyle = v == "xbox" || v == "1" ? 1 : v == "steamdeck" || v == "2" ? 2 : v == "switch" || v == "3" ? 3 : 0;
        }
        if (key == "text_size") {
            const std::string v = trim(value);
            cfg.textSize = v == "grande" || v == "large" || v == "0" ? 0 : v == "pequeno" || v == "small" || v == "2" ? 2 : 1;
        }
        if (key == "subtitles") cfg.subtitles = trim(value) != "0";
        if (key == "subtitles_direct") cfg.subtitlesDirect = trim(value) != "0";
        if (key == "story_save") cfg.storySave = trim(value);
        if (key == "display") cfg.display = trim(value);
        if (key == "window") cfg.window = trim(value);
        if (key == "fullscreen_mode") cfg.fullscreenMode = trim(value);
        if (key == "vsync") cfg.vsync = trim(value) != "0";
        if (key == "ray_tracing") cfg.rayTracing = trim(value) != "0";
        if (key == "volume") {
            const std::string text = trim(value);
            char* end = nullptr;
            const float volume = std::strtof(text.c_str(), &end);
            if (end != text.c_str() && volume >= 0.0f && volume <= 1.0f) cfg.volume = volume;
        }
        if (key == "mute") cfg.mute = trim(value) == "1";
        if (key == "haptics") cfg.haptics = std::strtof(trim(value).c_str(), nullptr);
        if (key == "haptics_strength") {
            const float strength = std::strtof(trim(value).c_str(), nullptr);
            if (strength > 0.0f) cfg.hapticsStrength = strength;
        }
        if (key == "fog") cfg.fog = trim(value);
        if (key == "water") cfg.water = trim(value);
        if (key == "weather") cfg.weather = trim(value);
        if (key == "modern_controls") cfg.modernControls = trim(value) == "1";
        if (key == "invert_camera") cfg.invertCamera = trim(value) == "1";
        if (key == "moving_fire") cfg.movingFire = trim(value) == "1";
        if (key == "shot_cancel") cfg.shotCancel = trim(value) != "0";
        if (key == "steady_lock_on") cfg.steadyLockOn = trim(value) != "0";
        if (key == "quick_exits") cfg.quickExits = trim(value) != "0";
        if (key == "quick_door_exits") cfg.quickDoorExits = trim(value) == "1";
        if (key == "sky_3d") cfg.sky3d = trim(value) == "1";
        if (key == "smooth_animations") cfg.smoothAnimations = trim(value) != "0";
        if (key == "sun_shadows") cfg.sunShadows = trim(value) == "1";
        if (key == "sun_disc") cfg.sunDisc = trim(value) == "1";
        if (key == "bloom") cfg.bloom = trim(value) == "1";
        if (key == "ambient_occlusion") cfg.ambientOcclusion = trim(value) == "1";
        if (key == "toon") cfg.toon = trim(value) == "1";
        if (key == "outline") cfg.outline = trim(value) == "1";
        if (key == "round_models") cfg.roundModels = trim(value) == "1";
        if (key == "hd_text") cfg.hdText = trim(value) != "0";
        if (key == "hd_panels") cfg.hdPanels = trim(value) != "0";
        if (key == "responsive_menu") cfg.responsiveMenu = trim(value) != "0";
        if (key == "unified_menus") cfg.unifiedMenus = trim(value) != "0";
        if (key == "dissolve") cfg.dissolve = trim(value) == "1";
        if (key == "particle_lights") cfg.particleLights = trim(value) == "1";
        if (key == "clearance") cfg.clearance = trim(value) == "1";
        if (key == "fog_distance") cfg.fogDistance = std::strtof(trim(value).c_str(), nullptr);
        if (key == "keys") cfg.keys = trim(value);
        if (key == "pad") cfg.pad = trim(value);
        if (key == "mouse") cfg.mouse = trim(value);
        if (key == "net") cfg.net = trim(value);
        if (key == "net_port") cfg.netPort = std::atoi(trim(value).c_str());
        if (key == "net_join") cfg.netJoin = trim(value);
        if (key == "net_name") cfg.netName = trim(value);
        if (key == "net_key") cfg.netKey = trim(value);
    }
    if (const std::string v = envValue("OPENDASH_DAT_DIR"); !v.empty()) cfg.datDir = pathValue(v);
    if (const std::string v = envValue("OPENDASH_EXE"); !v.empty()) cfg.exePath = pathValue(v);
    if (const std::string v = envValue("OPENDASH_LANG_DIR"); !v.empty()) cfg.langDir = pathValue(v);
    if (const std::string v = envValue("OPENDASH_LANG"); !v.empty()) { cfg.lang = v; languageSpecified = true; }
    if (const std::string v = envValue("OPENDASH_DISC"); !v.empty()) cfg.disc = pathValue(v);
    if (const std::string v = envValue("OPENDASH_DATA"); !v.empty()) cfg.data = v;
    if (cfg.exePath.empty()) cfg.exePath = cfg.datDir.parent_path() / "dash2.exe";
    if (cfg.data == "disc" && !languageSpecified) cfg.lang = "en";
    return cfg;
}

Config loadConfig() { return configFromValues(readConfigValues()); }

void saveConfigValue(const std::string& key, const std::string& value) {
    std::vector<std::string> lines;
    bool found = false;
    if (std::ifstream ini(g_iniPath); ini) {
        for (std::string line; std::getline(ini, line);) {
            const auto eq = line.find('=');
            if (eq != std::string::npos && trim(line.substr(0, eq)) == key) {
                line = key + "=" + value;
                found = true;
            }
            lines.push_back(line);
        }
    }
    if (!found) lines.push_back(key + "=" + value);
    std::ofstream out(g_iniPath, std::ios::trunc);
    for (const auto& l : lines) out << l << '\n';
}

void eraseConfigValue(const std::string& key) {
    std::vector<std::string> lines;
    bool found = false;
    if (std::ifstream ini(g_iniPath); ini) {
        for (std::string line; std::getline(ini, line);) {
            const auto eq = line.find('=');
            if (eq != std::string::npos && trim(line.substr(0, eq)) == key) {
                found = true;
                continue;
            }
            lines.push_back(line);
        }
    }
    if (!found) return;
    std::ofstream out(g_iniPath, std::ios::trunc);
    for (const auto& l : lines) out << l << '\n';
}

} // namespace od
