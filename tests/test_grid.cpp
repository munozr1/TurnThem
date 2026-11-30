#include "doctest/doctest.h"
#include "tt/grid.h"

using namespace tt;

TEST_CASE("initial grid controls only four rear rows per side") {
    const Grid grid = Grid::Initial();
    CHECK(grid.Count(Side::White) == 52);
    CHECK(grid.Count(Side::Black) == 52);
    CHECK(grid.at(0, 9).side == Side::Black);
    CHECK(grid.at(0, 10).side == Side::White);
    CHECK(grid.at(0, 10).control == ControlOwner::Neutral);
    CHECK(grid.at(0, 9).control == ControlOwner::Neutral);
    CHECK(grid.at(0, 16).control == ControlOwner::White);
    CHECK(grid.at(0, 3).control == ControlOwner::Black);
    CHECK(grid.at(0, 16).supplied);
    CHECK(grid.at(0, 3).supplied);
    CHECK_FALSE(grid.at(0, 9).supplied);
}

TEST_CASE("MarkWeapon occupies the cell and pads its neighbours, clipped at edges") {
    Grid grid = Grid::Initial();
    grid.MarkWeapon(0, 0);
    CHECK(grid.at(0, 0).occupied);
    CHECK(!grid.at(0, 0).padding);
    CHECK(grid.at(1, 0).padding);
    CHECK(grid.at(0, 1).padding);
    CHECK(grid.at(1, 1).padding);
    CHECK(!grid.at(2, 0).padding);

    grid.MarkWeapon(6, 12);
    int padded = 0;
    for (int r = 11; r <= 13; r++)
        for (int c = 5; c <= 7; c++) padded += grid.at(c, r).padding;
    CHECK(padded == 8);
}

TEST_CASE("ValidatePlacement enforces controlled supplied ground, occupancy and padding") {
    Grid grid = Grid::Initial();
    CHECK(ValidatePlacement(grid, Side::White, -1, 12) == PlaceError::OutOfBounds);
    CHECK(ValidatePlacement(grid, Side::White, 13, 12) == PlaceError::OutOfBounds);
    CHECK(ValidatePlacement(grid, Side::White, 0, 20) == PlaceError::OutOfBounds);
    CHECK(ValidatePlacement(grid, Side::White, 6, 5) == PlaceError::NotOwnTile);
    CHECK(ValidatePlacement(grid, Side::Black, 6, 15) == PlaceError::NotOwnTile);
    CHECK(ValidatePlacement(grid, Side::White, 6, 16) == PlaceError::Ok);
    CHECK(ValidatePlacement(grid, Side::Black, 6, 3) == PlaceError::Ok);
    grid.MarkWeapon(6, 16);
    CHECK(ValidatePlacement(grid, Side::White, 6, 16) == PlaceError::Occupied);
    CHECK(ValidatePlacement(grid, Side::White, 7, 16) == PlaceError::Padding);
    CHECK(ValidatePlacement(grid, Side::White, 8, 16) == PlaceError::Ok);
}

TEST_CASE("CellAt floors and rejects off-board points instead of clamping") {
    int c, r;
    CHECK(CellAt({0, 0}, c, r));
    CHECK((c == 0 && r == 0));
    CHECK(CellAt({519.9f, 799.9f}, c, r));
    CHECK((c == 12 && r == 19));
    CHECK(!CellAt({520, 0}, c, r));
    CHECK(!CellAt({-0.1f, 5}, c, r));
    CHECK(!CellAt({5, 800}, c, r));
    const Vec2 center = CellCenter(6, 12);
    CHECK(center.x == 260);
    CHECK(center.y == 500);
}

TEST_CASE("Checksum tracks tile state") {
    Grid a = Grid::Initial(), b = Grid::Initial();
    CHECK(a.Checksum() == b.Checksum());
    b.at(3, 9).side = Side::White;
    CHECK(a.Checksum() != b.Checksum());
    a.at(3, 9).side = Side::White;
    CHECK(a.Checksum() == b.Checksum());
    b.MarkWeapon(3, 15);
    CHECK(a.Checksum() != b.Checksum());
}

TEST_CASE("removing a weapon frees its cell and padding without changing territory") {
    for (const auto& cell : {std::array<int, 2>{0, 0}, {6, 12}, {12, 19}}) {
        const Grid initial = Grid::Initial();
        Grid grid = initial;
        grid.MarkWeapon(cell[0], cell[1]);
        grid.RemoveWeapon(cell[0], cell[1]);
        CHECK(grid.Checksum() == initial.Checksum());
        grid.RemoveWeapon(cell[0], cell[1]);
        CHECK(grid.Checksum() == initial.Checksum());
    }
}

TEST_CASE("removing artillery preserves overlapping clearance from surviving weapons") {
    Grid grid = Grid::Initial();
    grid.MarkWeapon(4, 16);
    grid.MarkWeapon(6, 16);
    grid.RemoveWeapon(4, 16);

    Grid expected = Grid::Initial();
    expected.MarkWeapon(6, 16);
    CHECK(grid.Checksum() == expected.Checksum());
    CHECK(ValidatePlacement(grid, Side::White, 4, 16) == PlaceError::Ok);
    CHECK(ValidatePlacement(grid, Side::White, 5, 16) == PlaceError::Padding);
    CHECK(ValidatePlacement(grid, Side::White, 6, 16) == PlaceError::Occupied);

    grid.RemoveWeapon(-1, 12);
    grid.RemoveWeapon(13, 12);
    CHECK(grid.Checksum() == expected.Checksum());
    grid.RemoveWeapon(6, 16);
    CHECK(grid.Checksum() == Grid::Initial().Checksum());
}

TEST_CASE("deployment follows supplied infantry control rather than original map halves") {
    Grid grid = Grid::Initial();
    for (int row = 7; row < 16; row++) grid.at(3, row).control = ControlOwner::White;
    RecomputeSupply(grid);
    CHECK(grid.at(3, 7).side == Side::Black);
    CHECK(ValidatePlacement(grid, Side::White, 3, 7) == PlaceError::Ok);
    CHECK(ValidatePlacement(grid, Side::Black, 3, 7) == PlaceError::NotOwnTile);
    grid.at(3, 12).control = ControlOwner::Neutral;
    RecomputeSupply(grid);
    CHECK(grid.at(3, 12).side == Side::White);
    CHECK(ValidatePlacement(grid, Side::White, 3, 12) == PlaceError::NotOwnTile);
    CHECK(ValidatePlacement(grid, Side::White, 3, 7) == PlaceError::Unsupplied);
}

TEST_CASE("headquarters reserve deployment space for both teams") {
    const Grid grid = Grid::Initial();
    CHECK(ValidatePlacement(grid, Side::White, 6, 18) == PlaceError::Occupied);
    CHECK(ValidatePlacement(grid, Side::Black, 6, 1) == PlaceError::Occupied);
    CHECK(ValidatePlacement(grid, Side::White, 5, 18) == PlaceError::Padding);
    CHECK(ValidatePlacement(grid, Side::Black, 7, 1) == PlaceError::Padding);
}
