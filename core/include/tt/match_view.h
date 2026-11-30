#pragma once
#include <array>
#include <deque>
#include <optional>
#include <unordered_map>
#include <vector>
#include "tt/elixir.h"
#include "tt/playback_clock.h"
#include "tt/protocol.h"

namespace tt {

struct ViewProjectile {
    uint32_t id, weapon_id;
    Side side;
    Vec2 spawn, vel;
    uint32_t spawn_tick;
    bool hit_known = false; // a buffered PROJ_HIT says where it stops
    Vec2 hit_point{};
    float max_distance = 0; // zero means unlimited
};

// a placement we've asked for but haven't seen played back yet
struct Ghost {
    uint32_t req_id;
    uint32_t weapon_id = 0; // known once PLACE_RESULT accepts it
    uint8_t slot;
    WeaponType type;
    uint8_t col, row;
    bool setup = false;
};

struct TacticGhost { uint32_t req_id; TacticType type; uint8_t col, row; };
struct ViewCombatFx { EvCombatFx effect; uint32_t tick; };

struct HandSlotView {
    std::optional<WeaponType> type;
    bool pending = false; // spent on a request the server hasn't answered yet
};

// The client's copy of a match: server messages played back `delay` ticks
// behind the server. Tiles only change when a server event is played back;
// weapons and control arrive in authoritative snapshots; projectiles move
// analytically from their spawn.
// No rendering here, so the game client and the headless bot share it.
class MatchView {
public:
    enum class Phase { Waiting, Setup, Countdown = Setup, Running, Ended };

    explicit MatchView(double delay_ticks = 6.0) : clock_(delay_ticks) {}

    void OnMessage(const ServerMsg& msg, double now_s);
    void Update(double now_s);

    // why (col,row) can't take a weapon right now, from what this client knows (board + pending)
    PlaceError CheckLocal(int col, int row) const;
    // CheckLocal plus the card itself: the slot holds a playable card and we can afford it
    PlaceError CheckPlace(uint8_t slot, int col, int row) const;
    // checks locally, records a ghost and marks the slot pending; returns the request to send
    std::optional<MsgPlaceRequest> RequestPlace(uint8_t slot, int col, int row);

    TrenchReleaseError CheckTrenchRelease(uint32_t soldier_id, uint32_t trench_id) const;
    std::optional<MsgTrenchReleaseRequest> RequestTrenchRelease(uint32_t soldier_id, uint32_t trench_id);
    bool TrenchReleasePending(uint32_t soldier_id) const;
    std::optional<TrenchReleaseError> TakeTrenchReleaseRejection();

    TacticError CheckTactic(TacticType type, int col, int row) const;
    std::optional<MsgTacticRequest> RequestTactic(TacticType type, int col, int row);
    bool TacticPending(TacticType type) const;
    float TacticCooldownLeft(TacticType type) const;
    std::optional<TacticError> TakeTacticRejection();
    const TacticsState& tactics() const { return tactics_; }
    const std::vector<TacticGhost>& tactic_ghosts() const { return tactic_ghosts_; }
    const std::vector<ViewCombatFx>& combat_fx() const { return combat_fx_; }

    Phase phase() const;
    Side side() const { return side_; }
    uint32_t match_id() const { return match_id_; }
    const Grid& grid() const { return grid_; }
    const std::vector<WeaponState>& weapons() const { return weapons_; }
    const std::array<HeadquartersState, 2>& bases() const { return bases_; }
    const std::vector<InfantryState>& infantry() const { return infantry_; }
    const std::vector<TrenchState>& trenches() const { return trenches_; }
    Vec2 InfantryPos(const InfantryState& soldier) const;
    const std::vector<ViewProjectile>& projectiles() const { return projectiles_; }
    Vec2 ProjectilePos(const ViewProjectile& p) const;
    const std::vector<Ghost>& ghosts() const { return ghosts_; }
    const std::array<HandSlotView, kHandSize>& hand() const { return hand_; }
    // our elixir as of the tick being shown (mirrors the server exactly)
    ElixirPoints elixir() const { return elixir_; }
    ElixirPoints setup_elixir() const { return setup_elixir_; }
    // The active phase's allowance, minus pending deployments in that phase.
    ElixirPoints AvailableElixir() const;
    bool CanAfford(WeaponType type) const { return AvailableElixir() >= CardCostPoints(type); }
    bool DoubleElixir() const;
    double playback() const { return clock_.playback(); }
    float SecondsLeft() const;
    float CountdownLeft() const;
    // the result, once playback has reached it
    std::optional<MsgMatchEnd> result() const;
    // the last rejected placement, cleared on read
    std::optional<PlaceError> TakeRejection();
    int checksum_mismatches() const { return checksum_mismatches_; }
    int checksums_verified() const { return checksums_verified_; }

private:
    void Reset(const MsgMatchStart& start, double now_s);
    void ApplyTick(const MsgTick& tick);
    bool ResultVisible() const;
    PlaceError CheckDeployment(WeaponType type, int col, int row) const;

    PlaybackClock clock_;
    bool started_ = false;
    uint32_t match_id_ = 0;
    Side side_ = Side::White;
    uint32_t start_tick_ = 0, end_tick_ = 0;
    Grid grid_ = Grid::Initial();
    std::vector<WeaponState> weapons_;
    std::array<HeadquartersState, 2> bases_ = MakeHeadquarters();
    std::vector<InfantryState> infantry_;
    std::vector<TrenchState> trenches_;
    TacticsState tactics_;
    std::vector<TacticGhost> tactic_ghosts_;
    std::vector<ViewCombatFx> combat_fx_;
    std::optional<TacticError> tactic_rejection_;
    std::vector<MsgTrenchReleaseRequest> pending_trench_releases_;
    std::optional<TrenchReleaseError> trench_release_rejection_;
    std::unordered_map<uint32_t, Vec2> previous_infantry_;
    std::vector<ViewProjectile> projectiles_;
    std::vector<Ghost> ghosts_;
    std::array<HandSlotView, kHandSize> hand_{};
    std::deque<MsgTick> buffered_;
    std::unordered_map<uint32_t, Vec2> early_hits_; // hits for projectiles not spawned in playback yet
    ElixirPoints elixir_ = kStartElixirPoints;
    ElixirPoints setup_elixir_ = ElixirToPoints(6);
    std::optional<MsgMatchEnd> result_;
    std::optional<PlaceError> rejection_;
    int64_t applied_tick_ = -1;
    uint32_t next_req_id_ = 1;
    int checksum_mismatches_ = 0;
    int checksums_verified_ = 0;
};

} // namespace tt
