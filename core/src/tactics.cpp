#include "tt/battle.h"
#include <algorithm>

namespace tt {
namespace {

float DistanceSquared(Vec2 a, Vec2 b) {
    const float dx = a.x - b.x, dy = a.y - b.y;
    return dx * dx + dy * dy;
}

void WaitForDrop(SupplyDropState& drop) {
    drop.phase = SupplyDropPhase::Waiting;
    drop.ticks_left = kDropIntervalTicks;
    drop.claimant = ControlOwner::Neutral;
    drop.capture_ticks = 0;
    drop.contested = false;
}

} // namespace

const char* TacticName(TacticType type) {
    switch (type) {
        case TacticType::Smoke: return "Smoke";
        case TacticType::Assault: return "Assault";
        case TacticType::Hold: return "Hold";
        case TacticType::Rally: return "Rally";
        case TacticType::Count: break;
    }
    return "Unknown";
}

const char* TacticErrorText(TacticError error) {
    switch (error) {
        case TacticError::Ok: return "ok";
        case TacticError::NotRunning: return "tactics are available during combat";
        case TacticError::OutOfBounds: return "off the battlefield";
        case TacticError::NoTroops: return "no friendly infantry in command range";
        case TacticError::Blocked: return "rally point is blocked";
        case TacticError::Cooldown: return "tactic is recharging";
        case TacticError::NotEnoughSupplies: return "not enough supplies";
        case TacticError::Pending: return "waiting for this command";
        case TacticError::BadType: return "unknown tactic";
        case TacticError::Count: break;
    }
    return "unknown";
}

bool HasVisibility(Vec2 from, Vec2 to, const std::vector<SmokeState>& smokes) {
    const float distance_squared = DistanceSquared(from, to);
    if (distance_squared <= kSmokeCloseRange * kSmokeCloseRange) return true;
    const Vec2 delta{to.x - from.x, to.y - from.y};
    for (const auto& smoke : smokes) {
        if (smoke.ticks_left == 0) continue;
        const float projection = ((smoke.pos.x - from.x) * delta.x +
                                   (smoke.pos.y - from.y) * delta.y) / distance_squared;
        const float t = std::clamp(projection, 0.0f, 1.0f);
        const Vec2 closest{from.x + delta.x * t, from.y + delta.y * t};
        if (DistanceSquared(closest, smoke.pos) <= kSmokeRadius * kSmokeRadius) return false;
    }
    return true;
}

PlaceError ValidateRallyPoint(const Grid& grid, int col, int row) {
    if (!Grid::InBounds(col, row)) return PlaceError::OutOfBounds;
    if (grid.at(col, row).occupied) return PlaceError::Occupied;
    const Vec2 pos = CellCenter(col, row);
    const float clearance = kBaseRadius + kInfantryRadius;
    for (Side side : {Side::White, Side::Black})
        if (DistanceSquared(pos, BaseCenter(side)) < clearance * clearance) return PlaceError::Occupied;
    return PlaceError::Ok;
}

TacticError ValidateTactic(const Grid& grid, Side side, TacticType type, int col, int row,
                          const std::vector<InfantryState>& infantry) {
    if ((unsigned)type >= (unsigned)TacticType::Count) return TacticError::BadType;
    if (!Grid::InBounds(col, row)) return TacticError::OutOfBounds;
    if (type == TacticType::Smoke) return TacticError::Ok;
    if (type == TacticType::Rally && ValidateRallyPoint(grid, col, row) != PlaceError::Ok)
        return TacticError::Blocked;
    const Vec2 center = CellCenter(col, row);
    const float radius = TacticRadius(type);
    for (const auto& soldier : infantry)
        if (soldier.side == side && soldier.health > 0 && soldier.trench_id == 0 && !soldier.exiting_trench &&
            DistanceSquared(center, soldier.pos) <= radius * radius)
            return TacticError::Ok;
    return TacticError::NoTroops;
}

std::optional<Side> StepTactics(TacticsState& state, const std::vector<InfantryState>& infantry) {
    for (auto& side : state.cooldowns)
        for (auto& cooldown : side)
            if (cooldown > 0) cooldown--;
    for (auto& smoke : state.smokes)
        if (smoke.ticks_left > 0) smoke.ticks_left--;
    state.smokes.erase(std::remove_if(state.smokes.begin(), state.smokes.end(),
                       [](const SmokeState& smoke) { return smoke.ticks_left == 0; }), state.smokes.end());

    auto& drop = state.drop;
    if (drop.phase != SupplyDropPhase::Available) {
        if (drop.ticks_left > 0) drop.ticks_left--;
        if (drop.ticks_left > 0) return std::nullopt;
        switch (drop.phase) {
            case SupplyDropPhase::Waiting: {
                constexpr float columns[] = {kBoardW / 2.0f, 140.0f, 380.0f};
                drop.id++;
                drop.pos = {columns[(drop.id - 1) % 3], kBoardH / 2.0f};
                drop.phase = SupplyDropPhase::Incoming;
                drop.ticks_left = kDropIncomingTicks;
                drop.claimant = ControlOwner::Neutral;
                drop.capture_ticks = 0;
                drop.contested = false;
                break;
            }
            case SupplyDropPhase::Incoming:
                drop.phase = SupplyDropPhase::Available;
                drop.ticks_left = kDropAvailableTicks;
                break;
            case SupplyDropPhase::Claimed:
            case SupplyDropPhase::Count:
                WaitForDrop(drop);
                break;
            case SupplyDropPhase::Available: break;
        }
        return std::nullopt;
    }

    uint8_t presence = 0;
    for (const auto& soldier : infantry)
        if (soldier.health > 0 && DistanceSquared(soldier.pos, drop.pos) <= kDropRadius * kDropRadius)
            presence |= (uint8_t)(1u << (unsigned)soldier.side);
    drop.contested = presence == 3;
    if (presence == 0) {
        drop.claimant = ControlOwner::Neutral;
        drop.capture_ticks = 0;
    } else if (!drop.contested) {
        const Side side = presence == 1 ? Side::White : Side::Black;
        const ControlOwner claimant = ControlFor(side);
        if (drop.claimant != claimant) {
            drop.claimant = claimant;
            drop.capture_ticks = 0;
        }
        if (++drop.capture_ticks >= kDropCaptureTicks) {
            drop.phase = SupplyDropPhase::Claimed;
            drop.ticks_left = kDropClaimedTicks;
            return side; // only the Available -> Claimed transition awards supplies
        }
    }
    // The final available tick can complete a claim; otherwise the crate expires.
    if (drop.ticks_left > 0) drop.ticks_left--;
    if (drop.ticks_left == 0) WaitForDrop(drop);
    return std::nullopt;
}

} // namespace tt
