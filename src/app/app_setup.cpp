#include "app/ui/prompts.hpp"
#include "app/own_world.hpp"
#include "app/app.hpp"
#include "content/late_game/end_scripts.hpp"
#include "app/music_choice.hpp"

#include <imgui.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <fstream>
#include <sstream>
#include <stdexcept>
#include <system_error>

#include "app/game_files.hpp"
#include "app/game_improvements.hpp"
#include "app/menu_vram.hpp"
#include "app/setup_screen.hpp"
#include "app/room_openness.hpp"
#include "engine/dat.hpp"
#include "engine/exe_coverage.hpp"
#include "game/vectors.hpp"
#include "engine/lang.hpp"
#include "engine/room.hpp"
#include "engine/screen_prim.hpp"
#include "engine/texture_pack.hpp"
#include "game/status_options.hpp"
#include "game/message.hpp"
#include "game/player/player_input.hpp"
#include "game/player/precise_pose.hpp"
#include "game/save_image.hpp"
#include "game/demo_playback.hpp"
#include "game/title.hpp"
#include "game/display.hpp"
#include "game/fade.hpp"
#include "game/stage_files.hpp"
#include "game/walker.hpp"
#include "render/render_logic.hpp"
#include <imgui_impl_sdl3.h>
#include "game/player/player_state.hpp"
#include "game/game_state.hpp"
#include "game/story_flags.hpp"


namespace od::app {

namespace {

// the video row's anti-aliasing choices (aa=), in its order
constexpr od::AaBackend kAaBackends[] = {od::AaBackend::Auto, od::AaBackend::None, od::AaBackend::Dlss,
                                        od::AaBackend::Fsr,  od::AaBackend::Xess, od::AaBackend::Nis,
                                        od::AaBackend::Msaa, od::AaBackend::Ssaa};
int aaIndex(od::AaBackend b) {
    const auto it = std::find(std::begin(kAaBackends), std::end(kAaBackends), b);
    return it == std::end(kAaBackends) ? 0 : int(it - std::begin(kAaBackends));
}

std::vector<StageInfo> scanStages() {
    std::vector<StageInfo> out;
    for (const auto& [stage, subs] : stageSubRooms()) out.push_back({stage, subs});
    return out;
}

} // namespace

void App::parseArgs(int argc, char** argv) {
    { // before the data source's first read of the exe (engine/exe_coverage): the flag, else OPENDASH_EXE_COVERAGE
        std::string cov;
        for (int i = 1; i + 1 < argc; ++i)
            if (std::string(argv[i]) == "--exe-coverage") cov = argv[i + 1];
        if (cov.empty())
            if (const char* e = std::getenv("OPENDASH_EXE_COVERAGE")) cov = e;
        if (!cov.empty()) od::exe_coverage::enable(cov);
    }
    for (int i = 1; i < argc; ++i) // flags without a value (the loop below only reads "--name value" pairs)
        if (std::string(argv[i]) == "--motion-selftest") motionSelfTest = true;
        else if (std::string(argv[i]) == "--resize-test") resizeTest = true;
        else if (std::string(argv[i]) == "--skip-title") skipTitle = true;
        else if (std::string(argv[i]) == "--setup") setupArg = true; // the setup screen (app/setup_screen) before the game
    for (int i = 1; i + 1 < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--stage") {
            stage = std::stoi(argv[++i], nullptr, 16);
            stageGiven = true;
        }
        else if (a == "--title-mode") titleModeArg = std::stoi(argv[++i]);
        else if (a == "--sub") sub = std::stoi(argv[++i]);
        else if (a == "--shot") shotPath = argv[++i];
        else if (a == "--aa") aaArg = argv[++i];
        else if (a == "--lang") langArg = argv[++i];
        else if (a == "--texture-dump") textureDumpArg = argv[++i];
        else if (a == "--vram-before") { // dev: "--vram-before ST53T.DAT,ST5301T.DAT" (g_vramBefore)
            std::stringstream files(argv[++i]);
            for (std::string f; std::getline(files, f, ',');) g_vramBefore.push_back(f);
        }
        else if (a == "--voice-test") voiceTestArg = argv[++i];
        else if (a == "--aa-quality") aaQualityArg = argv[++i];
        else if (a == "--vsync") vsyncArg = std::stoi(argv[++i]) != 0;
        else if (a == "--rt") rayTracingArg = std::stoi(argv[++i]) != 0;
        else if (a == "--view") {
            static const char* kViews[] = {"final", "color", "motion", "normal", "depth", "reactive"};
            const std::string v = argv[++i];
            for (int k = 0; k < 6; ++k)
                if (v == kViews[k]) debugView = k;
        }
        else if (a == "--shot-every") shotEvery = std::max(0, std::stoi(argv[++i]));
        else if (a == "--shot-from") shotFrom = std::stoull(argv[++i]);
        else if (a == "--shot-frames") shotFrames = std::max(1, std::stoi(argv[++i])); // frames before the shot
        else if (a == "--menu") forceMenu = std::stoi(argv[++i]) != 0;
        else if (a == "--tick") startTick = size_t(std::stoul(argv[++i])); // first viewer animation tick
        else if (a == "--sky2d") improvementArgs[od::port::ImprovementLine::Sky3d] = std::stoi(argv[++i]) == 0; // original 2D sky
        else if (a == "--nofog") noFog = std::stoi(argv[++i]) != 0;              // fog off (comparison)
        else if (a == "--fog") fogArg = argv[++i];                                // remaster | classic | off
        else if (a == "--weather") weatherArg = argv[++i];                        // remaster | classic
        else if (a == "--play") startPlay = std::stoi(argv[++i]) != 0;            // start in play mode
        else if (a == "--load") loadArg = argv[++i];
        else if (a == "--fps-log") fpsLog = true;
        else if (a == "--frame-log") frameLog = true;
        else if (a == "--newgame") newGameArg = std::stoi(argv[++i]);
        else if (a == "--newgame-stage" && i + 2 < argc) { // dev: "--newgame-stage 3a 0" (with --newgame D)
            newGameStageArg = std::stoi(argv[++i], nullptr, 16);
            newGameSubArg = std::stoi(argv[++i]);
        }
        else if (a == "--savegame") saveGameArg = std::stoi(argv[++i]);
        else if (a == "--audio") audioArg = std::stoi(argv[++i]) != 0;
        else if (a == "--audio-device") audioDeviceArg = std::stoi(argv[++i]) != 0;
        else if (a == "--audio-log") audioLogArg = std::stoi(argv[++i]) != 0;
        else if (a == "--orbit") startOrbit = std::stof(argv[++i]);
        else if (a == "--orbit-spin") orbitSpin = std::stof(argv[++i]);
        else if (a == "--orbit-tilt") orbitTilt = std::stof(argv[++i]); // dev: pitch rate (the camera aim evidence)
        else if (a == "--doortest") doorTestArg = std::stoi(argv[++i]);
        else if (a == "--hd-text") improvementArgs[od::port::ImprovementLine::HdText] = std::stoi(argv[++i]) != 0; // 0 = the PS1 bitmap font
        else if (a == "--hd-art") improvementArgs[od::port::ImprovementLine::HdPanels] = std::stoi(argv[++i]) != 0; // 0 = the containers' pixel art
        else if (a == "--menu-snappy") improvementArgs[od::port::ImprovementLine::ResponsiveMenu] = std::stoi(argv[++i]) != 0; // 0 = the PS1 cursor
        else if (a == "--menu-unified") improvementArgs[od::port::ImprovementLine::UnifiedMenus] = std::stoi(argv[++i]) != 0; // 0 = each menu's own pace
        // the session's co-op (app/own_world) starts by itself in a netplay session; these are test instruments for it
        else if (a == "--dev-world-alone" && i + 1 < argc) // dev: this game alone with a world process, from this save
            devWorldSave = argv[++i];
        else if (a == "--coop-guest" && i + 2 < argc) { // test instrument: a second player at this offset
            const int dx = std::stoi(argv[++i]), dz = std::stoi(argv[++i]);
            coopSetup.push_back([=](OwnWorldClient& w) { w.addGuest(dx, dz); });
        }
        else if (a == "--coop-test-level" && i + 2 < argc) { // test instrument
            const uint32_t tick = uint32_t(std::stoul(argv[++i]));
            const int8_t level = int8_t(std::stoi(argv[++i]));
            coopSetup.push_back([=](OwnWorldClient& w) { w.testLevelAt(tick, level); });
        }
        else if (a == "--coop-test-life" && i + 2 < argc) { // test instrument
            const uint32_t tick = uint32_t(std::stoul(argv[++i]));
            const int16_t life = int16_t(std::stoi(argv[++i]));
            coopSetup.push_back([=](OwnWorldClient& w) { w.testLifeAt(tick, life); });
        }
        else if (a == "--coop-test-clear-flag" && i + 1 < argc) { // test instrument
            const uint32_t flag = uint32_t(std::stoul(argv[++i], nullptr, 16));
            coopSetup.push_back([=](OwnWorldClient& w) { w.testClearFlag(flag); });
        }
        else if ((a == "--coop-test-clear-flag-at" || a == "--coop-test-set-flag-at") && i + 2 < argc) { // test instrument
            const uint32_t tick = uint32_t(std::stoul(argv[++i]));
            const uint32_t flag = uint32_t(std::stoul(argv[++i], nullptr, 16));
            const bool set = a == "--coop-test-set-flag-at";
            coopSetup.push_back([=](OwnWorldClient& w) { w.testFlagAt(tick, flag, set); });
        }
        else if (a == "--coop-gate" && i + 1 < argc) {
            const bool teleport = std::string_view(argv[++i]) == "teleport";
            coopSetup.push_back([=](OwnWorldClient& w) { w.setGateTeleport(teleport); });
        }
        else if (a == "--coop-test-force" && i + 1 < argc) { // test instrument
            const uint32_t tick = uint32_t(std::stoul(argv[++i]));
            coopSetup.push_back([=](OwnWorldClient& w) { w.testForceAt(tick); });
        }
        else if (a == "--coop-test-boss-fight") coopSetup.push_back([](OwnWorldClient& w) { w.testBossFight(); }); // test instrument
        else if (a == "--coop-test-story" && i + 1 < argc) { // test instrument
            const uint8_t story = uint8_t(std::stoi(argv[++i]));
            coopSetup.push_back([=](OwnWorldClient& w) { w.testStory(story); });
        }
        else if (a == "--coop-test-enemy-life" && i + 1 < argc) { // test instrument
            const int life = std::stoi(argv[++i]);
            coopSetup.push_back([=](OwnWorldClient& w) { w.testEnemyLife(life); });
        }
        else if (a == "--coop-stay") coopSetup.push_back([](OwnWorldClient& w) { w.stayOnJoin(); }); // test instrument
        else if (a == "--coop-test-weapon" && i + 1 < argc) { // test instrument
            const int weapon = std::stoi(argv[++i]);
            coopSetup.push_back([=](OwnWorldClient& w) { w.testWeapon(weapon); });
        }
        else if (a == "--classic") improvementArgs[od::port::ImprovementLine::ModernControls] = std::stoi(argv[++i]) == 0; // the original tank controls (scripted runs)
        else if (a == "--precise-poses") improvementArgs[od::port::ImprovementLine::SmoothAnimations] = std::stoi(argv[++i]) != 0; // 0 = the PS1 rounded poses
        else if (a == "--flag") flagArgs.push_back(uint32_t(std::stoul(argv[++i], nullptr, 0)));
        else if (a == "--clear-flag") flagClearArgs.push_back(uint32_t(std::stoul(argv[++i], nullptr, 0)));
        else if (a == "--story-save") storySaveArg = argv[++i]; // free play: story state of DASH2-NN.DAT (none = story 0)
        else if (a == "--sun" && i + 2 < argc) {
            sunAzimuth = std::stof(argv[++i]);
            sunElevation = std::stof(argv[++i]);
            improvementArgs[od::port::ImprovementLine::SunShadows] = true;
        }
        else if (a == "--sun-strength") sunStrength = std::stof(argv[++i]);
        else if (a == "--sun-strength-closed") sunStrengthClosed = std::stof(argv[++i]);
        else if (a == "--sun-softness") sunSoftness = std::stof(argv[++i]);
        else if (a == "--sun-tint") sunTint = std::stof(argv[++i]);
        else if (a == "--sun-map") sunMapSize = std::stoi(argv[++i]);
        else if (a == "--sun-map-reach") sunMapReach = std::stof(argv[++i]);
        else if (a == "--sun-disc") { // 0 = off
            sunDiscSize = std::stof(argv[++i]);
            improvementArgs[od::port::ImprovementLine::SunDisc] = sunDiscSize > 0.0f;
        }
        else if (a == "--ambient-occlusion") { // 0 = off
            occlusionStrength = std::stof(argv[++i]);
            improvementArgs[od::port::ImprovementLine::Occlusion] = occlusionStrength > 0.0f;
        }
        else if (a == "--ambient-occlusion-radius") occlusionRadius = std::stof(argv[++i]);
        else if (a == "--toon") improvementArgs[od::port::ImprovementLine::Toon] = std::stoi(argv[++i]) != 0;
        else if (a == "--toon-shade") toonShade = std::stof(argv[++i]);
        else if (a == "--toon-rim") toonRim = std::stof(argv[++i]);
        else if (a == "--toon-highlight") toonHighlight = std::stof(argv[++i]);
        else if (a == "--outline-colour") outlineOwnColour = std::stof(argv[++i]);
        else if (a == "--outline") { // 0 = off
            outlineWidth = std::stof(argv[++i]);
            improvementArgs[od::port::ImprovementLine::Outline] = outlineWidth > 0.0f;
        }
        else if (a == "--outline-scenery") outlineScenery = std::stoi(argv[++i]) != 0;
        else if (a == "--bloom") { // 0 = off
            bloomStrength = std::stof(argv[++i]);
            improvementArgs[od::port::ImprovementLine::Bloom] = bloomStrength > 0.0f;
        }
        else if (a == "--roof-study") roofStudyPath = argv[++i]; // dev: every room's openness to the sky, a CSV, and exits
        else if (a == "--model-subdivision") {
            modelSubdivisionLevel = std::clamp(std::stoi(argv[++i]), 1, 4);
            improvementArgs[od::port::ImprovementLine::RoundModels] = modelSubdivisionLevel > 1;
        }
        else if (a == "--model-subdivision-amount") modelSubdivisionAmount = std::stof(argv[++i]);
        else if (a == "--particle-lights") improvementArgs[od::port::ImprovementLine::EffectLights] = std::stoi(argv[++i]) != 0;
        else if (a == "--shot-orbit") shotOrbit = std::stof(argv[++i]); // dev: side views of effects (evidence)
        else if (a == "--shot-zoom") shotZoom = std::max(1.0f, std::stof(argv[++i])); // dev: --shot field of view / k
        else if (a == "--yaw") teleportYawArg = std::stoi(argv[++i]);
        else if (a == "--teleport" && i + 3 < argc) {
            teleportArg = true;
            for (int& v : teleportPosArg) v = std::stoi(argv[++i]);
        }
        else if (a == "--playscript") { // "<ticks> <btn+btn|->; ...", implies --play
            startPlay = true;
            parsePlayScript(argv[++i]);
        }
        else if (a == "--playscript-file") { // the same syntax from a file (';' or new lines, '#' comments)
            startPlay = true;
            std::ifstream f(argv[++i]);
            std::string text;
            for (std::string line; std::getline(f, line);) text += line.substr(0, line.find('#')) + ";";
            if (!f.eof() && text.empty()) SDL_Log("pt error: cannot read --playscript-file %s", argv[i]);
            parsePlayScript(text);
        }
        else if (a == "--savefile") saveFileArg = argv[++i]; // at the end of --playscript: save to this path
        else if (a == "--god") godArg = std::stoi(argv[++i]) != 0; // test-only: life refilled every tick
        else if (a == "--ghost-mirror") { // dev: ghost slot 0 = the local player, delayed + offset
            if (i + 3 >= argc) {
                SDL_Log("--ghost-mirror needs <delay ticks> <dx> <dz>: ignored");
                continue; // the next words are read as flags
            }
            MirrorSettings m;
            m.delayTicks = std::max(0, std::stoi(argv[++i]));
            m.dx = std::stoi(argv[++i]);
            m.dz = std::stoi(argv[++i]);
            mirrorArg = m;
        }
        else if (a == "--ghost-look") { // dev: the mirrored ghost's look (Megaman)
            if (i + 3 >= argc) {
                SDL_Log("--ghost-look needs <costume> <variant> <weapon>: ignored");
                continue; // the next words are read as flags
            }
            od::port::PlayerLook l;
            l.costume = uint8_t(std::stoi(argv[++i]));
            l.costumeVariant = uint8_t(std::stoi(argv[++i]));
            l.specialWeapon = int8_t(std::stoi(argv[++i]));
            ghostLookArg = l;
        }
        else if (a == "--net") {
            const std::string mode = argv[++i];
            if (mode == "off") netFlags.mode = NetMode::Off;
            else if (mode == "host") netFlags.mode = NetMode::Host;
            else if (mode == "join") netFlags.mode = NetMode::Join;
            else {
                SDL_Log("unknown --net mode %s (netplay off)", mode.c_str());
                netFlags.mode = NetMode::Off;
            }
        }
        else if (a == "--host") { // netplay: host a session on [port] (app/netplay, docs/netplay.md)
            netFlags.mode = NetMode::Host;
            if (i + 1 < argc && argv[i + 1][0] != '-') netFlags.port = std::stoi(argv[++i]);
        }
        else if (a == "--join" && i + 1 < argc) { // netplay: join the host at ip:port
            netFlags.mode = NetMode::Join;
            netFlags.join = argv[++i];
        }
        else if (a == "--net-name" && i + 1 < argc) netFlags.name = argv[++i];
        else if (a == "--net-key" && i + 1 < argc) netFlags.key = argv[++i];
        else if (a == "--net-sim") { // test instrument: <latency ms> <jitter ms> <loss %> on this end's datagrams
            if (i + 3 >= argc) {
                SDL_Log("--net-sim needs <latency ms> <jitter ms> <loss %%>: ignored");
                continue;
            }
            od::net::LinkSim sim;
            sim.latencyMs = std::max(0, std::stoi(argv[++i]));
            sim.jitterMs = std::max(0, std::stoi(argv[++i]));
            sim.lossPercent = std::clamp(std::stod(argv[++i]), 0.0, 100.0);
            netFlags.sim = sim;
        }
        else if (a == "--pt-speed") ptSpeed = std::max(1, std::stoi(argv[++i])); // scripted: logic ticks per frame
        else if (a == "--model-cull") g_modelsBothSides = std::stoi(argv[++i]) == 0;
        else if (a == "--cullsign") cullSign = std::stof(argv[++i]); // debug: -1 shows back faces
        else if (a == "--visible") visibleArg = true;
        else if (a == "--window-pos" && i + 2 < argc) {
            const int x = std::stoi(argv[++i]), y = std::stoi(argv[++i]);
            windowPosArg = std::pair{x, y};
        }
        else if (a == "--window" && i + 1 < argc) { // WxH: the window's size (e.g. the widescreen checks)
            if (std::sscanf(argv[++i], "%dx%d", &windowArgW, &windowArgH) != 2) windowArgW = windowArgH = 0;
        }
        else if (a == "--cam" && i + 5 < argc) {
            for (float& f : camArg) f = std::stof(argv[++i]);
            camGiven = true;
        }
    }
}

int App::init() {
    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMEPAD)) {
        SDL_Log("SDL_Init failed: %s", SDL_GetError());
        return 1;
    }
    if (const char* base = SDL_GetBasePath()) od::setConfigDir(base); // opendash.ini next to the executable
    cfg = od::loadConfig();
    // scripted / automated runs (--shot, --shot-every, --playscript, --doortest, the self-tests) render into a
    // hidden window and quit by themselves: nothing pops up, takes the focus or stays open; only plain interactive
    // launches show a window
    scripted = !shotPath.empty() || !playScript.empty() || doorTestArg >= 0 || motionSelfTest ||
                          resizeTest || !voiceTestArg.empty();
    // the safety net: a scripted run that has not ended after this many frames quits anyway
    scriptedFrameLimit = uint64_t(playScript.size()) * 4 + uint64_t(shotFrames) + 18000;
    // the player's copy of the game: the setup screen (after the window) chooses it on the first start (no
    // opendash.ini yet) or when it is not where opendash.ini says; a scripted run only checks it
    std::error_code iniError;
    const bool firstStart = !std::filesystem::exists(od::configPath(), iniError) || !gameFilesFound(cfg);
    if (scripted && !gameFilesFound(cfg)) {
        SDL_Log("game files: not found (data=%s, dat_dir=%s, exe=%s, disc=%s)", cfg.data.c_str(),
                cfg.datDir.string().c_str(), cfg.exePath.string().c_str(), cfg.disc.string().c_str());
        return 1;
    }
    // the display settings saved by the options page; --window WxH and the scripted runs: a window of that size /
    // the default. Created hidden, shown once in its mode (no window flashing at the default size first)
    video = videoFromConfig(cfg, SDL_GetPrimaryDisplay());
    if (windowArgW > 0 && windowArgH > 0) video.window = {windowArgW, windowArgH, 0};
    else if (scripted) video.window = kDefaultWindow; // not the player's saved window: the shots keep one size
    if (windowArgW > 0 || scripted) video.display = DisplayMode::Windowed;
    if (video.display != DisplayMode::Windowed) lastFullscreen = video.display;
#ifdef _WIN32
    constexpr SDL_WindowFlags kRendererWindow = 0; // D3D12 takes the HWND
#else
    constexpr SDL_WindowFlags kRendererWindow = SDL_WINDOW_VULKAN;
#endif
    window = SDL_CreateWindow("OpenDash (M1)", video.window.w, video.window.h,
                              SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIDDEN | kRendererWindow);
    video = videoApply(window, video);
    if (windowPosArg) SDL_SetWindowPosition(window, windowPosArg->first, windowPosArg->second);
    if (!scripted || visibleArg) SDL_ShowWindow(window);
    SDL_GetWindowSizeInPixels(window, &width, &height);
    renderer = od::createRenderer(window, width, height);
    if (!renderer) {
        SDL_Log("renderer init failed");
        if (!scripted) // a windowed app has no console: say why it closes (the details are in opendash.log)
            SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "OpenDash",
#ifdef _WIN32
                                     "Direct3D 12 could not start on this graphics card (Shader Model 6.0 "
                                     "required). Update the graphics driver; the details are in opendash.log next "
                                     "to opendash.exe.",
#else
                                     "Vulkan 1.3 could not start on this graphics card. Update the graphics "
                                     "driver (Mesa / the vendor's); the details are in opendash.log next to opendash.",
#endif
                                     window);
        return 1;
    }
    if (!scripted && (setupArg || firstStart)) {
        if (!runSetup(window, *renderer, firstStart)) return 0; // the player quit
        cfg = od::loadConfig(); // what the screen saved
        if (windowArgW <= 0) {
            video = videoApply(window, videoFromConfig(cfg, SDL_GetDisplayForWindow(window)));
            if (video.display != DisplayMode::Windowed) lastFullscreen = video.display;
            SDL_GetWindowSizeInPixels(window, &width, &height);
            renderer->resize(width, height);
        }
    }
    // the player has not chosen the controls yet: asked over the title
    controlsQuestion.open = !scripted && !improvementArgs.contains(od::port::ImprovementLine::ModernControls) &&
                            !od::readConfigValues().contains("modern_controls");
    if (!scripted) openPad(); // connected already: the setup screen took its event

    cam.cullSign = cullSign;
    bindMenuVramIo();
    ptView = &playerView;
    try {
        if (cfg.langDir.empty()) { // the language packs: lang/ next to the executable unless lang_dir= says otherwise
            const char* base = SDL_GetBasePath();
            cfg.langDir = std::filesystem::path(base ? base : "") / "lang";
        }
        if (!cfg.disc.empty()) // the PS1 disc image: the English pack (engine/lang_pack), the data with data=disc
            playerView.disc = std::make_shared<const od::DiscImage>(cfg.disc);
        if (cfg.data == "disc") {
            if (!playerView.disc) throw std::runtime_error("data=disc needs the disc image (disc= in opendash.ini)");
            data = std::make_unique<od::Ps1DataSource>(playerView.disc);
            SDL_Log("data: the PS1 disc %s", cfg.disc.string().c_str());
        } else {
            data = std::make_unique<od::PcDataSource>(cfg.datDir, cfg.exePath);
            od::music_choice::configure({cfg.extendedMusic, cfg.datDir.parent_path() / "musicas-originais", cfg.ps1Music,
                                         playerView.disc});
        }
        od::bindDataSource(data.get());
        setButtonStyle(cfg.buttonStyle); // the gamepad prompts' style (app/ui/prompts)
        { // the texture pack (the pages' larger images, engine/texture_pack): textures/ next to the executable unless
          // texture_pack= says otherwise; texture_dump= (or --texture-dump) the folder the pages it lacks go to
          // (relative paths are from the executable's folder)
            const char* base = SDL_GetBasePath();
            const std::filesystem::path exeDir = base ? base : "";
            std::error_code ec;
            if (cfg.texturePack.empty()) {
                if (std::filesystem::is_directory(exeDir / "textures", ec)) cfg.texturePack = exeDir / "textures";
            } else if (cfg.texturePack.is_relative()) {
                cfg.texturePack = exeDir / cfg.texturePack;
            }
            if (!textureDumpArg.empty()) cfg.textureDump = textureDumpArg;
            if (!cfg.textureDump.empty()) {
                if (cfg.textureDump.is_relative()) cfg.textureDump = exeDir / cfg.textureDump;
                od::bindPageDump(cfg.textureDump);
                SDL_Log("texture dump: %s", cfg.textureDump.string().c_str());
            }
        }
        if (!cfg.texturePack.empty()) {
            try {
                const uint64_t t0 = SDL_GetTicks();
                auto pack = std::make_shared<const od::TexturePack>(cfg.texturePack);
                SDL_Log("texture pack %s: %zu images, scale %d (%llu ms)", cfg.texturePack.string().c_str(), pack->size(),
                        pack->scale(), (unsigned long long)(SDL_GetTicks() - t0));
                od::bindTexturePack(std::move(pack));
            } catch (const std::exception& e) {
                SDL_Log("texture pack %s not used: %s", cfg.texturePack.string().c_str(), e.what());
            }
        }
        { // netplay and the ghost mirror (app/netplay): the session runs between game ticks only
            if (mirrorArg && ghostLookArg) mirrorArg->look = ghostLookArg;
            NetSettings net;
            try {
                net = resolveNetSettings(cfg, netFlags);
            } catch (const std::invalid_argument& e) {
                SDL_Log("netplay settings: %s (netplay off)", e.what());
            }
            gameDir = cfg.exePath.parent_path(); // the game's saves, for a save named by its slot
            netplay.start(NetSettings{}, mirrorArg, cfg.datDir, cfg.exePath, cfg.data == "disc" ? playerView.disc.get() : nullptr);
            if (net.mode != NetMode::Off || !devWorldSave.empty()) {
                const std::string why = sessionStart(net);
                if (!why.empty() && playerView.ownWorld) // the session did not start: say so
                    playerView.ownWorld->notice("Netplay did not start: " + why);
            }
        }
        stages = scanStages();
        for (const auto& si : stages) playerView.stageSubs.emplace_back(si.stage, si.subs);
        playerView.init(cfg);
        playerView.audioLog = audioLogArg;
        playerView.logLock = !playScript.empty();
        playerView.logSkateCam = !playScript.empty();
        playerView.audioInit(cfg, audioArg && (!scripted || audioDeviceArg)); // scripted runs: silent (no device)
        playerView.langDir = cfg.langDir;
        playerView.invertCamera = cfg.invertCamera;
        subtitles.enabled = cfg.subtitles;
        subtitles.direct = cfg.subtitlesDirect;
        setTextLanguage(od::lang::parseLanguage(langArg.empty() ? cfg.lang : langArg));
        playerView.setVoiceLanguage(od::lang::parseLanguage(
            !cfg.voiceLang.empty() ? cfg.voiceLang : langArg.empty() ? cfg.lang : langArg));
        {
            if (!weatherArg.empty()) improvementArgs[od::port::ImprovementLine::Snow] = weatherArg != "classic";
            const std::string fm = fogArg.empty() ? cfg.fog : fogArg;
            improvementArgs[od::port::ImprovementLine::Fog] = fm == "remaster";
            startImprovements();
            if (noFog || fm == "off") fogMode = od::FogMode::Off;
            fogDistance = std::clamp(cfg.fogDistance, 0.25f, 4.0f);
        }
        if (const auto c = voiceTestArg.find(':'); c != std::string::npos && playerView.mixer) {
            auto& mx = *playerView.mixer;
            const std::string file = voiceTestArg.substr(0, c);
            const uint32_t track = uint32_t(std::stoul(voiceTestArg.substr(c + 1)));
            const auto data = mx.readVoiceTrack(file, track);
            const uint32_t h = mx.createStream(data, 0);
            mx.streamVolume(h, 127);
            mx.streamPlay(h);
            mx.takePeak();
            mx.advance(1.0);
            const auto pk = mx.takePeak();
            SDL_Log("voice-test %s track %u: %zu bytes (%.4s), playing %d, peak %.3f %.3f", file.c_str(), track,
                    data.size(), data.size() >= 4 ? reinterpret_cast<const char*>(data.data()) : "", int(mx.streamPlaying(h)),
                    pk[0], pk[1]);
            mx.destroyStream(h);
        }
    } catch (const std::exception& e) {
        SDL_Log("config failed: %s", e.what());
        if (!scripted) SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "OpenDash", e.what(), window);
        return 1;
    }
    playerView.room = &current; // transitions load rooms through main's reload (game/transition room setup)
    playerView.loadRoom = [&](int st, int sb) { reload(st, sb, true); };
    reload(stage, sub);
    // saves: the game's DASH2-00..02.DAT (next to dash2.exe; only ever read) and OpenDash's own (saves/ next to
    // opendash.exe; "Salvar" writes there, in the game's format)
    savesDir = std::filesystem::path(SDL_GetBasePath() ? SDL_GetBasePath() : "") / "saves";
    photosDir = savesDir.parent_path() / "photos";
    gameDir = cfg.exePath.parent_path();
    playerView.savesDir = savesDir;
    refreshSaves();
    setStorySave(storySaveArg.empty() ? cfg.storySave : storySaveArg);
    if (!loadArg.empty()) { // --load N or path
        leaveTitle(); // the display mode / pace the title would have set
        std::filesystem::path p = loadArg;
        if (loadArg.size() <= 2 && std::isdigit(static_cast<unsigned char>(loadArg[0]))) {
            char nm[24];
            std::snprintf(nm, sizeof nm, "DASH2-%02d.DAT", std::stoi(loadArg));
            p = gameDir / nm;
        }
        loadSave(p);
        if (teleportArg && playerView.play) { // --teleport / --yaw after the load (oracle comparisons)
            od::port::Player& pl = od::port::player();
            od::port::Fixed16* const pos[3] = {&pl.pos.x, &pl.pos.y, &pl.pos.z};
            od::port::Fixed16* const prev[3] = {&pl.prevPos.x, &pl.prevPos.y, &pl.prevPos.z};
            for (int k = 0; k < 3; ++k) {
                *pos[k] = int32_t(teleportPosArg[k] * 65536);
                *prev[k] = int32_t(teleportPosArg[k] * 65536);
            }
            if (teleportYawArg >= 0) {
                pl.rotation.y = int16_t(teleportYawArg & 0xfff);
                pl.prevRotation.y = int16_t(teleportYawArg & 0xfff);
            }
            SDL_Log("teleport after load: %d %d %d yaw %d", teleportPosArg[0], teleportPosArg[1], teleportPosArg[2],
                    teleportYawArg);
        }
        playerView.orbit(startOrbit, 0.0f);
    } else if (newGameArg >= 0) {
        leaveTitle(); // the display mode / pace the title would have set
        playerView.newGameStage = uint8_t(newGameStageArg);
        playerView.newGameSub = uint8_t(newGameSubArg);
        playerView.startGame(nullptr, uint8_t(newGameArg));
        playerView.orbit(startOrbit, 0.0f);
    } else if (startPlay && titleModeArg < 0) {
        leaveTitle(); // the display mode / pace the title would have set
        playerView.doorTest = doorTestArg;
        playerView.teleport = teleportArg;
        playerView.teleportYaw = teleportYawArg;
        std::copy(std::begin(teleportPosArg), std::end(teleportPosArg), playerView.teleportPos);
        playerView.enterPlay(current);
        playerView.orbit(startOrbit, 0.0f);
    }
    applyFlags();
    // dev starts (--stage + --story-save + story flags): the game would have loaded the room for that story
    // state -- when its files differ from the ones loaded, the room is loaded again and play restarted with them
    if (startPlay && titleModeArg < 0 && loadArg.empty() && newGameArg < 0 && playerView.play &&
        !flagArgs.empty()) {
        std::string g, t;
        if (od::port::stageDatFiles(current.stage, g, t) && g != current.roomFileName) {
            try {
                RoomMesh mesh = loadRoom(current.stage, current.sub);
                seeThrough.roomLoaded(mesh.tris, mesh.semiStart[3] ? mesh.semiStart[0] : mesh.tris.size(), mesh.slices,
                                      mesh.sliceCount);
                modelClearance.roomLoaded(mesh.tris, mesh.semiStart[3] ? mesh.semiStart[0] : mesh.tris.size());
                if (!uploadRoom(*renderer, mesh)) SDL_Log("upload failed");
                current = std::move(mesh);
                playerView.enterPlay(current);
                applyFlags();
            } catch (const std::exception& e) {
                SDL_Log("story-state reload failed: %s", e.what());
            }
        }
    }
    titleScreen.mv.fontDat = "INIT.DAT";
    titleScreen.gameDir = gameDir;
    titleScreen.savesDir = savesDir;
    titleScreen.bindHost(&playerView.fadeTask);
    if (!scripted) { // the title menu's multiplayer row (a scripted run keeps the game's four rows)
        lobby.setDefaults(lobbyDefaults(cfg, netFlags));
        lobby.setHooks({[this](const NetSettings& net) {
                            std::string why = sessionStart(net);
                            if (!why.empty()) sessionStop(); // the lobby says why, and nothing of it stays
                            return why;
                        },
                        [this] { sessionStop(); },
                        [this] { return netplay.sessionActive(); }, [this] { return netplay.status(SDL_GetTicksNS()); }});
        titleScreen.host.lobby = [this](std::vector<od::port::ScreenPrim>* draw) { return lobby.frame(draw); };
        titleScreen.host.sessionOn = [this] { return netplay.sessionActive(); };
    }
    if (playerView.ok && !playerView.play && !motionSelfTest &&
        (titleModeArg >= 0 || (!skipTitle && loadArg.empty() && newGameArg < 0 && !startPlay && !stageGiven))) {
        titleScreen.start(uint8_t(std::clamp(titleModeArg, 0, 5)));
        SDL_Log("title: main task from mode %d", std::clamp(titleModeArg, 0, 5));
    }
    if (camGiven) {
        for (int c = 0; c < 3; ++c) cam.eye[c] = camArg[c];
        cam.yaw = camArg[3];
        cam.pitch = camArg[4];
    }
    renderer->setDebugView(od::DebugView(debugView));
    applySun();
    if (!roofStudyPath.empty()) writeRoofStudy();
    {
        const std::string b = aaArg.empty() ? cfg.aa : aaArg, q = aaQualityArg.empty() ? cfg.aaQuality : aaQualityArg;
        if (!od::parseAaBackend(b, aaBackend)) SDL_Log("aa: unknown backend '%s', using auto", b.c_str());
        if (!od::parseAaQuality(q, aaQuality)) SDL_Log("aa: unknown quality '%s', using native", q.c_str());
        if (motionSelfTest) aaBackend = od::AaBackend::None; // the self-test reads raw scene targets
        // scripted / headless runs (--shot, --playscript, --doortest): no upscaler at all unless --aa is given -- the
        // DLSS init (NGX) makes the NVIDIA driver start nvngx_update.exe for every process
        if (aaArg.empty() && (!shotPath.empty() || !playScript.empty() || doorTestArg >= 0)) aaBackend = od::AaBackend::None;
        renderer->setAntiAliasing(aaBackend, aaQuality);
    }
    vsync = vsyncArg >= 0 ? vsyncArg != 0 : cfg.vsync;
    renderer->setVsync(vsync);
    rayTracing = rayTracingArg >= 0 ? rayTracingArg != 0 : cfg.rayTracing;
    renderer->setRayTracing(rayTracing);
    { // the options page (game/status_options page 6: the status menu and the title's options) on OpenDash's settings
        od::port::OptionsHost& h = od::port::optionsHost();
        h.language = [&] { return int(od::lang::uiLanguage(playerView.language)); };
        h.languageCount = [] { return od::lang::kLanguageCount; };
        h.textLanguage = [&] { return int(playerView.language); };
        h.textLanguageOffered = [&](int l) { return playerView.packOffered(od::lang::Language(l)); };
        h.languageName = [](int l) { return od::lang::menuName(od::lang::Language(l)); };
        h.voiceLanguageCount = [] { return od::lang::kVoiceLanguageCount; };
        h.packsInstalled = [&] {
            for (int k = 0; k < od::lang::kLanguageCount; ++k)
                if (od::lang::packAvailable(playerView.langDir, od::lang::Language(k))) return true;
            return false;
        };
        h.subtitlesInstalled = [&](int text, int voice) {
            const auto t = od::lang::Language(text), v = od::lang::Language(voice);
            std::error_code ec;
            return std::filesystem::is_regular_file(Subtitles::fileFor(playerView.langDir, od::lang::code(t),
                                                                       od::lang::code(v), od::lang::fromJapanese(t)),
                                                    ec);
        };
        h.ownView = [&] { return !playerView.modern ? -1 : playerView.invertCamera ? 0 : 1; };
        h.setOwnView = [&](int v) {
            playerView.invertCamera = v == 0;
            od::saveConfigValue("invert_camera", v == 0 ? "1" : "0");
        };
        h.languageDescription = [&](int l) -> const char* { // assets/ui/text/<ui language>.txt langdesc.<code>
            const std::string* w = vectorUi.word(std::string("langdesc.") + od::lang::code(od::lang::Language(l)));
            return w ? w->c_str() : nullptr;
        };
        h.packPictures = [&](const char* dat) { return MenuVram::packPictures(playerView.pack.get(), dat); };
        h.readablePictures = [&](const char* dat) {
            const std::string own = od::lang::uiTextCode(playerView.language); // (the PC's are Japanese, the PS1's English)
            return hdArtArg || own == (od::dataSource().isPs1() ? "en" : "jp") || h.packPictures(dat);
        };
        h.glyphWidth = [&](uint16_t g) { return messageUi.pcAdvance(g, float(height) / 240.0f); };
        h.languagePicture = [&] { return MenuVram::languagePicture(playerView.pack.get()); };
        h.uiWord = [&](const char* key) -> const char* {
            const std::string* w = vectorUi.word(key);
            return w ? w->c_str() : nullptr;
        };
        h.setLanguage = [&](int l) {
            setTextLanguage(od::lang::Language(l));
            od::saveConfigValue("lang", od::lang::code(playerView.language));
        };
        h.voiceLanguage = [&] { return int(playerView.voiceLanguage); };
        h.setVoiceLanguage = [&](int l) {
            playerView.setVoiceLanguage(od::lang::Language(l));
            od::saveConfigValue("voice_lang", od::lang::code(playerView.voiceLanguage));
        };
        h.subtitles = [&] { return subtitles.enabled; };
        h.setSubtitles = [&](bool on) {
            subtitles.enabled = on;
            od::saveConfigValue("subtitles", on ? "1" : "0");
        };
        h.subtitleSource = [&] { return subtitles.direct ? 1 : 0; };
        h.setSubtitleSource = [&](int s) {
            subtitles.direct = s == 1;
            od::saveConfigValue("subtitles_direct", s == 1 ? "1" : "0");
        };
        h.creditsMusic = [&] { return playerView.creditsMusicUs ? 1 : 0; };
        h.setCreditsMusic = [&](int m) {
            playerView.creditsMusicUs = m == 1;
            od::saveConfigValue("credits_music", m == 1 ? "us" : "jp");
        };
        h.buttonStyle = [] { return buttonStyle(); };
        h.setButtonStyle = [](int v) {
            setButtonStyle(v);
            static const char* const kNames[kButtonStyles] = {"playstation", "xbox", "steamdeck", "switch"};
            od::saveConfigValue("button_style", kNames[buttonStyle()]);
        };
        // OpenDash (Herbert): the gallery -- the installed pictures, the Flutter's music (ST04T's, the original
        // or the extended as the Música row says) in its own slot while it is open, the title's song back after
        // the Extras' albums (assets/ui/extras/albums.txt: key|pt|en|jp)
        static std::vector<std::array<std::string, 4>> albums;
        static bool albumsRead = false;
        auto readAlbums = [] {
            if (albumsRead) return;
            albumsRead = true;
            std::ifstream f(assetsDir() / "ui" / "extras" / "albums.txt");
            for (std::string line; std::getline(f, line);) {
                std::array<std::string, 4> a;
                size_t at = 0;
                for (int k = 0; k < 4; ++k) {
                    const size_t bar = line.find('|', at);
                    a[size_t(k)] = line.substr(at, bar == std::string::npos ? std::string::npos : bar - at);
                    at = bar == std::string::npos ? line.size() : bar + 1;
                }
                if (!a[0].empty()) albums.push_back(a);
            }
        };
        auto langColumn = [&] {
            const std::string c = od::lang::uiTextCode(playerView.language);
            return c == "jp" || c == "ko" || c == "zh" ? 3 : c == "ptbr" ? 1 : 2;
        };
        // the groups (groups.txt: key|pt|en|jp) and the albums' group (albums.txt's fifth column)
        static std::vector<std::array<std::string, 4>> groups;
        static bool groupsRead = false;
        auto readGroups = [] {
            if (groupsRead) return;
            groupsRead = true;
            std::ifstream f(assetsDir() / "ui" / "extras" / "groups.txt");
            for (std::string line; std::getline(f, line);) {
                std::array<std::string, 4> a;
                size_t at = 0;
                for (int k = 0; k < 4; ++k) {
                    const size_t bar = line.find('|', at);
                    a[size_t(k)] = line.substr(at, bar == std::string::npos ? std::string::npos : bar - at);
                    at = bar == std::string::npos ? line.size() : bar + 1;
                }
                if (!a[0].empty()) groups.push_back(a);
            }
        };
        static std::vector<std::string> albumGroups; // (albums.txt's fifth column, by album)
        h.groupCount = [readGroups] {
            readGroups();
            return int(groups.size());
        };
        h.groupTitle = [readGroups, langColumn](int g) -> const char* {
            readGroups();
            return g >= 0 && g < int(groups.size()) ? groups[size_t(g)][size_t(langColumn())].c_str() : "";
        };
        h.albumGroup = [readGroups, readAlbums](int k) {
            readGroups();
            readAlbums();
            if (albumGroups.empty()) { // the fifth column of albums.txt
                std::ifstream f(assetsDir() / "ui" / "extras" / "albums.txt");
                for (std::string line; std::getline(f, line);) {
                    const size_t bar = line.rfind('|');
                    if (!line.empty()) albumGroups.push_back(std::count(line.begin(), line.end(), '|') >= 4 ? line.substr(bar + 1) : "");
                }
            }
            if (k < 0 || k >= int(albumGroups.size())) return -1;
            for (size_t g = 0; g < groups.size(); ++g)
                if (groups[g][0] == albumGroups[size_t(k)]) return int(g);
            return -1;
        };
        // the Extras' music: the Flutter's arranged song (dat_dir's own ST04T, the extended one) in slot 3; off: the
        // title's song again
        h.creditsStart = [] { od::port::creditsViewStart(); };
        h.creditsTick = [](bool skip) { return od::port::creditsViewTick(skip); };
        h.extrasMusic = [](bool on) {
            static std::unique_ptr<od::GameFile> file, chosen;
            od::port::stopMusicChannel(0);
            od::port::unloadMp3Slot(3);
            if (!on) {
                file.reset();
                chosen.reset();
                od::port::soundPlayMusicIfIdle(0);
                return;
            }
            try {
                file = std::make_unique<od::GameFile>(od::dataSource().gameFile("ST04T.DAT"));
                chosen = std::make_unique<od::GameFile>();
                const bool ps1 = od::music_choice::ps1(); // (the extended one else, whatever extended_music says)
                for (const od::FilePart& part :
                     (ps1 ? od::music_choice::musicOf("ST04T.DAT", *file, *chosen) : *file).parts)
                    if (part.kind == od::FilePart::Kind::Mp3Music || part.kind == od::FilePart::Kind::Ps1Music) {
                        od::port::loadMp3Slot(std::span<const uint8_t>(part.bytes), 3, part.arg);
                        od::port::musicChannelStart(0, 3);
                        break;
                    }
            } catch (const std::exception& e) {
                SDL_Log("extras: ST04T.DAT: %s", e.what());
            }
        };
        // the title's fifth row, Extras (game/title): the options page opened straight on its Extras list
        titleScreen.host.extras = [] { return true; };
        titleScreen.host.openExtras = [] { od::port::optionsOpenExtras(); };
        // the title's last row, Quit: the app's normal close (as the window's close button)
        titleScreen.host.quit = [] {
            SDL_Event e{};
            e.type = SDL_EVENT_QUIT;
            SDL_PushEvent(&e);
        };
        h.albumCount = [readAlbums] {
            readAlbums();
            return int(albums.size());
        };
        h.albumTitle = [readAlbums, langColumn](int k) -> const char* {
            readAlbums();
            return k >= 0 && k < int(albums.size()) ? albums[size_t(k)][size_t(langColumn())].c_str() : "";
        };
        h.galleryAlbum = [&, readAlbums](int k) {
            readAlbums();
            playerView.album.clear();
            if (k < 0 || k >= int(albums.size())) return;
            const auto dir = assetsDir() / "ui" / "extras" / albums[size_t(k)][0];
            std::ifstream f(dir / "list.txt");
            for (std::string line; std::getline(f, line);) {
                PlayerView::AlbumPicture p;
                size_t at = 0;
                for (int c = 0; c < 4; ++c) {
                    const size_t bar = line.find('|', at);
                    const std::string v = line.substr(at, bar == std::string::npos ? std::string::npos : bar - at);
                    at = bar == std::string::npos ? line.size() : bar + 1;
                    if (c == 0) p.file = dir / v;
                    else p.caption[c - 1] = v;
                }
                if (!p.file.filename().empty()) playerView.album.push_back(std::move(p));
            }
        };
        h.galleryCount = [&] { return int(playerView.album.size()); };
        // the sound test (assets/ui/extras/soundtest.txt: file|part|pt|en|jp): a song of a .DAT (its music part, the
        // original or the extended as the Música row says) in slot 3, the title's song back after
        static std::vector<std::array<std::string, 5>> songs;
        static bool songsRead = false;
        auto readSongs = [] {
            if (songsRead) return;
            songsRead = true;
            std::ifstream f(assetsDir() / "ui" / "extras" / "soundtest.txt");
            for (std::string line; std::getline(f, line);) {
                std::array<std::string, 5> a;
                size_t at = 0;
                for (int k = 0; k < 5; ++k) {
                    const size_t bar = line.find('|', at);
                    a[size_t(k)] = line.substr(at, bar == std::string::npos ? std::string::npos : bar - at);
                    at = bar == std::string::npos ? line.size() : bar + 1;
                }
                if (!a[0].empty()) songs.push_back(a);
            }
        };
        h.soundTestCount = [readSongs] {
            readSongs();
            return int(songs.size());
        };
        h.soundTestTitle = [&, readSongs](int k) -> const char* {
            readSongs();
            const std::string c = od::lang::uiTextCode(playerView.language);
            const size_t col = c == "ptbr" ? 2 : 3; // (the overlay draws Latin text: English for the others)
            return k >= 0 && k < int(songs.size()) ? songs[size_t(k)][col].c_str() : "";
        };
        h.soundTestPlay = [readSongs](int k) {
            static std::unique_ptr<od::GameFile> file, original;
            od::port::stopMusicChannel(0);
            od::port::unloadMp3Slot(3);
            if (k < 0) { // stopped (the Extras' music comes back from the options' side)
                file.reset();
                original.reset();
                return;
            }
            readSongs();
            if (k < 0 || k >= int(songs.size())) return;
            const auto& s = songs[size_t(k)];
            try {
                file = std::make_unique<od::GameFile>(od::dataSource().gameFile(s[0]));
                original = std::make_unique<od::GameFile>();
                int part = 0;
                const int want = std::atoi(s[1].c_str());
                for (const od::FilePart& p : od::music_choice::musicOf(s[0], *file, *original).parts)
                    if (p.kind == od::FilePart::Kind::Mp3Music || p.kind == od::FilePart::Kind::Ps1Music) {
                        if (part++ != want) continue;
                        od::port::loadMp3Slot(std::span<const uint8_t>(p.bytes), 3, p.arg);
                        od::port::musicChannelStart(0, 3);
                        break;
                    }
            } catch (const std::exception& e) {
                SDL_Log("sound test: %s: %s", s[0].c_str(), e.what());
            }
        };
        h.galleryShow = [&](int k) { playerView.galleryIndex = k; };
        h.galleryOpen = [&](bool open) {
            if (!open) playerView.galleryIndex = -1; // (the music is the Extras', extrasMusic)
        };
        h.textSize = [&] { return playerView.textSize; };
        (void)langColumn;
        h.setTextSize = [&](int v) {
            playerView.textSize = std::clamp(v, 0, 2);
            static const char* const kNames[3] = {"grande", "medio", "pequeno"};
            od::saveConfigValue("text_size", kNames[playerView.textSize]);
        };
        // the music row (app/music_choice): only with the originals' folder, and not over the PS1 disc's music
        if (od::music_choice::available() && !od::music_choice::ps1()) {
            h.music = [] { return od::music_choice::extended() ? 1 : 0; };
            h.setMusic = [](int m) {
                od::music_choice::setExtended(m == 1);
                od::saveConfigValue("extended_music", m == 1 ? "1" : "0");
            };
        }
        // the improvements' row (app/app_improvements): each line's switch
        h.improvement = [&](od::port::ImprovementLine line) { return improvementOn(line); };
        h.improvementOffered = [&](od::port::ImprovementLine line) { return improvementOffered(line); };
        h.setImprovement = [&](od::port::ImprovementLine line, bool on) { setImprovement(line, on); };
        h.rumble = [&] {
            if (!pad) return false;
            return SDL_GetBooleanProperty(SDL_GetGamepadProperties(pad), SDL_PROP_GAMEPAD_CAP_RUMBLE_BOOLEAN, false);
        };
        h.padPressed = [&] {
            for (int n = 1; n <= 12; ++n) // 11 / 12: L3 / R3 (OpenDash)
                if (padButtonDown(pad, n)) return n;
            return 0;
        };
        h.keyPressed = [] { // FUN_0040a090: the lowest DirectInput code down with a name
            const bool* k = SDL_GetKeyboardState(nullptr);
            int best = 0;
            for (const auto& [dik, sc] : kDikKeys)
                if (k[sc] && (best == 0 || dik < best)) best = dik;
            return best;
        };
        h.mousePressed = [] {
            const SDL_MouseButtonFlags b = SDL_GetMouseState(nullptr, nullptr);
            if (b & SDL_BUTTON_LMASK) return 1;
            if (b & SDL_BUTTON_RMASK) return 2;
            return 0;
        };
        h.bindingsChanged = [&] {
            od::saveConfigValue("keys", bindingsText(od::port::inputBindings().keys));
            od::saveConfigValue("pad", bindingsText(od::port::inputBindings().pad));
            od::saveConfigValue("mouse", bindingsText(od::port::inputBindings().mouse));
        };
        // the video row: OpenDash's anti-aliasing (aa=), the resolution and the display mode (app/video_mode)
        h.aaCount = [] { return int(std::size(kAaBackends)); };
        h.aaName = [](int i) { return std::string(od::aaBackendName(kAaBackends[size_t(std::clamp(i, 0, int(std::size(kAaBackends)) - 1))])); };
        h.video = [&] { return currentVideo(); };
        h.videoModes = [&](DisplayMode mode) { return videoModes(window, mode); };
        h.videoApply = [&](const Video& v) { setVideo(v); };
        h.returnToTitle = [&] { // as the held start + select does (afterFrame): the title resumes after the fade
            od::port::softReset(playerView.fadeTask);
            softReset = true;
        };
        h.fade = [&](uint32_t type, uint8_t param) { od::port::fadeStart(playerView.fadeTask, type, param); };
        // the bindings saved by the key configuration (the exe's config load 0x54a824 after the defaults)
        bindingsLoad(od::port::inputBindings().keys, cfg.keys);
        bindingsLoad(od::port::inputBindings().pad, cfg.pad);
        bindingsLoad(od::port::inputBindings().mouse, cfg.mouse)
;
    }
    if (motionSelfTest) { // static scene, camera moved 40 units sideways and turned 0.05 rad
        od::Camera b = cam;
        b.eye[0] += 40.0f;
        b.yaw += 0.05f;
        float err = 0.0f, still = 0.0f;
        const bool ran = renderer->motionSelfTest(cam, b, err, still);
        const bool ok = ran && err <= 0.5f && still <= 0.01f;
        SDL_Log("motion selftest: %s, max err %.4f px, static max %.4f px", ok ? "ok" : "FAILED", err, still);
        renderer.reset();
        SDL_DestroyWindow(window);
        SDL_Quit();
        return ok ? 0 : 1;
    }

    // Dear ImGui: stage / sub-room browser (F1) -- a development tool, not part of the original game
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGui::GetIO().IniFilename = nullptr; // no imgui.ini next to the exe
    ImGui::StyleColorsDark();
    ImGui_ImplSDL3_InitForOther(window); // the renderer backend is ours (imgui_nvrhi)
    renderer->imguiInit();
    showMenu = (shotPath.empty() && !titleScreen.active) || forceMenu;
    playerView.afterPad = [&] { titleScreen.demoShown = od::port::demoPadFrame(); };
    playerView.gameOver = [&] {
        if (od::port::gameOverModeFrame(playerView.fadeTask)) softReset = true;
    };
    playerView.afterFrame = [&] {
        if (od::port::softResetFrame(playerView.fadeTask)) softReset = true;
    };
    animTick = startTick;
    browseStage = stage;

    last = SDL_GetTicksNS();
    titleAt = last;
    return -1;
}

void App::reload(int newStage, int newSub, bool transition) {
    // a new room from the browser (F1, PgUp / PgDn, [ ]): out of play first -- the character's state kept for the
    // next F2 (leavePlay) before the room load writes over the game's memory
    if (!transition) {
        playerView.leavePlay();
        playerView.audioSilence();
    }
    try {
        const uint64_t loadAt = SDL_GetTicksNS();
        RoomMesh mesh = loadRoom(newStage, newSub);
        const uint64_t loadedAt = SDL_GetTicksNS();
        seeThrough.roomLoaded(mesh.tris, mesh.semiStart[3] ? mesh.semiStart[0] : mesh.tris.size(), mesh.slices,
                              mesh.sliceCount);
        modelClearance.roomLoaded(mesh.tris, mesh.semiStart[3] ? mesh.semiStart[0] : mesh.tris.size());
        const uint64_t uploadAt = SDL_GetTicksNS();
        if (!uploadRoom(*renderer, mesh)) SDL_Log("upload failed");
        SDL_Log("room load: files and pages %.0f ms, see-through and clearance %.0f ms, upload %.0f ms",
                double(loadedAt - loadAt) * 1e-6, double(uploadAt - loadedAt) * 1e-6, double(SDL_GetTicksNS() - uploadAt) * 1e-6);
        {
            std::vector<od::DynamicObject> dyn;
            dyn.push_back({od::objectId(od::kKindPlayer, 0), playerView.build(mesh)});
            renderer->uploadDynamic(dyn);
            dynPrev = dynCur = dyn; // frames before the next tick must not redraw the old room's actors
        }
        playerView.snap = true; // object ids restart in the new room: no blending with the old one
        renderer->resetHistory();
        if (mesh.bgCleared) renderer->setClearColor(0.0f, 0.0f, 0.0f); // SetSkyGradient(0): isbg, black
        else renderer->setClearColor(mesh.clear[0], mesh.clear[1], mesh.clear[2]);
        renderer->setFog(fogFor(mesh, fogMode, fogDistance));
        const float ext = std::max(mesh.hi[0] - mesh.lo[0], mesh.hi[2] - mesh.lo[2]);
        cam.eye[0] = (mesh.lo[0] + mesh.hi[0]) * 0.5f;
        cam.eye[1] = mesh.hi[1] + ext * 0.25f;
        cam.eye[2] = mesh.lo[2] - ext * 0.1f;
        cam.yaw = 0.0f;
        cam.pitch = -0.5f;
        stage = newStage;
        sub = newSub;
        mesh.camTris.clear(); // opaque surfaces stay on the CPU for the orbit camera's wall test
        for (size_t i = 0; i < std::min<size_t>(mesh.semiStart[0], mesh.tris.size()); ++i)
            mesh.camTris.push_back({mesh.tris[i].pos[0], mesh.tris[i].pos[1], mesh.tris[i].pos[2]});
        mesh.tris.clear();   // uploaded; keep only bounds and counters
        mesh.slices.clear();
        current = std::move(mesh);
        loadError.clear();
    } catch (const std::exception& e) {
        loadError = e.what();
        SDL_Log("load ST%02X sub %d failed: %s (set OPENDASH_DAT_DIR / OPENDASH_EXE or opendash.ini)",
                newStage, newSub, e.what());
    }
}

void App::refreshSaves() {
    saveList.clear();
    auto add = [&](const std::filesystem::path& p, bool own) {
        std::error_code ec;
        if (!std::filesystem::is_regular_file(p, ec)) return;
        SaveEntry e{p, {}, own};
        try {
            const auto b = od::readFile(p);
            e.valid = b.size() == od::port::kSaveSize && !od::port::saveChecksumBad(b);
            char buf[160];
            if (e.valid) {
                const uint32_t t = od::rd32(b.data() + 0x138); // play time, frames (60 / s)
                e.records = od::rd16(b.data() + 0x134);
                std::snprintf(buf, sizeof buf, "%s %s  ST%02X/%d  HP %d/%d  %u:%02u:%02u", own ? "opendash" : "jogo",
                              p.filename().string().c_str(), b[0x128], b[0x129], od::rd16(b.data() + 0x290),
                              od::rd16(b.data() + 0x292), t / 216000, t / 3600 % 60, t / 60 % 60);
            } else {
                std::snprintf(buf, sizeof buf, "%s %s  (invalido)", own ? "opendash" : "jogo",
                              p.filename().string().c_str());
            }
            e.label = buf;
        } catch (const std::exception&) {
            e.label = p.filename().string() + " (erro de leitura)";
        }
        saveList.push_back(std::move(e));
    };
    for (int n = 0; n < 3; ++n) {
        char nm[24];
        std::snprintf(nm, sizeof nm, "DASH2-%02d.DAT", n);
        add(gameDir / nm, false);
    }
    std::error_code ec;
    if (std::filesystem::is_directory(savesDir, ec))
        for (const auto& de : std::filesystem::directory_iterator(savesDir, ec))
            if (de.path().extension() == ".DAT") add(de.path(), true);
}

void App::setStorySave(const std::string& spec) {
    playerView.storySave.clear();
    playerView.sessionSave.clear(); // a story save chosen: F2 uses it, not the last session
    storySavePath.clear();
    storySaveLabel = "nenhum (historia 0)";
    std::string sp = spec;
    bool fallback = false;
    if (sp.empty()) {
        sp = "0";
        fallback = true; // the default: only when that save exists
    }
    if (sp == "none" || sp == "nenhum" || sp == "-1") return;
    std::filesystem::path p = sp;
    if (sp.size() <= 2 && std::all_of(sp.begin(), sp.end(), [](char c) { return c >= '0' && c <= '9'; })) {
        char nm[24];
        std::snprintf(nm, sizeof nm, "DASH2-%02d.DAT", std::stoi(sp));
        p = gameDir / nm;
    }
    std::error_code ec;
    if (!std::filesystem::is_regular_file(p, ec)) {
        if (!fallback) SDL_Log("story save %s: not found (story 0)", p.string().c_str());
        return;
    }
    try {
        auto b = od::readFile(p); // read only
        if (b.size() != od::port::kSaveSize || od::port::saveChecksumBad(b))
            throw std::runtime_error("bad size / checksum");
        char buf[96];
        std::snprintf(buf, sizeof buf, "%s (historia %u)", p.filename().string().c_str(), unsigned(b[0x12c]));
        storySaveLabel = buf;
        storySavePath = p;
        playerView.storySave = std::move(b);
        SDL_Log("free play story: %s", p.string().c_str());
    } catch (const std::exception& e) {
        SDL_Log("story save %s: %s (story 0)", p.string().c_str(), e.what());
    }
}

std::filesystem::path App::resolveSavePath(const std::string& name) const {
    if (name.empty()) return {};
    std::filesystem::path file = name;
    if (name.size() <= 2 && std::all_of(name.begin(), name.end(), [](char c) { return c >= '0' && c <= '9'; })) {
        char nm[24];
        std::snprintf(nm, sizeof nm, "DASH2-%02d.DAT", std::stoi(name));
        file = nm;
    }
    std::error_code ec;
    const std::filesystem::path exeDir = SDL_GetBasePath() ? SDL_GetBasePath() : "";
    for (const std::filesystem::path& p : {file, exeDir / "saves" / file, gameDir / file})
        if (!p.empty() && std::filesystem::is_regular_file(p, ec)) return std::filesystem::absolute(p, ec);
    SDL_Log("save %s: not found (as given, in saves/, next to dash2.exe)", name.c_str());
    return {};
}

void App::loadSave(const std::filesystem::path& p) {
    try {
        const auto b = od::readFile(p); // read-only
        if (playerView.startGame(&b, 0)) playerView.saveMessage = "carregado: " + p.filename().string();
    } catch (const std::exception& e) {
        playerView.playError = e.what();
    }
}

void App::applyFlags() {
    for (const uint32_t f : flagArgs) // --flag (FUN_00510e10)
        if (playerView.play && (f >> 3) < od::port::kStoryFlagBytes + od::port::kExtraFlagBytes) {
            od::port::setStoryFlag(f);
            if (playerView.ownWorld) playerView.ownWorld->startFlag(f, true, od::port::gameState().stage);
            SDL_Log("flag 0x%x set", f);
        }
    for (const uint32_t f : flagClearArgs) // --clear-flag (dev: start with a door unlocked)
        if (playerView.play && (f >> 3) < od::port::kStoryFlagBytes + od::port::kExtraFlagBytes) {
            od::port::clearStoryFlag(f);
            if (playerView.ownWorld) playerView.ownWorld->startFlag(f, false, od::port::gameState().stage);
            SDL_Log("flag 0x%x cleared", f);
        }
}

std::string App::sessionStart(const NetSettings& net) {
    // a netplay session is co-op: the host's game runs the session's worlds (from the game it starts), a client follows
    // the host's state and room
    sessionStop();
#ifdef _WIN32
    constexpr const char* kSelf = "opendash.exe";
#else
    constexpr const char* kSelf = "opendash";
#endif
    const std::filesystem::path self = std::filesystem::path(SDL_GetBasePath() ? SDL_GetBasePath() : "") / kSelf;
    playerView.ownWorld = std::make_shared<OwnWorldClient>(self, resolveSavePath(devWorldSave));
    for (const auto& f : coopSetup) f(*playerView.ownWorld);
    netplay.setWorldMode(true);
    netplay.startSession(net, cfg.datDir, cfg.exePath, cfg.data == "disc" ? playerView.disc.get() : nullptr);
    playerView.ownWorld->useSession(netplay.session(), net.mode == NetMode::Host);
    if (net.mode != NetMode::Off && !netplay.session()) return netplay.error().empty() ? "the session did not start" : netplay.error();
    return "";
}

void App::sessionStop() {
    if (playerView.ownWorld) playerView.ownWorld->sessionEnds();
    netplay.stop();
    playerView.ownWorld.reset();
    netplay.setWorldMode(false);
}

void App::leaveTitle() {
    if (titleScreen.active || titleScreen.inGame) {
        titleScreen.active = false;
        titleScreen.inGame = false;
        titleScreen.tasks = {};
        playerView.audioSilence();
    }
    // also with no title running (the command line's --load / --newgame / --play): the boot's pace byte is 0, which
    // the pacer runs as 1 (60 / s) and which never advances the soft reset's hold counter (FUN_005410b0)
    od::port::display().mode = 0;
    od::port::display().maskTicks = 1;
    od::port::display().pace = 2;
}

Video App::currentVideo() {
    Video v = video;
    v.aa = aaIndex(aaBackend);
    if (v.display == DisplayMode::Windowed) v.window = windowPixels(window); // resized by hand
    return v;
}

void App::setVideo(const Video& v) {
    const Video cur = currentVideo();
    if (v.display != cur.display || v.window != cur.window || v.exclusive != cur.exclusive) {
        video = videoApply(window, v);
        if (video.display != DisplayMode::Windowed) lastFullscreen = video.display;
        if (!scripted) videoSave(video);
    }
    if (v.aa != cur.aa) {
        aaBackend = kAaBackends[size_t(std::clamp(v.aa, 0, int(std::size(kAaBackends)) - 1))];
        renderer->setAntiAliasing(aaBackend, aaQuality); // an upscaler the GPU lacks falls back as aa= does
        if (!scripted) od::saveConfigValue("aa", od::aaBackendName(aaBackend));
    }
}

void App::writeRoofStudy() {
    std::ofstream csv(roofStudyPath);
    csv << "stage,sub,shift,samples,covered,sun_reach,walled,gap,sky_layers,sky_bands,bg_cleared,d3d_fog,depth_cue,clear_r,clear_g,clear_b,no_sky,luminance,clipped,vertex_shade\n";
    for (const StageInfo& si : stages)
        for (int s = 0; s < si.subs; ++s) {
            try {
                const RoomMesh mesh = loadRoom(si.stage, s);
                const RoomOpenness o = measureRoomOpenness(mesh);
                int layers = 0;
                for (const SkyLayer& l : mesh.sky) layers += (l.flags & 2) ? 1 : 0;
                char id[8];
                std::snprintf(id, sizeof id, "%02X", unsigned(si.stage));
                csv << id << ',' << s << ',' << mesh.shift << ',' << o.samples << ',' << o.covered << ',' << o.sunReach << ','
                    << o.walled << ',' << o.gap << ',' << layers << ',' << mesh.skyGrad.size() << ',' << mesh.bgCleared << ','
                    << mesh.d3dFog << ',' << mesh.depthCue << ',' << mesh.clear[0] << ',' << mesh.clear[1] << ',' << mesh.clear[2] << ','
                    << roomHasNoSky(mesh) << ',' << o.luminance << ',' << o.clipped << ',' << o.vertexShade << '\n';
            } catch (const std::exception& e) {
                SDL_Log("roof study: ST%02X sub %d: %s", si.stage, s, e.what());
            }
        }
    running = false;
}

void App::applySun() {
    od::SunLight sun;
    sun.enabled = sunOn;
    const float az = sunAzimuth * 3.14159265f / 180.0f, el = sunElevation * 3.14159265f / 180.0f;
    sun.dir[0] = std::cos(el) * std::sin(az);
    sun.dir[1] = std::sin(el);
    sun.dir[2] = std::cos(el) * std::cos(az);
    sun.sheltered = roomHasNoSky(current);
    sun.strength = sun.sheltered ? sunStrengthClosed : sunStrength;
    sun.softness = sunSoftness;
    sun.tint = sunTint;
    sun.disc = sunDiscOn ? sunDiscSize : 0.0f;
    sun.mapSize = sunMapSize;
    sun.mapReach = sunMapReach * float(1 << current.shift);
    renderer->setSun(sun);
}

void App::stepStage(int dir) { // PageUp/PageDown: neighbour stage, sub-room 0
    for (size_t i = 0; i < stages.size(); ++i)
        if (stages[i].stage == stage) {
            const size_t j = (i + stages.size() + size_t(dir > 0 ? 1 : stages.size() - 1)) % stages.size();
            reload(stages[j].stage, 0);
            return;
        }
    if (!stages.empty()) reload(stages[0].stage, 0);
}

int App::subCount(int st) {
    for (const auto& si : stages)
        if (si.stage == st) return si.subs;
    return 1;
}

void App::titleStep(uint16_t ps1) {
    for (; paceFrames > 0 && titleScreen.active; --paceFrames) { // the frames it runs are not the game loop's
        od::port::padUpdate(od::port::pad0(), ps1, 0x80, 0x80);
        std::vector<od::port::ScreenPrim> prims;
        od::port::padVibrationTick(); // 0x54a4cd: the pad vibration's tick (FUN_0055cc40)
        ++od::port::gameState().frame; // 0x54a4dc: the frame counter (u16), before the task's frame
        try {
            g_menuVram = &titleScreen.mv; // the options page's VRAM writes (game/status_screen)
            od::port::setTitlePs1Layout(titleScreen.mv.titlePs1);
            od::port::titleTaskFrame(titleScreen.tasks, titleScreen.host, &prims);
            od::port::messageTick();
        } catch (const std::exception& e) {
            SDL_Log("title: %s -- back to the stage viewer", e.what());
            titleScreen.error = e.what();
            titleScreen.active = false;
            return;
        }
        titleScreen.prims = std::move(prims);
        titleScreen.processDats();
        od::port::fadeTick(playerView.fadeTask);
        od::port::displayMaskTick();
        od::port::display().drawBuffer ^= 1u;
        playerView.audioTick();
        ++titleScreen.frames;
        if (!titleScreen.tasks.switched) continue;
        od::port::titleTaskCommit(titleScreen.tasks);
        if (titleScreen.tasks.running != od::port::TaskEntry::GameLoop) continue;
        titleScreen.active = false;
        titleScreen.inGame = true;
        titleScreen.gameMode = od::port::mainTask().modeAndStep();
        const od::port::GameState& game = od::port::gameState();
        SDL_Log("title: game loop: ST%02X sub %d, load flag %d, entry %d, story %d, difficulty %d", int(game.stage),
                int(game.room), int(game.loadSave), int(game.entryMode), int(game.story),
                int(game.difficulty));
        if (playerView.startGameFromState()) {
            titleScreen.startDemo(); // FUN_00542460 at the stage load (0xa6d18e == 2: the demo)
        } else {
            SDL_Log("title: the game loop could not start (%s) -- back to the title", playerView.playError.c_str());
            (void)0;
            titleScreen.inGame = false;
            titleScreen.active = true;
            titleScreen.tasks = {};
            od::port::mainTask().enterMode(od::port::MainMode::ToTitle);
        }
        --paceFrames; // this frame was the title task's
        return;
    }
}

void App::titleResume() {
    if (softReset) {
        softReset = false;
        titleScreen.inGame = true;
    }
    if (!titleScreen.inGame || od::port::mainTask().modeAndStep() == titleScreen.gameMode) return;
    titleScreen.demoShown = false;
    playerView.sessionSave.clear(); // the title: the next game is the one it starts / loads
    SDL_Log("title: back to the main task, mode %d", int(od::port::mainTask().mode));
    playerView.audioSilence();
    playerView.play = false;
    titleScreen.inGame = false;
    titleScreen.active = true;
    titleScreen.tasks = {};
    od::port::mainTask().step = 0;
}

} // namespace od::app
