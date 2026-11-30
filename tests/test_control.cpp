#include <algorithm>
#include "doctest/doctest.h"
#include "tt/battle.h"

using namespace tt;

namespace {
InfantryState Soldier(uint32_t id, Side side, int col, int row) {
    InfantryState soldier;
    soldier.id = id;
    soldier.side = side;
    soldier.pos = CellCenter(col, row);
    return soldier;
}

void CaptureTicks(Grid& grid, int ticks, const std::vector<InfantryState>& infantry,
                  const std::vector<WeaponState>& weapons = {},
                  const std::array<HeadquartersState, 2>& bases = MakeHeadquarters()) {
    for (int i = 0; i < ticks; i++) StepGroundControl(grid, infantry, weapons, bases);
}
}

TEST_CASE("ground requires exactly two seconds of living infantry presence") {
    Grid grid = Grid::Initial();
    const auto soldier = Soldier(1, Side::White, 3, 15);
    CaptureTicks(grid, kCaptureTicks - 1, {soldier});
    CHECK(grid.at(3, 15).control == ControlOwner::Neutral);
    CHECK(grid.at(3, 15).challenger == ControlOwner::White);
    CHECK(grid.at(3, 15).capture_ticks == kCaptureTicks - 1);
    CaptureTicks(grid, 1, {soldier});
    CHECK(grid.at(3, 15).control == ControlOwner::White);
    CHECK(grid.at(3, 15).challenger == ControlOwner::Neutral);
    CHECK(grid.at(3, 15).capture_ticks == 0);
    CHECK(grid.at(3, 15).supplied);
    CHECK(ValidatePlacement(grid, Side::White, 3, 15) == PlaceError::Ok);
}

TEST_CASE("control persists after infantry leaves but unfinished capture resets") {
    Grid grid = Grid::Initial();
    const auto soldier = Soldier(1, Side::White, 3, 15);
    CaptureTicks(grid, 60, {soldier});
    CaptureTicks(grid, 1, {});
    CHECK(grid.at(3, 15).capture_ticks == 0);
    CHECK(grid.at(3, 15).challenger == ControlOwner::Neutral);
    CaptureTicks(grid, kCaptureTicks, {soldier});
    CaptureTicks(grid, 300, {});
    CHECK(grid.at(3, 15).control == ControlOwner::White);
    CHECK(grid.at(3, 15).supplied);
}

TEST_CASE("dead infantry and distant infantry cannot claim ground") {
    Grid grid = Grid::Initial();
    auto dead = Soldier(1, Side::White, 3, 15);
    dead.health = 0;
    CaptureTicks(grid, kCaptureTicks, {dead});
    CHECK(grid.at(3, 15).control == ControlOwner::Neutral);
    auto distant = Soldier(2, Side::White, 3, 15);
    distant.pos.x += kCaptureRadius + 0.1f;
    CaptureTicks(grid, kCaptureTicks, {distant});
    CHECK(grid.at(3, 15).control == ControlOwner::Neutral);
}

TEST_CASE("stacked infantry never accelerates ground capture") {
    Grid single = Grid::Initial(), squad = Grid::Initial();
    const auto first = Soldier(1, Side::White, 3, 15);
    const auto second = Soldier(2, Side::White, 3, 15);
    const auto third = Soldier(3, Side::White, 3, 15);
    CaptureTicks(single, 60, {first});
    CaptureTicks(squad, 60, {first, second, third});
    CHECK(single.Checksum() == squad.Checksum());
    CHECK(squad.at(3, 15).capture_ticks == 60);
}

TEST_CASE("both sides contest ground and freeze existing progress regardless of input order") {
    Grid a = Grid::Initial(), b = Grid::Initial();
    const auto white = Soldier(1, Side::White, 3, 15);
    const auto black = Soldier(2, Side::Black, 3, 15);
    CaptureTicks(a, 45, {white});
    CaptureTicks(b, 45, {white});
    CaptureTicks(a, 180, {white, black});
    CaptureTicks(b, 180, {black, white});
    CHECK(a.Checksum() == b.Checksum());
    CHECK(a.at(3, 15).contested);
    CHECK(a.at(3, 15).capture_ticks == 45);
    CHECK(a.at(3, 15).control == ControlOwner::Neutral);
    CaptureTicks(a, kCaptureTicks - 45, {white});
    CHECK_FALSE(a.at(3, 15).contested);
    CHECK(a.at(3, 15).control == ControlOwner::White);
}

TEST_CASE("a different challenger starts a fresh capture and can recapture enemy ground") {
    Grid grid = Grid::Initial();
    const auto white = Soldier(1, Side::White, 3, 15);
    const auto black = Soldier(2, Side::Black, 3, 15);
    CaptureTicks(grid, 60, {white});
    CaptureTicks(grid, 1, {black});
    CHECK(grid.at(3, 15).challenger == ControlOwner::Black);
    CHECK(grid.at(3, 15).capture_ticks == 1);
    CaptureTicks(grid, kCaptureTicks, {white});
    CHECK(grid.at(3, 15).control == ControlOwner::White);
    CaptureTicks(grid, kCaptureTicks, {black});
    CHECK(grid.at(3, 15).control == ControlOwner::Black);
    CHECK_FALSE(grid.at(3, 15).supplied); // isolated from the black HQ
}

TEST_CASE("living enemy artillery protects its own cell without claiming surrounding ground") {
    Grid grid = Grid::Initial();
    grid.at(3, 15).control = ControlOwner::White;
    grid.MarkWeapon(3, 15);
    RecomputeSupply(grid);
    auto weapon = MakeWeapon(10, WeaponType::Cannon, Side::White, 3, 15, 0);
    const auto attacker = Soldier(1, Side::Black, 3, 15);
    CaptureTicks(grid, kCaptureTicks, {attacker}, {weapon});
    CHECK(grid.at(3, 15).control == ControlOwner::White);
    CHECK(grid.at(3, 15).capture_ticks == 0);
    CHECK(grid.at(3, 14).control == ControlOwner::Black);
    CHECK(weapon.side == Side::White); // ownership does not follow adjacent land
    weapon.health = 0;
    grid.RemoveWeapon(3, 15);
    CaptureTicks(grid, kCaptureTicks, {attacker}, {weapon});
    CHECK(grid.at(3, 15).control == ControlOwner::Black);
}

TEST_CASE("living headquarters cannot be captured by nearby infantry") {
    Grid grid = Grid::Initial();
    CaptureTicks(grid, kCaptureTicks, {Soldier(1, Side::Black, 5, 18)});
    CHECK(grid.at(6, 18).control == ControlOwner::White);
    CHECK(grid.at(5, 18).control == ControlOwner::Black);
}

TEST_CASE("supply connects orthogonally and breaks at contested ground") {
    Grid grid = Grid::Initial();
    for (int row = 0; row < kRows; row++)
        for (int col = 0; col < kCols; col++) grid.at(col, row).control = ControlOwner::Neutral;
    grid.at(6, 18).control = ControlOwner::White; // HQ
    grid.at(5, 17).control = ControlOwner::White; // diagonal island
    RecomputeSupply(grid);
    CHECK(grid.at(6, 18).supplied);
    CHECK_FALSE(grid.at(5, 17).supplied);
    grid.at(5, 18).control = ControlOwner::White;
    RecomputeSupply(grid);
    CHECK(grid.at(5, 17).supplied);
    grid.at(5, 18).contested = true;
    RecomputeSupply(grid);
    CHECK_FALSE(grid.at(5, 18).supplied);
    CHECK_FALSE(grid.at(5, 17).supplied);
    CHECK(grid.at(5, 17).control == ControlOwner::White);
    CHECK(ValidateControlledGround(grid, Side::White, 5, 18) == PlaceError::Contested);
    CHECK(ValidateControlledGround(grid, Side::White, 5, 17) == PlaceError::Unsupplied);
    grid.at(5, 18).contested = false;
    RecomputeSupply(grid);
    CHECK(grid.at(5, 17).supplied);
}

TEST_CASE("capturing a supply corridor disconnects distant ground until recaptured") {
    Grid grid = Grid::Initial();
    for (int row = 10; row < 16; row++) grid.at(3, row).control = ControlOwner::White;
    RecomputeSupply(grid);
    CHECK(ValidatePlacement(grid, Side::White, 3, 10) == PlaceError::Ok);
    grid.at(3, 13).control = ControlOwner::Black;
    RecomputeSupply(grid);
    CHECK(ValidatePlacement(grid, Side::White, 3, 10) == PlaceError::Unsupplied);
    CHECK(grid.at(3, 10).control == ControlOwner::White);
    CHECK(grid.at(3, 14).supplied);
    grid.at(3, 13).control = ControlOwner::White;
    RecomputeSupply(grid);
    CHECK(ValidatePlacement(grid, Side::White, 3, 10) == PlaceError::Ok);
}

TEST_CASE("infantry deployment requires its entire formation on supplied rear ground") {
    Grid grid = Grid::Initial();
    CHECK(ValidateInfantryPlacement(grid, Side::White, 3, 16, {}) == PlaceError::Ok);
    for (int row = 10; row < 16; row++) grid.at(3, row).control = ControlOwner::White;
    RecomputeSupply(grid);
    CHECK(ValidateArtilleryPlacement(grid, Side::White, 3, 10, {}) == PlaceError::Ok);
    CHECK(ValidateInfantryPlacement(grid, Side::White, 3, 10, {}) == PlaceError::OutsideRearZone);
    grid.at(3, 17).control = ControlOwner::Black; // rear member crosses into this cell
    RecomputeSupply(grid);
    CHECK(ValidateInfantryPlacement(grid, Side::White, 3, 16, {}) == PlaceError::NotOwnTile);
    grid.at(3, 17).control = ControlOwner::White;
    grid.at(3, 17).contested = true;
    RecomputeSupply(grid);
    CHECK(ValidateInfantryPlacement(grid, Side::White, 3, 16, {}) == PlaceError::Contested);
}

TEST_CASE("grid checksum includes capture progress ownership contest and supply") {
    const Grid original = Grid::Initial();
    auto check = [&](auto change) {
        Grid changed = original;
        change(changed.at(3, 15));
        CHECK(changed.Checksum() != original.Checksum());
    };
    check([](Tile& tile) { tile.control = ControlOwner::White; });
    check([](Tile& tile) { tile.challenger = ControlOwner::White; });
    check([](Tile& tile) { tile.capture_ticks = 1; });
    check([](Tile& tile) { tile.contested = true; });
    check([](Tile& tile) { tile.supplied = true; });
}
