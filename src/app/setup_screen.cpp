// The setup screen (see setup_screen.hpp).
#include "app/setup_screen.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <functional>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

#include "app/game_files.hpp"
#include "app/ui/ui_text.hpp"
#include "app/ui/vector_ui.hpp"
#include "app/video_mode.hpp"
#include "engine/config.hpp"
#include "engine/lang.hpp"
#include "render/render_logic.hpp"
#include "render/ui_canvas.hpp"

namespace od::app {

namespace {

using ui::Color;
using ui::rgba;
using ui::Vec2;

// the palette: a deep blue night, OpenDash's accent blue
constexpr Color kBgTop = rgba(14, 22, 40), kBgBottom = rgba(6, 10, 20);
constexpr Color kCard = rgba(24, 34, 56), kCardHover = rgba(30, 43, 70), kCardEdge = rgba(44, 58, 88);
constexpr Color kRow = rgba(255, 255, 255, 0), kRowFocus = rgba(36, 52, 84);
constexpr Color kText = rgba(236, 240, 248), kDim = rgba(156, 170, 196), kFaint = rgba(104, 118, 146);
constexpr Color kAccent = rgba(70, 160, 255), kAccentDark = rgba(30, 86, 160);
constexpr Color kGood = rgba(96, 214, 142), kBad = rgba(255, 112, 112), kWarn = rgba(255, 196, 92);
constexpr Color kDisabled = rgba(52, 62, 84);

// the layout's frame: 1280 x 720 units, scaled to fit the window and centred
constexpr float kW = 1280.0f, kH = 720.0f;

enum class Kind { Choice, Number, Folder, File, Text, Bindings };

struct Opt {
    std::string value, label, help;
};

struct Setting {
    std::string key, label, help;
    Kind kind = Kind::Choice;
    std::vector<Opt> opts;           // Choice
    float lo = 0, hi = 0, step = 0;  // Number
    const char* format = "%.2f";     // Number: how the value reads
    std::string env;                 // the environment variable that wins over the key
    std::string filterName, filter;  // File: the dialog's filter
    std::function<std::string()> def; // the value in effect when the key is unset
    std::function<bool()> shown;      // shown only when (null: always)
    std::string original, value;      // the ini's raw value at the start / now ("" = unset)
    bool answered = false; // written even at its default: unset, the game asks (app/controls_question)
};

struct Tab {
    std::string name;
    std::vector<int> rows; // settings
};

struct Hit {
    float x0, y0, x1, y1;
    std::function<void()> click;
    std::function<void()> hover;
};

enum class Nav { Up, Down, Left, Right, Accept, Back, Reset, TabPrev, TabNext };

constexpr int kFocusQuit = 1000, kFocusPlay = 1001;

std::string trimZeros(std::string s) {
    if (s.find('.') == std::string::npos) return s;
    while (!s.empty() && s.back() == '0') s.pop_back();
    if (!s.empty() && s.back() == '.') s.pop_back();
    return s;
}

std::filesystem::path u8path(const std::string& s) { return std::filesystem::path(std::u8string(s.begin(), s.end())); }
std::string pathText(const std::filesystem::path& p) {
    const auto s = p.generic_u8string();
    return std::string(s.begin(), s.end());
}

class Setup {
public:
    Setup(SDL_Window* window, od::Renderer& r, bool firstStart) : window_(window), r_(r), firstStart_(firstStart) {}

    bool run() {
        const std::filesystem::path fonts = assetsDir() / "fonts";
        if (!regular_.load(r_, fonts / "MPLUSRounded1c-Medium-Latin.ttf") ||
            !bold_.load(r_, fonts / "MPLUSRounded1c-ExtraBold-Latin.ttf")) {
            SDL_Log("setup: the UI fonts are missing (%s)", pathText(fonts).c_str());
            SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "OpenDash",
                                     "OpenDash's assets folder (its fonts) is missing next to opendash.exe.", window_);
            return false;
        }
        words_.setLanguage("en"); // the languages' descriptions (assets/ui/text/en.txt langdesc.<code>)
        build();
        while (!done_) {
            events();
            frame();
        }
        if (editing_ >= 0) SDL_StopTextInput(window_);
        for (SDL_Gamepad* g : pads_) SDL_CloseGamepad(g);
        if (play_) save();
        return play_;
    }

private:
    SDL_Window* window_;
    od::Renderer& r_;
    bool firstStart_;
    UiText regular_, bold_;
    VectorUi words_;
    ui::Canvas cv_;
    std::vector<Setting> settings_;
    std::map<std::string, int> index_;
    std::vector<Tab> tabs_;
    int tab_ = 0, focus_ = 0;
    std::vector<int> improvements_; // the improvements' tab
    float scroll_ = 0.0f, scrollMax_ = 0.0f;
    int editing_ = -1; // the Text setting being typed in
    std::string editText_;
    std::vector<Hit> hits_, nextHits_;
    float mouseX_ = -1, mouseY_ = -1;
    bool mouseMoved_ = false;
    std::vector<SDL_Gamepad*> pads_;
    float stickY_ = 0, stickX_ = 0;
    bool done_ = false, play_ = false;
    std::string notice_; // the last action's message (a file that was not the game's)
    Color noticeColor_ = kBad;
    // the system's file dialog: its answer arrives from SDL's callback (maybe another thread)
    struct Dialog {
        std::mutex lock;
        bool open = false, answered = false;
        std::string path;
        std::function<void(const std::string&)> then;
    } dialog_;
    // the files' check, redone when a path changes (reading a disc image is not free)
    std::string checkedKey_, pcProblem_, discProblem_;
    std::filesystem::path pcDat_, pcExe_;
    std::map<std::string, std::string> discChecked_;

    // ---- the settings ----

    Setting& at(const std::string& key) { return settings_[size_t(index_.at(key))]; }
    std::string effective(const Setting& s) const { return !s.value.empty() ? s.value : s.def ? s.def() : std::string(); }
    std::string get(const std::string& key) { return effective(at(key)); }
    bool envWins(const Setting& s) const { return !s.env.empty() && !envValue(s.env.c_str()).empty(); }
    void set(Setting& s, std::string v) {
        if (!s.answered && s.def && v == s.def()) v.clear(); // the default: the key leaves opendash.ini
        s.value = std::move(v);
        if (s.key == "data" || s.key == "disc" || s.key == "lang_dir") languages();
    }

    Setting& add(Setting s) {
        index_[s.key] = int(settings_.size());
        settings_.push_back(std::move(s));
        return settings_.back();
    }
    static Setting choice(std::string key, std::string label, std::string help, std::vector<Opt> opts, std::string def) {
        Setting s;
        s.key = std::move(key), s.label = std::move(label), s.help = std::move(help), s.opts = std::move(opts);
        s.def = [d = std::move(def)] { return d; };
        return s;
    }
    static Setting toggle(std::string key, std::string label, std::string help, bool on, std::string onHelp = {},
                          std::string offHelp = {}) {
        return choice(std::move(key), std::move(label), std::move(help),
                      {{"1", "On", std::move(onHelp)}, {"0", "Off", std::move(offHelp)}}, on ? "1" : "0");
    }
    static Setting path(std::string key, std::string label, std::string help, Kind kind, std::string defText) {
        Setting s;
        s.key = std::move(key), s.label = std::move(label), s.help = std::move(help), s.kind = kind;
        s.def = [d = std::move(defText)] { return d; };
        return s;
    }
    static Setting text(std::string key, std::string label, std::string help, std::string placeholder) {
        Setting s = path(std::move(key), std::move(label), std::move(help), Kind::Text, std::move(placeholder));
        return s;
    }

    std::filesystem::path exeDir() const {
        const char* base = SDL_GetBasePath();
        return base ? u8path(base) : std::filesystem::path();
    }
    std::filesystem::path langDir() {
        const std::string v = od::unquoted(at("lang_dir").value);
        return v.empty() ? exeDir() / "lang" : u8path(v);
    }

    // the languages the chosen data offers: the PC's Japanese, the disc's English, the packs in lang_dir
    void languages() {
        if (!index_.count("lang") || !index_.count("voice_lang")) return;
        const bool disc = get("data") == "disc";
        const bool discUsable = discProblem(od::unquoted(at("disc").value)).empty();
        const auto dir = langDir();
        std::vector<Opt> text, voice;
        voice.push_back({"", "Same as the text", "The voices follow the text's language when it has voices of its own."});
        for (int i = 0; i < od::lang::kLanguageCount; ++i) {
            const auto l = od::lang::Language(i);
            const std::string code = od::lang::code(l);
            bool offered = l == od::lang::Language::Japanese ? !disc
                           : l == od::lang::Language::English ? discUsable || od::lang::packAvailable(dir, l)
                                                               : od::lang::packAvailable(dir, l);
            if (!offered) continue;
            std::string name = od::lang::menuName(l);
            std::replace(name.begin(), name.end(), '\n', ' ');
            if (l == od::lang::Language::Japanese) name = "Japanese";
            if (l == od::lang::Language::English) name = "English";
            const std::string* desc = words_.word("langdesc." + code);
            text.push_back({code, name, desc ? *desc : std::string()});
            if (i < od::lang::kVoiceLanguageCount) {
                std::error_code ec;
                const bool voices = l == od::lang::Language::Japanese ? !disc
                                    : l == od::lang::Language::English && discUsable
                                        ? true
                                        : std::filesystem::is_directory(od::lang::packDir(dir, l) / "snd", ec);
                if (voices)
                    voice.push_back({code, name,
                                     l == od::lang::Language::Japanese ? "The PC version's Japanese voice acting."
                                     : l == od::lang::Language::English ? "The US release's English voice acting."
                                                                        : "The language pack's dub."});
            }
        }
        at("lang").opts = std::move(text);
        at("voice_lang").opts = std::move(voice);
    }

    std::string discProblem(const std::string& cue) {
        // a disc image is read once per path and file time (reading it is not free; a copied-in file is read again)
        std::error_code ec;
        const auto when = std::filesystem::last_write_time(u8path(cue), ec);
        const std::string key = cue + "|" + (ec ? std::string() : std::to_string(when.time_since_epoch().count()));
        if (const auto it = discChecked_.find(key); it != discChecked_.end()) return it->second;
        return discChecked_[key] = discFilesProblem(u8path(cue));
    }

    // the chosen data's files: checked again when their keys change
    void checkFiles() {
        const std::string key = at("dat_dir").value + "|" + at("exe").value + "|" + at("disc").value;
        if (key == checkedKey_) return;
        checkedKey_ = key;
        std::map<std::string, std::string> values;
        for (const char* k : {"dat_dir", "exe", "disc"})
            if (!at(k).value.empty()) values[k] = at(k).value;
        const od::Config c = od::configFromValues(values); // with the environment's overrides, as the game reads it
        pcDat_ = c.datDir, pcExe_ = c.exePath;
        pcProblem_ = pcFilesProblem(c.datDir, c.exePath);
        discProblem_ = discProblem(pathText(c.disc));
    }
    bool filesOk() {
        checkFiles();
        return get("data") == "disc" ? discProblem_.empty() : pcProblem_.empty();
    }

    void build() {
        const auto ini = od::readConfigValues();
        auto isPc = [this] { return get("data") != "disc"; };
        auto isDisc = [this] { return get("data") == "disc"; };

        // ---- the game's data (the cards) and its files ----
        {
            Setting& s = add(choice("data", "Game data", "Where the game's files come from.",
                                    {{"pc", "PC version (Japanese)", ""}, {"disc", "US PS1 disc (English)", ""}}, "pc"));
            s.env = "OPENDASH_DATA";
        }
        add(path("dat_dir", "PC: dat folder",
                 "The PC version's dat folder. Browse... takes the game's folder (the one with dash2.exe, dat and snd) "
                 "or its dat folder, and sets dash2.exe with it.",
                 Kind::Folder, "C:/Program Files (x86)/Capcom/Dash2/dat"))
            .env = "OPENDASH_DAT_DIR";
        {
            Setting& s = add(path("exe", "PC: dash2.exe",
                                  "The PC version's dash2.exe. OpenDash only reads it: its per-stage tables and its "
                                  "menus' text. It is never run.",
                                  Kind::File, "next to the dat folder"));
            s.env = "OPENDASH_EXE";
            s.filterName = "dash2.exe", s.filter = "exe";
        }
        {
            Setting& s = add(path("disc", "PS1 disc image (.cue)",
                                  "Your US Mega Man Legends 2 disc (SLUS-01140) as a .cue with its raw .bin tracks "
                                  "beside it. With the PS1 disc data it is the whole game; with the PC version it adds "
                                  "the English text and voices.",
                                  Kind::File, "none"));
            s.env = "OPENDASH_DISC";
            s.filterName = "PS1 disc image", s.filter = "cue";
        }
        add(path("lang_dir", "Language packs folder",
                 "The folder of the language packs: one subfolder per language code (ptbr, es, de...).", Kind::Folder,
                 "lang, next to opendash.exe"))
            .env = "OPENDASH_LANG_DIR";
        add(path("texture_pack", "Texture pack (experimental)",
                 "A folder of larger images for the PS1's texture pages, drawn in their place. No pack ships with "
                 "OpenDash, and a pack does not cover the whole game.",
                 Kind::Folder, "textures, if present"));
        add(path("texture_dump", "Texture dump (experimental)",
                 "A folder the texture pages the pack lacks are written to as the game shows them: the input for "
                 "upscaling a pack. Leave it unset to play.",
                 Kind::Folder, "none"));
        {
            Setting& s = add(path("story_save", "Free play's story",
                                  "The save whose story progress free play (F2, the stage browser) starts from: a PC save "
                                  "(DASH2-NN.DAT, only read) or none for the story's start. Unset: DASH2-00.DAT next to "
                                  "dash2.exe when it exists.",
                                  Kind::File, "DASH2-00.DAT, if present"));
            s.filterName = "Save", s.filter = "DAT;dat";
        }

        // ---- language and sound ----
        {
            Setting& s = add(choice("lang", "Text language",
                                    "The language of the text: the game's script, the menus and OpenDash's own words. "
                                    "The list is what your game data and language packs offer.",
                                    {}, ""));
            s.def = [this] { return get("data") == "disc" ? std::string("en") : std::string("jp"); };
            s.env = "OPENDASH_LANG";
        }
        add(choice("voice_lang", "Voice language",
                   "The voices' language, apart from the text's: for example the English text with the Japanese "
                   "voices.",
                   {}, ""));
        add(toggle("subtitles", "Subtitles",
                   "Subtitles for the voiced lines that have no text window (the cutscenes' voices, the barks), from "
                   "the language pack.",
                   true));
        add(toggle("subtitles_direct", "Subtitles of the spoken words",
                   "When the voices are in another language than the text, the subtitles translate what is spoken "
                   "(AI translation, where the pack has one) instead of repeating the script.",
                   true));
        {
            Setting& s = add(toggle("ps1_music", "PS1 music",
                                    "PC version: the music of the PS1 disc image, played by its own instruments, in "
                                    "place of the PC version's recordings. The staff roll's song has its own setting.",
                                    false, "The PS1 disc's music.", "The PC version's music."));
            s.shown = [this] { return get("data") != "disc" && (!at("disc").value.empty() || envWins(at("disc"))); };
        }
        {
            Setting& s = add(toggle("extended_music", "Extended music",
                                    "PC version: the music of the dat folder (the extended versions of this install), "
                                    "or the original tracks from a 'musicas-originais' folder next to dat, when it "
                                    "has them.",
                                    true, "The dat folder's music.", "The originals, from musicas-originais."));
            s.shown = [this] { return get("data") != "disc" && get("ps1_music") != "1"; };
        }
        {
            Setting& s = add(choice("credits_music", "Credits song", "The staff roll's song.",
                                    {{"jp", "Japanese", "The Japanese PC version's song."},
                                     {"us", "US", "The US release's song."}},
                                    "jp"));
            s.shown = isPc;
        }
        {
            Setting s;
            s.key = "haptics", s.label = "DualSense haptics (experimental)";
            s.help = "How strongly a DualSense controller's actuators play the game's sounds. 0 = off.";
            s.kind = Kind::Number, s.lo = 0, s.hi = 2, s.step = 0.1f, s.format = "%.1f";
            s.def = [] { return std::string("0"); };
            add(std::move(s));
        }

        // ---- display ----
        add(choice("display", "Display mode", "How the game takes the screen.",
                   {{"windowed", "Window", "A window you can resize."},
                    {"borderless", "Borderless full screen", "The whole screen at the desktop's resolution."},
                    {"exclusive", "Exclusive full screen", "The whole screen in a display mode of its own."}},
                   "windowed"));
        {
            Setting& s = add(choice("window", "Window size", "The window's size in pixels.", {}, "1280x720"));
            for (const VideoMode& m : videoModes(window_, DisplayMode::Windowed)) {
                const std::string v = std::to_string(m.w) + "x" + std::to_string(m.h);
                s.opts.push_back({v, std::to_string(m.w) + " x " + std::to_string(m.h), ""});
            }
            s.shown = [this] { return get("display") == "windowed"; };
        }
        {
            Setting& s = add(choice("fullscreen_mode", "Full screen mode",
                                    "The exclusive full screen's resolution and refresh rate.", {}, ""));
            for (const VideoMode& m : videoModes(window_, DisplayMode::Exclusive)) {
                const std::string v = std::to_string(m.w) + "x" + std::to_string(m.h) + "@" + std::to_string(m.hz);
                s.opts.push_back({v, std::to_string(m.w) + " x " + std::to_string(m.h) + " at " +
                                         std::to_string(m.hz) + " Hz", ""});
            }
            s.opts.insert(s.opts.begin(), {"", "The desktop's", "The display's current mode."});
            s.shown = [this] { return get("display") == "exclusive"; };
        }
        {
            const auto avail = r_.availableBackends();
            auto has = [&](od::AaBackend b) { return std::find(avail.begin(), avail.end(), b) != avail.end(); };
            auto note = [&](od::AaBackend b, std::string t) {
                return has(b) ? t : t + " Not available on this PC: the game uses Auto instead.";
            };
            add(choice("aa", "Anti-aliasing",
                       "How the edges are smoothed, and which upscaler renders the picture.",
                       {{"auto", "Auto", "The best this PC has: DLSS, else FSR, else none."},
                        {"none", "None", "No smoothing."},
                        {"dlss", "NVIDIA DLSS", note(od::AaBackend::Dlss, "NVIDIA's upscaler (RTX graphics cards).")},
                        {"fsr", "AMD FSR", note(od::AaBackend::Fsr, "AMD's upscaler (any recent graphics card).")},
                        {"xess", "Intel XeSS", note(od::AaBackend::Xess, "Intel's upscaler.")},
                        {"nis", "NVIDIA Image Scaling", note(od::AaBackend::Nis, "NVIDIA's spatial scaler.")},
                        {"msaa", "MSAA 4x", "4 samples per pixel, on any graphics card."},
                        {"ssaa", "SSAA 2x2", "The picture rendered at twice the size and scaled down: sharpest, "
                                             "heaviest."}},
                       "auto"));
        }
        add(choice("aa_quality", "Upscaler quality",
                   "The resolution the upscaler renders at, before it scales the picture to the window. MSAA and SSAA "
                   "ignore it.",
                   {{"native", "Native", "The window's resolution: anti-aliasing only."},
                    {"quality", "Quality", "About 67% of the resolution."},
                    {"balanced", "Balanced", "About 58% of the resolution."},
                    {"performance", "Performance", "Half the resolution."}},
                   "native"));
        add(toggle("vsync", "V-sync", "Frames wait for the display's refresh.", true, "No tearing.",
                   "As fast as the graphics card goes; the picture may tear. The game's speed is the same."));
        add(toggle("ray_tracing", "Ray tracing",
                   r_.rayTracingSupported()
                       ? "The sun's shadows traced with rays (this graphics card supports it)."
                       : "The sun's shadows traced with rays. This graphics card does not support it: the shadows "
                         "come from a shadow map either way.",
                   true, "Ray-traced shadows.", "The shadows from a shadow map."));

        // ---- look ----
        add(choice("fog", "Fog", "The distance fog.",
                   {{"remaster", "Remaster", "OpenDash's soft fog by distance and height, on every stage."},
                    {"classic", "Classic", "The game's own: the PC version's fog, none outdoors on the PS1 disc."},
                    {"off", "Off", "No fog."}},
                   "classic"));
        {
            Setting s;
            s.key = "fog_distance", s.label = "Fog distance";
            s.help = "How far the remaster fog starts: higher = clearer far away.";
            s.kind = Kind::Number, s.lo = 0.25f, s.hi = 4, s.step = 0.25f, s.format = "%.2fx";
            s.def = [] { return std::string("1"); };
            s.shown = [this] { return get("fog") == "remaster"; };
            add(std::move(s));
        }
        {
            Setting& s = add(choice("fog_source", "Fog of the disc's stages",
                                    "The PS1 disc has no fog of its own outdoors (only the dungeons darken with "
                                    "distance).",
                                    {{"opendash", "OpenDash's", "OpenDash's fog on every stage, as on the PC."},
                                     {"ps1", "The PS1's", "Only what the disc has."}},
                                    "opendash"));
            s.shown = [this, isDisc] { return isDisc() && get("fog") == "remaster"; };
        }
        add(choice("water", "Underwater look", "The flooded rooms.",
                   {{"remaster", "Remaster", "OpenDash's underwater look."},
                    {"classic", "Classic", "The original's screen wave."}},
                   "classic"));
        add(choice("weather", "Snow", "The snow and the blizzard.",
                   {{"remaster", "Remaster", "Snow falling in the world, around the camera."},
                    {"classic", "Classic", "The game's flat layers on the screen."}},
                   "classic"));
        add(toggle("particle_lights", "Light from effects",
                   "Shots, explosions and the other glowing effects light the surfaces near them.", false));
        add(toggle("dissolve", "See-through scenery",
                   "The scenery between the camera and Mega Man (or the target you lock on) fades around them.", false));
        add(toggle("clearance", "Keep Mega Man out of walls",
                   "Mega Man's model is drawn out of the walls it would sink into.", false));

        // ---- the game ----
        add(choice("button_style", "Button prompts", "The controller buttons the game shows.",
                   {{"playstation", "PlayStation", ""},
                    {"xbox", "Xbox / PC", ""},
                    {"steamdeck", "Steam Deck", ""},
                    {"switch", "Nintendo Switch", ""}},
                   "playstation"));
        add(choice("text_size", "Text size", "The text windows and the menus.",
                   {{"grande", "Large", "The original's size."},
                    {"medio", "Medium", ""},
                    {"pequeno", "Small", ""}},
                   "medio"));

        // ---- improvements: OpenDash's changes to the game (game/improvements), with their defaults (engine/config);
        // the ones not under "Look" or "Language & sound" ----
        const auto improvement = [this](const char* key, const char* label, const char* help, bool on = false) {
            add(toggle(key, label, help, on));
            improvements_.push_back(index_.at(key));
        };
        improvement("modern_controls", "Modern controls",
                    "The mouse moves the camera, Mega Man runs where it looks and shoots at the crosshair. Off: the "
                    "original's tank controls and camera.");
        at("modern_controls").answered = true;
        improvement("moving_fire", "Fire on the move",
                    "With the fire button held, running, turning or stopping does not interrupt the shots.");
        improvement("shot_cancel", "Shot animation cancel",
                    "With Fire on the move on, a tap forward still cuts the end of the shot's animation, as the original "
                    "always does.", true);
        improvement("steady_lock_on", "Steady lock-on",
                    "The lock-on takes no target through a wall and stays on its target when Mega Man is hit.", true);
        improvement("quick_exits", "Quick area exits",
                    "Areas are left with a short fade, without the original's wipe. In co-op the host's choice counts.", true);
        improvement("quick_door_exits", "Quick door exits",
                    "Doors leave the room as quickly as the other exits. In co-op the host's choice counts.");
        improvement("sky_3d", "3D sky", "The sky is a dome around the world instead of a flat picture that scrolls.");
        improvement("dark_dungeons", "Dark dungeons",
                    "The dungeons' rooms get dark with distance, as in the PS1's game.", true);
        improvement("smooth_animations", "Smooth animations", "The models move without the PS1's jitter.", true);
        improvement("sun_shadows", "Sun shadows", "The scenery and the characters cast shadows from the sun.");
        improvement("sun_disc", "Sun in the sky", "The sun is seen in the open sky.");
        improvement("bloom", "Glow", "Shots and explosions glow around their edges.");
        improvement("ambient_occlusion", "Darker corners",
                    "Corners and the ground under the characters lose light. Needs ray tracing.");
        improvement("toon", "Light in bands",
                    "The sun lights the characters in flat bands, as in a cartoon. Needs Sun shadows.");
        improvement("outline", "Outline", "A line is drawn around the characters.");
        improvement("round_models", "Rounder models", "The characters' models have smoother curves.");
        improvement("hd_text", "HD text", "The text in a sharp font instead of the PS1's pixels.", true);
        improvement("hd_panels", "HD panels", "The menus and windows redrawn sharp instead of the original's pixels.", true);
        improvement("responsive_menu", "Responsive menu", "The pause menu's cursor moves without waiting for its animation.",
                    true);
        improvement("unified_menus", "Unified menus", "Every menu repeats a held direction at the same pace.", true);
        {
            Setting s;
            s.key = "keys", s.label = "Controls", s.kind = Kind::Bindings;
            s.help = "The key, controller and mouse bindings. They are set in the game's options (Key config); here "
                     "they can only go back to the defaults.";
            add(std::move(s));
            Setting pad;
            pad.key = "pad";
            Setting mouse;
            mouse.key = "mouse";
            add(std::move(pad));
            add(std::move(mouse));
        }

        // ---- co-op ----
        add(choice("net", "Co-op at start",
                   "Start a co-op session as the game opens. Sessions can also be started from the title screen. "
                   "Every player needs the same OpenDash build and the same game data.",
                   {{"off", "Off", ""},
                    {"host", "Host", "This game is the session's: the others join it."},
                    {"join", "Join", "Join a host's session at its address."}},
                   "off"));
        {
            Setting& s = add(text("net_join", "Host address", "The host's ip:port.", "for example 192.168.0.10:27460"));
            s.shown = [this] { return get("net") == "join"; };
        }
        {
            Setting& s = add(text("net_port", "Host port", "The UDP port the host listens on.", "27460"));
            s.shown = [this] { return get("net") == "host"; };
        }
        add(text("net_name", "Player name", "Your name in the session.", "your Windows user name"));
        add(text("net_key", "Session key",
                 "A password for the session: the host refuses players with another key. Only its hash travels.",
                 "none"));
        add(choice("coop_gate", "Story gates in co-op", "How the players come together at a story gate.",
                   {{"wait", "Wait", "The gate waits until everyone has come."},
                    {"teleport", "Teleport", "The others are brought to it."}},
                   "wait"));

        for (Setting& s : settings_) {
            if (const auto it = ini.find(s.key); it != ini.end()) s.original = s.value = it->second;
            if (s.kind == Kind::Folder || s.kind == Kind::File) s.value = s.original = od::unquoted(s.value);
        }
        // the ini's raw value back when it was quoted (so an untouched key is not rewritten)
        for (Setting& s : settings_)
            if (const auto it = ini.find(s.key); it != ini.end() && (s.kind == Kind::Folder || s.kind == Kind::File))
                s.original = od::unquoted(it->second);
        languages();

        tabs_ = {{"Game data", {}},
                 {"Language & sound",
                  {idx("lang"), idx("voice_lang"), idx("subtitles"), idx("subtitles_direct"),
                   idx("ps1_music"), idx("extended_music"), idx("credits_music"), idx("haptics")}},
                 {"Display",
                  {idx("display"), idx("window"), idx("fullscreen_mode"), idx("aa"), idx("aa_quality"), idx("vsync"),
                   idx("ray_tracing")}},
                 {"Look",
                  {idx("fog"), idx("fog_distance"), idx("fog_source"), idx("water"), idx("weather"),
                   idx("particle_lights"), idx("dissolve"), idx("clearance"), idx("texture_pack")}},
                 {"Game", {idx("button_style"), idx("text_size"), idx("keys")}},
                 {"Improvements", improvements_},
                 {"Co-op",
                  {idx("net"), idx("net_join"), idx("net_port"), idx("net_name"), idx("net_key"), idx("coop_gate")}},
                 {"Files",
                  {idx("dat_dir"), idx("exe"), idx("disc"), idx("lang_dir"), idx("texture_dump"),
                   idx("story_save")}}};
        focus_ = get("data") == "disc" ? 1 : 0;
    }
    int idx(const char* key) { return index_.at(key); }

    std::vector<int> visibleRows() {
        std::vector<int> v;
        for (int i : tabs_[size_t(tab_)].rows)
            if (!settings_[size_t(i)].shown || settings_[size_t(i)].shown()) v.push_back(i);
        return v;
    }

    // ---- what the player does ----

    void cycle(Setting& s, int dir) {
        if (envWins(s) && s.key == "data") return;
        if (s.kind == Kind::Number) {
            float v = std::strtof(effective(s).c_str(), nullptr);
            v = std::clamp(std::round((v + dir * s.step) / s.step) * s.step, s.lo, s.hi);
            char buf[32];
            std::snprintf(buf, sizeof buf, "%.2f", v);
            set(s, trimZeros(buf));
            return;
        }
        if (s.kind != Kind::Choice || s.opts.empty()) return;
        const std::string cur = effective(s);
        int i = 0;
        for (size_t k = 0; k < s.opts.size(); ++k)
            if (s.opts[k].value == cur) i = int(k);
        i = (i + dir + int(s.opts.size())) % int(s.opts.size());
        set(s, s.opts[size_t(i)].value);
    }

    void reset(Setting& s) {
        if (s.kind == Kind::Bindings) {
            for (const char* k : {"keys", "pad", "mouse"}) at(k).value.clear();
            return;
        }
        set(s, {});
    }

    void browse(Setting& s) {
        const bool folder = s.kind == Kind::Folder;
        std::string start = folder || s.value.empty() ? s.value : pathText(u8path(s.value).parent_path());
        if (s.key == "dat_dir") start = pathText(pcDat_.parent_path());
        std::function<void(const std::string&)> then;
        if (s.key == "dat_dir") then = [this](const std::string& p) { pickPc(p); };
        else if (s.key == "disc") then = [this](const std::string& p) { pickDisc(p); };
        else then = [this, key = s.key](const std::string& p) { set(at(key), p); };
        openDialog(folder, s.filterName, s.filter, start, std::move(then));
    }

    void pickPc(const std::string& folder) {
        od::Config c;
        if (!gameFilesAt(u8path(folder), c)) {
            notice_ = "That folder does not have the PC version's files (dash2.exe and the dat and snd folders). "
                      "Choose the game's folder.";
            noticeColor_ = kBad;
            return;
        }
        set(at("dat_dir"), pathText(c.datDir));
        set(at("exe"), pathText(c.exePath));
        set(at("data"), "pc");
        notice_.clear();
    }
    void pickDisc(const std::string& cue) {
        const std::string why = discProblem(cue);
        if (!why.empty()) {
            notice_ = "That disc image cannot be used: " + why + ".";
            noticeColor_ = kBad;
            return;
        }
        set(at("disc"), cue);
        if (tab_ == 0) set(at("data"), "disc");
        notice_.clear();
    }

    void openDialog(bool folder, const std::string& filterName, const std::string& filter, const std::string& start,
                    std::function<void(const std::string&)> then) {
        {
            std::lock_guard g(dialog_.lock);
            if (dialog_.open) return;
            dialog_.open = true, dialog_.answered = false, dialog_.path.clear(), dialog_.then = std::move(then);
        }
        static std::string filterNameKeep, filterKeep; // SDL reads the filter while the dialog is open
        filterNameKeep = filterName, filterKeep = filter;
        static SDL_DialogFileFilter f;
        f = {filterNameKeep.c_str(), filterKeep.c_str()};
        const auto callback = [](void* user, const char* const* files, int) {
            auto* d = static_cast<Dialog*>(user);
            std::lock_guard g(d->lock);
            if (!files) SDL_Log("setup: the file dialog failed (%s)", SDL_GetError());
            else if (*files) d->path = *files;
            d->answered = true;
        };
        const char* where = start.empty() ? nullptr : start.c_str();
        if (folder) SDL_ShowOpenFolderDialog(callback, &dialog_, window_, where, false);
        else SDL_ShowOpenFileDialog(callback, &dialog_, window_, filter.empty() ? nullptr : &f, filter.empty() ? 0 : 1,
                                    where, false);
    }
    void dialogAnswer() {
        std::function<void(const std::string&)> then;
        std::string path;
        {
            std::lock_guard g(dialog_.lock);
            if (!dialog_.open || !dialog_.answered) return;
            dialog_.open = false;
            then = std::move(dialog_.then), path = dialog_.path;
        }
        if (!path.empty() && then) then(pathText(u8path(path)));
    }
    bool dialogOpen() {
        std::lock_guard g(dialog_.lock);
        return dialog_.open;
    }

    void startEdit(int i) {
        editing_ = i;
        editText_ = settings_[size_t(i)].value;
        SDL_StartTextInput(window_);
    }
    void endEdit(bool keep) {
        if (editing_ < 0) return;
        if (keep) set(settings_[size_t(editing_)], editText_);
        editing_ = -1;
        SDL_StopTextInput(window_);
    }

    void tryPlay() {
        if (!filesOk()) {
            notice_ = get("data") == "disc" ? "Choose your PS1 disc image first." : "Choose the PC version's folder first.";
            noticeColor_ = kBad;
            tab_ = 0;
            return;
        }
        play_ = true;
        done_ = true;
    }

    void accept() {
        if (focus_ == kFocusQuit) { done_ = true; return; }
        if (focus_ == kFocusPlay) { tryPlay(); return; }
        if (tab_ == 0) {
            Setting& data = at("data");
            const bool disc = focus_ == 1;
            if (!envWins(data)) set(data, disc ? "disc" : "pc");
            checkFiles();
            if (disc ? !discProblem_.empty() : !pcProblem_.empty()) browse(at(disc ? "disc" : "dat_dir"));
            return;
        }
        Setting& s = settings_[size_t(focus_)];
        switch (s.kind) {
        case Kind::Choice:
        case Kind::Number: cycle(s, 1); break;
        case Kind::Folder:
        case Kind::File: browse(s); break;
        case Kind::Text: startEdit(focus_); break;
        case Kind::Bindings: reset(s); break;
        }
    }

    void nav(Nav n) {
        notice_.clear();
        if (n == Nav::TabPrev || n == Nav::TabNext) {
            tab_ = (tab_ + (n == Nav::TabNext ? 1 : int(tabs_.size()) - 1)) % int(tabs_.size());
            focus_ = tab_ == 0 ? (get("data") == "disc" ? 1 : 0) : (visibleRows().empty() ? kFocusPlay : visibleRows()[0]);
            scroll_ = 0;
            return;
        }
        if (n == Nav::Accept) { accept(); return; }
        if (n == Nav::Back) {
            if (tab_ != 0) { tab_ = 0; focus_ = get("data") == "disc" ? 1 : 0; }
            else focus_ = kFocusQuit;
            return;
        }
        const bool bottom = focus_ == kFocusQuit || focus_ == kFocusPlay;
        if (bottom) {
            if (n == Nav::Left || n == Nav::Right) focus_ = focus_ == kFocusQuit ? kFocusPlay : kFocusQuit;
            else if (n == Nav::Up) {
                if (tab_ == 0) focus_ = get("data") == "disc" ? 1 : 0;
                else if (const auto rows = visibleRows(); !rows.empty()) focus_ = rows.back();
            }
            return;
        }
        if (tab_ == 0) {
            if (n == Nav::Left || n == Nav::Right) focus_ = 1 - focus_;
            else if (n == Nav::Down) focus_ = kFocusPlay;
            return;
        }
        const auto rows = visibleRows();
        const auto it = std::find(rows.begin(), rows.end(), focus_);
        const int pos = it == rows.end() ? 0 : int(it - rows.begin());
        Setting& s = settings_[size_t(focus_)];
        switch (n) {
        case Nav::Up: if (pos > 0) focus_ = rows[size_t(pos - 1)]; break;
        case Nav::Down: focus_ = pos + 1 < int(rows.size()) ? rows[size_t(pos + 1)] : kFocusPlay; break;
        case Nav::Left: cycle(s, -1); break;
        case Nav::Right: cycle(s, 1); break;
        case Nav::Reset: reset(s); break;
        default: break;
        }
    }

    void events() {
        dialogAnswer();
        const bool modal = dialogOpen();
        mouseMoved_ = false;
        SDL_Event e;
        while (SDL_PollEvent(&e)) {
            if (e.type == SDL_EVENT_QUIT || e.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED) done_ = true;
            if (e.type == SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED) r_.resize(e.window.data1, e.window.data2);
            if (e.type == SDL_EVENT_GAMEPAD_ADDED)
                if (SDL_Gamepad* g = SDL_OpenGamepad(e.gdevice.which)) pads_.push_back(g);
            if (modal) continue; // the file dialog has the input
            if (e.type == SDL_EVENT_MOUSE_MOTION) {
                const float d = SDL_GetWindowPixelDensity(window_);
                mouseX_ = e.motion.x * d, mouseY_ = e.motion.y * d;
                mouseMoved_ = true;
            }
            if (e.type == SDL_EVENT_MOUSE_BUTTON_DOWN && e.button.button == SDL_BUTTON_LEFT) {
                const float d = SDL_GetWindowPixelDensity(window_);
                mouseX_ = e.button.x * d, mouseY_ = e.button.y * d;
                if (editing_ >= 0) endEdit(true);
                notice_.clear();
                for (auto it = hits_.rbegin(); it != hits_.rend(); ++it)
                    if (mouseX_ >= it->x0 && mouseX_ < it->x1 && mouseY_ >= it->y0 && mouseY_ < it->y1) {
                        if (it->hover) it->hover();
                        if (it->click) it->click();
                        break;
                    }
            }
            if (e.type == SDL_EVENT_MOUSE_WHEEL) scroll_ = std::clamp(scroll_ - e.wheel.y * 44.0f, 0.0f, scrollMax_);
            if (e.type == SDL_EVENT_TEXT_INPUT && editing_ >= 0) editText_ += e.text.text;
            if (e.type == SDL_EVENT_KEY_DOWN) key(e.key.key, e.key.mod);
            if (e.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN) {
                if (editing_ >= 0) { endEdit(e.gbutton.button == SDL_GAMEPAD_BUTTON_SOUTH); continue; }
                switch (e.gbutton.button) {
                case SDL_GAMEPAD_BUTTON_DPAD_UP: nav(Nav::Up); break;
                case SDL_GAMEPAD_BUTTON_DPAD_DOWN: nav(Nav::Down); break;
                case SDL_GAMEPAD_BUTTON_DPAD_LEFT: nav(Nav::Left); break;
                case SDL_GAMEPAD_BUTTON_DPAD_RIGHT: nav(Nav::Right); break;
                case SDL_GAMEPAD_BUTTON_SOUTH: nav(Nav::Accept); break;
                case SDL_GAMEPAD_BUTTON_EAST: nav(Nav::Back); break;
                case SDL_GAMEPAD_BUTTON_WEST: nav(Nav::Reset); break;
                case SDL_GAMEPAD_BUTTON_LEFT_SHOULDER: nav(Nav::TabPrev); break;
                case SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER: nav(Nav::TabNext); break;
                case SDL_GAMEPAD_BUTTON_START: tryPlay(); break;
                default: break;
                }
            }
            if (e.type == SDL_EVENT_GAMEPAD_AXIS_MOTION && editing_ < 0) { // the left stick: one step per push
                const float v = e.gaxis.value / 32767.0f;
                auto edge = [&](float& held, Nav neg, Nav pos) {
                    if (std::abs(v) > 0.6f && std::abs(held) <= 0.6f) nav(v < 0 ? neg : pos);
                    held = v;
                };
                if (e.gaxis.axis == SDL_GAMEPAD_AXIS_LEFTY) edge(stickY_, Nav::Up, Nav::Down);
                if (e.gaxis.axis == SDL_GAMEPAD_AXIS_LEFTX) edge(stickX_, Nav::Left, Nav::Right);
            }
        }
        if (mouseMoved_ && !modal)
            for (auto it = hits_.rbegin(); it != hits_.rend(); ++it)
                if (mouseX_ >= it->x0 && mouseX_ < it->x1 && mouseY_ >= it->y0 && mouseY_ < it->y1) {
                    if (it->hover) it->hover();
                    break;
                }
    }

    void key(SDL_Keycode k, SDL_Keymod mod) {
        if (editing_ >= 0) {
            if (k == SDLK_BACKSPACE && !editText_.empty()) {
                do editText_.pop_back(); // a whole UTF-8 character
                while (!editText_.empty() && (uint8_t(editText_.back()) & 0xc0) == 0x80);
                if (!editText_.empty() && (uint8_t(editText_.back()) & 0xc0) == 0xc0) editText_.pop_back();
            }
            if (k == SDLK_RETURN || k == SDLK_KP_ENTER || k == SDLK_TAB) endEdit(true);
            if (k == SDLK_ESCAPE) endEdit(false);
            if (k == SDLK_V && (mod & SDL_KMOD_CTRL))
                if (char* clip = SDL_GetClipboardText()) { editText_ += clip; SDL_free(clip); }
            return;
        }
        switch (k) {
        case SDLK_UP: nav(Nav::Up); break;
        case SDLK_DOWN: nav(Nav::Down); break;
        case SDLK_LEFT: nav(Nav::Left); break;
        case SDLK_RIGHT: nav(Nav::Right); break;
        case SDLK_RETURN:
        case SDLK_KP_ENTER:
        case SDLK_SPACE: nav(Nav::Accept); break;
        case SDLK_ESCAPE: nav(Nav::Back); break;
        case SDLK_DELETE: nav(Nav::Reset); break;
        case SDLK_TAB: nav(mod & SDL_KMOD_SHIFT ? Nav::TabPrev : Nav::TabNext); break;
        case SDLK_Q:
        case SDLK_PAGEUP: nav(Nav::TabPrev); break;
        case SDLK_E:
        case SDLK_PAGEDOWN: nav(Nav::TabNext); break;
        case SDLK_F5: tryPlay(); break;
        default: break;
        }
    }

    // ---- drawing ----

    float s_ = 1.0f;
    Vec2 o_{};
    Vec2 P(float x, float y) const { return {o_.x + x * s_, o_.y + y * s_}; }

    void hit(float x0, float y0, float x1, float y1, std::function<void()> click, std::function<void()> hover = {}) {
        const Vec2 a = P(x0, y0), b = P(x1, y1);
        nextHits_.push_back({a.x, a.y, b.x, b.y, std::move(click), std::move(hover)});
    }
    bool hovered(float x0, float y0, float x1, float y1) const {
        const Vec2 a = P(x0, y0), b = P(x1, y1);
        return mouseX_ >= a.x && mouseX_ < b.x && mouseY_ >= a.y && mouseY_ < b.y;
    }

    void rect(float x0, float y0, float x1, float y1, float rad, Color c) { cv_.roundRect(P(x0, y0), P(x1, y1), rad * s_, c); }
    void frameRect(float x0, float y0, float x1, float y1, float rad, float edge, Color edgeCol, Color fill) {
        rect(x0, y0, x1, y1, rad, edgeCol);
        rect(x0 + edge, y0 + edge, x1 - edge, y1 - edge, std::max(0.0f, rad - edge), fill);
    }
    void txt(UiText& f, const std::string& t, float x, float y, float size, Color c) {
        f.draw(cv_, t, P(x, y).x, P(x, y).y, size * s_, c);
    }
    float tw(UiText& f, const std::string& t, float size) { return f.width(t, size * s_) / s_; }
    void txtRight(UiText& f, const std::string& t, float x, float y, float size, Color c) {
        txt(f, t, x - tw(f, t, size), y, size, c);
    }
    void txtCentre(UiText& f, const std::string& t, float cx, float y, float size, Color c) {
        txt(f, t, cx - tw(f, t, size) * 0.5f, y, size, c);
    }
    // the text cut to maxW from its start ("...rest"): a long path keeps its end
    std::string fitLeft(UiText& f, std::string t, float size, float maxW) {
        if (tw(f, t, size) <= maxW) return t;
        while (!t.empty() && tw(f, "..." + t, size) > maxW) {
            size_t n = 1;
            while (n < t.size() && (uint8_t(t[n]) & 0xc0) == 0x80) ++n;
            t.erase(0, n);
        }
        return "..." + t;
    }
    // the text cut to maxW from its end ("start...")
    std::string fitRight(UiText& f, std::string t, float size, float maxW) {
        if (tw(f, t, size) <= maxW) return t;
        while (!t.empty() && tw(f, t + "...", size) > maxW) {
            t.pop_back();
            while (!t.empty() && (uint8_t(t.back()) & 0xc0) == 0x80) t.pop_back();
            if (!t.empty() && (uint8_t(t.back()) & 0xc0) == 0xc0) t.pop_back();
        }
        return t + "...";
    }
    std::vector<std::string> wrap(UiText& f, const std::string& t, float size, float maxW) {
        std::vector<std::string> lines;
        std::string line, word;
        auto flushWord = [&] {
            if (word.empty()) return;
            const std::string tryLine = line.empty() ? word : line + " " + word;
            if (!line.empty() && tw(f, tryLine, size) > maxW) {
                lines.push_back(line);
                line = word;
            } else {
                line = tryLine;
            }
            word.clear();
        };
        for (char c : t) {
            if (c == ' ') flushWord();
            else if (c == '\n') { flushWord(); lines.push_back(line); line.clear(); }
            else word += c;
        }
        flushWord();
        if (!line.empty()) lines.push_back(line);
        return lines;
    }
    // wrapped text from y (the first baseline); returns the y after it
    float para(UiText& f, const std::string& t, float x, float y, float size, float maxW, Color c, float lead = 1.4f) {
        for (const std::string& l : wrap(f, t, size, maxW)) {
            txt(f, l, x, y, size, c);
            y += size * lead;
        }
        return y;
    }

    void check(float x, float y, float sz, Color c) { // a tick: the baseline's middle at (x, y)
        cv_.line(P(x, y - sz * 0.35f), P(x + sz * 0.35f, y), c, 2.2f * s_);
        cv_.line(P(x + sz * 0.35f, y), P(x + sz, y - sz * 0.8f), c, 2.2f * s_);
    }
    void cross(float x, float y, float sz, Color c) {
        cv_.line(P(x + sz * 0.1f, y - sz * 0.75f), P(x + sz * 0.85f, y), c, 2.2f * s_);
        cv_.line(P(x + sz * 0.85f, y - sz * 0.75f), P(x + sz * 0.1f, y), c, 2.2f * s_);
    }
    void arrow(float cx, float cy, float sz, bool right, Color c) {
        const float d = right ? 1.0f : -1.0f;
        cv_.convexFillAA(std::array<Vec2, 3>{P(cx - d * sz * 0.4f, cy - sz * 0.55f), P(cx + d * sz * 0.5f, cy),
                                             P(cx - d * sz * 0.4f, cy + sz * 0.55f)}
                             .data(),
                         3, c);
    }

    void button(const std::string& label, float x0, float y0, float x1, float y1, bool primary, bool enabled, int focusId,
                std::function<void()> click) {
        const bool focus = focus_ == focusId, over = hovered(x0, y0, x1, y1);
        const Color fill = !enabled ? kDisabled : primary ? (over || focus ? kAccent : kAccentDark)
                                                         : (over || focus ? kCardHover : kCard);
        if (focus) rect(x0 - 3, y0 - 3, x1 + 3, y1 + 3, 12, kText);
        frameRect(x0, y0, x1, y1, 10, 1.5f, primary && enabled ? kAccent : kCardEdge, fill);
        const float size = std::min(18.0f, (y1 - y0) * 0.42f);
        txtCentre(bold_, label, (x0 + x1) * 0.5f, (y0 + y1) * 0.5f + size * 0.36f, size, enabled ? kText : kFaint);
        hit(x0, y0, x1, y1, std::move(click), focusId >= 0 ? std::function<void()>([this, focusId] { focus_ = focusId; })
                                                           : std::function<void()>());
    }

    void frame() {
        int w = 0, h = 0;
        SDL_GetWindowSizeInPixels(window_, &w, &h);
        s_ = std::min(float(w) / kW, float(h) / kH);
        o_ = {(float(w) - kW * s_) * 0.5f, (float(h) - kH * s_) * 0.5f};
        cv_.begin(float(w), float(h));
        nextHits_.clear();
        cv_.rectFilledMultiColor({0, 0}, {float(w), float(h)}, kBgTop, kBgTop, kBgBottom, kBgBottom);

        header();
        tabsBar();
        if (tab_ == 0) dataPage();
        else optionsPage();
        bottomBar();
        if (dialogOpen()) {
            cv_.rectFilled({0, 0}, {float(w), float(h)}, rgba(0, 0, 0, 140));
            txtCentre(bold_, "Waiting for the file dialog...", kW * 0.5f, kH * 0.5f, 22, kText);
        }

        hits_ = std::move(nextHits_);
        regular_.flush(r_);
        bold_.flush(r_);
        od::Camera cam{};
        r_.draw(cam, nullptr, [this] { r_.renderCanvas(cv_); });
    }

    void header() {
        txt(bold_, "OpenDash", 48, 62, 34, kText);
        txt(regular_, "Setup", 48 + tw(bold_, "OpenDash", 34) + 14, 62, 22, kDim);
        txtRight(regular_, "Saved to " + pathText(od::configPath().filename()) + " next to opendash.exe", kW - 48, 56,
                 14, kFaint);
    }

    void tabsBar() {
        float x = 48;
        for (int i = 0; i < int(tabs_.size()); ++i) {
            const std::string& n = tabs_[size_t(i)].name;
            const float wdt = tw(bold_, n, 17) + 28;
            const bool on = i == tab_, over = hovered(x, 86, x + wdt, 122);
            if (on || over) rect(x, 86, x + wdt, 122, 18, on ? kRowFocus : kCard);
            txt(bold_, n, x + 14, 110, 17, on ? kText : over ? kDim : kFaint);
            if (on) cv_.rectFilled(P(x + 14, 125), P(x + wdt - 14, 128), kAccent);
            hit(x, 86, x + wdt, 122, [this, i] {
                tab_ = i;
                scroll_ = 0;
                focus_ = i == 0 ? (get("data") == "disc" ? 1 : 0) : (visibleRows().empty() ? kFocusPlay : visibleRows()[0]);
            });
            x += wdt + 6;
        }
        cv_.rectFilled(P(48, 136), P(kW - 48, 137), kCardEdge);
    }

    struct CardText {
        std::string title, tag, subtitle, need;
        std::vector<std::string> pros, cons;
    };

    void dataPage() {
        checkFiles();
        if (firstStart_ && notice_.empty())
            txt(regular_, "Choose where your copy of Mega Man Legends 2 comes from. OpenDash ships no game data.", 48,
                170, 16, kDim);
        const CardText pc{
            "PC version",
            "JAPANESE",
            "Mega Man Legends 2 for Windows (2002), installed",
            "The installed game's folder: dash2.exe and the dat and snd folders.",
            {"The original Japanese text and voice acting.",
             "The PC's recorded music, and the extended music when your install has it.",
             "The source OpenDash was built on: the most played and tested.",
             "English text and voices too, by adding the PS1 disc image (Language & sound)."},
            {"The PC version was never sold in the West and is hard to find.",
             "Without the disc image or a language pack, the text is Japanese only."}};
        const CardText disc{
            "PS1 disc",
            "ENGLISH",
            "Mega Man Legends 2, US PlayStation release (SLUS-01140)",
            "An image of your own US disc: the .cue and its raw .bin tracks.",
            {"No PC installation: the disc image is the whole game.",
             "The US release's English script and English voice acting.",
             "A disc you own is easy to dump with common tools."},
            {"No Japanese text or voices.",
             "The music is the PS1's, played by OpenDash's own synthesizer (close, not a cycle-exact PS1).",
             "Newer in OpenDash than the PC version, so less tested.",
             "Only the US disc works: not the Japanese or European ones."}};
        card(0, 48, pc, "Game folder", pathText(pcDat_.parent_path()), pcProblem_, "dat_dir");
        card(1, 652, disc, "Disc image",
             at("disc").value.empty() && envValue("OPENDASH_DISC").empty() ? std::string()
                                                                           : od::unquoted(get("disc")),
             discProblem_, "disc");
        txt(regular_,
            "Both run every language pack in the lang folder and the texture packs. Co-op players must all use the "
            "same game data.",
            48, 640, 14, kFaint);
        if (envWins(at("data")))
            txt(regular_, "OPENDASH_DATA is set in the environment: it chooses the game data, whatever is picked here.",
                48, 620, 14, kWarn);
    }

    void card(int which, float x, const CardText& c, const std::string& pathLabel, const std::string& pathValue,
              const std::string& problem, const char* pathKey) {
        const float y0 = 186, y1 = 604, x1 = x + 580;
        const bool chosen = (get("data") == "disc") == (which == 1);
        const bool focus = focus_ == which, over = hovered(x, y0, x1, y1);
        if (focus) rect(x - 4, y0 - 4, x1 + 4, y1 + 4, 20, rgba(236, 240, 248, 90));
        frameRect(x, y0, x1, y1, 16, chosen ? 2.5f : 1.5f, chosen ? kAccent : kCardEdge, over ? kCardHover : kCard);
        hit(x, y0, x1, y1, [this, which] {
            focus_ = which;
            Setting& d = at("data");
            if (!envWins(d)) set(d, which == 1 ? "disc" : "pc");
        }, [this, which] { focus_ = which; });

        // the radio, the title, the language tag
        cv_.disc(P(x + 34, y0 + 38), 11 * s_, chosen ? kAccent : kCardEdge);
        cv_.disc(P(x + 34, y0 + 38), (chosen ? 5.0f : 8.5f) * s_, chosen ? kText : kCard);
        txt(bold_, c.title, x + 56, y0 + 47, 26, kText);
        const float tagW = tw(bold_, c.tag, 12) + 20;
        rect(x1 - 24 - tagW, y0 + 24, x1 - 24, y0 + 50, 13, chosen ? kAccentDark : kCardEdge);
        txt(bold_, c.tag, x1 - 14 - tagW, y0 + 42, 12, kText);
        float y = para(regular_, c.subtitle, x + 28, y0 + 78, 15, 524, kDim);

        y += 6;
        txt(bold_, "YOU NEED", x + 28, y, 12, kFaint);
        y = para(regular_, c.need, x + 28, y + 20, 15, 524, kText);
        y += 6;
        for (const std::string& p : c.pros) {
            check(x + 28, y - 4, 13, kGood);
            y = para(regular_, p, x + 50, y, 15, 502, kText);
        }
        y += 4;
        for (const std::string& p : c.cons) {
            cross(x + 28, y - 1, 12, kBad);
            y = para(regular_, p, x + 50, y, 15, 502, kDim);
        }

        // the files: where, found or what is wrong, Browse...
        const float py = y1 - 86;
        cv_.rectFilled(P(x + 20, py - 10), P(x1 - 20, py - 9), kCardEdge);
        txt(bold_, pathLabel, x + 28, py + 14, 12, kFaint);
        txt(regular_, pathValue.empty() ? std::string("not chosen") : fitLeft(regular_, pathValue, 14, 380), x + 28,
            py + 36, 14, pathValue.empty() ? kFaint : kText);
        if (problem.empty()) {
            check(x + 28, py + 60, 13, kGood);
            txt(regular_, "Found", x + 48, py + 62, 14, kGood);
        } else {
            cross(x + 28, py + 62, 12, kBad);
            txt(regular_, fitLeft(regular_, problem, 14, 360), x + 48, py + 62, 14, kBad);
        }
        button("Browse...", x1 - 170, py + 16, x1 - 28, py + 58, false, !dialogOpen(), -1, [this, which, pathKey] {
            focus_ = which;
            browse(at(pathKey));
        });
    }

    void optionsPage() {
        const auto rows = visibleRows();
        const float top = 150, bottom = 640, rowH = 46, listX0 = 48, listX1 = 748;
        scrollMax_ = std::max(0.0f, rows.size() * rowH - (bottom - top));
        // keep the focused row in view
        for (size_t i = 0; i < rows.size(); ++i)
            if (rows[i] == focus_) {
                const float ry = i * rowH;
                if (ry < scroll_) scroll_ = ry;
                if (ry + rowH > scroll_ + (bottom - top)) scroll_ = ry + rowH - (bottom - top);
            }
        scroll_ = std::clamp(scroll_, 0.0f, scrollMax_);
        cv_.pushClip(P(listX0 - 6, top), P(listX1 + 6, bottom));
        for (size_t i = 0; i < rows.size(); ++i) {
            const float y = top + i * rowH - scroll_;
            if (y + rowH < top || y > bottom) continue;
            row(rows[i], listX0, y, listX1, y + rowH - 4);
        }
        cv_.popClip();
        if (scrollMax_ > 0) { // the scroll bar
            const float th = (bottom - top) * (bottom - top) / (rows.size() * rowH);
            const float ty = top + (bottom - top - th) * (scroll_ / scrollMax_);
            rect(listX1 + 10, ty, listX1 + 14, ty + th, 2, kCardEdge);
        }
        if (focus_ >= 0 && focus_ < int(settings_.size())) details(settings_[size_t(focus_)], 784, top, kW - 48);
    }

    std::string shownValue(const Setting& s, bool& dim) {
        dim = false;
        switch (s.kind) {
        case Kind::Choice: {
            const std::string v = effective(s);
            for (const Opt& o : s.opts)
                if (o.value == v) return o.label;
            if (v.empty()) return "none";
            return v + " (custom)";
        }
        case Kind::Number: {
            char buf[32];
            std::snprintf(buf, sizeof buf, s.format, std::strtof(effective(s).c_str(), nullptr));
            return buf;
        }
        case Kind::Folder:
        case Kind::File:
        case Kind::Text:
            if (s.value.empty()) { dim = true; return s.def ? s.def() : std::string(); }
            return s.key == "net_key" ? std::string(std::min<size_t>(s.value.size(), 12), '*') : s.value;
        case Kind::Bindings:
            return at("keys").value.empty() && at("pad").value.empty() && at("mouse").value.empty()
                       ? std::string("Defaults")
                       : std::string("Custom (from the game's options)");
        }
        return {};
    }

    void row(int i, float x0, float y0, float x1, float y1) {
        Setting& s = settings_[size_t(i)];
        const bool focus = focus_ == i, over = hovered(x0, y0, x1, y1);
        rect(x0, y0, x1, y1, 10, focus ? kRowFocus : over ? kCard : kRow);
        if (focus) cv_.rectFilled(P(x0, y0 + 8), P(x0 + 3, y1 - 8), kAccent);
        const float my = (y0 + y1) * 0.5f;
        if (!s.value.empty() && s.kind != Kind::Bindings) cv_.disc(P(x0 + 14, my), 3 * s_, kAccent); // set in the ini
        txt(regular_, s.label, x0 + 26, my + 6, 16, focus ? kText : kDim);
        if (envWins(s)) {
            const float ew = tw(bold_, "ENV", 10) + 12;
            const float ex = x0 + 34 + tw(regular_, s.label, 16);
            rect(ex, my - 9, ex + ew, my + 9, 9, rgba(120, 90, 30));
            txt(bold_, "ENV", ex + 6, my + 4, 10, kWarn);
        }
        hit(x0, y0, x1, y1, [this, i] {
            focus_ = i;
            Setting& t = settings_[size_t(i)];
            if (t.kind == Kind::Text) startEdit(i);
            else if (t.kind == Kind::Folder || t.kind == Kind::File) browse(t);
            else if (t.kind == Kind::Bindings) reset(t);
            else cycle(t, 1);
        }, [this, i] { focus_ = i; });

        const float vx0 = x0 + 330, vx1 = x1 - 14;
        bool dim = false;
        std::string v = editing_ == i ? editText_ : shownValue(s, dim);
        if (s.kind == Kind::Choice || s.kind == Kind::Number) {
            arrow(vx0 + 10, my, 10, false, focus || over ? kText : kFaint);
            arrow(vx1 - 10, my, 10, true, focus || over ? kText : kFaint);
            hit(vx0 - 4, y0, vx0 + 30, y1, [this, i] { focus_ = i; cycle(settings_[size_t(i)], -1); });
            hit(vx1 - 30, y0, vx1 + 4, y1, [this, i] { focus_ = i; cycle(settings_[size_t(i)], 1); });
            txtCentre(regular_, fitLeft(regular_, v, 15, vx1 - vx0 - 60), (vx0 + vx1) * 0.5f, my + 5.5f, 15, kText);
        } else if (s.kind == Kind::Text) {
            frameRect(vx0, y0 + 6, vx1, y1 - 6, 8, 1.5f, editing_ == i ? kAccent : kCardEdge, kBgBottom);
            const std::string shown = fitLeft(regular_, v, 15, vx1 - vx0 - 30);
            txt(regular_, shown, vx0 + 12, my + 5.5f, 15, dim && editing_ != i ? kFaint : kText);
            if (editing_ == i && (SDL_GetTicks() / 500) % 2 == 0) {
                const float cx = vx0 + 13 + tw(regular_, shown, 15);
                cv_.rectFilled(P(cx, my - 9), P(cx + 1.5f, my + 9), kText);
            }
        } else if (s.kind == Kind::Folder || s.kind == Kind::File) {
            txt(regular_, dim ? fitRight(regular_, v, 14, vx1 - vx0 - 110) : fitLeft(regular_, v, 14, vx1 - vx0 - 110), vx0,
                my + 5, 14, dim ? kFaint : kText);
            button("Browse...", vx1 - 100, y0 + 6, vx1, y1 - 6, false, !dialogOpen(), -1, [this, i] {
                focus_ = i;
                browse(settings_[size_t(i)]);
            });
        } else {
            txt(regular_, v, vx0, my + 5, 15, kText);
        }
    }

    void details(Setting& s, float x0, float y0, float x1) {
        const float wdt = x1 - x0 - 48;
        frameRect(x0, y0, x1, 640, 16, 1.5f, kCardEdge, kCard);
        float y = para(bold_, s.label, x0 + 24, y0 + 42, 22, wdt, kText, 1.3f);
        y = para(regular_, s.help, x0 + 24, y + 8, 15, wdt, kDim) + 6;
        if (s.kind == Kind::Choice) {
            const std::string cur = effective(s);
            for (const Opt& o : s.opts)
                if (o.value == cur && !o.help.empty()) {
                    txt(bold_, o.label, x0 + 24, y + 10, 15, kAccent);
                    y = para(regular_, o.help, x0 + 24, y + 32, 15, wdt, kText) + 4;
                }
        }
        y += 10;
        std::string def;
        if (s.kind == Kind::Choice) {
            const std::string dv = s.def ? s.def() : std::string();
            for (const Opt& o : s.opts)
                if (o.value == dv) def = o.label;
            if (def.empty()) def = dv.empty() ? "none" : dv;
        } else if (s.kind == Kind::Number) {
            def = s.def ? s.def() : "";
        } else if (s.kind != Kind::Bindings) {
            def = s.def ? s.def() : "";
        }
        if (!def.empty()) y = para(regular_, "Default: " + def, x0 + 24, y + 10, 14, wdt, kFaint);
        const std::string line = s.kind == Kind::Bindings ? std::string("keys=, pad=, mouse=")
                                 : s.value.empty()        ? s.key + "= (not set)"
                                                          : s.key + "=" + s.value;
        y = para(regular_, "opendash.ini: " + line, x0 + 24, y + 6, 14, wdt, kFaint);
        if (envWins(s))
            y = para(regular_, s.env + " is set in the environment and wins over this setting.", x0 + 24, y + 10, 14,
                     wdt, kWarn);
        const char* how = s.kind == Kind::Choice || s.kind == Kind::Number ? "Left / Right to change."
                          : s.kind == Kind::Text                             ? "Enter to type, Enter again to keep."
                          : s.kind == Kind::Bindings                         ? "Enter to go back to the defaults."
                                                                             : "Enter to browse.";
        txt(regular_, std::string(how) + "  Delete or (X) for the default.", x0 + 24, 620, 13, kFaint);
    }

    void bottomBar() {
        cv_.rectFilled(P(48, 656), P(kW - 48, 657), kCardEdge);
        const bool ok = filesOk();
        std::string status;
        Color col = kGood;
        if (!notice_.empty()) {
            status = notice_, col = noticeColor_;
        } else if (ok) {
            status = get("data") == "disc" ? "Ready: the PS1 disc." : "Ready: the PC version.";
        } else {
            status = get("data") == "disc" ? "Choose your US PS1 disc image (.cue)." : "Choose the PC version's folder.";
            col = kWarn;
        }
        txt(regular_, fitLeft(regular_, status, 15, 760), 48, 691, 15, col);
        txtRight(regular_, "Tab / LB RB: pages", kW - 340, 691, 13, kFaint);
        button("Quit", kW - 312, 668, kW - 196, 708, false, true, kFocusQuit, [this] { done_ = true; });
        button("Play", kW - 176, 668, kW - 48, 708, true, ok, kFocusPlay, [this] { tryPlay(); });
    }

    // ---- opendash.ini ----
    void save() {
        for (Setting& s : settings_) {
            if (s.value == s.original) continue;
            if (s.value.empty()) od::eraseConfigValue(s.key);
            else od::saveConfigValue(s.key, s.value);
        }
        od::saveConfigValue("data", get("data")); // the ini exists from now on: the next start goes to the game
        SDL_Log("setup: saved %s", pathText(od::configPath()).c_str());
    }
};

} // namespace

bool runSetup(SDL_Window* window, od::Renderer& renderer, bool firstStart) {
    Setup s(window, renderer, firstStart);
    return s.run();
}

} // namespace od::app
