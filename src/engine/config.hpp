#pragma once

#include <filesystem>
#include <map>
#include <string>

namespace od {

struct Config {
    std::filesystem::path datDir;
    std::filesystem::path exePath; // dash2.exe (per-stage tables); default <datDir>/../dash2.exe
    std::string aa = "auto";          // aa= auto|none|dlss|fsr|xess|nis
    std::string aaQuality = "native"; // aa_quality= native|quality|balanced|performance
    std::filesystem::path langDir; // lang_dir= / OPENDASH_LANG_DIR: language packs, default <exe dir>/lang
    std::string lang = "jp";       // lang= jp|en|ptbr / OPENDASH_LANG (--lang overrides)
    std::string voiceLang;         // voice_lang= jp|en|ptbr: the voices' language apart from the text's ("": lang's)
    std::filesystem::path disc;    // disc= / OPENDASH_DISC: the PS1 disc image (.cue); the English pack is read off it
    std::string data = "pc";       // data= pc|disc / OPENDASH_DATA: the game's files and tables from the PC install or
                                   // the disc image (engine/ps1_data_source)
    std::string coopGate = "wait"; // coop_gate= wait|teleport: how a session's players come to a story gate
    bool extendedMusic = true;     // extended_music= 0|1: dat_dir's music; 0 = the originals' (app/music_choice)
    bool ps1Music = false;         // ps1_music= 0|1: the PS1 disc's music with the PC data (app/music_choice)
    bool creditsMusicUs = false;   // credits_music= jp|us: the staff roll's song (default the Japanese PC one)
    int buttonStyle = 0;           // button_style= playstation|xbox|steamdeck|switch: the gamepad prompts' style (OpenDash, Herbert)
    int textSize = 1;              // text_size= grande|medio|pequeno (large|medium|small): the windows and menus text size (default medio)
    bool subtitles = true;         // subtitles= 0|1: the voiced lines without a window, from the pack's legendas.tsv
    bool subtitlesDirect = true;   // subtitles_direct= 0|1: with other voices, their text translated straight (AI); on by default (Herbert)
    // texture_pack= the texture pack's folder (the pages' larger images, engine/texture_pack), a relative path from
    // the executable's folder; unset: textures/ next to the executable when present, else the PS1 pages as they are
    std::filesystem::path texturePack;
    // texture_dump= the folder the pages with no image in the pack are written to (the upscaler's input,
    // tools/upscale_pages.py), a relative path from the executable's folder; unset: none
    std::filesystem::path textureDump;
    // story_save= the save whose story state / event flags free play (F2, the stage browser) uses: a slot number
    // (DASH2-NN.DAT next to dash2.exe, read only), a path, or nenhum / none (story 0). Unset: DASH2-00 if present.
    std::string storySave;
    // the options page (game/status_options, page 6) persists these: the display (display= windowed|borderless|exclusive,
    // window= WxH the window's size in pixels, fullscreen_mode= WxH@Hz the exclusive full screen's display mode) and
    // the bindings of the key configuration (keys= / pad= / mouse=: code:ps1bit hex pairs, comma separated)
    std::string display = "windowed";
    std::string window;
    std::string fullscreenMode;
    bool vsync = true; // vsync= 0|1 (F1 Video, --vsync): presents wait for the display's refresh
    bool rayTracing = true; // ray_tracing= 0|1 (F1 Video, --rt): where the GPU has it; 0 = the sun's shadow map instead
    float volume = 0.8f; // volume= 0..1 (F1 Som): the sound's master volume
    bool mute = false;   // mute= (F1 Som)
    float haptics = 0.0f; // haptics= 0..2 (F1 Som), experimental: the DualSense actuators' strength (audio/haptics), 0 = off
    float hapticsStrength = 1.0f; // haptics_strength=: the strength the options page's line turns on (the last one used)
    std::string keys, pad, mouse;
    // fog= remaster|classic|off (F1 Visual; classic: the game's own, the dungeons' darkness with it), fog_distance= scale
    // of the remaster fog's distance
    std::string fog = "classic";
    float fogDistance = 1.0f;
    // water= remaster|classic (F1 Video): the flooded rooms' underwater look (OpenDash's or the PS1 / PSP screen wave)
    std::string water = "classic";
    // weather= remaster|classic (F1 Video): the snow / blizzard (OpenDash's, in the world, or the game's screen quads)
    std::string weather = "classic";
    // OpenDash's changes to the game, each 0|1 (game/improvements ImprovementLine: the options page's list, F1), and with
    // them weather=, water=, fog=, dissolve=, clearance=, particle_lights=, ps1_music=, haptics= here. On by default:
    // the menus' ones, what the original has (shot_cancel=) and the small ones that do not change the
    // picture nor how it plays much; modern_controls= is asked at the first opening (app/controls_question)
    bool modernControls = false; // modern_controls=: the mouse's camera, moving where it looks, the free aim
    bool invertCamera = false;   // invert_camera= 0|1 (the options' View row, --setup): up looks down with that camera
    bool movingFire = false, shotCancel = true, steadyLockOn = true, quickExits = true, quickDoorExits = false;
    bool sky3d = false, smoothAnimations = true;
    bool sunShadows = false, sunDisc = false, bloom = false, ambientOcclusion = false, toon = false, outline = false;
    bool roundModels = false;
    bool hdText = true, hdPanels = true, responsiveMenu = true, unifiedMenus = true;
    // dissolve= 0|1 (F1 Visual): the scenery between the camera and the characters in focus (the player, the lock-on
    // target) dissolves around them, Baldur's Gate style
    bool dissolve = false;
    // clearance= 0|1 (F1 Visual): the player's model is drawn out of the walls it sinks into (app/model_clearance)
    bool clearance = false;
    // particle_lights= 0|1 (F1 Video): the additive effects light the opaque surfaces near them (renderer ParticleLighting)
    bool particleLights = false;
    // netplay (app/netplay, docs/netplay.md): net= off|host|join, net_port= the host's UDP port (unset / 0: 27460;
    // a client binds any free port), net_join= the host's ip:port, net_name= this player's name, net_key= the session key (the host refuses
    // a player whose key differs; only its hash travels). --host / --join / --net-name / --net-key override them.
    std::string net = "off";
    int netPort = 0;
    std::string netJoin;
    std::string netName;
    std::string netKey;
};

// opendash.ini's folder: the executable's (the app sets it before loadConfig); an opendash.ini in the working directory
// still wins. Unset: the working directory.
void setConfigDir(const std::filesystem::path& dir);
const std::filesystem::path& configPath();

// Resolution order: OPENDASH_DAT_DIR env var, then `dat_dir=` in opendash.ini,
// then the default install path. exePath: OPENDASH_EXE, `exe=`, default next to dat/. No game data ships with OpenDash.
Config loadConfig();

// opendash.ini's key=value lines as written (values trimmed, quotes kept; a later line of a key wins)
std::map<std::string, std::string> readConfigValues();
// a value of readConfigValues without its quotes (as a path= key reads it)
std::string unquoted(const std::string& value);
// the settings of `values` (readConfigValues' form), the environment variables over them, as loadConfig reads them
Config configFromValues(const std::map<std::string, std::string>& values);

// The environment variable `name`, empty when unset
std::string envValue(const char* name);

// Sets `key=value` in opendash.ini (replaces the key's line or appends it; other lines kept). Settings the player
// changes in the app (lang=) persist this way.
void saveConfigValue(const std::string& key, const std::string& value);
// removes key's lines from opendash.ini (the key back to its default)
void eraseConfigValue(const std::string& key);

} // namespace od
