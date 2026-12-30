// The OpenDash host: the window, the renderer, the stage viewer, the play session (PlayerView), the title flow and
// the scripted runs. main() runs App::run: parseArgs, init, then frame() until the window closes (or a scripted run
// ends), then shutdown.
//   app/main.cpp          main, run, the frame (events, clock, the fixed-step loop), shutdown
//   app/app_setup.cpp     the command line, init (window, renderer, game, saves, title, options page), room reloads
//   app/app_frame.cpp     the simulation step, the camera, the scene upload, the 2D overlays, the present / shots
//   app/playthrough.cpp   --playscript: its steps, the playthrough waits / timeline, the dev bots
//   app/debug_ui.cpp      the F1 window (stage browser, play, saves, video / audio settings)
#pragma once

#include <SDL3/SDL.h>

#include <array>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "app/controls_question.hpp"
#include "app/ghost_view.hpp"
#include "app/input.hpp"
#include "app/lobby.hpp"
#include "app/model_clearance.hpp"
#include "app/netplay.hpp"
#include "app/photo_mode.hpp"
#include "app/play_session.hpp"
#include "app/room_mesh.hpp"
#include "app/see_through.hpp"
#include "app/subtitles.hpp"
#include "app/game_pacer.hpp"
#include "app/title_screen.hpp"
#include "app/video_mode.hpp"
#include "app/ui/hud_ui.hpp"
#include "app/ui/mission_art.hpp"
#include "app/ui/message_ui.hpp"
#include "app/ui/prim_painter.hpp"
#include "app/ui/vector_ui.hpp"
#include "engine/config.hpp"
#include "engine/pc_data_source.hpp"
#include "engine/ps1_data_source.hpp"
#include "game/improvements.hpp"
#include "game/player/player_input.hpp"
#include "render/renderer.hpp"
#include "render/ui_canvas.hpp"

namespace od::app {

constexpr uint64_t kSimStepNs = 1'000'000'000ull / 30; // game logic runs at 30 Hz
constexpr uint64_t kSlowFrameNs = 25'000'000ull;       // --frame-log: a frame this long (ms: 25) is logged
// --playscript wait markers (no real pad state has every bit set): see parsePlayScript / ptNextPad
constexpr uint16_t kPtCalm = 0xffff, kPtMash = 0xfffe;
constexpr int kPtWaitLimit = 30000;
// "talk N *": the class word of every live pool-0x20 actor in turn, and the bot frames one gets before the next
constexpr uint32_t kTalkEach = 0xffffffffu;
constexpr size_t kTalkEachTicks = 600;

struct StageInfo {
    int stage;
    int subs; // valid sub-grids = sub-rooms
};

struct App {
    // ---- the command line (parseArgs) ----
    int stage = 0x08, sub = 0;
    std::string shotPath;
    int shotFrames = 5;
    int shotEvery = 0; // --shot-every N: in play, also a numbered shot every N sim ticks (<shot>_tNNNN.bmp; scripted)
    uint64_t shotFrom = 0; // --shot-from T: the --shot-every shots start at sim tick T (frame-by-frame windows)
    float cullSign = 1.0f;
    bool forceMenu = false;
    size_t startTick = 0;
    bool noFog = false;
    std::string fogArg; // --fog: over opendash.ini fog=
    std::string weatherArg; // --weather: over opendash.ini weather=
    // experimental ray-traced sun shadows: --sun <azimuth deg> <elevation deg> (0 0 = off), F1 "Sol"
    float sunAzimuth = 14.0f, sunElevation = 33.0f;
    // what a pixel out of the sun loses: under an open sky, and in a room with no sky (roomHasNoSky)
    float sunStrength = 0.2f, sunStrengthClosed = 0.4f;
    bool sunOn = false;
    // experiments on the sun (renderer SunLight; F1 Video): its angular radius in degrees (--sun-softness, 0 = hard
    // shadows) and the shadows' colour (--sun-tint 0..1)
    float sunSoftness = 0.0f, sunTint = 0.0f;
    // without ray tracing, the shadow map's texels a side and how far it reaches around the view in game units
    // (renderer SunLight::mapSize / mapReach; F1 Video, --sun-map <texels>, --sun-map-reach <units>)
    int sunMapSize = 2048;
    float sunMapReach = 4000.0f;
    // the sun seen in the sky (renderer SunLight::disc; F1 Video, --sun-disc <radius deg>): only where the room has a sky
    bool sunDiscOn = false;
    float sunDiscSize = 1.5f;
    // the experiment of the ambient occlusion (renderer AmbientOcclusion; F1 Video, --ambient-occlusion <strength>):
    // the rays' reach in game units
    bool occlusionOn = false;
    float occlusionStrength = 0.6f, occlusionRadius = 120.0f;
    // the experiment of the bloom (renderer Bloom; F1 Video, --bloom <strength>)
    bool bloomOn = false;
    float bloomStrength = 1.0f;
    // the experiment of the anime look (renderer ToonStyle; F1 Video): the sun's light in flat bands on the characters
    // (--toon 1, --toon-shade, --toon-rim) and the line around them (--outline <width>, --outline-scenery 1)
    bool toonOn = false, outlineOn = false, outlineScenery = false;
    float toonShade = 0.2f, toonRim = 0.28f, outlineWidth = 1.0f;
    float toonHighlight = 0.1f, outlineOwnColour = 0.5f; // --toon-highlight, --outline-colour
    // the light of the particles (renderer ParticleLighting; F1 Video, particle_lights=): radius in game units
    bool particleLights = false;
    float particleLightStrength = 1.5f, particleLightRadius = 400.0f;
    // the experiment of the characters' subdivision (renderer ModelSubdivision; F1 Video, --model-subdivision): 1 = off
    int modelSubdivisionLevel = 1;
    float modelSubdivisionAmount = 0.2f;
    float shotZoom = 1.0f;
    float shotOrbit = 0.0f; // --shot-orbit A: dev, the --shot-every shots' camera turned A radians around the player
    bool startPlay = false;
    std::string loadArg;   // --load N (the game's DASH2-0N.DAT, read-only) or a file path: start from that save
    int newGameStageArg = 0x39, newGameSubArg = 0; // --newgame-stage SS sub (dev): the room a new game starts in
    int newGameArg = -1;   // --newgame D: start a new game with difficulty D (title menu: 1 unless the game was cleared)
    bool skipTitle = false; // --skip-title: the stage viewer at start (the development start before the title port)
    int windowArgW = 0, windowArgH = 0; // --window WxH
    int titleModeArg = -1;  // --title-mode M: start the main task at mode M (0 boot = default, 2 title, 4 attract)
    bool stageGiven = false;
    int saveGameArg = -1;  // --savegame N: at the end of --playscript, save to OpenDash's saves/DASH2-0N.DAT
    bool audioArg = true, audioLogArg = false;
    int doorTestArg = -1;    // --doortest k (see PlayerView::doorTest)
    bool hdArtArg = false;          // --hd-art 0: the containers' pixel art (F1 "paineis HD")
    // the improvements the command line sets (--classic, --hd-text, --sun ...): over opendash.ini, never written to it
    std::map<od::port::ImprovementLine, bool> improvementArgs;
    std::string storySaveArg;       // --story-save N|path|none (see PlayerView::storySave; read-only)
    // a netplay session's co-op test instruments (applied once its world client exists) and the dev world alone's save
    std::vector<std::function<void(class OwnWorldClient&)>> coopSetup;
    std::string devWorldSave;
    std::vector<uint32_t> flagArgs;  // --flag N: event flags set after the start (dev: e.g. 0x6ff opens a shop)
    std::vector<uint32_t> flagClearArgs; // --clear-flag N: event flags cleared after the start (dev: 0x711 opens ST1E's door)
    bool teleportArg = false; // --teleport x y z (see PlayerView::teleport)
    int teleportYawArg = -1;  // --yaw (with --teleport)
    int teleportPosArg[3]{};
    float startOrbit = 0.0f; // --orbit: radians added to the orbit camera yaw at play start (scripted tests)
    float orbitSpin = 0.0f;  // --orbit-spin r: orbit input of r radians / s every frame (a mouse held moving; scripted)
    float orbitTilt = 0.0f;  // --orbit-tilt r: the same for the pitch (dev: the camera aim evidence)
    std::vector<uint16_t> playScript; // scripted PS1 buttons per tick (--playscript)
    size_t playScriptPos = 0;
    size_t talkEachSlot = 0, talkEachTicks = 0; // "talk N *": the pool-0x20 slot talked to, its bot frames
    bool talkEachWasBusy = false;               // its talk ran (the next idle frame moves on)
    // "tp X Y Z YAW" steps of --playscript: the player teleported (position + previous position, yaw) before the
    // script tick at that index
    std::map<size_t, std::array<int, 4>> playScriptTeleports;
    // "view YAW" steps: the orbit camera turned to YAW (12-bit, the game camera's yaw) once the script reaches that index
    std::map<size_t, int> playScriptViews;
    // dev bots (verification runs: the player turned / moved / buttons pressed as a player would; no game state cheats
    // beyond --god):
    // "aim N CLASS... [~HEX] [*]": N ticks of lock-on (R2) + buster taps (square; "*": the special weapon, triangle),
    //   turned toward the nearest live actor of those classes (pools 0x20 / 0x60), walking to it past ~HEX (0x280)
    // "catch N CLASS @ANCHOR ^FACING [!]": guard a point from the anchor toward FACING, lift what comes near (triangle
    //   held) and throw it (lock R2 on one heading for the anchor, triangle)
    // "guard N CLASS @ANCHOR ^FACING [!]": the same point, lock + special weapon at the ones heading for the anchor
    // "!": the anchor's life refilled every tick (as --god does for the player: an ally the bot cannot fully protect)
    struct AimSeg { size_t from, to; std::vector<uint32_t> cls; uint32_t anchor = 0, facing = 0; bool catcher = false,
                    guard = false, protect = false, spray = false, ride = false, route = false, strafe = false, go = false, talk = false, skate = false, walk = false, lift = false;
                    int reach = 0x280;
                    int tgt[3] = {}; std::vector<std::pair<int, int>> rooms; };
    std::vector<AimSeg> playScriptAims;
    bool camGiven = false;
    uint64_t nextEveryShot = 0;
    int debugView = 0;          // --view final|color|motion|normal|depth|reactive (index of od::DebugView)
    bool fpsLog = false;         // --fps-log: log frames per second + average frame time once a second
    bool frameLog = false;       // --frame-log: log each slow frame and what it spent its time on
    float pagesSyncMs = 0.0f;    // this frame's vramMovesApply + clutAnimationSync + pagesMadeApply
    bool motionSelfTest = false; // --motion-selftest: render two camera poses, check the motion vectors, exit
    bool resizeTest = false;     // --resize-test: in --shot mode, resize to 640x360, 1x1, back, reset history
    std::string aaArg, aaQualityArg; // --aa / --aa-quality override opendash.ini
    int vsyncArg = -1;               // --vsync 0|1 overrides vsync=
    int rayTracingArg = -1;          // --rt 0|1 overrides ray_tracing=
    std::string langArg;             // --lang jp|en|ptbr overrides opendash.ini lang=
    std::string textureDumpArg;      // --texture-dump <dir> overrides opendash.ini texture_dump=
    bool audioDeviceArg = false;     // --audio-device 1: scripted runs open the real audio device (shutdown test)
    std::string voiceTestArg;        // --voice-test xa10_18.dat:3 -- play one voice-pack track (silent mixer), log it
    float camArg[5]{};
    std::string saveFileArg; // --savefile PATH (playthrough segments: the next one --load's it)
    bool godArg = false;     // --god 1 (playthrough tests only): the player's life 0xa71d90 := max 0xa71d92 before every
    int ptSpeed = 0;         // --pt-speed K: a scripted run advances K logic ticks per frame (0: the --shot / real clock)
    // the ghost mirror (dev / test instrument for the ghost view, app/netplay): --ghost-mirror <delay ticks> <dx> <dz>
    // feeds a ghost slot with the local player's state of `delay` logic ticks ago, moved by (dx, dz) game units;
    // --ghost-look <costume> <variant> <weapon> gives that ghost another look
    std::optional<MirrorSettings> mirrorArg;
    std::optional<od::port::PlayerLook> ghostLookArg;
    NetFlags netFlags; // --host / --join / --net-name / --net-key / --net-sim (over opendash.ini's net keys)
    // ---- the window, the renderer, the room, the game (init) ----
    int width = 0, height = 0;
    // scripted / automated runs (--shot, --shot-every, --playscript, --doortest, the self-tests) render into a
    // hidden window and quit by themselves: nothing pops up, takes the focus or stays open; only plain interactive
    // launches show a window
    bool scripted = false;
    // --visible: a scripted run shows its window (to watch a test play); --window-pos X Y: where it stands
    bool visibleArg = false;
    bool setupArg = false; // --setup: the setup screen (app/setup_screen) before the game, its files found or not
    std::optional<std::pair<int, int>> windowPosArg;
    // the safety net: a scripted run that has not ended after this many frames quits anyway
    uint64_t scriptedFrameLimit = 0;
    uint64_t scriptedFrames = 0;
    bool scriptEnded = false;
    bool scriptFailed = false;
    // ---- playthrough segments ----
    uint64_t ptTicks = 0;      // logic ticks of the script so far
    std::string ptLast;        // the last timeline state printed
    uint32_t ptCalmRun = 0, ptWait = 0;
    PlayerView* ptView = nullptr; // set once playerView exists
    SDL_Window* window = nullptr;
    Video video;                                       // the display settings in effect (aa: index into kAaBackends)
    DisplayMode lastFullscreen = DisplayMode::Borderless; // what Alt+Enter goes back to from the window
    std::unique_ptr<od::Renderer> renderer;
    od::Camera cam{};
    od::Camera drawCam{}; // cam in the endless-track travel frame (+ PlayerView::renderOffset): what the renderer gets
    VectorUi vectorUi;  // the vector UI of the 2D screens (shared by the painters)
    // the mouse on the sub-screens (game/menu_pointer MenuPointer): the row under it, a click's press waiting for its tick
    int hoverRow = -1;
    uint16_t clickPress = 0; // PS1 bit: 0x2000 confirm (left), 0x4000 cancel (right)
    uint32_t tapLatch = 0;   // the buttons held on a rendered frame since the last game frame (simStep): a tap shorter
                             // than a game frame (33 ms) is not lost
    int clickDelay = 0;      // sim steps before the press (the cursor first moves onto the clicked row)
    bool subScreenOpen() const;
    bool pointerScreen() const; // a sub-screen or a message window's choice: the mouse is free and picks

    // the cursor list row drawn under window pixel (x, y), -1 = none
    int menuRowAt(float x, float y) const;
    void menuMouse(const SDL_Event& e);
    bool titleMouse(const SDL_Event& e); // the title's menus (TitleScreen::rowAt); true = the event was theirs
    ui::Canvas canvas; // the game's 2D layer this frame (menus, windows, HUD, fades); ImGui = the F1 panels only
    MessageUi messageUi;
    Subtitles subtitles; // the voiced lines without a window (app/subtitles)
    PrimPainter menuPainter; // the status sub-screen's packets (game/status_screen)
    HudUi hudUi;
    MissionArt missionArt; // the mission banners in HD in the text's language (app/ui/mission_art)
    od::FogMode fogMode = od::FogMode::Classic; // F1 Visual; the room's fog, if it has one
    float fogDistance = 1.0f;
    bool waterRemaster = false; // F1 Video: the underwater look (remaster / the PS1 screen wave)
    bool weatherRemaster = false; // F1 Video: the snow / blizzard (remaster: in the world / the game's screen quads)
    od::weather::Conditions weatherLog; // the weather of the last "precipitation:" log line
    // F1 Video > Neve: the remaster precipitation tuned live, one set for the towns' snow and one for the blizzards
    // (precipitationOf picks by the weather; "copiar valores" puts the shown set on the clipboard): the snow's fall and
    // drift, the blizzard's wind, then od::Precipitation's look -- scales of OpenDash's base values
    struct PrecipTuning {
        float fall = 1.0f, drift = 1.0f, blow = 1.0f;
        float density = 1.0f, size = 1.0f, brightness = 1.0f, swirl = 1.0f, flutter = 1.0f, reach = 1.0f, streak = 1.0f,
              chaos = 1.0f;
    };
    // the looks the user tuned in game (2026-10-27): Yosyonke's snow (bright enough to stay white over the snowy
    // ground: below it the big near flakes read as grey blots; falling briskly, calm, out to the furthest reach) and
    // the blizzard (a steep, chaotic gale with few eddies)
    static constexpr PrecipTuning kSnowTuning{2.34f, 1.00f, 1.00f, 0.70f, 1.00f, 1.19f, 1.00f, 1.03f, 3.00f, 1.00f, 0.00f};
    static constexpr PrecipTuning kBlizzardTuning{4.00f, 0.00f, 0.67f, 1.02f, 1.08f, 1.00f, 0.37f, 1.00f, 1.00f, 1.00f,
                                                  1.31f};
    PrecipTuning snowTuning = kSnowTuning, blizzardTuning = kBlizzardTuning;
    od::Config cfg;
    // the game's data (DAT/ and dash2.exe read as files: engine/pc_data_source), bound for the whole run (before
    // playerView: it outlives everything that reads it)
    std::unique_ptr<od::DataSource> data; // the PC install's (engine/pc_data_source) or the disc's (ps1_data_source)
    PlayerView playerView;
    GhostView ghosts; // the ghost players (posed after the tick loop, drawn next to the player)
    Netplay netplay;  // the session and the ghosts' sources (app/netplay)
    Lobby lobby;      // the title menu's multiplayer lobby (app/lobby)
    bool lobbyTyping = false; // SDL's text input is on for the lobby's field
    // a netplay session started / ended from the lobby (as the start's: the world client with it); "" or why not
    std::string sessionStart(const NetSettings& net);
    void sessionStop();
    bool classicControls = true; // the original tank controls + the game's follow camera (improvement ModernControls off)
    // OpenDash's changes to the game, line by line (app/app_improvements): the switch as it is now, whether this data
    // and this PC have the line, a change of it (live), the player's (live and written to opendash.ini), all at start
    bool improvementOn(od::port::ImprovementLine line) const;
    bool improvementOffered(od::port::ImprovementLine line) const;
    void switchImprovement(od::port::ImprovementLine line, bool on);
    void setImprovement(od::port::ImprovementLine line, bool on);
    void startImprovements();
    std::vector<StageInfo> stages;
    RoomMesh current;
    std::string loadError;
    std::vector<od::DynamicObject> dynPrev, dynCur; // dynamic geometry (one object per actor) of the last two ticks
    // saves: the game's DASH2-00..02.DAT (next to dash2.exe; only ever read) and OpenDash's own (saves/ next to
    // opendash.exe; "Salvar" writes there, in the game's format)
    std::filesystem::path savesDir, gameDir;
    struct SaveEntry {
        std::filesystem::path path;
        std::string label;
        bool own = false, valid = false;
        uint16_t records = 0; // +0x134 (0xa6d19c, merged with max on load; the title offers difficulties when != 0)
    };
    std::vector<SaveEntry> saveList;
    // free play's story state (F2 / the stage browser): a user save's story + event flags, read only (opendash.ini
    // story_save=, --story-save, F1 "historia do jogo livre"); unset = DASH2-00 when present; nenhum / none = story 0
    std::string storySaveLabel = "nenhum (historia 0)";
    std::filesystem::path storySavePath;
    TitleScreen titleScreen; // the boot / title flow (game/title): the default start
    GamePacer pacer;         // the exe's frame pacer: when the title / game frames run (app/game_pacer)
    int paceFrames = 0;      // this sim step's game frames (title task or the game loop)
    // the title task or the game, started by the title or not (F1, the command line): the steps follow the exe's pacer,
    // not the 30 Hz grid (the flooded rooms run at 20 / s). On the grid: a scripted run without the title (its scripts
    // count the steps) and a co-op session's game (its worlds run at 30 / s)
    bool paced() const {
        return titleScreen.active || titleScreen.inGame || (playerView.play && !scripted && !playerView.ownWorld);
    }
    od::AaBackend aaBackend = od::AaBackend::Auto;
    od::AaQuality aaQuality = od::AaQuality::NativeAA;
    bool vsync = true;
    bool rayTracing = true; // where supported (renderer setRayTracing)
    SDL_Gamepad* pad = nullptr; // the first gamepad (openPad)
    void openPad();             // the first one connected, if none is open
    od::port::PadMotors rumbleSent;       // the motors last sent to the gamepad (App::rumble)
    uint64_t rumbleSentAt = 0, rumbleFrameAt = 0;
    uint16_t rumbleFrame = 0;
    bool showMenu = false;
    bool softReset = false;
    size_t animTick = 0, shownTick = 0;
    bool skyDome = false; // sky layers on a sphere or the original 2D screen-space scroll
    bool dissolve = false; // F1 Visual / dissolve=: the scenery between the camera and the characters in focus dissolves
    bool seeThroughDebug = false; // F1 Visual: the see-through's pieces tinted, the open ones red
    SeeThrough seeThrough;        // which scenery pieces open (app/see_through)
    bool clearance = false;         // F1 Visual / clearance=: the player's model drawn out of the walls
    ModelClearance modelClearance;  // (app/model_clearance)
    int browseStage = 0;

    Input input;
    uint64_t simTicks = 0, accumulator = 0, last = 0, titleAt = 0;
    bool running = true;
    int frames = 0;    // the frames drawn (--shot counts them)
    int fpsFrames = 0; // the frames since the window title's last fps
    bool windowFocused = true, escReleased = false, playCapture = false, captureClick = false; // mouse capture in play mode (see below)
    // this frame (App::frame): its clock, the step's length, the blend of the last two ticks, the camera's source
    uint64_t now = 0;
    float dt = 0.0f, alpha = 0.0f;
    const char* camSource = "orbit";
    // the photo mode (app/photo_mode, app/app_photo.cpp): the game still, a free camera, no 2D layer, P / Esc
    PhotoMode photo;
    std::filesystem::path photosDir;   // photos/ next to opendash.exe
    float photoWheel = 0.0f;           // the wheel's turns since the last frame (zoom)
    float photoLook[2]{};              // the mouse's look since the last frame (radians)
    uint64_t photoEnteredNs = 0;       // when it opened (the wall-clock timers wait as long)
    uint64_t photoSavedAt = 0;         // when the last picture was saved (the "saved" line), 0 = none
    std::string photoSavedName;
    bool photoAllowed() const;
    void photoEnter();
    void photoLeave();
    // an event while the mode is open, or the one that opens it; true = it was the photo mode's
    bool photoEvent(const SDL_Event& e);
    ControlsQuestion controlsQuestion; // the first opening's popup
    bool questionClosing = false;      // answered, its button still down: not the game's
    bool questionHasInput();           // the popup is open or its button still down
    // the frame's camera from the photo mode's input (updateCamera while it is open)
    void photoCamera();
    // the released buttons of a closed mode: the game runs again (frame, before the ticks)
    void photoResume();
    void photoHint(); // the controls on the canvas (drawOverlays while it is open)
    void photoSave(); // this frame's picture without the 2D layer (present)

    int run(int argc, char** argv);

    // ---- app/app_setup.cpp
    void parseArgs(int argc, char** argv);
    // -1: go on; else the process' exit code (SDL / renderer failures, --motion-selftest)
    int init();
    // (re)load a stage / sub-room; the camera restarts above the -Z edge looking in and down
    void reload(int newStage, int newSub, bool transition = false);
    void refreshSaves();
    void setStorySave(const std::string& spec);
    void loadSave(const std::filesystem::path& p);
    // a save named as the game's save loader names one: a path, else a file in saves/ next to opendash.exe, else next to
    // dash2.exe (a slot number: DASH2-NN.DAT); an absolute path, empty when there is none
    std::filesystem::path resolveSavePath(const std::string& name) const;
    void applyFlags();
    // F1 "Novo jogo" / "Carregar save" / F2 / the command line start play outside the title flow: stop the title / its game loop and
    // give the game its display mode back (Maybe_SetDisplayMode(0): mode 0, pace 2 = 30 / s) -- otherwise the
    // title's 640 x 480 pace 1 (60 / s) made the game run at twice the speed
    void leaveTitle();
    // azimuth 0 = +Z, 90 = +X; elevation above the horizon
    void applySun();
    std::string roofStudyPath; // --roof-study
    void writeRoofStudy();
    // the options page's video row / Alt+Enter: the display mode and resolution (app/video_mode) when they changed,
    // the anti-aliasing when it changed; persisted unless the run is scripted
    void setVideo(const Video& v);
    Video currentVideo(); // the settings in effect, the window's live size (resized by hand) included
    void stepStage(int dir);
    int subCount(int st);
    // one sim step of the main task / title task (the task's frames by the pace byte 0x6d0005): pad, the task, the
    // windows (FUN_005578a0), the DAT loads, the fade task, the frame flags, the sound update; a switch to the game
    // loop starts PlayerView's play on the state the title left
    void titleStep(uint16_t ps1);
    // the game loop handed the frame back to the main task (*0xa7a000 changed: the end of the attract, the soft
    // reset (start + select held), ...)
    void titleResume();

    // ---- app/main.cpp
    void frame();
    void rumble(); // the game's motors on the gamepad
    void handleEvents();
    void shutdown();

    // ---- app/app_frame.cpp
    // one step: input, then `gameFrames` frames of the title task / the game loop (paced: 1 per pacer iteration;
    // the viewer's 30 Hz steps: 0, the preview animation clock only)
    void simStep(int gameFrames);
    void updateCamera();
    void updateScene();
    void drawOverlays();
    void setTextLanguage(od::lang::Language l); // the text's language, with all that the menus are built from
    void present();

    // ---- app/playthrough.cpp --playscript steps: "<ticks> <btn+btn|->", "tp X Y Z YAW", and the playthrough
    // waits: "calm" = no input until field play is calm (kPtCalm), "mash" = tap circle (1 of 10 ticks) until calm
    // the state line: game mode, stage / sub, story, script, request, event, player state, position / 256
    std::string ptState();
    // field play with control: mode 3 / 2, no request, no room script, no event, player state 1 (RuinDriver.step)
    bool ptCalm();
    // the next pad of --playscript: a wait marker holds the script (no input / circle taps) until 4 calm ticks
    uint16_t ptNextPad();
    void parsePlayScript(const std::string& text);
    // the dev bots of the current --playscript tick: the pad bits they add (approach / back / side / buttons)
    void botStep(bool& aimApproach, bool& aimBack, uint16_t& aimSide, uint16_t& aimPad);
    // --playscript: the trace of the player's state, the playthrough timeline, the end of the script (logs, saves)
    void playscriptLog();

    // ---- app/debug_ui.cpp
    void drawDebugMenu();
};

} // namespace od::app
