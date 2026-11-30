#include "tt/battle.h"
#include <algorithm>
#include <cmath>
#include <limits>

namespace tt {
namespace {

float DistanceSquared(Vec2 a, Vec2 b) {
    const float dx = a.x - b.x, dy = a.y - b.y;
    return dx * dx + dy * dy;
}

float SegmentDistanceSquared(Vec2 from, Vec2 to, Vec2 point) {
    const Vec2 delta{to.x - from.x, to.y - from.y};
    const float length_squared = delta.x * delta.x + delta.y * delta.y;
    const float t = length_squared > 0
        ? std::clamp(((point.x - from.x) * delta.x + (point.y - from.y) * delta.y) / length_squared, 0.0f, 1.0f)
        : 0.0f;
    return DistanceSquared(point, {from.x + delta.x * t, from.y + delta.y * t});
}

const InfantryState* FindSoldier(const std::vector<InfantryState>& infantry, uint32_t id) {
    if (id == 0) return nullptr;
    const auto found = std::find_if(infantry.begin(), infantry.end(),
                                  [&](const InfantryState& soldier) { return soldier.id == id && soldier.health > 0; });
    return found == infantry.end() ? nullptr : &*found;
}

bool BodyTouchesCell(const InfantryState& soldier, int col, int row) {
    if (soldier.health == 0) return false;
    const Vec2 closest{std::clamp(soldier.pos.x, (float)col * kCell, (float)(col + 1) * kCell),
                       std::clamp(soldier.pos.y, (float)row * kCell, (float)(row + 1) * kCell)};
    return DistanceSquared(soldier.pos, closest) < kInfantryRadius * kInfantryRadius;
}

} // namespace

std::array<Vec2, kTrenchCapacity> TrenchSlots(const TrenchState& trench) {
    return {{CellCenter((int)trench.col - 1, trench.row), CellCenter(trench.col, trench.row),
             CellCenter((int)trench.col + 1, trench.row)}};
}

bool TrenchContainsCell(const TrenchState& trench, int col, int row) {
    return row == trench.row && col >= (int)trench.col - 1 && col <= (int)trench.col + 1;
}

PlaceError ValidateTrenchPlacement(const Grid& grid, Side side, int col, int row,
                                   const std::vector<InfantryState>& infantry,
                                   const std::vector<TrenchState>& trenches) {
    if (!Grid::InBounds(col - 1, row) || !Grid::InBounds(col + 1, row)) return PlaceError::OutOfBounds;
    for (int c = col - 1; c <= col + 1; c++) {
        const PlaceError ground = ValidateControlledGround(grid, side, c, row);
        if (ground != PlaceError::Ok) return ground;
        if (grid.at(c, row).occupied) return PlaceError::Occupied;
        for (const auto& trench : trenches)
            if (TrenchContainsCell(trench, c, row)) return PlaceError::Occupied;
        for (const auto& soldier : infantry)
            if (BodyTouchesCell(soldier, c, row)) return PlaceError::Occupied;
    }
    return PlaceError::Ok;
}

void ReleaseTrench(InfantryState& soldier, std::vector<TrenchState>& trenches) {
    // Remove by soldier ID too, so a cancelled approach cannot leave a stale seat.
    for (auto& trench : trenches)
        for (auto& slot : trench.slots)
            if (slot == soldier.id) slot = 0;
    soldier.trench_id = 0;
    soldier.trench_slot = 0;
    soldier.trench_idle_ticks = 0;
    soldier.trench_reentry_ticks = kTrenchReentryTicks;
}

void StepTrenches(const Grid& grid, std::vector<TrenchState>& trenches,
                  std::vector<InfantryState>& infantry) {
    for (auto& trench : trenches) {
        for (size_t slot = 0; slot < trench.slots.size(); slot++) {
            const InfantryState* soldier = FindSoldier(infantry, trench.slots[slot]);
            if (!soldier || soldier->trench_id != trench.id || soldier->trench_slot != slot)
                trench.slots[slot] = 0;
        }
    }
    // A completed earthwork survives a change of control. An unfinished job
    // cannot be inherited for free by the side that captured its anchor.
    trenches.erase(std::remove_if(trenches.begin(), trenches.end(), [&](const TrenchState& trench) {
        return trench.dig_ticks < kTrenchBuildTicks &&
               grid.at(trench.col, trench.row).control == ControlFor(Opponent(trench.builder_side));
    }), trenches.end());
    for (auto& soldier : infantry) {
        if (soldier.trench_id == 0) continue;
        const auto trench = std::find_if(trenches.begin(), trenches.end(),
                                         [&](const TrenchState& t) { return t.id == soldier.trench_id; });
        if (soldier.health == 0 || trench == trenches.end() || soldier.trench_slot >= kTrenchCapacity ||
            trench->slots[soldier.trench_slot] != soldier.id ||
            grid.at(trench->col, trench->row).control != ControlFor(soldier.side))
            ReleaseTrench(soldier, trenches);
    }
    for (auto& trench : trenches) {
        if (trench.dig_ticks >= kTrenchBuildTicks) continue;
        bool supplied = true;
        for (int c = (int)trench.col - 1; c <= (int)trench.col + 1; c++)
            supplied &= ValidateControlledGround(grid, trench.builder_side, c, trench.row) == PlaceError::Ok;
        if (supplied) trench.dig_ticks++;
    }
}

std::optional<TrenchSlotChoice> FindTrenchSlot(const Grid& grid, const InfantryState& soldier,
                                             const std::vector<TrenchState>& trenches,
                                             const std::vector<InfantryState>& infantry) {
    if (soldier.health == 0 || soldier.trench_id != 0 || soldier.trench_reentry_ticks > 0 ||
        soldier.exiting_trench) return std::nullopt;
    std::optional<TrenchSlotChoice> best;
    float best_distance = std::numeric_limits<float>::infinity();
    for (const auto& trench : trenches) {
        if (trench.id == soldier.dismissed_trench_id || trench.dig_ticks < kTrenchBuildTicks ||
            grid.at(trench.col, trench.row).control != ControlFor(soldier.side)) continue;
        bool enemy_reserved = false;
        for (uint32_t id : trench.slots) {
            const InfantryState* other = FindSoldier(infantry, id);
            if (other && other->side != soldier.side) enemy_reserved = true;
        }
        if (enemy_reserved) continue;
        const auto positions = TrenchSlots(trench);
        for (uint8_t slot = 0; slot < kTrenchCapacity; slot++) {
            if (trench.slots[slot] != 0) continue;
            const Vec2 pos = positions[slot];
            const float distance = DistanceSquared(soldier.pos, pos);
            // Nearby cover is useful even before an enemy arrives, including
            // a trench beside or behind the marching soldier.
            if (distance > kTrenchSeekRange * kTrenchSeekRange) continue;
            const int col = (int)trench.col + slot - 1;
            if (grid.at(col, trench.row).occupied) continue;
            bool blocked = false;
            for (const auto& other : infantry)
                if (other.id != soldier.id && other.health > 0 &&
                    DistanceSquared(other.pos, pos) < 4 * kInfantryRadius * kInfantryRadius) blocked = true;
            if (blocked) continue;
            const int rank = soldier.side == Side::White ? slot : kTrenchCapacity - 1 - slot;
            const int best_rank = !best ? kTrenchCapacity : soldier.side == Side::White ? best->slot : kTrenchCapacity - 1 - best->slot;
            if (!best || distance < best_distance ||
                (distance == best_distance && (trench.id < best->id || (trench.id == best->id && rank < best_rank)))) {
                best = TrenchSlotChoice{trench.id, slot, pos};
                best_distance = distance;
            }
        }
    }
    return best;
}

std::optional<Vec2> TrenchExitPosition(const Grid& grid, const InfantryState& soldier,
                                      uint32_t trench_id, const std::vector<TrenchState>& trenches,
                                      const std::vector<InfantryState>& infantry) {
    if (soldier.health == 0) return std::nullopt;
    const auto trench = std::find_if(trenches.begin(), trenches.end(),
                                    [&](const TrenchState& t) { return t.id == trench_id; });
    if (trench == trenches.end()) return std::nullopt;
    const auto positions = TrenchSlots(*trench);
    int nearest_slot = soldier.side == Side::White ? 0 : kTrenchCapacity - 1;
    float nearest = std::numeric_limits<float>::infinity();
    for (int rank = 0; rank < kTrenchCapacity; rank++) {
        const int slot = soldier.side == Side::White ? rank : kTrenchCapacity - 1 - rank;
        const float distance = DistanceSquared(soldier.pos, positions[slot]);
        if (distance < nearest) { nearest = distance; nearest_slot = slot; }
    }
    const int col = (int)trench->col + nearest_slot - 1, row = trench->row;
    const int forward = soldier.side == Side::White ? -1 : 1;
    // Prefer the front lip, then its corners; retreat and side exits are
    // available when friendly bodies or buildings obstruct that approach.
    const int dc[8] = {0, forward, -forward, 0, forward, -forward, forward, -forward};
    const int dr[8] = {forward, forward, forward, -forward, -forward, -forward, 0, 0};
    for (int i = 0; i < 8; i++) {
        const int c = col + dc[i], r = row + dr[i];
        if (TrenchContainsCell(*trench, c, r) || ValidateRallyPoint(grid, c, r) != PlaceError::Ok) continue;
        // A clear diagonal destination can still clip a building's corner.
        if (c != col && r != row && (grid.at(c, row).occupied || grid.at(col, r).occupied)) continue;
        const Vec2 candidate = CellCenter(c, r);
        bool blocked = false;
        for (const auto& other : infantry)
            if (other.id != soldier.id && other.health > 0 &&
                SegmentDistanceSquared(soldier.pos, candidate, other.pos) < 4 * kInfantryRadius * kInfantryRadius)
                blocked = true;
        if (!blocked) return candidate;
    }
    return std::nullopt;
}

TrenchReleaseError ValidateTrenchRelease(const Grid& grid, Side side, uint32_t soldier_id,
                                          uint32_t trench_id, const std::vector<InfantryState>& infantry,
                                          const std::vector<TrenchState>& trenches) {
    const InfantryState* soldier = FindSoldier(infantry, soldier_id);
    if (!soldier) return TrenchReleaseError::NoSoldier;
    if (soldier->side != side) return TrenchReleaseError::NotOwnSoldier;
    if (trench_id == 0 || soldier->trench_id != trench_id) return TrenchReleaseError::StaleTrench;
    if (!IsInTrench(*soldier, trenches)) return TrenchReleaseError::NotInTrench;
    if (!TrenchExitPosition(grid, *soldier, trench_id, trenches, infantry)) return TrenchReleaseError::Blocked;
    return TrenchReleaseError::Ok;
}

const char* TrenchReleaseErrorText(TrenchReleaseError error) {
    switch (error) {
        case TrenchReleaseError::Ok: return "ok";
        case TrenchReleaseError::NotRunning: return "release soldiers during combat";
        case TrenchReleaseError::NoSoldier: return "soldier is no longer available";
        case TrenchReleaseError::NotOwnSoldier: return "select one of your soldiers";
        case TrenchReleaseError::StaleTrench: return "soldier has changed trenches";
        case TrenchReleaseError::NotInTrench: return "soldier has not entered the trench";
        case TrenchReleaseError::Blocked: return "trench exit is blocked";
        case TrenchReleaseError::Pending: return "waiting for this release";
        case TrenchReleaseError::Count: break;
    }
    return "unknown";
}

bool IsInTrench(const InfantryState& soldier, const std::vector<TrenchState>& trenches) {
    if (soldier.health == 0 || soldier.trench_id == 0 || soldier.trench_slot >= kTrenchCapacity) return false;
    const auto trench = std::find_if(trenches.begin(), trenches.end(),
                                     [&](const TrenchState& t) { return t.id == soldier.trench_id; });
    return trench != trenches.end() && trench->dig_ticks >= kTrenchBuildTicks &&
           trench->slots[soldier.trench_slot] == soldier.id &&
           DistanceSquared(soldier.pos, TrenchSlots(*trench)[soldier.trench_slot]) <=
               kTrenchArrivalRadius * kTrenchArrivalRadius;
}

uint16_t CoverDamage(uint16_t damage, bool shell, Side occupant_side, Vec2 occupant_pos, Vec2 source_pos) {
    if (damage == 0) return 0;
    const float dx = source_pos.x - occupant_pos.x;
    const float forward = (source_pos.y - occupant_pos.y) * (occupant_side == Side::White ? -1.0f : 1.0f);
    // Cover faces the opposing HQ, never follows the soldier's current aim.
    if (forward <= 0 || forward < std::fabs(dx)) return damage;
    const uint32_t percent = shell ? 75 : 50;
    return (uint16_t)((damage * percent + 99) / 100);
}

} // namespace tt
