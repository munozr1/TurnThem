#include <cmath>
#include "doctest/doctest.h"
#include "tt/battle.h"

using namespace tt;

TEST_CASE("headquarters and squad formations mirror exactly between players") {
    const auto bases = MakeHeadquarters();
    CHECK(bases[0].side == Side::White);
    CHECK(bases[1].side == Side::Black);
    CHECK(bases[0].id != bases[1].id);
    CHECK(bases[0].pos.x + bases[1].pos.x == doctest::Approx(kBoardW));
    CHECK(bases[0].pos.y + bases[1].pos.y == doctest::Approx(kBoardH));
    const auto white = SquadPositions(Side::White, 3, 16);
    const auto black = SquadPositions(Side::Black, kCols - 1 - 3, kRows - 1 - 16);
    for (int i = 0; i < kSquadSize; i++) {
        CHECK(white[i].x + black[i].x == doctest::Approx(kBoardW));
        CHECK(white[i].y + black[i].y == doctest::Approx(kBoardH));
        for (int j = 0; j < i; j++)
            CHECK(std::hypot(white[i].x - white[j].x, white[i].y - white[j].y) >= 2 * kInfantryRadius);
    }
}

TEST_CASE("formation validation checks every soldier before deployment") {
    Grid grid = Grid::Initial();
    CHECK(ValidateInfantryPlacement(grid, Side::White, 3, 16, {}) == PlaceError::Ok);
    CHECK(ValidateInfantryPlacement(grid, Side::Black, 3, 16, {}) == PlaceError::OutsideRearZone);
    CHECK(ValidateInfantryPlacement(grid, Side::White, -1, 16, {}) == PlaceError::OutOfBounds);
    CHECK(ValidateInfantryPlacement(grid, Side::White, 6, 18, {}) == PlaceError::Occupied);
    CHECK(ValidateInfantryPlacement(grid, Side::Black, 6, 1, {}) == PlaceError::Occupied);
    // The rear soldier's body extends over the arena edge even when its anchor cell is valid.
    CHECK(ValidateInfantryPlacement(grid, Side::White, 3, 19, {}) == PlaceError::OutOfBounds);
    CHECK(ValidateInfantryPlacement(grid, Side::Black, 3, 0, {}) == PlaceError::OutOfBounds);
    grid.MarkWeapon(3, 16);
    CHECK(ValidateInfantryPlacement(grid, Side::White, 3, 16, {}) == PlaceError::Occupied);
    grid.RemoveWeapon(3, 16);
    const auto positions = SquadPositions(Side::White, 3, 16);
    InfantryState blocker;
    blocker.id = 17;
    blocker.pos = positions[2]; // block only the third member
    CHECK(ValidateInfantryPlacement(grid, Side::White, 3, 16, {blocker}) == PlaceError::Occupied);
    blocker.health = 0;
    CHECK(ValidateInfantryPlacement(grid, Side::White, 3, 16, {blocker}) == PlaceError::Ok);
}

TEST_CASE("the infantry cap is per side and reserves room for all three soldiers") {
    const Grid grid = Grid::Initial();
    std::vector<InfantryState> infantry(kMaxInfantryPerSide - kSquadSize);
    for (size_t i = 0; i < infantry.size(); i++) {
        infantry[i].id = (uint32_t)i + 1;
        infantry[i].pos = {20, 200}; // outside the proposed formation
    }
    CHECK(ValidateInfantryPlacement(grid, Side::White, 3, 16, infantry) == PlaceError::Ok);
    infantry.push_back(infantry.back());
    infantry.back().id++;
    CHECK(ValidateInfantryPlacement(grid, Side::White, 3, 16, infantry) == PlaceError::UnitLimit);
    infantry.back().health = 0;
    CHECK(ValidateInfantryPlacement(grid, Side::White, 3, 16, infantry) == PlaceError::Ok);
    for (auto& soldier : infantry) soldier.side = Side::Black;
    CHECK(ValidateInfantryPlacement(grid, Side::White, 3, 16, infantry) == PlaceError::Ok);
}

TEST_CASE("battle checksum detects damage movement and targeting but ignores cosmetic artillery age") {
    Grid grid = Grid::Initial();
    auto bases = MakeHeadquarters();
    std::vector<WeaponState> weapons{MakeWeapon(10, WeaponType::Cannon, Side::White, 3, 16, 0)};
    InfantryState unit;
    unit.id = 20;
    unit.pos = CellCenter(8, 13);
    std::vector<InfantryState> infantry{unit};
    const uint32_t initial = BattleChecksum(grid, weapons, bases, infantry);
    weapons[0].age++;
    CHECK(BattleChecksum(grid, weapons, bases, infantry) == initial);
    weapons[0].health--;
    CHECK(BattleChecksum(grid, weapons, bases, infantry) != initial);
    weapons[0].health++;
    bases[1].health--;
    CHECK(BattleChecksum(grid, weapons, bases, infantry) != initial);
    bases[1].health++;
    infantry[0].pos.x += 1;
    CHECK(BattleChecksum(grid, weapons, bases, infantry) != initial);
    infantry[0].pos.x -= 1;
    infantry[0].target_kind = CombatTargetKind::Headquarters;
    infantry[0].target_id = bases[1].id;
    CHECK(BattleChecksum(grid, weapons, bases, infantry) != initial);
}

TEST_CASE("battle checksum detects sentry activity and shared trench occupancy") {
    const Grid grid = Grid::Initial();
    const auto bases = MakeHeadquarters();
    const WeaponState sentry = MakeWeapon(10, WeaponType::SCannon, Side::White, 3, 16, 0);
    const uint32_t resting = BattleChecksum(grid, {sentry}, bases, {});
    auto active = sentry;
    active.active = true;
    active.aim_deg = 90;
    CHECK(BattleChecksum(grid, {active}, bases, {}) != resting);
    auto cooling = sentry;
    cooling.burst_shots = 1;
    cooling.cooldown = 12;
    CHECK(BattleChecksum(grid, {cooling}, bases, {}) != resting);
    TrenchState trench;
    trench.id = 30;
    trench.col = 3;
    trench.row = 16;
    trench.dig_ticks = kTrenchBuildTicks;
    const uint32_t empty = BattleChecksum(grid, {sentry}, bases, {}, {trench});
    CHECK(empty != resting);
    trench.slots[0] = 20;
    CHECK(BattleChecksum(grid, {sentry}, bases, {}, {trench}) != empty);
    InfantryState soldier;
    soldier.id = 20;
    const uint32_t outside = BattleChecksum(grid, {sentry}, bases, {soldier}, {trench});
    soldier.trench_id = 30;
    CHECK(BattleChecksum(grid, {sentry}, bases, {soldier}, {trench}) != outside);
}

TEST_CASE("artillery cannot be placed over a digging or completed trench footprint") {
    const Grid grid = Grid::Initial();
    TrenchState trench;
    trench.id = 30;
    trench.col = 3;
    trench.row = 16;
    for (uint16_t progress : {uint16_t{0}, kTrenchBuildTicks}) {
        trench.dig_ticks = progress;
        for (int col = 2; col <= 4; col++)
            CHECK(ValidateArtilleryPlacement(grid, Side::White, col, 16, {}, {trench}) == PlaceError::Occupied);
    }
    CHECK(ValidateArtilleryPlacement(grid, Side::White, 8, 16, {}, {trench}) == PlaceError::Ok);
}
