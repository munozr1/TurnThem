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

SquadFormation SquadPositions(Side side, int col, int row, WeaponType type) {
    const Vec2 center = CellCenter(col, row);
    const float facing = side == Side::White ? 1.0f : -1.0f;
    SquadFormation formation{{}, Card(type).members};
    if (formation.count == 1) formation.positions[0] = center;
    else formation.positions = {{{center.x - 12.0f * facing, center.y},
                                 {center.x + 12.0f * facing, center.y},
                                 {center.x, center.y + 14.0f * facing}}};
    return formation;
}

PlaceError ValidateArtilleryPlacement(const Grid& grid, Side side, int col, int row,
                                      const std::vector<InfantryState>& infantry) {
    const PlaceError board = ValidatePlacement(grid, side, col, row);
    if (board != PlaceError::Ok) return board;
    for (const auto& soldier : infantry) {
        const float dx = soldier.pos.x - std::clamp(soldier.pos.x, (float)col * kCell, (float)(col + 1) * kCell);
        const float dy = soldier.pos.y - std::clamp(soldier.pos.y, (float)row * kCell, (float)(row + 1) * kCell);
        const float radius = BodyRadius(soldier.type);
        if (soldier.health > 0 && dx * dx + dy * dy < radius * radius) return PlaceError::Occupied;
    }
    return PlaceError::Ok;
}

PlaceError ValidateInfantryPlacement(const Grid& grid, Side side, int col, int row,
                                    const std::vector<InfantryState>& infantry, WeaponType type) {
    if (!Grid::InBounds(col, row)) return PlaceError::OutOfBounds;
    if (!InDeploymentZone(side, col, row)) return PlaceError::NotOwnTile;
    int count = 0;
    for (const auto& soldier : infantry) count += soldier.side == side && soldier.health > 0;
    const auto formation = SquadPositions(side, col, row, type);
    if (count + formation.count > kMaxInfantryPerSide) return PlaceError::UnitLimit;
    const float body_radius = BodyRadius(type);
    for (Vec2 pos : formation) {
        if (pos.x < body_radius || pos.x > kBoardW - body_radius ||
            pos.y < body_radius || pos.y > kBoardH - body_radius) return PlaceError::OutOfBounds;
        // Keep every formation member entirely in its deployment half.
        if (side == Side::White ? pos.y - body_radius < kBoardH / 2.0f
                                : pos.y + body_radius > kBoardH / 2.0f) return PlaceError::NotOwnTile;
        for (int r = 0; r < kRows; r++) {
            for (int c = 0; c < kCols; c++) {
                if (!grid.at(c, r).occupied) continue;
                const float dx = pos.x - std::clamp(pos.x, (float)c * kCell, (float)(c + 1) * kCell);
                const float dy = pos.y - std::clamp(pos.y, (float)r * kCell, (float)(r + 1) * kCell);
                if (dx * dx + dy * dy < body_radius * body_radius) return PlaceError::Occupied;
            }
        }
        for (Side owner : {Side::White, Side::Black}) {
            const Vec2 base = BaseCenter(owner);
            const float dx = pos.x - base.x, dy = pos.y - base.y;
            const float radius = kBaseRadius + body_radius;
            if (dx * dx + dy * dy < radius * radius) return PlaceError::Occupied;
        }
        for (const auto& soldier : infantry) {
            const float dx = pos.x - soldier.pos.x, dy = pos.y - soldier.pos.y;
            const float separation = body_radius + BodyRadius(soldier.type);
            if (soldier.health > 0 && dx * dx + dy * dy < separation * separation)
                return PlaceError::Occupied;
        }
    }
    return PlaceError::Ok;
}

PlaceError ValidateCardPlacement(const Grid& grid, Side side, int col, int row,
                                 const std::vector<InfantryState>& units, WeaponType card) {
    if (card == WeaponType::SignalJam) return Grid::InBounds(col, row) ? PlaceError::Ok : PlaceError::OutOfBounds;
    if (IsMobile(card)) return ValidateInfantryPlacement(grid, side, col, row, units, card);
    return ValidateArtilleryPlacement(grid, side, col, row, units);
}

uint32_t BattleChecksum(const Grid& grid, const std::vector<WeaponState>& weapons,
                        const std::array<HeadquartersState, 2>& bases,
                        const std::vector<InfantryState>& infantry, const std::vector<SignalOrder>& signals) {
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
    }
    for (const auto& base : bases) {
        integer(base.id); integer((uint32_t)base.side); position(base.pos); integer(base.health);
    }
    integer((uint32_t)infantry.size());
    for (const auto& soldier : infantry) {
        integer(soldier.id); integer((uint32_t)soldier.side); position(soldier.pos);
        integer((uint32_t)soldier.type); integer(soldier.health); integer((uint32_t)soldier.target_kind); integer(soldier.target_id);
        integer((uint32_t)soldier.phase); integer(soldier.cooldown); integer(soldier.jam_ticks);
    }
    integer((uint32_t)signals.size());
    for (const auto& signal : signals) {
        integer((uint32_t)signal.side); integer(signal.col); integer(signal.row); integer(signal.ticks_left);
    }
    return hash;
}

} // namespace tt
