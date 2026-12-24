// The coordinator's worlds: one process per occupied room, started when the first player
// enters it and stopped when the last one leaves. Runs between frames in the host's game.
#pragma once

#include <array>
#include <cstdint>
#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <vector>

#include "app/world_link.hpp"
#include "game/global_state.hpp"
#include "game/improvements.hpp"
#include "game/stage_record.hpp"

struct SDL_Process;

namespace od::app {

// A room: a stage and a sub-room
struct WorldRoom {
    int stage = 0, sub = 0;
    friend auto operator<=>(const WorldRoom&, const WorldRoom&) = default;
};

// What a world last said of itself
struct WorldReport {
    uint64_t tick = 0;
    uint8_t players = 0;
};

class WorldHost {
public:
    static constexpr size_t kPlayers = 8;

    // exe: the game's executable; storySave: the save image the worlds start from (empty: a new game's state)
    WorldHost(std::filesystem::path exe, std::filesystem::path storySave, int32_t zenny = 0);
    ~WorldHost(); // every world stopped

    // the player enters the room in this state (from another room, if they were in one): its world starts if it has none
    // ... its game holding these stage banks (app/stage_banks, encoded): a world started for them starts with them
    // (entry: the player's game's count of its entries, WorldMessage::entry: what the worlds tell it from here on carries it)
    void enter(uint8_t playerId, WorldRoom room, const std::vector<uint8_t>& playerState, const std::vector<uint8_t>& banks = {},
               uint8_t entry = 0);
    // the player's state of this tick, to their world
    void state(uint8_t playerId, const std::vector<uint8_t>& playerState);
    // the player is out of the session: the world they were in stops if they were its last
    void leave(uint8_t playerId);
    // the network state of the world the client's player is in (game/world_net_state): the client wants it, what came for it
    // since the last call, what it holds
    void netJoin(uint8_t client);
    std::vector<WorldMessage> takeNet(uint8_t client);
    void netAck(uint8_t client, uint16_t sequence);
    // what must arrive, to the world the client's player is in (a fire, a report)
    void netSend(uint8_t client, WorldMessageType type, std::vector<uint8_t> bytes);
    // ... what the next one replaces (a player's state, its acknowledgement)
    void netSendLatest(uint8_t client, WorldMessageType type, std::vector<uint8_t> bytes);
    // what the session shares changed in this player's game
    void globalFromPlayer(uint8_t playerId, std::span<const uint8_t> bytes);
    // one who is down asks to come back next to a standing teammate: told where, unless nobody stands or a story boss is
    // being fought where they are
    void respawnAsk(uint8_t playerId);
    // a player who has just joined the session: told to come next to the host's Mega Man
    void placeNextToHost(uint8_t playerId);
    // everyone is down, once: the players told by the caller. Every world stops and the session's state goes back to this save
    bool takeEveryoneDown();
    void reloadFrom(const std::vector<uint8_t>& save);
    // the save a world started from now on starts from (the host's live state; the running worlds go on). It goes to the
    // world's process over its link, never through a file another room's entry could be rewriting as the world reads it
    void setSave(std::vector<uint8_t> save) { storySave_ = std::move(save); }
    // test instrument: this flag is clear from the session's start, whatever the save says
    void testClearFlag(uint32_t flag);
    // ... or set it now, told to the worlds as a change of the session
    void testFlagNow(uint32_t flag, bool set, uint8_t stage);
    // test instrument: the story's value from the session's start
    void testStory(uint8_t story);
    // test instrument: the worlds started from here on hold their enemies' life at this most (a fight's end in reach)
    void testEnemyLife(int life) { testEnemyLife_ = life; }
    // The gates. Teleport: those far away are brought at once; else they are waited for
    void setGateTeleport(bool teleport) { gateTeleport_ = teleport; }
    // what went wrong, in the log and on every player's screen
    void alert(const std::string& text);
    void setPlayerName(uint8_t playerId, const std::string& name) { names_.at(playerId) = name; }
    void gateAsk(uint8_t playerId, const std::vector<uint8_t>& move);
    void gateLeave(uint8_t playerId);
    // this player's own event or scene goes to another room (move: as a gate's ask): everyone else in the session goes too
    void storyMove(uint8_t playerId, const std::vector<uint8_t>& move);
    // the host starts it without those missing, after a visible countdown
    void gateForce(uint64_t nowNs);
    // a player takes the invitation to the event of everyone's that waits for them (NetInvite): brought beside its owner
    void inviteAccept(uint8_t playerId);
    // the turn between frames: the links, the worlds' reports, the keep-alives; a world that ended on its own is forgotten
    void poll(uint64_t nowNs);

    // the sockets of every world's link, for one who waits for what the worlds send (UdpSocket::waitAnyReadable)
    std::vector<uintptr_t> socketHandles() const;

    // a world's tick is still arriving (WorldLink::midBurst): what it says to its players is not whole yet
    bool midBurst() const;

    size_t worldCount() const { return worlds_.size(); }
    std::optional<WorldRoom> roomOf(uint8_t playerId) const { return playerRoom_.at(playerId); }
    // the room's world's last report (none before its first, or with no world)
    std::optional<WorldReport> report(WorldRoom room) const;
    // the stage's record while someone is in the stage (none once it has emptied: its enemies are back)
    std::optional<od::port::StageRecord> stageRecord(int stage) const;

private:
    struct World {
        WorldLink link;
        SDL_Process* process = nullptr;
        std::optional<WorldReport> report;
        std::vector<uint8_t> players;
        uint64_t lastKeepAliveNs = 0;
        uint64_t startedNs = 0; // its process started then; 0 once it was heard
        bool running = false;   // it has reported: its room is loaded and its ticks go
        ~World();
    };
    World& worldOf(WorldRoom room, const std::vector<uint8_t>& banks = {});
    // a world process with these arguments (its link's port added)
    std::unique_ptr<World> startWorldProcess(const std::vector<std::string>& args);
    // the host's improvements, to a world as it starts and to every one when they change (F1)
    void tellImprovements(World& world);
    od::port::Improvements toldImprovements_ = od::port::improvements();
    // a world process that has loaded the game's files and waits for its room (WorldMessageType::Assign): the next room
    // entered starts at once from it
    std::unique_ptr<World> standby_;
    int testEnemyLife_ = -1; // test instrument (testEnemyLife)
    void removeFromWorld(uint8_t playerId);
    void dropEmptiedStage(int stage);
    void globalChanged(const od::port::GlobalChange& change, const World* fromWorld, std::optional<uint8_t> fromPlayer);

    std::filesystem::path exe_;
    std::vector<uint8_t> storySave_; // what a world started now starts from (none: the story's start)
    std::map<WorldRoom, std::unique_ptr<World>> worlds_;
    std::vector<std::unique_ptr<World>> stopping_; // told to stop, waiting for the process to end
    std::array<std::optional<WorldRoom>, kPlayers> playerRoom_{};
    std::map<int, od::port::StageRecord> stageRecords_;
    std::array<std::vector<WorldMessage>, kPlayers> netInbox_{};
    std::array<uint8_t, kPlayers> entry_{}; // each player's entry into the room they are in (WorldMessage::entry)
    od::port::GlobalMaster global_;
    std::array<std::optional<WorldBrief::Entry>, kPlayers> briefs_{};
    std::map<WorldRoom, bool> bossFight_;
    bool gameOverSent_ = false, everyoneDown_ = false;
    std::array<bool, kPlayers> joining_{}; // to be placed next to the host, as soon as the host's place is known
    void gameOverTurn();
    struct Gate {
        bool scene = false;       // a scene waits in `room`; else a door, to `move`
        bool invite = false;      // ... an event of everyone's: nobody is brought, those elsewhere are invited
        bool mission = false;     // ... a mission's: everyone walks there, nobody is brought
        WorldRoom room{};
        std::vector<uint8_t> move;
        std::set<uint8_t> waiting;
        uint8_t first = 0;        // who got there first
        std::set<uint8_t> brought;
        uint64_t forceAtNs = 0, nextNoticeNs = 0;
    };
    std::optional<Gate> gate_;
    // the event of everyone's that waits at the gate (Gate::invite), and who is invited to it (those elsewhere as it began)
    struct Invite {
        WorldRoom room{};
        uint8_t owner = 0;
        std::set<uint8_t> invited;
    };
    std::optional<Invite> invite_;
    void inviteTell(uint8_t playerId, bool on, uint8_t owner);
    void inviteEnd(); // its invitations withdrawn
    std::set<WorldRoom> sceneAsks_; // the rooms whose scene asked while a door's gate was on: theirs come next
    std::map<WorldRoom, uint8_t> eventAsks_; // ... whose event of everyone's asked while another gate was on: its owner
    void eventGate(WorldRoom room, uint8_t owner);
    void sceneGate(WorldRoom room);
    bool gateTeleport_ = false;
    std::array<std::string, kPlayers> names_{};
    uint64_t lastNowNs_ = 0;
    void gateTurn(uint64_t nowNs);
    void gateNotice(const std::string& text);
    void moveTo(uint8_t playerId, const std::vector<uint8_t>& move);
};

} // namespace od::app
