#include "tt/battle.h"
#include <algorithm>
#include <cstring>

namespace tt {

Vec2 BaseCenter(Side side) {
    return CellCenter(kCols / 2, side == Side::White ? kRows - 2 : 1);
}

std::array<HeadquartersState, 2> MakeHeadquarters() {
    return {{{1, Side::White, BaseCenter(Side::White), kBaseMaxHealth},
             {2, Side::Black, BaseCenter(Side::Black), kBaseMaxHealth}}};
}

std::array<Vec2, kSquadSize> SquadPositions(Side side, int col, int row) {
    const Vec2 center = CellCenter(col, row);
    const float facing = side == Side::White ? 1.0f : -1.0f;
    return {{{center.x - 12.0f * facing, center.y},
             {center.x + 12.0f * facing, center.y},
             {center.x, center.y + 14.0f * facing}}};
}

PlaceError ValidateArtilleryPlacement(const Grid& grid, Side side, int col, int row,
                                      const std::vector<InfantryState>& infantry,
                                      const std::vector<TrenchState>& trenches) {
    const PlaceError board = ValidatePlacement(grid, side, col, row);
    if (board != PlaceError::Ok) return board;
    for (const auto& trench : trenches)
        if (TrenchContainsCell(trench, col, row)) return PlaceError::Occupied;
    for (const auto& soldier : infantry) {
        const float dx = soldier.pos.x - std::clamp(soldier.pos.x, (float)col * kCell, (float)(col + 1) * kCell);
        const float dy = soldier.pos.y - std::clamp(soldier.pos.y, (float)row * kCell, (float)(row + 1) * kCell);
        if (soldier.health > 0 && dx * dx + dy * dy < kInfantryRadius * kInfantryRadius) return PlaceError::Occupied;
    }
    return PlaceError::Ok;
}

PlaceError ValidateInfantryPlacement(const Grid& grid, Side side, int col, int row,
                                    const std::vector<InfantryState>& infantry) {
    if (!Grid::InBounds(col, row)) return PlaceError::OutOfBounds;
    if (!InRearZone(side, col, row)) return PlaceError::OutsideRearZone;
    const PlaceError ground = ValidateControlledGround(grid, side, col, row);
    if (ground != PlaceError::Ok) return ground;
    int count = 0;
    for (const auto& soldier : infantry) count += soldier.side == side && soldier.health > 0;
    if (count + kSquadSize > kMaxInfantryPerSide) return PlaceError::UnitLimit;
    for (Vec2 pos : SquadPositions(side, col, row)) {
        if (pos.x < kInfantryRadius || pos.x > kBoardW - kInfantryRadius ||
            pos.y < kInfantryRadius || pos.y > kBoardH - kInfantryRadius) return PlaceError::OutOfBounds;
        // Validate every tile touched by each member's body, including the
        // rear member extending past the anchor cell. No partial deployment.
        const int first_col = (int)((pos.x - kInfantryRadius) / kCell);
        const int last_col = (int)((pos.x + kInfantryRadius) / kCell);
        const int first_row = (int)((pos.y - kInfantryRadius) / kCell);
        const int last_row = (int)((pos.y + kInfantryRadius) / kCell);
        for (int r = first_row; r <= last_row; r++) {
            for (int c = first_col; c <= last_col; c++) {
                if (!InRearZone(side, c, r)) return PlaceError::OutsideRearZone;
                const PlaceError cell = ValidateControlledGround(grid, side, c, r);
                if (cell != PlaceError::Ok) return cell;
            }
        }
        for (int r = 0; r < kRows; r++) {
            for (int c = 0; c < kCols; c++) {
                if (!grid.at(c, r).occupied) continue;
                const float dx = pos.x - std::clamp(pos.x, (float)c * kCell, (float)(c + 1) * kCell);
                const float dy = pos.y - std::clamp(pos.y, (float)r * kCell, (float)(r + 1) * kCell);
                if (dx * dx + dy * dy < kInfantryRadius * kInfantryRadius) return PlaceError::Occupied;
            }
        }
        for (Side owner : {Side::White, Side::Black}) {
            const Vec2 base = BaseCenter(owner);
            const float dx = pos.x - base.x, dy = pos.y - base.y;
            const float radius = kBaseRadius + kInfantryRadius;
            if (dx * dx + dy * dy < radius * radius) return PlaceError::Occupied;
        }
        for (const auto& soldier : infantry) {
            const float dx = pos.x - soldier.pos.x, dy = pos.y - soldier.pos.y;
            if (soldier.health > 0 && dx * dx + dy * dy < 4 * kInfantryRadius * kInfantryRadius)
                return PlaceError::Occupied;
        }
    }
    return PlaceError::Ok;
}

uint32_t BattleChecksum(const Grid& grid, const std::vector<WeaponState>& weapons,
                        const std::array<HeadquartersState, 2>& bases,
                        const std::vector<InfantryState>& infantry,
                        const std::vector<TrenchState>& trenches,
                        const TacticsState& tactics) {
    uint32_t hash = 2166136261u;
    auto integer = [&](uint32_t value) {
        for (int i = 0; i < 4; i++) {
            hash = (hash ^ (value & 0xff)) * 16777619u;
            value >>= 8;
        }
    };
    auto position = [&](Vec2 pos) {
        uint32_t x, y;
        std::memcpy(&x, &pos.x, sizeof(x));
        std::memcpy(&y, &pos.y, sizeof(y));
        integer(x);
        integer(y);
    };
    integer(grid.Checksum());
    integer((uint32_t)weapons.size());
    for (const auto& w : weapons) {
        integer(w.id); integer((uint32_t)w.type); integer((uint32_t)w.side);
        integer(w.col); integer(w.row); integer(w.health);
        integer(w.active); integer((uint32_t)w.aim_deg); integer((uint32_t)w.angle_deg);
        integer(w.burst_shots); integer(w.cooldown);
    }
    for (const auto& base : bases) {
        integer(base.id); integer((uint32_t)base.side); position(base.pos); integer(base.health);
    }
    integer((uint32_t)infantry.size());
    for (const auto& soldier : infantry) {
        integer(soldier.id); integer((uint32_t)soldier.side); position(soldier.pos);
        integer(soldier.health); integer((uint32_t)soldier.target_kind); integer(soldier.target_id);
        integer((uint32_t)soldier.phase); integer(soldier.cooldown);
        integer(soldier.trench_id); integer(soldier.trench_slot);
        integer(soldier.trench_idle_ticks); integer(soldier.trench_reentry_ticks);
        integer((uint32_t)soldier.order); integer(soldier.order_ticks); position(soldier.order_pos);
        integer(soldier.dismissed_trench_id); integer(soldier.exiting_trench); position(soldier.trench_exit_pos);
    }
    integer((uint32_t)trenches.size());
    for (const auto& trench : trenches) {
        integer(trench.id); integer((uint32_t)trench.builder_side);
        integer(trench.col); integer(trench.row); integer(trench.dig_ticks);
        for (uint32_t occupant : trench.slots) integer(occupant);
    }
    for (const auto& side : tactics.cooldowns)
        for (uint16_t cooldown : side) integer(cooldown);
    integer((uint32_t)tactics.smokes.size());
    for (const auto& smoke : tactics.smokes) {
        integer(smoke.id); integer((uint32_t)smoke.side); position(smoke.pos); integer(smoke.ticks_left);
    }
    const auto& drop = tactics.drop;
    integer(drop.id); position(drop.pos); integer((uint32_t)drop.phase); integer(drop.ticks_left);
    integer((uint32_t)drop.claimant); integer(drop.capture_ticks); integer(drop.contested);
    return hash;
}

} // namespace tt
