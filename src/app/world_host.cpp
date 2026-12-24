// The coordinator's worlds (see world_host.hpp).
#include <utility>
#include "app/world_host.hpp"

#include <SDL3/SDL.h>

#include "engine/dat.hpp"
#include "game/actor_movement.hpp"

#include <algorithm>
#include <cstdio>
#include <memory>
#include <span>
#include <stdexcept>
#include <string>

namespace od::app {

namespace {
constexpr uint64_t kKeepAliveNs = 1'000'000'000;
// a world that starts is unheard while it loads its room (under a second as measured): past this it is not coming
constexpr uint64_t kStartSilenceNs = 30'000'000'000;
} // namespace

WorldHost::World::~World() {
    if (!process) return;
    int code = 0;
    if (!SDL_WaitProcess(process, false, &code)) SDL_KillProcess(process, true);
    SDL_DestroyProcess(process);
}

WorldHost::WorldHost(std::filesystem::path exe, std::filesystem::path storySave, int32_t zenny)
    : exe_(std::move(exe)),
      storySave_(!storySave.empty() && std::filesystem::exists(storySave) ? od::readFile(storySave) : std::vector<uint8_t>{}),
      global_(zenny) {}

WorldHost::~WorldHost() {
    for (auto& [room, world] : worlds_) world->link.sendReliable({WorldMessageType::Stop});
    if (standby_) standby_->link.sendReliable({WorldMessageType::Stop});
    const uint64_t until = SDL_GetTicksNS() + 2'000'000'000;
    while (SDL_GetTicksNS() < until) {
        bool settled = true;
        for (auto& [room, world] : worlds_) {
            world->link.poll(SDL_GetTicksNS());
            settled = settled && world->link.settled();
        }
        if (standby_ && standby_->link.hasPeer()) {
            standby_->link.poll(SDL_GetTicksNS());
            settled = settled && standby_->link.settled();
        }
        if (settled) break;
        SDL_DelayNS(5'000'000);
    }
    // ~World: a world that did not take the stop in time is ended
}

WorldHost::World& WorldHost::worldOf(WorldRoom room, const std::vector<uint8_t>& banks) {
    const auto it = worlds_.find(room);
    if (it != worlds_.end()) return *it->second;
    const auto hex = [](std::span<const uint8_t> bytes) {
        std::string out;
        char byte[3];
        for (const uint8_t b : bytes) {
            std::snprintf(byte, sizeof byte, "%02x", unsigned(b));
            out += byte;
        }
        return out;
    };
    char stage[8], sub[8];
    std::snprintf(stage, sizeof stage, "%02X", unsigned(room.stage));
    std::snprintf(sub, sizeof sub, "%d", room.sub);
    // the room's world: its room, what the stage's other worlds hold, what the session's state is by now, the save, the
    // stage's alternate banks the entering player's game holds
    std::vector<std::string> args = {"--world", stage, sub};
    if (const auto it = stageRecords_.find(room.stage); it != stageRecords_.end()) {
        args.push_back("--stage-record");
        args.push_back(hex(od::port::encodeStageRecord(it->second)));
    }
    args.push_back("--global-state");
    args.push_back(hex(od::port::encode(global_.all(uint8_t(room.stage)))));
    if (!banks.empty()) {
        args.push_back("--stage-banks");
        args.push_back(hex(banks));
    }
    if (testEnemyLife_ >= 0) {
        args.push_back("--world-test-enemy-life");
        args.push_back(std::to_string(testEnemyLife_));
    }
    // the process waiting with the game's files loaded takes the room (else one started now): the save first, then the
    // room and what it is told
    std::unique_ptr<World> world;
    const bool waiting = standby_ && !standby_->link.silent(SDL_GetTicksNS());
    if (waiting) {
        world = std::move(standby_);
    } else {
        standby_.reset();
        world = startWorldProcess({"--world-standby"});
    }
    if (!storySave_.empty()) {
        WorldMessage save{WorldMessageType::NetSave};
        save.netState = storySave_;
        world->link.sendReliable(save);
    }
    WorldMessage assign{WorldMessageType::Assign};
    for (const std::string& a : args) {
        assign.netState.insert(assign.netState.end(), a.begin(), a.end());
        assign.netState.push_back(0);
    }
    world->link.sendReliable(assign);
    SDL_Log("coordinator: world ST%s sub %s %s", stage, sub, waiting ? "given to the waiting process" : "started");
    world->startedNs = SDL_GetTicksNS();
    World& placed = *worlds_.emplace(room, std::move(world)).first->second;
    standby_ = startWorldProcess({"--world-standby"}); // the next room's, ready when it is entered
    return placed;
}

std::unique_ptr<WorldHost::World> WorldHost::startWorldProcess(const std::vector<std::string>& args) {
    auto world = std::make_unique<World>();
    char port[8];
    std::snprintf(port, sizeof port, "%u", unsigned(world->link.port()));
    const std::string exe = exe_.string();
    std::vector<const char*> argv = {exe.c_str()};
    for (const std::string& a : args) argv.push_back(a.c_str());
    argv.push_back("--world-link");
    argv.push_back(port);
    argv.push_back(nullptr);
    world->process = SDL_CreateProcess(argv.data(), false);
    if (!world->process) throw std::runtime_error(std::string("world process: ") + SDL_GetError());
    tellImprovements(*world);
    return world;
}

void WorldHost::tellImprovements(World& world) {
    WorldMessage m{WorldMessageType::Improvements};
    od::port::Improvements on = od::port::improvements();
    on.freeAim = true; // (each player's own: a game with the original controls sends no ray)
    m.netState = {od::port::improvementBits(on)};
    world.link.sendReliable(m);
}

void WorldHost::dropEmptiedStage(int stage) {
    for (const auto& [room, world] : worlds_)
        if (room.stage == stage) return;
    global_.dropStage(uint8_t(stage));
    if (stageRecords_.erase(stage)) SDL_Log("coordinator: ST%02X emptied, its enemies are back", unsigned(stage));
}

void WorldHost::removeFromWorld(uint8_t playerId) {
    const std::optional<WorldRoom> was = playerRoom_.at(playerId);
    if (!was) return;
    playerRoom_[playerId].reset();
    briefs_[playerId].reset();
    gateLeave(playerId);
    if (invite_ && invite_->owner == playerId) { // (the one who would talk has left the room: nothing waits)
        inviteEnd();
        if (gate_ && gate_->invite) gate_.reset();
    } else if (invite_ && invite_->invited.erase(playerId) != 0) {
        inviteTell(playerId, false, invite_->owner);
    }
    const auto it = worlds_.find(*was);
    if (it == worlds_.end()) return;
    World& world = *it->second;
    std::erase(world.players, playerId);
    if (!world.players.empty()) {
        WorldMessage m{WorldMessageType::Leave};
        m.playerId = playerId;
        world.link.sendReliable(m);
        return;
    }
    world.link.sendReliable({WorldMessageType::Stop}); // its last player: the room is empty
    SDL_Log("coordinator: world ST%02X sub %d stopping", unsigned(was->stage), was->sub);
    stopping_.push_back(std::move(it->second));
    worlds_.erase(it);
    dropEmptiedStage(was->stage);
}

void WorldHost::enter(uint8_t playerId, WorldRoom room, const std::vector<uint8_t>& playerState, const std::vector<uint8_t>& banks,
                      uint8_t entry) {
    entry_.at(playerId) = entry; // (the same room bound again: its world tells it all anew, after this)
    if (playerRoom_.at(playerId) == room) return;
    World& world = worldOf(room, banks); // before the old world goes: a move inside a stage does not empty it
    if (const auto from = playerRoom_.at(playerId)) {
        WorldMessage leaving{WorldMessageType::NetLeave};
        leaving.playerId = playerId;
        worlds_.at(*from)->link.sendReliable(leaving);
    }
    removeFromWorld(playerId);
    WorldMessage m{WorldMessageType::Join};
    m.playerId = playerId;
    m.playerState = playerState;
    world.link.sendReliable(m);
    world.players.push_back(playerId);
    playerRoom_[playerId] = room;
}

void WorldHost::state(uint8_t playerId, const std::vector<uint8_t>& playerState) {
    const std::optional<WorldRoom> room = playerRoom_.at(playerId);
    if (!room) return;
    WorldMessage m{WorldMessageType::State};
    m.playerId = playerId;
    m.playerState = playerState;
    worlds_.at(*room)->link.sendLatest(m);
}

void WorldHost::leave(uint8_t playerId) { removeFromWorld(playerId); }

void WorldHost::netJoin(uint8_t client) {
    const std::optional<WorldRoom> room = playerRoom_.at(client);
    if (!room) return;
    // what came from the room they left is over; where the coordinator sends them is not
    std::erase_if(netInbox_.at(client), [](const WorldMessage& held) {
        return held.type != WorldMessageType::NetMoveTo && held.type != WorldMessageType::NetInvite;
    });
    WorldMessage m{WorldMessageType::NetJoin};
    m.playerId = client;
    worlds_.at(*room)->link.sendReliable(m);
    WorldMessage state{WorldMessageType::GlobalChange}; // what has happened in the session by now
    state.playerId = client;
    state.netState = od::port::encode(global_.all(uint8_t(room->stage)));
    netInbox_.at(client).push_back(std::move(state));
}

void WorldHost::globalChanged(const od::port::GlobalChange& change, const World* fromWorld, std::optional<uint8_t> fromPlayer) {
    const od::port::GlobalMaster::Out out = global_.merge(change);
    for (const od::port::GlobalChange* c : {&out.shared, &out.stage})
        for (const od::port::GlobalChange::Bits& bits : c->flags)
            SDL_Log("coordinator: flags of byte %03x: set %02x, cleared %02x", unsigned(bits.byte), unsigned(bits.set), unsigned(bits.clear));
    if (out.zenny) SDL_Log("coordinator: zenny %d", int(*out.zenny));
    const auto withZenny = [&](od::port::GlobalChange c) {
        c.zennyNow = out.zenny;
        return c;
    };
    const std::vector<uint8_t> shared = od::port::encode(withZenny(out.shared));
    od::port::GlobalChange both = out.shared;
    both.flags.insert(both.flags.end(), out.stage.flags.begin(), out.stage.flags.end());
    const std::vector<uint8_t> inStage = od::port::encode(withZenny(both));
    od::port::GlobalChange justZenny;
    justZenny.stage = change.stage;
    const std::vector<uint8_t> zenny = od::port::encode(withZenny(justZenny));
    const bool nothingShared = out.shared.empty() && !out.zenny, nothingInStage = both.empty() && !out.zenny;
    for (auto& [room, world] : worlds_) {
        const bool here = room.stage == change.stage;
        WorldMessage m{WorldMessageType::GlobalChange};
        if (world.get() == fromWorld) {
            if (!out.zenny) continue;
            m.netState = zenny;
        } else if (here) {
            if (nothingInStage) continue;
            m.netState = inStage;
        } else {
            if (nothingShared) continue;
            m.netState = shared;
        }
        world->link.sendReliable(m);
    }
    for (uint8_t id = 0; id < kPlayers; ++id) {
        const std::optional<WorldRoom> room = playerRoom_[id];
        if (!room) continue;
        WorldMessage m{WorldMessageType::GlobalChange};
        m.playerId = id;
        if (fromPlayer == id) {
            if (!out.zenny) continue;
            m.netState = zenny;
        } else if (room->stage == change.stage) {
            if (nothingInStage) continue;
            m.netState = inStage;
        } else {
            if (nothingShared) continue;
            m.netState = shared;
        }
        netInbox_[id].push_back(std::move(m));
    }
}

void WorldHost::globalFromPlayer(uint8_t playerId, std::span<const uint8_t> bytes) {
    const std::optional<WorldRoom> room = playerRoom_.at(playerId);
    if (!room) return;
    if (auto change = od::port::decodeGlobalChange(bytes)) {
        change->stage = uint8_t(room->stage);
        globalChanged(*change, nullptr, playerId);
    }
}

std::vector<WorldMessage> WorldHost::takeNet(uint8_t client) { return std::exchange(netInbox_.at(client), {}); }

void WorldHost::netSend(uint8_t client, WorldMessageType type, std::vector<uint8_t> bytes) {
    const std::optional<WorldRoom> room = playerRoom_.at(client);
    if (!room) return;
    WorldMessage m{type};
    m.playerId = client;
    m.netState = std::move(bytes);
    worlds_.at(*room)->link.sendReliable(m);
}

void WorldHost::netSendLatest(uint8_t client, WorldMessageType type, std::vector<uint8_t> bytes) {
    const std::optional<WorldRoom> room = playerRoom_.at(client);
    if (!room) return;
    WorldMessage m{type};
    m.playerId = client;
    m.netState = std::move(bytes);
    worlds_.at(*room)->link.sendLatest(m);
}

void WorldHost::netAck(uint8_t client, uint16_t sequence) {
    const std::optional<WorldRoom> room = playerRoom_.at(client);
    if (!room) return;
    WorldMessage m{WorldMessageType::NetAck};
    m.playerId = client;
    m.netSequence = sequence;
    worlds_.at(*room)->link.sendLatest(m);
}

void WorldHost::moveTo(uint8_t playerId, const std::vector<uint8_t>& move) {
    WorldMessage m{WorldMessageType::NetMoveTo};
    m.playerId = playerId;
    m.netState = move;
    // the room it was meant in: a game that has left it since takes no move of it
    const std::optional<WorldRoom> from = playerRoom_.at(playerId);
    m.netState.push_back(from ? uint8_t(from->stage) : uint8_t(0xff));
    m.netState.push_back(from ? uint8_t(from->sub) : uint8_t(0xff));
    netInbox_.at(playerId).push_back(std::move(m));
}

namespace {
// the place of the k-th player arriving through one move: the first at it, each next one beside the one before, as a
// joining player is placed beside the host
std::vector<uint8_t> arrivalBeside(std::vector<uint8_t> move, size_t k) {
    // the k-th one a step further along the way in (the arrival's facing): the place an exit gives is just past its
    // door, facing into the room -- a step aside of a narrow door is in its wall or out of the room
    constexpr int kStep = 0x80;
    if (move.size() < 10 || k == 0) return move;
    const auto half = [&](size_t at) { return int16_t(uint16_t(move[at] | move[at + 1] << 8)); };
    int16_t at[3] = {half(2), half(4), half(6)};
    od::port::moveAlongYaw16(at, half(8), 0, 0, kStep * int(k));
    for (size_t q = 0; q < 3; ++q) {
        move[2 + q * 2] = uint8_t(at[q]);
        move[3 + q * 2] = uint8_t(uint16_t(at[q]) >> 8);
    }
    return move;
}
} // namespace

void WorldHost::alert(const std::string& text) {
    SDL_Log("coordinator: %s", text.c_str());
    for (uint8_t id = 0; id < kPlayers; ++id) {
        if (id != 0 && !playerRoom_[id]) continue;
        WorldMessage m{WorldMessageType::NetAlert};
        m.playerId = id;
        m.netState.assign(text.begin(), text.end());
        netInbox_[id].push_back(std::move(m));
    }
}

void WorldHost::gateNotice(const std::string& text) {
    for (uint8_t id = 0; id < kPlayers; ++id) {
        if (!playerRoom_[id]) continue;
        WorldMessage m{WorldMessageType::NetNotice};
        m.playerId = id;
        m.netState.assign(text.begin(), text.end());
        netInbox_[id].push_back(std::move(m));
    }
}

void WorldHost::gateAsk(uint8_t playerId, const std::vector<uint8_t>& move) {
    if (move.size() != 13) return;
    if (gate_ && gate_->scene) return; // a scene comes first
    if (!gate_) {
        Gate g;
        g.mission = move[12] != 0;
        g.move.assign(move.begin(), move.begin() + 12);
        g.first = playerId;
        gate_ = g;
    }
    gate_->waiting.insert(playerId);
    SDL_Log("coordinator: player %u waits at the exit to ST%02X sub %u%s", unsigned(playerId), unsigned(gate_->move[0]),
            unsigned(gate_->move[1]), gate_->mission ? " (a mission's)" : "");
}

void WorldHost::storyMove(uint8_t playerId, const std::vector<uint8_t>& move) {
    if (move.size() < 12) return;
    const std::vector<uint8_t> where(move.begin(), move.begin() + 12);
    SDL_Log("coordinator: player %u's story goes to ST%02X sub %u: everyone goes", unsigned(playerId), unsigned(where[0]), unsigned(where[1]));
    size_t k = 1; // beside the one who goes there by its own
    for (uint8_t id = 0; id < kPlayers; ++id)
        if (id != playerId && playerRoom_[id]) moveTo(id, arrivalBeside(where, k++));
}

void WorldHost::inviteTell(uint8_t playerId, bool on, uint8_t owner) {
    WorldMessage m{WorldMessageType::NetInvite};
    m.playerId = playerId;
    m.netState = {uint8_t(on ? 1 : 0), owner};
    netInbox_.at(playerId).push_back(std::move(m));
}

void WorldHost::inviteEnd() {
    if (!invite_) return;
    for (const uint8_t id : invite_->invited) inviteTell(id, false, invite_->owner);
    invite_.reset();
}

void WorldHost::inviteAccept(uint8_t playerId) {
    // (one whose invitation is over, or who is there already, is not moved; one who takes it is asked no more)
    if (!invite_ || invite_->invited.erase(playerId) == 0) return;
    inviteTell(playerId, false, invite_->owner);
    if (!playerRoom_.at(playerId) || playerRoom_[playerId] == invite_->room || !briefs_[invite_->owner]) return;
    SDL_Log("coordinator: player %u goes to player %u's talk in ST%02X sub %d", unsigned(playerId), unsigned(invite_->owner),
            unsigned(invite_->room.stage), invite_->room.sub);
    const WorldBrief::Entry& e = *briefs_[invite_->owner]; // beside the one who talks, as a scene brings its players
    const int16_t x = int16_t(e.x + 0x80);
    moveTo(playerId, {uint8_t(invite_->room.stage), uint8_t(invite_->room.sub), uint8_t(x), uint8_t(uint16_t(x) >> 8), uint8_t(e.y),
                      uint8_t(uint16_t(e.y) >> 8), uint8_t(e.z), uint8_t(uint16_t(e.z) >> 8), uint8_t(e.yaw), uint8_t(uint16_t(e.yaw) >> 8), 2, 0x11});
}

void WorldHost::gateLeave(uint8_t playerId) {
    if (!gate_ || gate_->scene) return;
    gate_->waiting.erase(playerId);
    SDL_Log("coordinator: player %u walked off the exit", unsigned(playerId));
    if (gate_->waiting.empty()) gate_.reset();
}

void WorldHost::gateForce(uint64_t nowNs) {
    constexpr uint64_t kForceCountdownNs = 5'000'000'000;
    if (gate_ && gate_->forceAtNs == 0) gate_->forceAtNs = nowNs + kForceCountdownNs;
}

void WorldHost::sceneGate(WorldRoom room) {
    // a scene (an event of everyone's) wants the room: who is here is waiting for the rest
    const auto it = worlds_.find(room);
    if (it == worlds_.end()) return;
    Gate g;
    g.scene = true;
    g.room = room;
    g.first = it->second->players.empty() ? uint8_t(0) : it->second->players[0];
    gate_ = g;
}

void WorldHost::eventGate(WorldRoom room, uint8_t owner) {
    if (worlds_.find(room) == worlds_.end()) return;
    Gate g;
    g.scene = true;
    g.invite = true;
    g.room = room;
    g.first = owner;
    gate_ = g;
    invite_ = Invite{room, owner, {}};
    for (uint8_t id = 0; id < kPlayers; ++id) {
        if (id == owner || !playerRoom_[id] || playerRoom_[id] == room) continue;
        invite_->invited.insert(id);
        inviteTell(id, true, owner);
    }
}

void WorldHost::gateTurn(uint64_t nowNs) {
    while (!gate_ && !sceneAsks_.empty()) sceneGate(sceneAsks_.extract(sceneAsks_.begin()).value());
    while (!gate_ && !eventAsks_.empty()) {
        const auto ask = eventAsks_.extract(eventAsks_.begin());
        eventGate(ask.key(), ask.mapped());
    }
    if (!gate_) return;
    Gate& g = *gate_;
    size_t all = 0, here = 0;
    for (uint8_t id = 0; id < kPlayers; ++id) {
        if (!playerRoom_[id] || (briefs_[id] && briefs_[id]->downed)) continue;
        ++all;
        if (g.scene ? playerRoom_[id] == g.room : g.waiting.count(id) != 0) ++here;
    }
    // a scene brings everyone to its room (it is everyone's); a door's gate, with the session's teleport option
    const bool bring = (g.scene || gateTeleport_) && !g.mission && !g.invite;
    if (bring) {
        if (g.scene) { // next to who is there
            for (uint8_t id = 0; id < kPlayers; ++id) {
                if (!playerRoom_[id] || playerRoom_[id] == g.room || !briefs_[g.first] || g.brought.count(id) != 0) continue;
                g.brought.insert(id);
                const WorldBrief::Entry& e = *briefs_[g.first];
                const int16_t x = int16_t(e.x + 0x80);
                moveTo(id, {uint8_t(g.room.stage), uint8_t(g.room.sub), uint8_t(x), uint8_t(uint16_t(x) >> 8), uint8_t(e.y), uint8_t(uint16_t(e.y) >> 8), uint8_t(e.z),
                            uint8_t(uint16_t(e.z) >> 8), uint8_t(e.yaw), uint8_t(uint16_t(e.yaw) >> 8), 2, 0x11});
            }
        } else { // through the door with who asked
            size_t k = 0;
            for (uint8_t id = 0; id < kPlayers; ++id)
                if (playerRoom_[id]) moveTo(id, arrivalBeside(g.move, k++));
            gate_.reset();
            return;
        }
    }
    const bool forced = g.forceAtNs != 0 && nowNs >= g.forceAtNs;
    if (here >= all || forced) {
        if (g.scene) {
            if (const auto it = worlds_.find(g.room); it != worlds_.end()) it->second->link.sendReliable({WorldMessageType::NetSceneGo});
            if (g.invite) inviteEnd(); // (it starts: whoever did not come is invited no more)
        } else if (g.mission && forced && playerRoom_[g.first]) {
            // a mission is one world: a forced start takes its whole room along
            const WorldRoom room = *playerRoom_[g.first];
            size_t k = 0;
            for (uint8_t id = 0; id < kPlayers; ++id)
                if (playerRoom_[id] == room) moveTo(id, arrivalBeside(g.move, k++));
        } else {
            size_t k = 0;
            for (const uint8_t id : g.waiting)
                if (playerRoom_[id]) moveTo(id, arrivalBeside(g.move, k++));
        }
        gate_.reset();
        return;
    }
    if (nowNs < g.nextNoticeNs) return;
    g.nextNoticeNs = nowNs + 500'000'000;
    if (!g.scene && playerRoom_[g.first] && briefs_[g.first]) {
        // the door glows for those in its room
        const WorldBrief::Entry& e = *briefs_[g.first];
        for (uint8_t id = 0; id < kPlayers; ++id) {
            if (playerRoom_[id] != playerRoom_[g.first]) continue;
            WorldMessage glow{WorldMessageType::NetGateGlow};
            glow.playerId = id;
            glow.netState = {uint8_t(e.x), uint8_t(uint16_t(e.x) >> 8), uint8_t(e.y), uint8_t(uint16_t(e.y) >> 8), uint8_t(e.z), uint8_t(uint16_t(e.z) >> 8)};
            netInbox_[id].push_back(std::move(glow));
        }
    }
    char text[96];
    const std::string name = !names_[g.first].empty() ? names_[g.first] : g.first == 0 ? "The host" : "Player " + std::to_string(int(g.first));
    if (g.forceAtNs != 0)
        std::snprintf(text, sizeof text, "Starting in %d", int((g.forceAtNs - nowNs) / 1'000'000'000) + 1);
    else if (g.mission)
        std::snprintf(text, sizeof text, "%s is waiting at the exit (%zu/%zu)", name.c_str(), here, all);
    else
        std::snprintf(text, sizeof text, "%s is waiting (%zu/%zu)", name.c_str(), here, all);
    gateNotice(text);
}

void WorldHost::poll(uint64_t nowNs) {
    if (!(toldImprovements_ == od::port::improvements())) {
        toldImprovements_ = od::port::improvements();
        for (const auto& [room, world] : worlds_) tellImprovements(*world);
        if (standby_) tellImprovements(*standby_);
    }
    for (auto it = worlds_.begin(); it != worlds_.end();) {
        World& world = *it->second;
        for (const WorldMessage& m : world.link.poll(nowNs)) {
            if (world.startedNs != 0) {
                SDL_Log("coordinator: the world of ST%02X sub %d answers %llu ms after its start", unsigned(it->first.stage), it->first.sub,
                        static_cast<unsigned long long>((SDL_GetTicksNS() - world.startedNs) / 1'000'000));
                world.startedNs = 0;
            }
            if (m.type == WorldMessageType::Report) {
                world.report = WorldReport{m.tick, m.players};
                world.running = true;
            }
            if ((m.type == WorldMessageType::NetEvents || m.type == WorldMessageType::NetUpdate ||
                 m.type == WorldMessageType::NetHit || m.type == WorldMessageType::NetShotHit ||
                 m.type == WorldMessageType::NetPlayer || m.type == WorldMessageType::NetPlayerAck ||
                 m.type == WorldMessageType::NetGift || m.type == WorldMessageType::NetEventStart ||
                 m.type == WorldMessageType::NetEventPad || m.type == WorldMessageType::NetEventEnd ||
                 m.type == WorldMessageType::NetRevived || m.type == WorldMessageType::NetPresent ||
                 m.type == WorldMessageType::NetSceneStart || m.type == WorldMessageType::NetScenePad ||
                 m.type == WorldMessageType::NetSceneEnd || m.type == WorldMessageType::NetHold ||
                 m.type == WorldMessageType::NetWarp || m.type == WorldMessageType::NetScreen ||
                 m.type == WorldMessageType::NetRoomPlayer || m.type == WorldMessageType::NetEquip ||
                 m.type == WorldMessageType::NetGauges || m.type == WorldMessageType::NetLifted ||
                 m.type == WorldMessageType::NetStageBanks) &&
                m.playerId < kPlayers &&
                playerRoom_[m.playerId] == it->first) {
                netInbox_[m.playerId].push_back(m);
                netInbox_[m.playerId].back().entry = entry_[m.playerId];
            }
            if (m.type == WorldMessageType::NetInvite) {
                // an event of everyone's waits there for everyone (its gate, by invitation), or waits no more
                const bool on = !m.netState.empty() && m.netState[0] != 0 && m.playerId < kPlayers;
                if (!on) {
                    eventAsks_.erase(it->first);
                    if (gate_ && gate_->invite && gate_->room == it->first) {
                        inviteEnd();
                        gate_.reset();
                    }
                } else if (gate_) {
                    eventAsks_[it->first] = m.playerId; // another gate is on: this one comes after it
                } else {
                    eventGate(it->first, m.playerId);
                }
                continue;
            }
            if (m.type == WorldMessageType::NetSceneGate) {
                if (gate_ && !gate_->scene) {
                    sceneAsks_.insert(it->first); // a door's gate is on: the scene's (an event's of everyone's) comes after it
                } else if (!gate_) {
                    sceneGate(it->first);
                }
                continue;
            }
            if (m.type == WorldMessageType::NetWorldExit) {
                // everyone in the room goes where the scene or the room's logic takes them
                SDL_Log("coordinator: the world of ST%02X sub %d sends its players on", unsigned(it->first.stage), it->first.sub);
                size_t k = 0;
                for (const uint8_t id : world.players) {
                    WorldMessage move{WorldMessageType::NetMoveTo};
                    move.playerId = id;
                    move.netState = arrivalBeside(m.netState, k++);
                    move.netState.push_back(uint8_t(it->first.stage)); // (moveTo)
                    move.netState.push_back(uint8_t(it->first.sub));
                    netInbox_[id].push_back(std::move(move));
                }
                continue;
            }
            if (m.type == WorldMessageType::PlayerBrief) {
                if (const auto brief = decodeBrief(m.netState)) {
                    if (bool& fight = bossFight_[it->first]; fight != brief->bossFight) {
                        fight = brief->bossFight;
                        SDL_Log("coordinator: ST%02X sub %d: a story boss fight %s", unsigned(it->first.stage), it->first.sub, fight ? "starts" : "ends");
                        for (const uint8_t id : world.players) {
                            WorldMessage notice{WorldMessageType::NetBossFight};
                            notice.playerId = id;
                            notice.netState = {uint8_t(fight ? 1 : 0)};
                            netInbox_[id].push_back(std::move(notice));
                        }
                    }
                    for (const WorldBrief::Entry& e : brief->players)
                        if (e.id < kPlayers && playerRoom_[e.id] == it->first) briefs_[e.id] = e;
                }
                continue;
            }
            if (m.type == WorldMessageType::GlobalChange) {
                if (auto change = od::port::decodeGlobalChange(m.netState)) {
                    change->stage = uint8_t(it->first.stage);
                    globalChanged(*change, &world, std::nullopt);
                }
                continue;
            }
            if (m.type != WorldMessageType::StageState) continue;
            const auto changed = od::port::decodeStageRecord(m.stageRecord);
            if (!changed) continue;
            const int stage = it->first.stage;
            const auto held = stageRecords_.find(stage);
            const od::port::StageRecord merged =
                held == stageRecords_.end() ? *changed : od::port::mergeStageRecord(held->second, *changed);
            stageRecords_[stage] = merged;
            WorldMessage out{WorldMessageType::StageState}; // to the stage's other worlds
            out.stageRecord = od::port::encodeStageRecord(merged);
            for (auto& [room, other] : worlds_)
                if (room.stage == stage && other.get() != &world) other->link.sendReliable(out);
        }
        if (nowNs - world.lastKeepAliveNs >= kKeepAliveNs) {
            world.lastKeepAliveNs = nowNs;
            world.link.sendLatest({WorldMessageType::KeepAlive});
        }
        // a world that ended on its own (it failed), or that answers no more (a running one reports every tick; one that
        // starts loads its room first, unheard meanwhile): its players have no world until they enter again
        const bool ended = !world.process || SDL_WaitProcess(world.process, false, nullptr);
        const bool unheard = !ended && world.link.quietNs(nowNs) > (world.running ? WorldLink::kSilenceNs : kStartSilenceNs);
        if (!ended && !unheard) {
            ++it;
            continue;
        }
        {
            char text[160];
            std::snprintf(text, sizeof text, "The world of ST%02X sub %d %s (opendash-world-ST%02X-%d.log)", unsigned(it->first.stage),
                          it->first.sub, ended ? "stopped" : "answers no more", unsigned(it->first.stage), it->first.sub);
            alert(text);
        }
        for (uint8_t id : world.players) playerRoom_[id].reset();
        eventAsks_.erase(it->first);
        if (invite_ && invite_->room == it->first) {
            inviteEnd();
            if (gate_ && gate_->invite) gate_.reset();
        }
        const int stage = it->first.stage;
        it = worlds_.erase(it);
        dropEmptiedStage(stage);
    }
    if (standby_) { // the waiting process: kept alive; one that ended (or never answered) is replaced at the next room
        (void)standby_->link.poll(nowNs);
        if (nowNs - standby_->lastKeepAliveNs >= kKeepAliveNs) {
            standby_->lastKeepAliveNs = nowNs;
            standby_->link.sendLatest({WorldMessageType::KeepAlive});
        }
        if (SDL_WaitProcess(standby_->process, false, nullptr)) {
            SDL_Log("coordinator: the waiting world process ended");
            standby_.reset();
        }
    }
    gameOverTurn();
    gateTurn(nowNs);
    if (briefs_[0])
        for (uint8_t id = 1; id < kPlayers; ++id)
            if (joining_[id]) placeNextToHost(id);
    std::erase_if(stopping_, [&](const std::unique_ptr<World>& world) {
        world->link.poll(nowNs); // the stop is resent until taken
        return SDL_WaitProcess(world->process, false, nullptr);
    });
}

std::vector<uintptr_t> WorldHost::socketHandles() const {
    std::vector<uintptr_t> out;
    for (const auto& [room, world] : worlds_) out.push_back(world->link.socketHandle());
    if (standby_) out.push_back(standby_->link.socketHandle());
    for (const std::unique_ptr<World>& world : stopping_) out.push_back(world->link.socketHandle());
    return out;
}

bool WorldHost::midBurst() const {
    for (const auto& [room, world] : worlds_)
        if (world->link.midBurst()) return true;
    return false;
}

void WorldHost::gameOverTurn() {
    bool anyone = false, allDown = true;
    for (uint8_t id = 0; id < kPlayers; ++id) {
        if (!playerRoom_[id]) continue;
        anyone = true;
        allDown = allDown && briefs_[id] && briefs_[id]->downed;
    }
    if (!anyone || !allDown) {
        gameOverSent_ = false;
        return;
    }
    if (gameOverSent_) return;
    gameOverSent_ = true;
    SDL_Log("coordinator: everyone is down");
    everyoneDown_ = true;
}

bool WorldHost::takeEveryoneDown() { return std::exchange(everyoneDown_, false); }

void WorldHost::reloadFrom(const std::vector<uint8_t>& save) {
    inviteEnd();
    eventAsks_.clear();
    for (auto& [room, world] : worlds_) {
        world->link.sendReliable({WorldMessageType::Stop});
        stopping_.push_back(std::move(world));
    }
    worlds_.clear();
    for (uint8_t id = 0; id < kPlayers; ++id) {
        playerRoom_[id].reset();
        briefs_[id].reset();
        joining_[id] = false;
        netInbox_[id].clear();
    }
    stageRecords_.clear();
    bossFight_.clear();
    gate_.reset();
    gameOverSent_ = false;
    global_ = od::port::GlobalMaster(od::port::saveZenny(save));
    storySave_ = save;
}

void WorldHost::testClearFlag(uint32_t flag) {
    od::port::GlobalChange c;
    c.flags.push_back({uint16_t(flag >> 3), 0, uint8_t(1u << (flag & 7))});
    global_.merge(c);
}

void WorldHost::testFlagNow(uint32_t flag, bool set, uint8_t stage) {
    od::port::GlobalChange c;
    c.stage = stage;
    const uint8_t bit = uint8_t(1u << (flag & 7));
    c.flags.push_back({uint16_t(flag >> 3), set ? bit : uint8_t(0), set ? uint8_t(0) : bit});
    globalChanged(c, nullptr, std::nullopt);
}

void WorldHost::testStory(uint8_t story) {
    od::port::GlobalChange c;
    c.values = {{0, story}, {1, story}};
    global_.merge(c);
}

void WorldHost::placeNextToHost(uint8_t playerId) {
    if (playerId == 0) return;
    if (!playerRoom_[0] || !briefs_[0]) {
        joining_[playerId] = true;
        return;
    }
    joining_[playerId] = false;
    constexpr int kBeside = 0x80;
    const WorldBrief::Entry& e = *briefs_[0];
    WorldMessage move{WorldMessageType::NetMoveTo};
    move.playerId = playerId;
    const int16_t x = int16_t(e.x + kBeside);
    move.netState = {uint8_t(playerRoom_[0]->stage), uint8_t(playerRoom_[0]->sub), uint8_t(x), uint8_t(uint16_t(x) >> 8), uint8_t(e.y), uint8_t(uint16_t(e.y) >> 8),
                     uint8_t(e.z), uint8_t(uint16_t(e.z) >> 8), uint8_t(e.yaw), uint8_t(uint16_t(e.yaw) >> 8), 2, 0x11};
    netInbox_[playerId].push_back(std::move(move));
}

void WorldHost::respawnAsk(uint8_t playerId) {
    const std::optional<WorldRoom> room = playerRoom_.at(playerId);
    if (!room) return;
    if (const auto fight = bossFight_.find(*room); fight != bossFight_.end() && fight->second) return;
    std::optional<uint8_t> beside;
    for (uint8_t id = 0; id < kPlayers; ++id) {
        if (id == playerId || !playerRoom_[id] || !briefs_[id] || briefs_[id]->downed) continue;
        if (!beside || playerRoom_[id] == room) beside = id;
        if (playerRoom_[id] == room) break;
    }
    if (!beside) return;
    const WorldBrief::Entry& e = *briefs_[*beside];
    const WorldRoom to = *playerRoom_[*beside];
    WorldBrief where; // the teammate's place, in the form of an entry
    where.players.push_back(e);
    WorldMessage m{WorldMessageType::NetRespawnAt};
    m.playerId = playerId;
    m.netState = {uint8_t(to.stage), uint8_t(to.sub)};
    const std::vector<uint8_t> place = encodeBrief(where);
    m.netState.insert(m.netState.end(), place.begin(), place.end());
    netInbox_[playerId].push_back(std::move(m));
}

std::optional<od::port::StageRecord> WorldHost::stageRecord(int stage) const {
    const auto it = stageRecords_.find(stage);
    return it == stageRecords_.end() ? std::nullopt : std::optional(it->second);
}

std::optional<WorldReport> WorldHost::report(WorldRoom room) const {
    const auto it = worlds_.find(room);
    return it == worlds_.end() ? std::nullopt : it->second->report;
}

} // namespace od::app
