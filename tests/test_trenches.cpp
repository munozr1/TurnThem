#include "doctest/doctest.h"
#include "tt/battle.h"

using namespace tt;

namespace {

Grid Controlled(Side side) {
    Grid grid = Grid::Initial();
    for (int row = 0; row < kRows; row++) {
        for (int col = 0; col < kCols; col++) {
            auto& tile = grid.at(col, row);
            tile.control = ControlFor(side);
            tile.contested = false;
            tile.supplied = true;
        }
    }
    return grid;
}

TrenchState Trench(uint32_t id = 40, Side builder = Side::White, bool ready = true) {
    TrenchState trench;
    trench.id = id;
    trench.builder_side = builder;
    trench.col = 6;
    trench.row = 12;
    trench.dig_ticks = ready ? kTrenchBuildTicks : 0;
    return trench;
}

InfantryState Soldier(uint32_t id = 80, Side side = Side::White) {
    InfantryState soldier;
    soldier.id = id;
    soldier.side = side;
    soldier.pos = CellCenter(6, 13);
    return soldier;
}

} // namespace

TEST_CASE("trenches reserve three horizontal cells without blocking walking") {
    const auto trench = Trench();
    const auto positions = TrenchSlots(trench);
    for (int slot = 0; slot < kTrenchCapacity; slot++) {
        CHECK(TrenchContainsCell(trench, 5 + slot, 12));
        CHECK(positions[slot].x == CellCenter(5 + slot, 12).x);
        CHECK(positions[slot].y == CellCenter(5 + slot, 12).y);
    }
    CHECK_FALSE(TrenchContainsCell(trench, 4, 12));
    CHECK_FALSE(TrenchContainsCell(trench, 8, 12));
    CHECK_FALSE(TrenchContainsCell(trench, 6, 11));
    Grid grid = Controlled(Side::White);
    const uint32_t before = grid.Checksum();
    std::vector<TrenchState> trenches{Trench(40, Side::White, false)};
    std::vector<InfantryState> soldiers;
    for (int tick = 0; tick < kTrenchBuildTicks; tick++) StepTrenches(grid, trenches, soldiers);
    CHECK(grid.Checksum() == before);
    for (int col = 5; col <= 7; col++) CHECK_FALSE(grid.at(col, 12).occupied);
}

TEST_CASE("trench placement validates the entire footprint and rejects occupied ground") {
    Grid grid = Controlled(Side::White);
    CHECK(ValidateTrenchPlacement(grid, Side::White, 6, 12, {}, {}) == PlaceError::Ok);
    CHECK(ValidateTrenchPlacement(grid, Side::White, 0, 12, {}, {}) == PlaceError::OutOfBounds);
    CHECK(ValidateTrenchPlacement(grid, Side::White, kCols - 1, 12, {}, {}) == PlaceError::OutOfBounds);
    grid.at(7, 12).control = ControlFor(Side::Black);
    CHECK(ValidateTrenchPlacement(grid, Side::White, 6, 12, {}, {}) == PlaceError::NotOwnTile);
    grid.at(7, 12).control = ControlFor(Side::White);
    grid.at(5, 12).contested = true;
    CHECK(ValidateTrenchPlacement(grid, Side::White, 6, 12, {}, {}) == PlaceError::Contested);
    grid.at(5, 12).contested = false;
    grid.at(7, 12).supplied = false;
    CHECK(ValidateTrenchPlacement(grid, Side::White, 6, 12, {}, {}) == PlaceError::Unsupplied);
    grid.at(7, 12).supplied = true;
    grid.MarkWeapon(7, 12);
    CHECK(ValidateTrenchPlacement(grid, Side::White, 6, 12, {}, {}) == PlaceError::Occupied);
    grid.RemoveWeapon(7, 12);
    const auto trench = Trench();
    CHECK(ValidateTrenchPlacement(grid, Side::White, 8, 12, {}, {trench}) == PlaceError::Occupied);
    CHECK(ValidateTrenchPlacement(grid, Side::White, 9, 12, {}, {trench}) == PlaceError::Ok);
    auto soldier = Soldier();
    soldier.pos = CellCenter(7, 12);
    CHECK(ValidateTrenchPlacement(grid, Side::White, 6, 12, {soldier}, {}) == PlaceError::Occupied);
    soldier.health = 0;
    CHECK(ValidateTrenchPlacement(grid, Side::White, 6, 12, {soldier}, {}) == PlaceError::Ok);
}

TEST_CASE("digging takes three seconds and pauses under contest or supply loss") {
    Grid grid = Controlled(Side::White);
    std::vector<TrenchState> trenches{Trench(40, Side::White, false)};
    std::vector<InfantryState> soldiers;
    for (int tick = 0; tick < 100; tick++) StepTrenches(grid, trenches, soldiers);
    REQUIRE(trenches.size() == 1);
    CHECK(trenches[0].dig_ticks == 100);
    grid.at(5, 12).contested = true;
    for (int tick = 0; tick < 20; tick++) StepTrenches(grid, trenches, soldiers);
    CHECK(trenches[0].dig_ticks == 100);
    grid.at(5, 12).contested = false;
    grid.at(7, 12).supplied = false;
    StepTrenches(grid, trenches, soldiers);
    CHECK(trenches[0].dig_ticks == 100);
    grid.at(7, 12).supplied = true;
    for (int tick = 100; tick < kTrenchBuildTicks; tick++) StepTrenches(grid, trenches, soldiers);
    CHECK(trenches[0].dig_ticks == kTrenchBuildTicks);
    StepTrenches(grid, trenches, soldiers);
    CHECK(trenches[0].dig_ticks == kTrenchBuildTicks);
}

TEST_CASE("capturing the anchor cancels an unfinished job but preserves completed earthworks") {
    Grid grid = Controlled(Side::White);
    std::vector<TrenchState> trenches{Trench(40, Side::White, false)};
    std::vector<InfantryState> soldiers;
    grid.at(6, 12).control = ControlOwner::Neutral;
    StepTrenches(grid, trenches, soldiers);
    REQUIRE(trenches.size() == 1);
    CHECK(trenches[0].dig_ticks == 0);
    grid.at(6, 12).control = ControlFor(Side::Black);
    StepTrenches(grid, trenches, soldiers);
    CHECK(trenches.empty());
    trenches.push_back(Trench());
    StepTrenches(grid, trenches, soldiers);
    REQUIRE(trenches.size() == 1);
    CHECK(trenches[0].builder_side == Side::White);
}

TEST_CASE("entry needs a ready nearby trench without requiring an enemy or forward approach") {
    Grid grid = Controlled(Side::White);
    auto soldier = Soldier();
    std::vector<TrenchState> trenches{Trench()};
    const auto choice = FindTrenchSlot(grid, soldier, trenches, {soldier});
    REQUIRE(choice);
    CHECK(choice->id == 40);
    CHECK(choice->slot == 1);
    CHECK(choice->pos.x == CellCenter(6, 12).x);
    CHECK(choice->pos.y == CellCenter(6, 12).y);
    // No enemy state is needed to find cover.
    REQUIRE(FindTrenchSlot(grid, soldier, trenches, {soldier}));
    trenches[0].dig_ticks = kTrenchBuildTicks - 1;
    CHECK_FALSE(FindTrenchSlot(grid, soldier, trenches, {soldier}));
    trenches[0].dig_ticks = kTrenchBuildTicks;
    soldier.pos = CellCenter(6, 16);
    CHECK_FALSE(FindTrenchSlot(grid, soldier, trenches, {soldier}));
    soldier.pos = CellCenter(6, 11); // the trench is now behind the soldier
    REQUIRE(FindTrenchSlot(grid, soldier, trenches, {soldier}));
    soldier.pos = CellCenter(4, 12); // lateral approach
    REQUIRE(FindTrenchSlot(grid, soldier, trenches, {soldier}));
    soldier = Soldier();
    soldier.trench_reentry_ticks = 1;
    CHECK_FALSE(FindTrenchSlot(grid, soldier, trenches, {soldier}));
}

TEST_CASE("a reservation grants no cover until the soldier physically reaches its slot") {
    auto soldier = Soldier();
    std::vector<TrenchState> trenches{Trench()};
    soldier.trench_id = 40;
    soldier.trench_slot = 1;
    trenches[0].slots[1] = soldier.id;
    CHECK_FALSE(IsInTrench(soldier, trenches));
    soldier.pos = TrenchSlots(trenches[0])[1];
    CHECK(IsInTrench(soldier, trenches));
    soldier.pos.x += kTrenchArrivalRadius + 0.1f;
    CHECK_FALSE(IsInTrench(soldier, trenches));
    soldier.pos = TrenchSlots(trenches[0])[1];
    trenches[0].dig_ticks = kTrenchBuildTicks - 1;
    CHECK_FALSE(IsInTrench(soldier, trenches));
    trenches[0].dig_ticks = kTrenchBuildTicks;
    soldier.health = 0;
    CHECK_FALSE(IsInTrench(soldier, trenches));
}

TEST_CASE("a full trench cannot accept another reservation and releases dead seats") {
    Grid grid = Controlled(Side::White);
    std::vector<TrenchState> trenches{Trench()};
    std::vector<InfantryState> soldiers;
    for (int slot = 0; slot < kTrenchCapacity; slot++) {
        auto soldier = Soldier(80 + slot);
        soldier.pos = TrenchSlots(trenches[0])[slot];
        soldier.trench_id = 40;
        soldier.trench_slot = (uint8_t)slot;
        trenches[0].slots[slot] = soldier.id;
        soldiers.push_back(soldier);
    }
    const auto incoming = Soldier(90);
    CHECK_FALSE(FindTrenchSlot(grid, incoming, trenches, soldiers));
    soldiers[1].health = 0;
    StepTrenches(grid, trenches, soldiers);
    CHECK(trenches[0].slots[1] == 0);
    CHECK(soldiers[1].trench_id == 0);
    const auto choice = FindTrenchSlot(grid, incoming, trenches, soldiers);
    REQUIRE(choice);
    CHECK(choice->slot == 1);
    ReleaseTrench(soldiers[0], trenches);
    CHECK(trenches[0].slots[0] == 0);
    CHECK(soldiers[0].trench_reentry_ticks == kTrenchReentryTicks);
}

TEST_CASE("opponents reuse captured trenches only after hostile occupants are cleared") {
    Grid grid = Controlled(Side::Black);
    std::vector<TrenchState> trenches{Trench(40, Side::White)};
    auto incoming = Soldier(90, Side::Black);
    incoming.pos = CellCenter(6, 11);
    REQUIRE(FindTrenchSlot(grid, incoming, trenches, {incoming}));
    auto defender = Soldier(80, Side::White);
    defender.pos = TrenchSlots(trenches[0])[0];
    defender.trench_id = 40;
    defender.trench_slot = 0;
    trenches[0].slots[0] = defender.id;
    std::vector<InfantryState> soldiers{incoming, defender};
    CHECK_FALSE(FindTrenchSlot(grid, incoming, trenches, soldiers));
    soldiers[1].health = 0;
    StepTrenches(grid, trenches, soldiers);
    REQUIRE(FindTrenchSlot(grid, incoming, trenches, soldiers));
    grid.at(6, 12).control = ControlOwner::Neutral;
    CHECK_FALSE(FindTrenchSlot(grid, incoming, trenches, soldiers));
    grid.at(6, 12).control = ControlFor(Side::White);
    CHECK_FALSE(FindTrenchSlot(grid, incoming, trenches, soldiers));
}

TEST_CASE("a captured anchor releases an approaching reservation before publishing the tick") {
    Grid grid = Controlled(Side::White);
    std::vector<TrenchState> trenches{Trench()};
    auto soldier = Soldier();
    soldier.trench_id = trenches[0].id;
    soldier.trench_slot = 1;
    soldier.trench_idle_ticks = 100;
    trenches[0].slots[1] = soldier.id;
    std::vector<InfantryState> soldiers{soldier};
    grid.at(6, 12).contested = true;
    StepTrenches(grid, trenches, soldiers);
    CHECK(soldiers[0].trench_id == trenches[0].id); // friendly control still held
    CHECK(trenches[0].slots[1] == soldier.id);
    grid.at(6, 12).contested = false;
    grid.at(6, 12).control = ControlFor(Side::Black);
    StepTrenches(grid, trenches, soldiers);
    CHECK(soldiers[0].trench_id == 0);
    CHECK(soldiers[0].trench_idle_ticks == 0);
    CHECK(soldiers[0].trench_reentry_ticks == kTrenchReentryTicks);
    CHECK(trenches[0].slots[1] == 0);
    CHECK(trenches[0].dig_ticks == kTrenchBuildTicks);
}

TEST_CASE("trench slot ties mirror between white and black") {
    auto white = Soldier(80, Side::White), black = Soldier(80, Side::Black);
    std::vector<TrenchState> a{Trench()}, b{Trench()};
    b[0].row = kRows - 1 - a[0].row;
    white.pos = CellCenter(6, 13);
    black.pos = {kBoardW - white.pos.x, kBoardH - white.pos.y};
    // Reserve the central slot, leaving both equally distant outer slots.
    a[0].slots[1] = b[0].slots[1] = 999;
    const auto left = FindTrenchSlot(Controlled(Side::White), white, a, {white});
    const auto right = FindTrenchSlot(Controlled(Side::Black), black, b, {black});
    REQUIRE(left);
    REQUIRE(right);
    CHECK(left->slot + right->slot == kTrenchCapacity - 1);
    CHECK(left->pos.x + right->pos.x == doctest::Approx(kBoardW));
    CHECK(left->pos.y + right->pos.y == doctest::Approx(kBoardH));
}

TEST_CASE("directional cover reduces only frontal rifle and shell damage") {
    const Vec2 center{260, 400};
    for (Side side : {Side::White, Side::Black}) {
        const float forward = side == Side::White ? -1.0f : 1.0f;
        CHECK(CoverDamage(10, false, side, center, {260, 400 + 80 * forward}) == 5);
        CHECK(CoverDamage(35, true, side, center, {260, 400 + 80 * forward}) == 27);
        CHECK(CoverDamage(10, false, side, center, {300, 400 + 40 * forward}) == 5);
        CHECK(CoverDamage(10, false, side, center, {301, 400 + 40 * forward}) == 10);
        CHECK(CoverDamage(10, false, side, center, {340, 400}) == 10);
        CHECK(CoverDamage(35, true, side, center, {260, 400 - 80 * forward}) == 35);
        CHECK(CoverDamage(10, false, side, center, center) == 10);
        CHECK(CoverDamage(1, false, side, center, {260, 400 + 80 * forward}) == 1);
        CHECK(CoverDamage(0, false, side, center, {260, 400 + 80 * forward}) == 0);
    }
}

TEST_CASE("automatic entry skips dismissed trenches and soldiers still physically exiting") {
    const Grid grid = Controlled(Side::White);
    auto soldier = Soldier();
    std::vector<TrenchState> trenches{Trench()};
    soldier.dismissed_trench_id = trenches[0].id;
    CHECK_FALSE(FindTrenchSlot(grid, soldier, trenches, {soldier}));
    auto alternate = Trench(41);
    alternate.col = 3;
    alternate.row = 13;
    trenches.push_back(alternate);
    const auto choice = FindTrenchSlot(grid, soldier, trenches, {soldier});
    REQUIRE(choice);
    CHECK(choice->id == alternate.id);
    soldier.exiting_trench = true;
    CHECK_FALSE(FindTrenchSlot(grid, soldier, trenches, {soldier}));
    soldier.exiting_trench = false;
    soldier.health = 0;
    CHECK_FALSE(FindTrenchSlot(grid, soldier, trenches, {soldier}));
}

TEST_CASE("nearby entry range is inclusive and occupied slot bodies are avoided") {
    Grid grid = Controlled(Side::White);
    const std::vector<TrenchState> trenches{Trench()};
    auto soldier = Soldier();
    soldier.pos = CellCenter(6, 14); // exactly 80 pixels from the central seat
    REQUIRE(FindTrenchSlot(grid, soldier, trenches, {soldier}));
    soldier.pos.y += 0.1f;
    CHECK_FALSE(FindTrenchSlot(grid, soldier, trenches, {soldier}));
    soldier = Soldier();
    auto other = Soldier(81);
    other.pos = TrenchSlots(trenches[0])[1];
    const auto choice = FindTrenchSlot(grid, soldier, trenches, {soldier, other});
    REQUIRE(choice);
    CHECK(choice->slot != 1);
    for (int col = 5; col <= 7; col++) grid.MarkWeapon(col, 12);
    CHECK_FALSE(FindTrenchSlot(grid, soldier, trenches, {soldier}));
}

TEST_CASE("a quiet garrison retains its reservation without an idle timeout") {
    const Grid grid = Controlled(Side::White);
    std::vector<TrenchState> trenches{Trench()};
    auto soldier = Soldier();
    soldier.trench_id = trenches[0].id;
    soldier.trench_slot = 1;
    soldier.pos = TrenchSlots(trenches[0])[1];
    trenches[0].slots[1] = soldier.id;
    std::vector<InfantryState> infantry{soldier};
    for (int tick = 0; tick < 10 * kTrenchIdleTicks; tick++) StepTrenches(grid, trenches, infantry);
    CHECK(infantry[0].trench_id == trenches[0].id);
    CHECK(trenches[0].slots[1] == soldier.id);
    CHECK(IsInTrench(infantry[0], trenches));
}

TEST_CASE("individual trench release validates owner identity physical arrival and a free exit") {
    Grid grid = Controlled(Side::White);
    std::vector<TrenchState> trenches{Trench()};
    auto soldier = Soldier();
    soldier.trench_id = trenches[0].id;
    soldier.trench_slot = 1;
    trenches[0].slots[1] = soldier.id;
    CHECK(ValidateTrenchRelease(grid, Side::White, 999, 40, {soldier}, trenches) == TrenchReleaseError::NoSoldier);
    CHECK(ValidateTrenchRelease(grid, Side::Black, soldier.id, 41, {soldier}, trenches) == TrenchReleaseError::NotOwnSoldier);
    CHECK(ValidateTrenchRelease(grid, Side::White, soldier.id, 41, {soldier}, trenches) == TrenchReleaseError::StaleTrench);
    CHECK(ValidateTrenchRelease(grid, Side::White, soldier.id, 40, {soldier}, trenches) == TrenchReleaseError::NotInTrench);
    soldier.pos = TrenchSlots(trenches[0])[1];
    CHECK(ValidateTrenchRelease(grid, Side::White, soldier.id, 40, {soldier}, trenches) == TrenchReleaseError::Ok);
    soldier.health = 0;
    CHECK(ValidateTrenchRelease(grid, Side::White, soldier.id, 40, {soldier}, trenches) == TrenchReleaseError::NoSoldier);
    soldier.health = kInfantryMaxHealth;
    for (int row : {11, 13})
        for (int col = 5; col <= 7; col++) grid.MarkWeapon(col, row);
    CHECK(ValidateTrenchRelease(grid, Side::White, soldier.id, 40, {soldier}, trenches) == TrenchReleaseError::Blocked);
    CHECK_FALSE(TrenchExitPosition(grid, soldier, 40, trenches, {soldier}));
}

TEST_CASE("trench exits mirror and can retreat when the front is blocked") {
    for (Side side : {Side::White, Side::Black}) {
        Grid grid = Controlled(side);
        auto trench = Trench(40, side);
        if (side == Side::Black) trench.row = kRows - 1 - trench.row;
        auto soldier = Soldier(80, side);
        soldier.pos = TrenchSlots(trench)[1];
        soldier.trench_id = trench.id;
        soldier.trench_slot = 1;
        trench.slots[1] = soldier.id;
        const int forward = side == Side::White ? -1 : 1;
        auto exit = TrenchExitPosition(grid, soldier, trench.id, {trench}, {soldier});
        REQUIRE(exit);
        CHECK(exit->x == CellCenter(6, trench.row + forward).x);
        CHECK(exit->y == CellCenter(6, trench.row + forward).y);
        // The diagonals are empty, but reaching them would clip the front gun.
        grid.MarkWeapon(6, trench.row + forward);
        CHECK_FALSE(grid.at(5, trench.row + forward).occupied);
        CHECK_FALSE(grid.at(7, trench.row + forward).occupied);
        exit = TrenchExitPosition(grid, soldier, trench.id, {trench}, {soldier});
        REQUIRE(exit);
        CHECK(exit->y == CellCenter(6, trench.row - forward).y);
        CHECK_FALSE(TrenchContainsCell(trench, (int)(exit->x / kCell), (int)(exit->y / kCell)));
        // Re-evaluation during movement cannot depend on a cleared reservation.
        soldier.trench_id = 0;
        soldier.trench_slot = 0;
        soldier.exiting_trench = true;
        soldier.pos.y -= forward * 15.0f;
        exit = TrenchExitPosition(grid, soldier, trench.id, {trench}, {soldier});
        REQUIRE(exit);
        CHECK(exit->y == CellCenter(6, trench.row - forward).y);
    }
}

TEST_CASE("exit destinations avoid living bodies and individual release preserves other seats") {
    const Grid grid = Controlled(Side::White);
    std::vector<TrenchState> trenches{Trench()};
    auto soldier = Soldier();
    soldier.pos = TrenchSlots(trenches[0])[1];
    soldier.trench_id = 40;
    soldier.trench_slot = 1;
    trenches[0].slots = {81, soldier.id, 82};
    auto obstruction = Soldier(90);
    obstruction.pos = CellCenter(6, 11);
    auto exit = TrenchExitPosition(grid, soldier, 40, trenches, {soldier, obstruction});
    REQUIRE(exit);
    CHECK(exit->x == CellCenter(5, 11).x);
    CHECK(exit->y == CellCenter(5, 11).y);
    // A clear destination is insufficient when another body blocks the path.
    obstruction.pos = {soldier.pos.x, soldier.pos.y - kCell / 2.0f};
    exit = TrenchExitPosition(grid, soldier, 40, trenches, {soldier, obstruction});
    REQUIRE(exit);
    CHECK(exit->x == CellCenter(5, 11).x);
    CHECK(exit->y == CellCenter(5, 11).y);
    obstruction.health = 0;
    exit = TrenchExitPosition(grid, soldier, 40, trenches, {soldier, obstruction});
    REQUIRE(exit);
    CHECK(exit->x == CellCenter(6, 11).x);
    ReleaseTrench(soldier, trenches);
    CHECK(trenches[0].slots[0] == 81);
    CHECK(trenches[0].slots[1] == 0);
    CHECK(trenches[0].slots[2] == 82);
    CHECK(soldier.trench_id == 0);
}
