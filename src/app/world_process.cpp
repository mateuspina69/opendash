// A world process (see world_process.hpp).
#include "app/world_process.hpp"

#include <SDL3/SDL.h>

#include <algorithm>
#include <array>
#include <cstdio>
#include <exception>
#include <map>
#include <memory>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#include "app/dat_cache.hpp"
#include "app/game_files.hpp"
#include "app/game_improvements.hpp"
#include "app/log_file.hpp"
#include "app/play_session.hpp"
#include "app/room_mesh.hpp"
#include "app/scene_pads.hpp"
#include "app/stage_banks.hpp"
#include "app/world_link.hpp"
#include "net/wire.hpp"
#include "content/registry.hpp"
#include "engine/config.hpp"
#include "engine/dat.hpp"
#include "engine/data_source.hpp"
#include "engine/lang.hpp"
#include "engine/pc_data_source.hpp"
#include "engine/ps1_data_source.hpp"
#include "game/actors.hpp"
#include "game/demo_playback.hpp"
#include "game/display.hpp"
#include "game/fade.hpp"
#include "game/modern_aim.hpp"
#include "game/encounter.hpp"
#include "game/event.hpp"
#include "game/game_state.hpp"
#include "game/global_state.hpp"
#include "content/nino/st16_script33.hpp"
#include "game/player/room_player_effects.hpp"
#include "game/presentation.hpp"
#include "game/script_engine.hpp"
#include "game/spawn.hpp"
#include "game/story_table.hpp"
#include "game/script_state.hpp"
#include "game/transition.hpp"
#include "game/stage_record.hpp"
#include "game/room_grid.hpp"
#include "game/distances.hpp"
#include "game/hud.hpp"
#include "game/improvements.hpp"
#include "game/player/net_player.hpp"
#include "game/player/player_downed.hpp"
#include "game/player/player_snapshot.hpp"
#include "game/player/remote_combat.hpp"
#include "game/player/remote_player.hpp"
#include "game/ghost.hpp"
#include "game/title.hpp"
#include "game/world_view.hpp"
#include "game/world_digest.hpp"
#include "game/world_net_state.hpp"
#include "game/story_flags.hpp"

namespace od::app {

namespace {

constexpr uint64_t kTickNs = 1'000'000'000ull / 30;
constexpr uint64_t kStatsEvery = 150;
constexpr uint64_t kBriefTicks = 15; // how often a world says where its players stand

struct WorldArgs {
    int stage = -1, sub = 0;
    uint64_t ticks = 0; // 0: until the process is stopped
    bool unpaced = false;
    std::string storySave;
    std::vector<uint16_t> pad; // the PS1 pad bits of each tick (past the end: none)
    struct Guest {
        size_t id = 0;
        int dx = 0, dz = 0;
    };
    // test instrument: remote players that follow player 0's state at this offset (game units); with hostAway, player 0
    // is out of the world and they stand where they were placed
    std::vector<Guest> guests;
    bool hostAway = false;
    bool listActors = false; // test instrument
    int linkPort = 0; // the coordinator's port (app/world_link): its players, until it stops this world
    std::optional<od::port::StageRecord> stageRecord; // what the stage's other worlds hold
    std::optional<od::port::GlobalChange> globalState; // what the session's state is by now
    std::optional<StageBanks> stageBanks;              // the stage's alternate banks the entering player's game holds
    int markDefeated = -1; // test instrument: this enemy id counts as defeated from the first tick on
    int testEnemyLife = -1; // test instrument: the animated actors' life is held at this most
    bool client = false;       // the receiver of a world's network state (see runClient)
    uint8_t clientId = 0;      // its client id: the player whose own shots the world does not send it
    bool keepPlayer = false;   // test instrument: on a link, the world's own player stays, driven by the pad
    int netTicks = od::port::kNetDefaultUpdateTicks; // the ticks between two updates of the network state
    std::string poseLog;       // test instrument: each actor's pose per tick, in this local file
    std::string netStats;      // test instrument: the bytes of the network state for one client, in this local file
    std::string effectLog;     // test instrument: the effects a receiver starts, in this local file
    bool standby = false;      // the game's files loaded, it waits on its link for its room (WorldMessageType::Assign)
};

// "<ticks> <hex PS1 pad bits>; ..."
std::vector<uint16_t> parsePad(const std::string& text) {
    std::vector<uint16_t> pad;
    std::stringstream all(text);
    for (std::string step; std::getline(all, step, ';');) {
        std::istringstream ss(step);
        int ticks = 0;
        unsigned bits = 0;
        if (!(ss >> std::dec >> ticks >> std::hex >> bits)) throw std::invalid_argument("--world-pad: " + step);
        pad.insert(pad.end(), size_t(std::max(ticks, 0)), uint16_t(bits));
    }
    return pad;
}

WorldArgs parseArgs(int argc, char** argv) {
    WorldArgs w;
    for (int i = 1; i < argc; ++i) {
        const std::string_view a = argv[i];
        const bool more = i + 1 < argc;
        if (a == "--world" && i + 2 < argc) {
            w.stage = std::stoi(argv[++i], nullptr, 16);
            w.sub = std::stoi(argv[++i]);
        } else if (a == "--world-ticks" && more) {
            w.ticks = std::stoull(argv[++i]);
        } else if (a == "--world-unpaced") {
            w.unpaced = true;
        } else if (a == "--world-pad" && more) {
            w.pad = parsePad(argv[++i]);
        } else if (a == "--world-guest" && i + 3 < argc) {
            WorldArgs::Guest g;
            g.id = size_t(std::stoul(argv[++i]));
            g.dx = std::stoi(argv[++i]);
            g.dz = std::stoi(argv[++i]);
            if (g.id == 0 || g.id >= od::port::kPlayerSlots) throw std::invalid_argument("--world-guest: id 1..7");
            w.guests.push_back(g);
        } else if (a == "--world-link" && more) {
            w.linkPort = std::stoi(argv[++i]);
        } else if (a == "--stage-record" && more) {
            const std::string hex = argv[++i];
            std::vector<uint8_t> bytes;
            for (size_t k = 0; k + 1 < hex.size(); k += 2) bytes.push_back(uint8_t(std::stoi(hex.substr(k, 2), nullptr, 16)));
            w.stageRecord = od::port::decodeStageRecord(bytes);
            if (!w.stageRecord) throw std::invalid_argument("--stage-record");
        } else if (a == "--global-state" && more) {
            const std::string hex = argv[++i];
            std::vector<uint8_t> bytes;
            for (size_t k = 0; k + 1 < hex.size(); k += 2) bytes.push_back(uint8_t(std::stoi(hex.substr(k, 2), nullptr, 16)));
            w.globalState = od::port::decodeGlobalChange(bytes);
            if (!w.globalState) throw std::invalid_argument("--global-state");
        } else if (a == "--stage-banks" && more) {
            const std::string hex = argv[++i];
            std::vector<uint8_t> bytes;
            for (size_t k = 0; k + 1 < hex.size(); k += 2) bytes.push_back(uint8_t(std::stoi(hex.substr(k, 2), nullptr, 16)));
            w.stageBanks = decodeStageBanks(bytes);
            if (!w.stageBanks) throw std::invalid_argument("--stage-banks");
        } else if (a == "--world-mark-defeated" && more) {
            w.markDefeated = std::stoi(argv[++i]);
        } else if (a == "--world-test-enemy-life" && more) {
            w.testEnemyLife = std::stoi(argv[++i]);
        } else if (a == "--world-client") {
            w.client = true;
        } else if (a == "--world-client-id" && more) {
            w.clientId = uint8_t(std::stoi(argv[++i]));
        } else if (a == "--world-keep-player") {
            w.keepPlayer = true;
        } else if (a == "--world-net-ticks" && more) {
            w.netTicks = std::max(std::stoi(argv[++i]), 1);
        } else if (a == "--world-pose-log" && more) {
            w.poseLog = argv[++i];
        } else if (a == "--world-effect-log" && more) {
            w.effectLog = argv[++i];
        } else if (a == "--world-net-stats" && more) {
            w.netStats = argv[++i];
        } else if (a == "--world-list-actors") {
            w.listActors = true;
        } else if (a == "--world-host-away") {
            w.hostAway = true;
        } else if (a == "--story-save" && more) {
            w.storySave = argv[++i];
        } else if (a == "--world-standby") {
            w.standby = true;
        }
    }
    if (w.stage < 0 && !w.standby) throw std::invalid_argument("--world <stage> <sub>");
    return w;
}

std::unique_ptr<od::DataSource> openData(od::Config& cfg, PlayerView& view) {
    if (cfg.langDir.empty()) {
        const char* base = SDL_GetBasePath();
        cfg.langDir = std::filesystem::path(base ? base : "") / "lang";
    }
    if (!cfg.disc.empty()) view.disc = std::make_shared<const od::DiscImage>(cfg.disc);
    if (cfg.data != "disc") return std::make_unique<od::PcDataSource>(cfg.datDir, cfg.exePath);
    if (!view.disc) throw std::runtime_error("data=disc needs the disc image (disc= in opendash.ini)");
    return std::make_unique<od::Ps1DataSource>(view.disc);
}

// the room a world holds: what the game's logic reads of it; the triangles and pages are the renderer's
void holdRoom(RoomMesh& held, int stage, int sub) {
    RoomMesh mesh = loadRoom(stage, sub);
    mesh.tris.clear();
    mesh.slices.clear();
    held = std::move(mesh);
}

// A file opened for the test instruments
struct LocalFile {
    std::FILE* f = nullptr;
    explicit LocalFile(const std::string& path, const char* mode = "wb") {
        if (path.empty()) return;
#ifdef _WIN32
        if (fopen_s(&f, path.c_str(), mode) != 0) f = nullptr;
#else
        f = std::fopen(path.c_str(), mode);
#endif
        if (!f) throw std::runtime_error("cannot write " + path);
    }
    ~LocalFile() {
        if (f) std::fclose(f);
    }
    LocalFile(const LocalFile&) = delete;
    LocalFile& operator=(const LocalFile&) = delete;
};

// What one client's network state takes, tick by tick (--world-net-stats): the update's period, acknowledged as late as a
// round trip of about 270 ms would (kAckLagUpdates at 15 a second, no loss)
class NetStats {
public:
    static constexpr int kAckLagUpdates = 4;
    static constexpr uint32_t kSettledTick = 30; // the room's first spawns are over: what a client that joined then is told
    static constexpr uint32_t kJoinTick = 150;   // a client joins here: what it is told at once
    NetStats(std::string path, int every) : path_(std::move(path)), every_(every) {}

    void tick(const od::port::NetWorldTable& table, uint32_t tick) {
        for (Run& r : runs_) {
            for (const auto& batch : r.sender.events(table))
                if (tick >= kSettledTick) r.laterEventBytes += batch.size();
            if (tick == kJoinTick) {
                od::port::NetStateSender joining(r.filter);
                for (const auto& batch : joining.events(table)) r.joinEventBytes += batch.size();
            }
            if (int(tick) % every_ != 0) continue;
            const std::vector<uint8_t> update = r.sender.update(table);
            r.updates.push_back(uint32_t(update.size()));
            r.lastSequence = uint16_t(r.lastSequence + 1);
            if (r.lastSequence > kAckLagUpdates) r.sender.acknowledge(uint16_t(r.lastSequence - kAckLagUpdates));
        }
        if (od::port::playerPresent(0)) {
            const od::port::NetPlayerFields fields = playerWatch_.see(od::port::player(), tick);
            if (int(tick) % every_ == 0) {
                playerUpdates_.push_back(uint32_t(playerSender_.update(0, tick, fields).size()));
                const uint16_t sent = uint16_t(playerUpdates_.size());
                if (sent > kAckLagUpdates) playerSender_.acknowledge(uint16_t(sent - kAckLagUpdates));
            }
        }
        size_t live = 0;
        for (size_t i = 0; i < od::port::kNetSlots; ++i)
            if (table.actors[i].live && od::port::netSlotVisible(uint8_t(i))) ++live;
        maxLive_ = std::max(maxLive_, live);
        occupants_ = table.occupants;
    }

    void write(uint32_t ticks, size_t playerStateBytes) {
        LocalFile out(path_);
        std::fprintf(out.f, "ticks %u every %d liveMax %zu occupants %llu playerState %zu\n", ticks, every_, maxLive_,
                     (unsigned long long)occupants_, playerStateBytes);
        std::fprintf(out.f, "playerUpdates");
        for (const uint32_t n : playerUpdates_) std::fprintf(out.f, " %u", n);
        std::fprintf(out.f, "\n");
        for (const Run& r : runs_) {
            std::fprintf(out.f, "run %s joinEvents %llu laterEvents %llu cut %llu updates", r.name,
                         (unsigned long long)r.joinEventBytes, (unsigned long long)r.laterEventBytes,
                         (unsigned long long)r.sender.updatesCut());
            for (const uint32_t n : r.updates) std::fprintf(out.f, " %u", n);
            std::fprintf(out.f, "\n");
            const od::port::NetStateSender::UpdateBytes& b = r.sender.largestUpdate();
            std::fprintf(out.f, "largest %u head %u position %u rotation %u animation %u visual %u aim %u paint %u solids %u lock %u path %u\n",
                         b.total, b.head, b.position, b.rotation, b.animation, b.visual, b.aim, b.paint, b.solids, b.lock, b.path);
            const od::port::NetStateSender::UpdateBytes& a = r.sender.updateBytes();
            std::fprintf(out.f, "all %u head %u position %u rotation %u animation %u visual %u aim %u paint %u solids %u lock %u path %u picture %u\n",
                         a.total, a.head, a.position, a.rotation, a.animation, a.visual, a.aim, a.paint, a.solids, a.lock, a.path, a.picture);
            const od::port::NetStateSender::EventBytes& e = r.sender.eventBytes();
            std::fprintf(out.f, "events head %u appear %u go %u effect %u flash %u room %u appears %u goes %u effects %u flashes %u\n", e.head,
                         e.appear, e.go, e.effect, e.flash, e.room, e.appears, e.goes, e.effects, e.flashes);
        }
    }

private:
    struct Run {
        const char* name;
        od::port::NetSlotFilter filter;
        od::port::NetStateSender sender;
        std::vector<uint32_t> updates{};
        uint64_t joinEventBytes = 0, laterEventBytes = 0;
        uint16_t lastSequence = 0;
    };
    std::string path_;
    int every_;
    od::port::NetPlayerWatch playerWatch_;
    od::port::NetPlayerSender playerSender_;
    std::vector<uint32_t> playerUpdates_;
    size_t maxLive_ = 0;
    uint64_t occupants_ = 0;
    std::array<Run, 1> runs_{Run{"all", od::port::netSlotNetworked, od::port::NetStateSender(od::port::netSlotNetworked)}};
};

// test instrument: each effect a receiver starts, a line flushed at once, so that the file tells what ran before an end
class LoggedNetActors : public od::port::PoolNetActors {
public:
    explicit LoggedNetActors(std::FILE* file) : file_(file) {}
    void effect(const od::port::NetEffect& e) override {
        if (file_) {
            std::fprintf(file_, "pool %02x type %02x subtype %02x variant %02x loop %02x params %02x %02x %02x %02x\n", unsigned(e.pool),
                         unsigned(e.type), unsigned(e.subtype), unsigned(e.variant), unsigned(e.loopFlags), unsigned(e.params[0]),
                         unsigned(e.params[1]), unsigned(e.params[2]), unsigned(e.params[3]));
            std::fflush(file_);
        }
        PoolNetActors::effect(e);
    }

private:
    std::FILE* file_;
};

// The receiver of a world's network state: the room's files and each actor's animation, no world update
int runClient(const WorldArgs& w) {
    od::Config cfg = od::loadConfig();
    applyImprovements(cfg); // (the players it simulates, their exits: the host's choice)
    if (!gameFilesFound(cfg)) {
        SDL_Log("world: the game files opendash.ini names are missing");
        return 1;
    }
    auto view = std::make_unique<PlayerView>();
    const std::unique_ptr<od::DataSource> data = openData(cfg, *view);
    od::bindDataSource(data.get());
    view->stageSubs = stageSubRooms();
    view->modern = false;
    view->init(cfg);
    if (!w.storySave.empty()) {
        view->storySave = od::readFile(w.storySave);
        if (view->storySave.size() != od::port::kSaveSize || od::port::saveChecksumBad(view->storySave))
            throw std::runtime_error("--story-save: bad size / checksum");
    }
    RoomMesh current;
    view->room = &current;
    view->loadRoom = [&](int st, int sb) { holdRoom(current, st, sb); };
    holdRoom(current, w.stage, w.sub);
    if (!view->enterRoomAsClient(current)) {
        SDL_Log("client: %s", view->playError.c_str());
        return 1;
    }
    if (w.linkPort == 0) throw std::invalid_argument("--world-client needs --world-link");
    WorldLink link{uint16_t(w.linkPort)};
    const uint8_t client = w.clientId;
    link.sendReliable({WorldMessageType::Hello});
    WorldMessage join{WorldMessageType::NetJoin};
    join.playerId = client;
    link.sendReliable(join);

    LocalFile poses(w.poseLog), effects(w.effectLog);
    LoggedNetActors actors(effects.f);
    od::port::NetStateClient state(actors);
    od::port::NetRenderClock clock(w.netTicks);
    od::port::NetLocalRunFailures failures;
    const auto acknowledge = [&](std::optional<uint16_t> sequence) {
        if (!sequence) return;
        WorldMessage ack{WorldMessageType::NetAck};
        ack.playerId = client;
        ack.netSequence = *sequence;
        link.sendLatest(ack);
    };
    bool stopped = false, shownAny = false;
    uint32_t shown = 0;
    uint64_t next = SDL_GetTicksNS(), ticks = 0;
    while (!stopped && (w.ticks == 0 || ticks < w.ticks)) {
        const uint64_t now = SDL_GetTicksNS();
        for (const WorldMessage& m : link.poll(now)) {
            switch (m.type) {
            case WorldMessageType::NetEvents:
                if (!state.applyEvents(m.netState)) throw std::runtime_error("client: a bad event batch");
                acknowledge(state.applyHeld());
                break;
            case WorldMessageType::NetUpdate:
                acknowledge(state.applyUpdate(m.netState));
                if (state.heard()) clock.heard(state.newestTick(), now);
                break;
            case WorldMessageType::Stop: stopped = true; break;
            default: break;
            }
        }
        if (link.silent(now)) stopped = true;
        if (clock.running()) {
            const int64_t at = int64_t(clock.at(now));
            for (; at >= 0 && (!shownAny || int64_t(shown) < at);) {
                shown = shownAny ? shown + 1 : uint32_t(at);
                shownAny = true;
                state.advance(shown);
                od::port::runNetLocalActors(view->env, view->actors, false, failures);
                od::port::runNetLocalActors(view->env, view->actors, true, failures);
                od::port::actorSystem().hitCount = 0; // the world decides what hits
                actors.endTick();
                if (poses.f) od::port::writeNetPoses(poses.f, shown, od::port::netSlotVisibleOrShot, true);
            }
        }
        ++ticks;
        next += kTickNs;
        const uint64_t after = SDL_GetTicksNS();
        if (next > after) SDL_DelayNS(next - after);
        else next = after;
    }
    SDL_Log("client: ended at world tick %u, %zu actors shown, %llu effects started, %zu classes failed", shown, state.shownCount(),
            (unsigned long long)actors.effectsStarted(), failures.classes.size());
    for (const std::string& f : failures.classes) SDL_Log("client: failed: %s", f.c_str());
    return 0;
}

// the host changed its improvements (F1): this world's exits go by them from here on
void takeImprovements(const WorldMessage& m) {
    if (m.netState.empty()) return;
    od::port::setImprovements(od::port::improvementsFromBits(m.netState[0]));
    SDL_Log("world: the host's improvements %02x", unsigned(m.netState[0]));
}

int run(const WorldArgs& given) {
    if (given.client) return runClient(given);
    WorldArgs w = given;
    od::Config cfg = od::loadConfig();
    applyImprovements(cfg); // (the players it simulates, their exits: the host's choice)
    if (!gameFilesFound(cfg)) {
        SDL_Log("world: the game files opendash.ini names are missing");
        return 1;
    }
    auto view = std::make_unique<PlayerView>();
    const std::unique_ptr<od::DataSource> data = openData(cfg, *view);
    od::bindDataSource(data.get());

    view->stageSubs = stageSubRooms();
    view->modern = false; // no orbit camera drives the game's camera here: the game's own camera follows
    view->headless = true;
    view->init(cfg);
    view->audioInit(cfg, false);
    view->langDir = cfg.langDir;
    view->setLanguage(od::lang::parseLanguage(cfg.lang));
    view->setVoiceLanguage(od::lang::parseLanguage(cfg.voiceLang.empty() ? cfg.lang : cfg.voiceLang));
    // a process started ahead of its room: what came with the room (its joins, its players' first messages) is played once
    // the room runs
    std::unique_ptr<WorldLink> waitingLink;
    std::vector<WorldMessage> cameWithRoom;
    std::vector<uint8_t> givenSave; // the save the room's world starts from, sent before the room
    if (w.standby) {
        if (w.linkPort == 0) throw std::invalid_argument("--world-standby needs --world-link");
        waitingLink = std::make_unique<WorldLink>(uint16_t(w.linkPort));
        waitingLink->sendReliable({WorldMessageType::Hello});
        SDL_Log("world: ready, waiting for a room");
        bool assigned = false;
        uint64_t lastSaid = 0;
        while (!assigned) {
            const uint64_t now = SDL_GetTicksNS();
            for (WorldMessage& m : waitingLink->poll(now)) {
                if (assigned) {
                    cameWithRoom.push_back(std::move(m));
                } else if (m.type == WorldMessageType::Improvements) {
                    takeImprovements(m);
                } else if (m.type == WorldMessageType::NetSave) {
                    givenSave = std::move(m.netState);
                } else if (m.type == WorldMessageType::Assign) {
                    std::vector<std::string> args{"opendash"};
                    for (size_t at = 0; at < m.netState.size();) {
                        const auto end = std::find(m.netState.begin() + ptrdiff_t(at), m.netState.end(), uint8_t(0));
                        args.emplace_back(m.netState.begin() + ptrdiff_t(at), end);
                        at = size_t(end - m.netState.begin()) + 1;
                    }
                    std::vector<char*> argv;
                    for (std::string& a : args) argv.push_back(a.data());
                    WorldArgs room = parseArgs(int(argv.size()), argv.data());
                    room.linkPort = w.linkPort;
                    w = room;
                    assigned = true;
                    char log[48];
                    std::snprintf(log, sizeof log, "opendash-world-ST%02X-%d.log", w.stage, w.sub);
                    renameLogFile(log);
                    SDL_Log("world: given ST%02X sub %d", w.stage, w.sub);
                } else if (m.type == WorldMessageType::Stop) {
                    discardLogFile();
                    return 0;
                }
            }
            if (!assigned && waitingLink->silent(now)) { // the coordinator is gone
                discardLogFile();
                return 0;
            }
            if (!assigned && now - lastSaid >= 1'000'000'000) { // (its keep-alive: the coordinator hears it waits)
                lastSaid = now;
                waitingLink->sendLatest({WorldMessageType::KeepAlive});
            }
            if (!assigned) waitingLink->wait(100'000'000); // until the coordinator says something, or the next look at the clock
        }
    }
    if (!givenSave.empty()) {
        view->storySave = std::move(givenSave);
        if (view->storySave.size() != od::port::kSaveSize || od::port::saveChecksumBad(view->storySave))
            throw std::runtime_error("the save given with the room: bad size / checksum");
    } else if (!w.storySave.empty()) {
        view->storySave = od::readFile(w.storySave);
        if (view->storySave.size() != od::port::kSaveSize || od::port::saveChecksumBad(view->storySave))
            throw std::runtime_error("--story-save: bad size / checksum");
    }

    RoomMesh current;
    view->room = &current;
    view->loadRoom = [&](int st, int sb) { holdRoom(current, st, sb); };
    view->afterPad = [] { od::port::demoPadFrame(); };
    view->gameOver = [&] { od::port::gameOverModeFrame(view->fadeTask); };
    view->afterFrame = [&] { od::port::softResetFrame(view->fadeTask); };
    holdRoom(current, w.stage, w.sub);
    if (w.stageRecord) od::port::setStartingStageRecord(*w.stageRecord);
    if (w.linkPort != 0 || w.globalState) od::port::setStartingGlobalState(w.globalState.value_or(od::port::GlobalChange{}));

    // the boot's display state, which no title sets here (App::leaveTitle)
    od::port::display().mode = 0;
    od::port::display().maskTicks = 1;
    od::port::display().pace = 2;
    // the stage load flips the type-1 buffers and puts the stage's bank in the one now current: from the entering
    // player's parity it lands in the buffer that game holds it in, and the actors bind the same model addresses
    if (w.stageBanks && w.stageBanks->stageSlot < kAltBankBuffers.size())
        od::port::stage().bankBuffer = uint8_t(w.stageBanks->stageSlot ^ 1u);
    if (!view->enterPlay(current)) {
        SDL_Log("world: %s", view->playError.c_str());
        return 1;
    }
    // the story flags the room's logic starts from, before its first tick: a game that plays a scene of this room rebuilds
    // the room with them (one that came in later holds the flags this room's first visit has set since)
    const od::port::StoryFlags entryFlags = od::port::storyFlags();
    // the banks a script mapped before in the stage, as the game keeps them through its rooms (enterRoomOfState)
    if (w.stageBanks) view->applyStageBanks(*w.stageBanks);
    const auto guestState = [](const WorldArgs::Guest& g) {
        od::port::PlayerSnapshot s = od::port::capturePlayerSnapshot(od::port::player());
        s.pos[0] = int32_t(uint32_t(s.pos[0]) + (uint32_t(g.dx) << 16));
        s.pos[2] = int32_t(uint32_t(s.pos[2]) + (uint32_t(g.dz) << 16));
        return s;
    };
    for (const WorldArgs::Guest& g : w.guests) od::port::remotePlayerJoin(g.id, guestState(g));
    if (w.hostAway) od::port::leavePlayer(0);
    SDL_Log("world: ST%02X sub %d running, %u live actors", w.stage, w.sub, od::port::worldDigest().liveActors);

    od::port::PresentationBatch present;
    bool sceneOn = false, sceneGated = false, sceneAsked = false, worldWhite = false;
    // a scene's script asked for another room (each player's game goes there with its own copy of the scene); once that
    // scene is over this room is over: its players are gone, what the script loaded for the next room is not this one's,
    // and the world runs it no further until the coordinator stops it
    bool sceneWentAway = false, roomOver = false;
    uint32_t sceneEndedTicksAgo = 0xffffffffu; // a scene's script asks its room change as it ends: that is still the scene's
    static constexpr uint32_t kSceneExitTicks = 2; // ... taken by the field mode within these ticks of the script's end
    // the player whose game last changed the room's state (a talk's answer, an event's end, a Use): a scene the room's
    // logic starts right after is what they did
    uint8_t lastActor = 0xff;
    uint32_t lastActorTicksAgo = 0xffffffffu;
    uint8_t sceneCause = 0xff; // who caused the scene that waits for everyone (it drives it once it plays)
    static constexpr uint32_t kSceneCauseTicks = 4;
    const auto noteActor = [&](uint8_t id) {
        lastActor = id;
        lastActorTicksAgo = 0;
    };
    std::vector<uint8_t> lastScreen;
    std::vector<uint8_t> lastGauges;                   // the enemy gauges last told
    static constexpr int kGaugesAgainTicks = 30;       // ... told again this often (a lost one is replaced)
    ScenePads scenePads; // the scene's owner's pad, as this world's copy plays it
    // what a player's game sent of a scene it started on the room's first tick, before this world's own start: the
    // owner's are its scene's first
    struct EarlyPad {
        uint8_t player;
        std::vector<uint8_t> bytes;
    };
    std::vector<EarlyPad> earlyPads;
    uint8_t sceneOwner = 0;
    uint8_t sceneScript = 0; // the scene's script: each game starts it itself
    std::map<uint8_t, od::port::NetStateSender> netClients;
    std::map<uint8_t, uint16_t> netSequenceOf; // each client's update numbering, kept across its joins and leaves
    std::array<std::vector<uint8_t>, od::port::kPlayerSlots> equipOf{}; // what each player here wears (their NetEquip)
    const auto dropNetClient = [&](uint8_t id) {
        if (const auto c = netClients.find(id); c != netClients.end()) {
            netSequenceOf[id] = c->second.nextSequence();
            netClients.erase(c);
        }
    };
    // on a link: no player of its own; the coordinator's come and go, and its silence ends the world
    std::unique_ptr<WorldLink> link;
    std::vector<uint8_t> banksTold = encodeStageBanks(view->stageBanks()); // what the players' games were told of the banks
    const auto banksMessage = [&](uint8_t client) {
        WorldMessage m{WorldMessageType::NetStageBanks};
        m.playerId = client;
        m.netState = banksTold;
        link->sendReliable(m);
    };
    // player `about`'s equipment to client `to`: u8 about, then the equipment
    const auto equipMessage = [&](uint8_t to, uint8_t about) {
        WorldMessage e{WorldMessageType::NetEquip};
        e.playerId = to;
        e.netState.push_back(about);
        e.netState.insert(e.netState.end(), equipOf[about].begin(), equipOf[about].end());
        link->sendReliable(e);
    };
    std::array<std::optional<int16_t>, 2> roomPlayerFields{}; // in the water, the burden: what a joining player is told
    const auto roomPlayerMessage = [&](uint8_t client, od::port::RoomPlayerField field, int16_t value) {
        WorldMessage m{WorldMessageType::NetRoomPlayer};
        m.playerId = client;
        m.netState = {uint8_t(field), uint8_t(value), uint8_t(uint16_t(value) >> 8)};
        link->sendReliable(m);
    };
    // an event the room or everyone sees (game/event EventReach): its owner's game plays it, the others' a copy of it on the
    // owner's pad; one of everyone's waits for everyone to be in the room first: nobody is brought, whoever is elsewhere
    // is invited to it (NetInvite) and comes by taking the invitation or on their own
    struct SharedEvent {
        od::port::OwnerEvent start;
        std::vector<std::vector<uint8_t>> pads; // the owner's, as heard: a game joining during it is told them all
    };
    std::optional<SharedEvent> sharedEvent;
    std::optional<od::port::OwnerEvent> heldEvent;
    const auto inviteMessage = [&](size_t owner, bool on) {
        WorldMessage invite{WorldMessageType::NetInvite};
        invite.playerId = uint8_t(owner);
        invite.netState = {uint8_t(on ? 1 : 0)};
        link->sendReliable(invite);
    };
    std::optional<od::port::OwnerEvent> waitingEvent; // the room's, started before anyone was in: the first one in plays it
    const auto eventFollowMessage = [&](uint8_t client) {
        od::port::OwnerEvent copy = sharedEvent->start;
        copy.follows = uint8_t(copy.player);
        copy.menus = od::port::kEventMenusNone; // what its choices open (the save, the hints) is its owner's
        WorldMessage start{WorldMessageType::NetEventStart};
        start.playerId = client;
        start.netState = od::port::encode(copy);
        link->sendReliable(start);
        for (const std::vector<uint8_t>& pad : sharedEvent->pads) {
            WorldMessage p{WorldMessageType::NetEventPad};
            p.playerId = client;
            p.netState = pad;
            link->sendReliable(p);
        }
    };
    // the shared event's owner ended it at this tick of theirs (0: at once, they are gone): its copies end there too
    const auto endSharedEvent = [&](uint8_t owner, std::vector<uint8_t> at) {
        if (heldEvent && heldEvent->player == owner && at.empty()) { // (its owner is gone before it began: nothing waits)
            heldEvent.reset();
            inviteMessage(owner, false);
        }
        if (!sharedEvent || sharedEvent->start.player != owner) return;
        if (at.size() != 4) at = {0, 0, 0, 0};
        for (const auto& [client, sender] : netClients) {
            if (client == owner) continue;
            WorldMessage end{WorldMessageType::NetEventEnd};
            end.playerId = client;
            end.netState = at;
            link->sendReliable(end);
        }
        sharedEvent.reset();
    };
    const auto startOwnerEvent = [&](const od::port::OwnerEvent& e) {
        WorldMessage m{WorldMessageType::NetEventStart};
        m.playerId = uint8_t(e.player);
        m.netState = od::port::encode(e);
        link->sendReliable(m);
        if (e.reach == od::port::EventReach::Owner) return;
        if (sharedEvent) endSharedEvent(uint8_t(sharedEvent->start.player), {}); // one at a time: the one before ends there
        sharedEvent = SharedEvent{e, {}};
        SDL_Log("world: player %zu's event (message %u) plays for %s", e.player, unsigned(e.message),
                e.reach == od::port::EventReach::Everyone ? "everyone" : "the room");
        for (const auto& [client, sender] : netClients)
            if (client != e.player) eventFollowMessage(client);
    };
    // an event of this room runs on its player's machine; one of everyone's once everyone is here
    const auto routeEvent = [&](const od::port::OwnerEvent& e) {
        if (e.reach == od::port::EventReach::Everyone && !od::port::storyOptionalStage(uint8_t(w.stage))) {
            heldEvent = e;
            inviteMessage(e.player, true);
            SDL_Log("world: player %zu's event (message %u) is everyone's: it waits for them", e.player, unsigned(e.message));
            return;
        }
        startOwnerEvent(e);
    };
    if (w.linkPort != 0) {
        link = waitingLink ? std::move(waitingLink) : std::make_unique<WorldLink>(uint16_t(w.linkPort));
        if (!w.keepPlayer) {
            od::port::setWorldHasNoView(true);
            od::port::leavePlayer(0);
        }
        link->sendReliable({WorldMessageType::Hello});
        od::port::setPresentationBatch(&present);
        od::port::setRoomPlayersHook([&](od::port::RoomPlayerField field, int16_t value) {
            roomPlayerFields[size_t(field)] = value;
            for (const auto& [client, sender] : netClients) roomPlayerMessage(client, field, value);
        });
        od::port::setWorldWarpHook([&](const od::port::TransitionRequest& r) {
            // (a scene's warp to another room of the stage: its players' games go there by their own copies, to that
            // room's world)
            if (sceneOn) sceneWentAway = int(r.destStage) != w.stage || int(r.destRoom) != w.sub; // (the last one counts)
            const auto half = [](int16_t v, std::vector<uint8_t>& o) {
                o.push_back(uint8_t(v));
                o.push_back(uint8_t(uint16_t(v) >> 8));
            };
            std::vector<uint8_t> bytes = {r.destStage, r.destRoom};
            half(r.trigger.x, bytes);
            half(r.trigger.y, bytes);
            half(r.trigger.z, bytes);
            half(r.destination.x, bytes);
            half(r.destination.y, bytes);
            half(r.destination.z, bytes);
            half(r.destination.yaw, bytes);
            for (const auto& [client, sender] : netClients) {
                WorldMessage warp{WorldMessageType::NetWarp};
                warp.playerId = client;
                warp.netState = bytes;
                link->sendReliable(warp);
            }
        });
        sceneGated = !od::port::storyOptionalStage(uint8_t(w.stage));
        od::port::setScriptsGated(sceneGated);
        od::port::setOwnScriptsHeld(true);
        od::port::setWorldExitHook([&](const od::port::TransitionRequest& r) {
            SDL_Log("world: a transition armed: state %u kind %u exit %02x %02x %02x -> ST%02X sub %u at %d %d %d", unsigned(r.state),
                    unsigned(r.kind), unsigned(r.exitId), unsigned(r.exitByte1), unsigned(r.exitByte2), unsigned(r.destStage),
                    unsigned(r.destRoom), int(r.destination.x), int(r.destination.y), int(r.destination.z));
            // no exit of the room's table and no place named: not a room change this world carries out (a scene's, whose
            // script moves each player's game itself, or a door's that its player's game asks the gate for)
            if (r.exitId == 0 && r.destStage == 0 && r.destRoom == 0) return;
            // a scene's room change: every game in the room plays the scene and its script changes that game's room
            // itself (moved again from here, each would be put beside the others: a narrow door's sides are out of it)
            if (sceneOn) sceneWentAway = int(r.destStage) != w.stage || int(r.destRoom) != w.sub; // (the last one counts)
            if (sceneOn || sceneEndedTicksAgo <= kSceneExitTicks) return;
            const auto half = [](int16_t v, std::vector<uint8_t>& o) {
                o.push_back(uint8_t(v));
                o.push_back(uint8_t(uint16_t(v) >> 8));
            };
            WorldMessage exit{WorldMessageType::NetWorldExit};
            exit.netState = {r.destStage, r.destRoom};
            half(r.destination.x, exit.netState);
            half(r.destination.y, exit.netState);
            half(r.destination.z, exit.netState);
            half(r.destination.yaw, exit.netState);
            exit.netState.push_back(r.fadeIn);
            exit.netState.push_back(r.fadeOut);
            link->sendReliable(exit);
        });
        od::port::st16SetHoldHook([&](size_t player, uint8_t slot, uint8_t pose, bool holds) {
            SDL_Log("world: the box carrier %s player %u", holds ? "holds" : "lets go of", unsigned(player));
            WorldMessage hold{WorldMessageType::NetHold};
            hold.playerId = uint8_t(player);
            hold.netState = {slot, pose, uint8_t(holds ? 1 : 0)};
            link->sendReliable(hold);
        });
        // a class lifted onto a player: their game lifts the actor (its copy there) too
        od::port::setRemoteLiftHook([&](size_t player, const od::port::ActorHeader& actor, uint8_t mode) {
            WorldMessage lifted{WorldMessageType::NetLifted};
            lifted.playerId = uint8_t(player);
            lifted.netState = {uint8_t(actor.slot), mode};
            link->sendReliable(lifted);
        });
        // ... and how the class places it at their hands: their game places the copy so
        od::port::setRemoteCarryHook([&](size_t player, const od::port::ActorHeader& actor, int x, int32_t yWord, int z) {
            WorldMessage at{WorldMessageType::NetLifted};
            at.playerId = uint8_t(player);
            const auto half = [&](int v) {
                at.netState.push_back(uint8_t(v));
                at.netState.push_back(uint8_t(uint32_t(v) >> 8));
            };
            at.netState = {uint8_t(actor.slot), 0};
            half(x);
            half(z);
            half(int(uint32_t(yWord) & 0xffff));
            half(int(uint32_t(yWord) >> 16));
            link->sendReliable(at);
        });
        // an event of this room runs on its player's machine; one of everyone's once everyone is here
        od::port::setEventOwnerHook([&](const od::port::OwnerEvent& e) {
            if (!od::port::playerPresent(e.player)) {
                waitingEvent = e;
                SDL_Log("world: an event (message %u) before anyone is in: it waits for the first one", unsigned(e.message));
                return;
            }
            routeEvent(e);
        });
    }
    bool stopped = false;
    if (w.markDefeated >= 0) od::port::encounterState().defeated[size_t(w.markDefeated) >> 5] |= 0x80000000u >> (w.markDefeated & 0x1f);
    od::port::StageRecord lastRecord{}; // what the coordinator was last told; a first change goes out at once
    if (w.stageRecord) lastRecord = *w.stageRecord;
    // the network state: one sender per client
    struct FiredShot {
        bool live = false;
        uint8_t player = 0, clientSlot = 0;
        uint16_t serial = 0;
        bool turning = false;       // deflected: its pose goes out once it has turned
        bool hitSolidActor = false; // the last tick's actor collision met a solid actor (its end, next tick)
        std::array<int16_t, 3> lastPos{};
    };
    std::array<FiredShot, od::port::ShotPool::size()> fired{}; // the world's shots that came from a client's fire
    // the players' states: what each owner sends, played here from this world's files; what goes on to the others
    struct RemoteMirror {
        od::port::NetPlayerReceiver from;
        std::array<od::port::NetPlayerTrack, 2> tracks{};
        uint32_t ownerTick = 0;
        bool heard = false;
    };
    std::array<RemoteMirror, od::port::kPlayerSlots> mirrors{};
    // the files each player poses on here: their look (from their owner's state) over this world's files, built again when
    // it changes -- a look whose data the world's own files do not hold (a weapon without a PL00R, another costume) is
    // never read from them
    struct LookFiles {
        std::optional<od::port::PlayerLook> look;
        std::optional<od::LoadedFileData> files;
    };
    std::array<LookFiles, od::port::kPlayerSlots> lookFiles{};
    const auto filesOfPlayer = [&](size_t id) -> od::LoadedFileData* {
        if (id >= lookFiles.size() || !mirrors[id].heard) return nullptr;
        const od::port::PlayerLook& look = mirrors[id].from.fields().look;
        LookFiles& lf = lookFiles[id];
        if (!lf.look || !(*lf.look == look)) {
            lf.look = look;
            std::string missing;
            lf.files = od::ghost::lookFiles(look, [](const std::string& dat) -> const od::GameFile& { return datCache().file(dat); }, &missing);
            if (!lf.files) SDL_Log("world: player %zu's look has no files here%s%s", id, missing.empty() ? "" : ": ", missing.c_str());
        }
        return lf.files ? &*lf.files : nullptr;
    };
    od::port::setRemotePlayerFiles(filesOfPlayer);
    std::map<std::pair<uint8_t, uint8_t>, od::port::NetPlayerSender> playerSenders; // by client, player
    const auto playersFromOwners = [&] {
        for (uint8_t id = 0; id < od::port::kPlayerSlots; ++id) {
            RemoteMirror& m = mirrors[id];
            if (!m.heard || !od::port::playerPresent(id) || !od::port::playerIsRemote(id)) continue;
            if (sceneOn) continue; // the scene's players wait for it to end
            ++m.ownerTick;
            const od::port::NetPlayerFields& f = m.from.fields();
            // their animations and their state are played from their look's files (a special arm's scripts come with
            // its PL00R)
            od::LoadedFileData* files = filesOfPlayer(id);
            if (!files) continue; // a look this world cannot hold: not played (as a ghost that cannot be shown)
            const od::ScopedLoadedFiles bound(*files);
            for (size_t c = 0; c < 2; ++c) m.tracks[c].step(f.channels[c], f.stageAnims, m.ownerTick);
            od::port::remotePlayerState(id, od::port::netPlayerSnapshot(f, m.tracks));
            od::port::applyNetArm(od::port::playerById(id), f);
            od::port::setPlayerAimPoint(id, f.aimSet != 0, f.aimPoint); // their shots and beams aim at their crosshair
            od::port::setWorldPlayerCamera(id, f.camera);
        }
    };
    const auto playersToOthers = [&](uint32_t netTick) {
        // all the others in one datagram: u8 length, an update
        if (sceneOn) return; // in a scene every game runs its own Mega Man under the script; the others are hidden
        for (auto& [client, sender] : netClients) {
            WorldMessage m{WorldMessageType::NetPlayer};
            m.playerId = client;
            for (uint8_t id = 0; id < od::port::kPlayerSlots; ++id) {
                if (id == client || !mirrors[id].heard || !od::port::playerPresent(id)) continue;
                od::port::NetPlayerFields told = mirrors[id].from.fields();
                told.camera = {}; // an owner's camera is for their world only
                // the owner's ticks in this world's: the others' timelines run on this world's ticks
                for (od::port::NetPlayerChannel& c : told.channels)
                    if (c.tick != od::port::kNetPlayerNoTick) c.tick = uint32_t(c.tick + (netTick - mirrors[id].ownerTick));
                const std::vector<uint8_t> one = playerSenders[{client, id}].update(id, netTick, told);
                m.netState.push_back(uint8_t(one.size()));
                m.netState.insert(m.netState.end(), one.begin(), one.end());
            }
            if (!m.netState.empty()) link->sendLatest(m);
        }
    };
    const auto fightTurn = [&] {
        for (uint8_t id = 0; id < od::port::kPlayerSlots; ++id) {
            if (!od::port::playerPresent(id) || !od::port::playerIsRemote(id)) continue;
            if (const auto hit = od::port::takeRemotePlayerHit(od::port::playerById(id))) {
                WorldMessage m{WorldMessageType::NetHit};
                m.playerId = id;
                m.netState = od::port::encode(*hit);
                link->sendReliable(m);
            }
        }
        for (const od::port::NetGift& gift : od::port::takeGifts()) {
            WorldMessage m{WorldMessageType::NetGift};
            m.playerId = gift.player;
            m.netState = od::port::encode(gift);
            link->sendReliable(m);
        }
        for (size_t i = 0; i < fired.size(); ++i) {
            FiredShot& f = fired[i];
            if (!f.live) continue;
            const od::port::ShotActor& shot = od::port::shotPool()[i];
            // what the world's shot did, to its owner's shot and to the copy each other player runs of this world slot
            const auto tell = [&](od::port::NetShotHit e) {
                e.clientSlot = f.clientSlot;
                e.serial = f.serial;
                WorldMessage m{WorldMessageType::NetShotHit};
                m.playerId = f.player;
                m.netState = od::port::encode(e);
                link->sendReliable(m);
                e.clientSlot = uint8_t(od::port::kShotClass + i);
                e.serial = od::port::kNetShotCopy;
                for (const auto& [client, sender] : netClients) {
                    if (client == f.player) continue;
                    WorldMessage c{WorldMessageType::NetShotHit};
                    c.playerId = client;
                    c.netState = od::port::encode(e);
                    link->sendReliable(c);
                }
            };
            if (!(shot.flags & od::port::kActorLive)) {
                f.live = false;
                // it ended on a solid actor (the actor collision pass: a key, a shield's body): there, for the others too
                if (f.hitSolidActor) {
                    od::port::NetShotHit e;
                    e.event = od::port::NetShotEvent::EndedAt;
                    e.pos = f.lastPos;
                    tell(e);
                }
                continue;
            }
            if (f.turning) { // it turned away last tick (a ricochet): where it is and where it goes now
                f.turning = false;
                od::port::NetShotHit e;
                e.event = od::port::NetShotEvent::Turned;
                e.pos = {shot.pos.x.whole, shot.pos.y.whole, shot.pos.z.whole};
                e.rotX = shot.rotation.x;
                e.rotY = shot.rotation.y;
                tell(e);
            }
            if (shot.hitBox.result != 0) {
                od::port::NetShotHit e;
                e.hit = {shot.hitBox.result,
                         {shot.hitBox.contact.x, shot.hitBox.contact.y, shot.hitBox.contact.z, shot.hitBox.contactKind}};
                tell(e);
                if (shot.hitBox.result & od::port::kHitAttackDeflects) f.turning = true;
            }
            f.hitSolidActor = shot.actorHit != 0;
            f.lastPos = {shot.pos.x.whole, shot.pos.y.whole, shot.pos.z.whole};
        }
    };
    std::unique_ptr<od::port::NetWorldTable> netTable;
    const LocalFile poses(w.poseLog);
    std::unique_ptr<NetStats> netStats;
    if (link || !w.netStats.empty()) netTable = std::make_unique<od::port::NetWorldTable>();
    if (!w.netStats.empty()) netStats = std::make_unique<NetStats>(w.netStats, w.netTicks);
    if (netTable) {
        od::port::watchNetPoses();
        // the room block as its file holds it: what the game has changed since goes to the clients
        const od::FileDataBlock pristine(od::roomBlock(*current.roomFile));
        netTable->roomShadow.assign(pristine.data(), pristine.data() + pristine.size());
    }
    const auto relayScenePad = [&](const std::vector<uint8_t>& bytes) {
        // every game runs the scene itself: the others' copies take the owner's pad
        for (const auto& [client, sender] : netClients) {
            if (client == sceneOwner) continue;
            WorldMessage pad{WorldMessageType::NetScenePad};
            pad.playerId = client;
            pad.netState = bytes;
            link->sendReliable(pad);
        }
    };
    const auto sceneStartMessage = [&](uint8_t client) {
        WorldMessage start{WorldMessageType::NetSceneStart};
        start.playerId = client;
        const uint32_t at = scenePads.tick(); // a client joining during the scene: this many ticks in
        start.netState = {sceneOwner, sceneScript, 0, uint8_t(at), uint8_t(at >> 8), uint8_t(at >> 16), uint8_t(at >> 24)};
        start.netState.insert(start.netState.end(), entryFlags.bytes.begin(), entryFlags.bytes.end());
        link->sendReliable(start);
    };
    // a script runs in the room: a scene, played once, with one Mega Man, for everyone in it
    const auto sceneTurn = [&] {
        if (sceneEndedTicksAgo != 0xffffffffu) ++sceneEndedTicksAgo;
        if (lastActorTicksAgo != 0xffffffffu) ++lastActorTicksAgo;
        const bool now = od::port::scriptState().inUse() && od::port::scriptState().id != 0;
        if (now && !sceneOn && sceneGated && od::port::storyScriptGated(od::port::scriptState().id)) { // everyone first
            if (!sceneAsked) {
                link->sendReliable({WorldMessageType::NetSceneGate});
                sceneCause = lastActorTicksAgo <= kSceneCauseTicks ? lastActor : uint8_t(0xff);
            }
            sceneAsked = true;
            return;
        }
        if (now && !sceneOn && !od::port::storyScriptGated(od::port::scriptState().id) && lastActorTicksAgo <= kSceneCauseTicks &&
            lastActor < od::port::kPlayerSlots && netClients.contains(lastActor)) {
            // a scene of what one player just did (their talk's answer, a door's): not the story's, so it is theirs alone
            // -- their game plays it, and its room change is theirs; the others go on in the room as it is
            const uint8_t script = od::port::scriptState().id;
            od::port::scriptState().clearBlockBytes();
            WorldMessage start{WorldMessageType::NetSceneStart};
            start.playerId = lastActor;
            start.netState = {lastActor, script, 1};
            link->sendReliable(start);
            SDL_Log("world: player %u's scene (script %02x): theirs alone", unsigned(lastActor), unsigned(script));
            lastActorTicksAgo = 0xffffffffu;
            return;
        }
        if (now && !sceneOn) {
            sceneOn = true;
            sceneWentAway = false;
            od::port::setOwnScriptsHeld(false);
            // who caused it (their talk, their step on its trigger) drives it; else the first one here
            const uint8_t cause = sceneCause != 0xff ? sceneCause : lastActorTicksAgo <= kSceneCauseTicks ? lastActor : uint8_t(0xff);
            sceneCause = 0xff;
            if (cause < od::port::kPlayerSlots && od::port::playerPresent(cause)) {
                sceneOwner = cause;
            } else {
                sceneOwner = 0;
                while (sceneOwner < od::port::kPlayerSlots && !od::port::playerPresent(sceneOwner)) ++sceneOwner;
                if (sceneOwner == od::port::kPlayerSlots) sceneOwner = 0;
            }
            if (sceneOwner != 0) { // the host is elsewhere: the first one here stands in
                od::port::remotePlayerJoin(0, od::port::capturePlayerSnapshot(od::port::playerById(sceneOwner)));
            }
            od::port::remotePlayersSceneStart();
            scenePads.start();
            sceneScript = od::port::scriptState().id;
            SDL_Log("world: a scene starts (script %02x), its owner is player %u", unsigned(od::port::scriptState().id), unsigned(sceneOwner));
            for (const auto& [client, sender] : netClients) sceneStartMessage(client);
            for (const EarlyPad& e : std::exchange(earlyPads, {})) {
                const auto pad = ScenePads::decode(e.bytes);
                if (e.player != sceneOwner || !pad || pad->script != sceneScript) continue;
                scenePads.heard(pad->at, pad->pad);
                relayScenePad(e.bytes);
            }
        } else if (!now && sceneOn) {
            sceneOn = false;
            sceneEndedTicksAgo = 0;
            sceneAsked = false;
            sceneGated = !od::port::storyOptionalStage(uint8_t(w.stage));
            od::port::setScriptsGated(sceneGated);
            od::port::setOwnScriptsHeld(true);
            const od::port::Player& man = od::port::player();
            const auto half = [](int16_t v, std::vector<uint8_t>& o) {
                o.push_back(uint8_t(v));
                o.push_back(uint8_t(uint16_t(v) >> 8));
            };
            std::vector<uint8_t> at;
            half(man.pos.x.whole, at);
            half(man.pos.y.whole, at);
            half(man.pos.z.whole, at);
            half(man.rotation.y, at);
            at.push_back(sceneOwner);
            SDL_Log("world: the scene ends");
            if (std::exchange(sceneWentAway, false)) {
                roomOver = true;
                SDL_Log("world: the scene took its players to another room: this room is over");
            }
            for (const auto& [client, sender] : netClients) {
                WorldMessage end{WorldMessageType::NetSceneEnd};
                end.playerId = client;
                end.netState = at;
                link->sendReliable(end);
            }
            if (sceneOwner != 0) od::port::leavePlayer(0);
            od::port::remotePlayersSceneEnd();
        }
    };
    const auto netTurn = [&](uint32_t netTick) {
        if (poses.f) od::port::writeNetPoses(poses.f, netTick, od::port::netSlotVisibleOrShot, false);
        if (!netTable) return;
        // every tick from the first, whoever is connected: a client that joins later is told how long ago each animation
        // started
        od::port::captureNetWorld(*netTable, netTick);
        const od::port::RoomGridState& grid = od::port::roomGrid();
        const std::span<const uint8_t> block(view->roomBlock.data(), view->roomBlock.size());
        // the two ranges of the room block that decide what collides
        const size_t cellsAt = grid.cells - grid.block, segmentsAt = grid.segments - grid.block;
        netTable->watchRoomBlock(block, cellsAt, cellsAt + size_t(grid.width) * grid.depth * od::kGridCellSize);
        netTable->watchRoomBlock(block, segmentsAt,
                                 segmentsAt + od::kListHeaderSize +
                                     size_t(od::port::SegmentListHeader(grid.segments).segmentCount) * od::kSegmentEntrySize);
        if (link) {
            fightTurn();
            sceneTurn();
            if (od::port::hudScriptWhiteNow() != worldWhite) {
                worldWhite = !worldWhite;
                present.white(worldWhite);
            }
            if (int(netTick) % w.netTicks == 0) {
                // the enemy gauges and their actors' life: on a change, and again now and then (what the next replaces)
                if (std::vector<uint8_t> gauges = od::port::hudNetGaugesCapture();
                    gauges != lastGauges || int(netTick) % kGaugesAgainTicks == 0) {
                    lastGauges = gauges;
                    for (const auto& [client, sender] : netClients) {
                        WorldMessage m{WorldMessageType::NetGauges};
                        m.playerId = client;
                        m.netState = gauges;
                        link->sendLatest(m);
                    }
                }
                if (std::vector<uint8_t> screen = od::port::netScreenCapture(); screen != lastScreen) {
                    lastScreen = screen;
                    for (const auto& [client, sender] : netClients) {
                        WorldMessage m{WorldMessageType::NetScreen};
                        m.playerId = client;
                        m.netState = screen;
                        link->sendReliable(m); // (told on a change only: a lost one would leave the last screen)
                    }
                }
            }
            if (sceneOn) {
                (void)present.take(); // a scene's windows, fades and sounds are each game's own: it runs the scene
            } else if (!present.empty()) {
                const std::vector<uint8_t> batch = present.take();
                for (const auto& [client, sender] : netClients) {
                    WorldMessage m{WorldMessageType::NetPresent};
                    m.playerId = client;
                    m.netState = batch;
                    link->sendReliable(m);
                }
            }
        }
        if (netStats) netStats->tick(*netTable, netTick);
        // a script mapped other banks here: the players' games hold the same
        if (std::vector<uint8_t> banks = encodeStageBanks(view->stageBanks()); banks != banksTold) {
            banksTold = std::move(banks);
            for (const auto& [client, sender] : netClients) banksMessage(client);
            // ... and the players pose on them here: their looks' files, made over this world's files as they were, are
            // made again (a stage animation of the new bank is read from there)
            for (LookFiles& lf : lookFiles) lf.look.reset();
        }
        for (auto& [client, sender] : netClients) {
            for (auto& batch : sender.events(*netTable)) {
                WorldMessage events{WorldMessageType::NetEvents};
                events.playerId = client;
                events.netState = std::move(batch);
                link->sendReliable(events);
            }
            if (int(netTick) % w.netTicks != 0) continue;
            WorldMessage update{WorldMessageType::NetUpdate};
            update.playerId = client;
            update.netState = sender.update(*netTable);
            link->sendLatest(update);
        }
        if (link && int(netTick) % w.netTicks == 0) playersToOthers(netTick);
    };
    // what a scene's script left in this room (NetSceneLeft): made once the room plays (a world just started is still
    // setting its room up, which would take them with it)
    std::vector<od::port::SpawnNote> sceneLeft;
    const auto sceneLeftTurn = [&] {
        if (sceneLeft.empty()) return;
        const od::port::GameState& g = od::port::gameState();
        if (g.gameMode() != od::port::GameMode::Field || g.fieldStep() != od::port::FieldStep::Playing ||
            od::port::transitionRequest().state != od::port::kTransitionNone)
            return;
        od::port::scriptSpawnNotesReplay(sceneLeft);
        SDL_Log("world: a scene left %zu actors in this room", sceneLeft.size());
        sceneLeft.clear();
    };
    const auto linkTurn = [&](uint64_t tick) {
        const uint64_t now = SDL_GetTicksNS();
        std::vector<WorldMessage> arrived = std::exchange(cameWithRoom, {});
        for (WorldMessage& m : link->poll(now)) arrived.push_back(std::move(m));
        for (const WorldMessage& m : arrived) {
            const auto state = m.playerState.empty() ? std::nullopt : od::port::decodePlayerState(m.playerState);
            switch (m.type) {
            case WorldMessageType::Join:
                // the owner's game starts its numbering over when it binds a room (its first updates then carry every
                // field); when it did not (a scene's or a warp's join) it goes on with what changed: the mirror keeps its
                // fields and takes the next update whatever its number
                if (m.playerId < od::port::kPlayerSlots) mirrors[m.playerId].from.acceptRestart();
                if (state && m.playerId < od::port::kPlayerSlots) {
                    od::port::remotePlayerJoin(m.playerId, state->snapshot);
                    if (waitingEvent) { // the room's event that waited for someone: theirs
                        od::port::OwnerEvent e = *std::exchange(waitingEvent, std::nullopt);
                        if (od::port::eventOfOwner(e.player).active) {
                            od::port::eventMoveOwner(e.player, m.playerId);
                            e.player = m.playerId;
                            routeEvent(e);
                        }
                    }
                    // what they wore here before (their game tells it on a change only)
                    if (!equipOf[m.playerId].empty()) od::port::applyEquipment(od::port::playerById(m.playerId), equipOf[m.playerId]);
                }
                break;
            case WorldMessageType::State:
                if (state && m.playerId < od::port::kPlayerSlots && od::port::playerIsRemote(m.playerId))
                    od::port::remotePlayerState(m.playerId, state->snapshot);
                break;
            case WorldMessageType::Leave:
                if (m.playerId < od::port::kPlayerSlots && od::port::playerIsRemote(m.playerId))
                {
                    od::port::eventOwnerLeft(m.playerId);
                    endSharedEvent(m.playerId, {});
                    od::port::remotePlayerLeave(m.playerId);
                    mirrors[m.playerId].heard = false; // not shown to the others until they are back and heard
                    mirrors[m.playerId].from.acceptRestart(); // (what they wear stays: their game tells it on a change only)
                }
                break;
            case WorldMessageType::StageState:
                if (const auto record = od::port::decodeStageRecord(m.stageRecord)) {
                    od::port::applyStageRecord(*record);
                    lastRecord = od::port::captureStageRecord(); // no echo of what came from the others
                }
                break;
            case WorldMessageType::NetJoin:
                // a client that joins (again: its game bound the room anew) holds nothing yet: it is told all of it
                dropNetClient(m.playerId);
                {
                    od::port::NetStateSender& fresh = netClients.try_emplace(m.playerId, od::port::netSlotNetworked, m.playerId).first->second;
                    if (const auto s = netSequenceOf.find(m.playerId); s != netSequenceOf.end()) fresh.continueFrom(s->second);
                }
                for (auto& [key, sender] : playerSenders) // the numbering goes on: an update of before is older here
                    if (key.first == m.playerId) sender.restart();
                for (uint8_t other = 0; other < od::port::kPlayerSlots; ++other) // what the others wear
                    if (other != m.playerId && !equipOf[other].empty()) equipMessage(m.playerId, other);
                if (sceneOn) sceneStartMessage(m.playerId); // joining during a scene: their game runs it too
                if (sharedEvent && sharedEvent->start.player != m.playerId) eventFollowMessage(m.playerId); // ... an event
                lastScreen.clear();                          // ... and is told the screen again
                banksMessage(m.playerId);                    // ... and the stage's banks
                for (size_t f = 0; f < roomPlayerFields.size(); ++f)
                    if (roomPlayerFields[f]) roomPlayerMessage(m.playerId, od::port::RoomPlayerField(f), *roomPlayerFields[f]);
                break;
            case WorldMessageType::NetSceneGo: {
                const bool forEvent = heldEvent.has_value();
                if (heldEvent) { // everyone is here: the event of everyone's plays (its owner still in it)
                    const od::port::OwnerEvent e = *std::exchange(heldEvent, std::nullopt);
                    if (od::port::playerPresent(e.player) && od::port::eventOfOwner(e.player).active) startOwnerEvent(e);
                }
                if (sceneAsked || !forEvent) { // the scene's: its script starts
                    sceneGated = false;
                    od::port::setScriptsGated(false);
                }
                break;
            }
            case WorldMessageType::NetEventPad:
                if (sharedEvent && m.playerId == sharedEvent->start.player && ScenePads::decode(m.netState)) {
                    sharedEvent->pads.push_back(m.netState);
                    for (const auto& [client, sender] : netClients) {
                        if (client == m.playerId) continue;
                        WorldMessage pad{WorldMessageType::NetEventPad};
                        pad.playerId = client;
                        pad.netState = m.netState;
                        link->sendReliable(pad);
                    }
                }
                break;
            case WorldMessageType::NetScenePad:
                if (const auto pad = ScenePads::decode(m.netState); !pad) {
                    break;
                } else if (!sceneOn) {
                    // (a script still to run here; one of another scene -- theirs alone -- goes when one starts)
                    earlyPads.push_back({m.playerId, m.netState});
                    constexpr size_t kEarlyPads = 256; // a scene's start comes ticks after: what is older is of no scene here
                    if (earlyPads.size() > kEarlyPads) earlyPads.erase(earlyPads.begin());
                } else if (m.playerId == sceneOwner && pad->script == sceneScript) {
                    scenePads.heard(pad->at, pad->pad);
                    relayScenePad(m.netState);
                }
                break;
            case WorldMessageType::NetFire: {
                static const bool fireLog = std::getenv("OD_NET_FIRE_LOG") != nullptr; // test instrument
                const auto fire = od::port::decodeFire(m.netState);
                if (fireLog)
                    SDL_Log("world: fire of player %u: %s, remote %d", unsigned(m.playerId), fire ? "decoded" : "bad",
                            m.playerId < od::port::kPlayerSlots ? int(od::port::playerIsRemote(m.playerId)) : -1);
                if (fire && m.playerId < od::port::kPlayerSlots && od::port::playerIsRemote(m.playerId)) {
                    const od::port::ShotActor* shot = od::port::startFiredShot(m.playerId, *fire);
                    if (fireLog) SDL_Log("world: its shot type %02x %s", unsigned(fire->type), shot ? "started" : "not started (pool full)");
                    if (shot) fired[od::port::ShotPool::index(*shot)] = {true, m.playerId, fire->clientSlot, fire->serial};
                }
                break;
            }
            case WorldMessageType::NetPlayer:
                if (m.playerId < od::port::kPlayerSlots && !m.netState.empty()) {
                    RemoteMirror& mirror = mirrors[m.playerId];
                    // an owner's update, after its length byte
                    if (const auto heard = mirror.from.apply(std::span<const uint8_t>(m.netState).subspan(1))) {
                        if (!mirror.heard || int32_t(heard->tick - mirror.ownerTick) > 0) mirror.ownerTick = heard->tick;
                        mirror.heard = true;
                        od::net::ByteWriter ack;
                        ack.u8(heard->playerId);
                        ack.u16(heard->sequence);
                        WorldMessage back{WorldMessageType::NetPlayerAck};
                        back.playerId = m.playerId;
                        back.netState = ack.take();
                        link->sendLatest(back);
                    }
                }
                break;
            case WorldMessageType::NetPlayerAck: {
                od::net::ByteReader ack(m.netState);
                while (ack.remaining() >= 3) {
                    const uint8_t about = ack.u8();
                    const uint16_t sequence = ack.u16();
                    if (const auto s = playerSenders.find({m.playerId, about}); s != playerSenders.end()) s->second.acknowledge(sequence);
                }
                break;
            }
            case WorldMessageType::NetEquip:
                if (m.playerId < od::port::kPlayerSlots && od::port::playerIsRemote(m.playerId)) {
                    od::port::applyEquipment(od::port::playerById(m.playerId), m.netState);
                    // the others' games run this player's shots too: they wear it there as well
                    equipOf[m.playerId] = m.netState;
                    for (const auto& [client, sender] : netClients)
                        if (client != m.playerId) equipMessage(client, m.playerId);
                }
                break;
            case WorldMessageType::NetReport:
                if (const auto report = od::port::decodeReport(m.netState);
                    report && m.playerId < od::port::kPlayerSlots && od::port::playerIsRemote(m.playerId))
                    od::port::applyPlayerReport(od::port::playerById(m.playerId), *report);
                break;
            case WorldMessageType::GlobalChange:
                if (const auto change = od::port::decodeGlobalChange(m.netState)) {
                    od::port::globalWatchApply(*change);
                    if (!change->flags.empty()) noteActor(m.playerId);
                }
                break;
            case WorldMessageType::NetUse:
                if (m.playerId < od::port::kPlayerSlots && od::port::playerIsRemote(m.playerId)) {
                    od::port::remotePlayerUse(m.playerId);
                    SDL_Log("world: player %u uses: %s", unsigned(m.playerId),
                            od::port::playerById(m.playerId).interactionTarget.none() ? "nothing in reach" : "a target");
                    noteActor(m.playerId);
                }
                break;
            case WorldMessageType::NetLift:
                if (m.playerId < od::port::kPlayerSlots && od::port::playerIsRemote(m.playerId) && !m.netState.empty()) {
                    od::port::remotePlayerLiftRefused(m.playerId); // its game could not lift what a class took
                } else if (m.playerId < od::port::kPlayerSlots && od::port::playerIsRemote(m.playerId)) {
                    od::port::remotePlayerLift(m.playerId);
                    SDL_Log("world: player %u lifts: %s", unsigned(m.playerId),
                            od::port::playerById(m.playerId).interactionTarget.none() ? "nothing in reach" : "a target");
                }
                break;
            case WorldMessageType::NetSceneLeft: // what a scene's script left in this room, from its owner's game
                for (const od::port::SpawnNote& n : od::port::decodeSpawnNotes(m.netState)) sceneLeft.push_back(n);
                break;
            case WorldMessageType::NetEventEnd:
                od::port::eventOwnerEnded(m.playerId);
                noteActor(m.playerId);
                endSharedEvent(m.playerId, m.netState);
                break;
            case WorldMessageType::NetRevive: {
                const uint8_t target = m.netState.empty() ? uint8_t(0xff) : m.netState[0];
                if (target < od::port::kPlayerSlots && od::port::playerIsRemote(target) && m.playerId < od::port::kPlayerSlots &&
                    od::port::playerIsRemote(m.playerId) &&
                    od::port::distance3(od::port::playerById(target).pos, od::port::playerById(m.playerId).pos) < 2 * od::port::kReviveReach) {
                    WorldMessage revived{WorldMessageType::NetRevived};
                    revived.playerId = target;
                    link->sendReliable(revived);
                }
                break;
            }
            case WorldMessageType::NetSpeaker:
                if (m.netState.size() == 1 && m.playerId < od::port::kPlayerSlots) od::port::eventOfOwner(m.playerId).speakerAnimation = m.netState[0];
                break;
            case WorldMessageType::NetLeave:
                endSharedEvent(m.playerId, {}); // its owner's game left the room's world: its copies end
                dropNetClient(m.playerId);
                break;
            case WorldMessageType::NetAck:
                if (const auto c = netClients.find(m.playerId); c != netClients.end()) c->second.acknowledge(m.netSequence);
                break;
            case WorldMessageType::Improvements: takeImprovements(m); break;
            case WorldMessageType::Stop: stopped = true; break;
            default: break;
            }
        }
        if (link->silent(now)) {
            SDL_Log("world: the coordinator went silent");
            stopped = true;
        }
        if (const od::port::StageRecord now_ = od::port::captureStageRecord(); now_ != lastRecord) {
            lastRecord = now_;
            WorldMessage changed{WorldMessageType::StageState};
            changed.stageRecord = od::port::encodeStageRecord(now_);
            link->sendReliable(changed);
        }
        if (const od::port::GlobalChange change = od::port::globalWatchTake(uint8_t(w.stage)); !change.empty()) {
            WorldMessage changed{WorldMessageType::GlobalChange};
            changed.netState = od::port::encode(change);
            link->sendReliable(changed);
        }
        if (tick % kBriefTicks == 0) {
            WorldBrief brief;
            brief.bossFight = od::port::hudBossGaugeShown() && !od::port::storyOptionalStage(uint8_t(w.stage));
            for (uint8_t id = 0; id < od::port::kPlayerSlots; ++id) {
                if (!od::port::playerPresent(id) || !od::port::playerIsRemote(id)) continue;
                const od::port::Player& p = od::port::playerById(id);
                brief.players.push_back({id, p.pos.x.whole, p.pos.y.whole, p.pos.z.whole, p.rotation.y, p.hitPoints, mirrors[id].from.fields().downed != 0});
            }
            WorldMessage briefMessage{WorldMessageType::PlayerBrief};
            briefMessage.netState = encodeBrief(brief);
            link->sendLatest(briefMessage);
        }
        WorldMessage report{WorldMessageType::Report};
        report.tick = tick;
        for (size_t id = 0; id < od::port::kPlayerSlots; ++id)
            if (od::port::playerPresent(id)) ++report.players;
        link->sendLatest(report);
    };

    uint64_t next = SDL_GetTicksNS(), statsNs = 0, statsMaxNs = 0, tick = 0;
    if (link) {
        link->flush();
        link->defer(); // from the first tick: what a tick says leaves as it ends
    }
    while (view->play && !stopped && (w.ticks == 0 || tick < w.ticks)) {
        if (link) linkTurn(tick);
        const uint64_t at = SDL_GetTicksNS();
        const uint16_t pad = sceneOn ? scenePads.step() : tick < w.pad.size() ? w.pad[size_t(tick)] : uint16_t(0);
        // the directions as the stick the logic reads when no stick is held, as the windowed game hands them
        const float lx = float(((pad & 0x20) != 0) - ((pad & 0x80) != 0));
        const float ly = float(((pad & 0x40) != 0) - ((pad & 0x10) != 0));
        if (!roomOver) { // (a room that is over: only the link, until the coordinator stops this world)
            if (!w.hostAway)
                for (const WorldArgs::Guest& g : w.guests) od::port::remotePlayerState(g.id, guestState(g));
            if (link) playersFromOwners();
            sceneLeftTurn();
            if (w.testEnemyLife >= 0)
                for (size_t i = 0; i < od::port::kAnimatedFieldSlots; ++i)
                    if (od::port::AnimatedActor& a = od::port::animatedPool()[i]; (a.flags & od::port::kActorLive) && a.hitPoints > w.testEnemyLife)
                        a.hitPoints = int16_t(w.testEnemyLife);
            view->playTick(pad, 128, 128, lx, ly);
            if (link) {
                od::port::remotePlayersTalkDone();
                od::port::st16WorldCatchTick();
            }
            netTurn(uint32_t(tick)); // (the scene's end is seen here: what it did is told on this turn still)
        }
        if (view->assetsDirty && !roomOver) {
            view->assetsDirty = false;
            g_inStageSwitch = true;
            holdRoom(current, current.stage, current.sub);
            g_inStageSwitch = false;
        }
        if (link) link->flush(); // the tick's whole say, at once
        const uint64_t cost = SDL_GetTicksNS() - at;
        statsNs += cost;
        statsMaxNs = std::max(statsMaxNs, cost);
        if (++tick % kStatsEvery == 0) {
            SDL_Log("world: tick %llu, tick cost avg %.1f us, max %.1f us, %u live actors", (unsigned long long)tick,
                    double(statsNs) / double(kStatsEvery) * 1e-3, double(statsMaxNs) * 1e-3,
                    od::port::worldDigest().liveActors);
            statsNs = statsMaxNs = 0;
        }
        if (!w.unpaced) {
            next += kTickNs;
            const uint64_t after = SDL_GetTicksNS();
            if (next > after) SDL_DelayNS(next - after);
            else next = after; // late: no burst to catch up, the tick rate falls
        }
    }
    if (link) link->flush(); // (what its last turn said)
    if (w.listActors) { // test instrument: what stands in the room
        const auto list = [](auto& pool, size_t count, od::port::ActorPool kind) {
            for (size_t i = 0; i < count; ++i) {
                if (!(pool[i].flags & od::port::kActorLive)) continue;
                const od::RoutineRef h = od::port::actorHandler(pool[i], kind, false);
                SDL_Log("world actor: %s at %d %d %d", h ? od::routineName(h.id()) : "?", int(pool[i].pos.x.whole), int(pool[i].pos.y.whole),
                        int(pool[i].pos.z.whole));
            }
        };
        list(od::port::animatedPool(), od::port::kAnimatedFieldSlots, od::port::ActorPool::Animated);
        list(od::port::staticPool(), od::port::StaticPool::size(), od::port::ActorPool::Statics);
    }
    if (netStats) netStats->write(uint32_t(tick), od::port::encodePlayerState({}).size());
    const int rc = view->playError.empty() ? 0 : 1;
    if (rc != 0) SDL_Log("world: stopped at tick %llu: %s", (unsigned long long)tick, view->playError.c_str());
    else SDL_Log("world: ended after %llu ticks", (unsigned long long)tick);
    od::port::setPresentationBatch(nullptr);
    od::port::setRemotePlayerFiles(nullptr); // (its files are this loop's)
    od::port::setSoundBackend(nullptr);
    view->mixer.reset();
    return rc;
}

} // namespace

bool worldProcessRequested(int argc, char** argv) {
    for (int i = 1; i < argc; ++i)
        if (std::string_view(argv[i]) == "--world" || std::string_view(argv[i]) == "--world-standby") return true;
    return false;
}

int runWorldProcess(int argc, char** argv) {
    int rc = 1;
    try {
        const WorldArgs w = parseArgs(argc, argv);
        char log[48];
        if (w.standby) std::snprintf(log, sizeof log, "opendash-world-waiting-%d.log", w.linkPort); // (named for its room later)
        else
            std::snprintf(log, sizeof log, w.client ? "opendash-client-ST%02X-%d.log" : "opendash-world-ST%02X-%d.log", w.stage, w.sub);
        startLogFile(log);
        od::content::registerAll(); // the game code dispatches into the content through its registry
        if (!SDL_Init(0)) throw std::runtime_error(SDL_GetError());
        if (const char* base = SDL_GetBasePath()) od::setConfigDir(base);
        rc = run(w);
    } catch (const std::exception& e) {
        SDL_Log("world failed: %s", e.what());
    }
    SDL_Quit();
    return rc;
}

} // namespace od::app
