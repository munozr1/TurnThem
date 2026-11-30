#include "doctest/doctest.h"
#include "tt/bot.h"

using namespace tt;

namespace {

std::vector<InfantryState> Squad(Side side, int col, int row) {
    std::vector<InfantryState> units;
    for (Vec2 pos : SquadPositions(side, col, row)) {
        InfantryState unit;
        unit.id = (uint32_t)units.size() + 10;
        unit.side = side;
        unit.pos = pos;
        units.push_back(unit);
    }
    return units;
}

TacticsState Drop(SupplyDropPhase phase = SupplyDropPhase::Available) {
    TacticsState tactics;
    tactics.drop.phase = phase;
    tactics.drop.pos = CellCenter(6, 10);
    tactics.drop.ticks_left = kDropAvailableTicks;
    return tactics;
}

TrenchState Garrison(std::vector<InfantryState>& units, Side side = Side::White, int row = 12) {
    TrenchState trench;
    trench.id = 100;
    trench.builder_side = side;
    trench.col = 6;
    trench.row = (uint8_t)row;
    trench.dig_ticks = kTrenchBuildTicks;
    units = Squad(side, 6, row);
    for (int slot = 0; slot < kTrenchCapacity; slot++) {
        units[slot].pos = TrenchSlots(trench)[slot];
        units[slot].trench_id = trench.id;
        units[slot].trench_slot = (uint8_t)slot;
        trench.slots[slot] = units[slot].id;
    }
    return trench;
}

} // namespace

TEST_CASE("bot saves supplies instead of ordering an absent or depleted force") {
    const auto grid = Grid::Initial();
    CHECK_FALSE(ChooseBotTactic(grid, Side::White, {}, {}, Drop(), kMaxElixirPoints));
    auto units = Squad(Side::White, 6, 13);
    units.resize(1);
    CHECK_FALSE(ChooseBotTactic(grid, Side::White, units, {}, Drop(), ElixirToPoints(3)));
    REQUIRE(ChooseBotTactic(grid, Side::White, units, {}, Drop(), ElixirToPoints(4)));
    units[0].health = 0;
    CHECK_FALSE(ChooseBotTactic(grid, Side::White, units, {}, Drop(), kMaxElixirPoints));
}

TEST_CASE("bot screens a squad from a sentry then assaults through the smoke") {
    const auto grid = Grid::Initial();
    auto units = Squad(Side::White, 6, 12);
    const std::vector<WeaponState> guns{MakeWeapon(100, WeaponType::SCannon, Side::Black, 6, 8, 0)};
    TacticsState tactics;
    CHECK_FALSE(ChooseBotTactic(grid, Side::White, units, guns, tactics, ElixirToPoints(2)));
    const auto smoke = ChooseBotTactic(grid, Side::White, units, guns, tactics, ElixirToPoints(3));
    REQUIRE(smoke);
    CHECK(smoke->type == TacticType::Smoke);
    CHECK(ValidateTactic(grid, Side::White, smoke->type, smoke->col, smoke->row, units) == TacticError::Ok);
    SmokeState cloud;
    cloud.id = 1;
    cloud.pos = CellCenter(smoke->col, smoke->row);
    tactics.smokes.push_back(cloud);
    tactics.cooldowns[0][(int)TacticType::Smoke] = TacticCooldown(TacticType::Smoke);
    const auto assault = ChooseBotTactic(grid, Side::White, units, guns, tactics, ElixirToPoints(2));
    REQUIRE(assault);
    CHECK(assault->type == TacticType::Assault);
    tactics.cooldowns[0][(int)TacticType::Assault] = 1;
    CHECK_FALSE(ChooseBotTactic(grid, Side::White, units, guns, tactics, kMaxElixirPoints));
    tactics.cooldowns[0][(int)TacticType::Assault] = 0;
    for (auto& unit : units) { unit.order = InfantryOrder::Assault; unit.order_ticks = 1; }
    CHECK_FALSE(ChooseBotTactic(grid, Side::White, units, guns, tactics, kMaxElixirPoints));
}

TEST_CASE("bot uses a close assault when smoke would consume its reserve") {
    const auto grid = Grid::Initial();
    auto units = Squad(Side::White, 6, 12);
    auto enemies = Squad(Side::Black, 6, 10);
    for (auto& unit : enemies) unit.id += 100;
    units.insert(units.end(), enemies.begin(), enemies.end());
    const auto choice = ChooseBotTactic(grid, Side::White, units, {}, {}, ElixirToPoints(2));
    REQUIRE(choice);
    CHECK(choice->type == TacticType::Assault);
    CHECK_FALSE(ChooseBotTactic(grid, Side::White, units, {}, {}, ElixirToPoints(1)));
}

TEST_CASE("bot does not waste smoke on allies, dead enemies, distant guns or blind cannons") {
    const auto grid = Grid::Initial();
    const auto units = Squad(Side::White, 6, 12);
    for (auto gun : {MakeWeapon(100, WeaponType::SCannon, Side::White, 6, 8, 0),
                     MakeWeapon(100, WeaponType::SCannon, Side::Black, 6, 5, 0),
                     MakeWeapon(100, WeaponType::Cannon, Side::Black, 6, 8, 0)}) {
        CHECK_FALSE(ChooseBotTactic(grid, Side::White, units, {gun}, {}, kMaxElixirPoints));
    }
    auto dead = MakeWeapon(100, WeaponType::SCannon, Side::Black, 6, 8, 0);
    dead.health = 0;
    CHECK_FALSE(ChooseBotTactic(grid, Side::White, units, {dead}, {}, kMaxElixirPoints));
}

TEST_CASE("bot rallies to incoming and available supplies without restarting that rally") {
    const auto grid = Grid::Initial();
    for (auto phase : {SupplyDropPhase::Incoming, SupplyDropPhase::Available}) {
        auto units = Squad(Side::White, 6, 13);
        auto tactics = Drop(phase);
        const auto rally = ChooseBotTactic(grid, Side::White, units, {}, tactics, ElixirToPoints(2));
        REQUIRE(rally);
        CHECK(rally->type == TacticType::Rally);
        CHECK(rally->col == 6);
        CHECK(rally->row == 10);
        for (auto& unit : units) {
            unit.order = InfantryOrder::Rally;
            unit.order_ticks = 1; // even a nearly expired order must not be reset
            unit.order_pos = CellCenter(rally->col, rally->row);
        }
        CHECK_FALSE(ChooseBotTactic(grid, Side::White, units, {}, tactics, kMaxElixirPoints));
    }
}

TEST_CASE("bot holds troops in the capture circle and respects an ongoing push") {
    const auto grid = Grid::Initial();
    auto units = Squad(Side::White, 6, 10);
    const auto tactics = Drop();
    const auto hold = ChooseBotTactic(grid, Side::White, units, {}, tactics, ElixirToPoints(2));
    REQUIRE(hold);
    CHECK(hold->type == TacticType::Hold);
    for (auto& unit : units) { unit.order = InfantryOrder::Hold; unit.order_ticks = 1; }
    CHECK_FALSE(ChooseBotTactic(grid, Side::White, units, {}, tactics, kMaxElixirPoints));
    for (auto& unit : units) { unit.order = InfantryOrder::Assault; unit.order_ticks = 60; }
    CHECK_FALSE(ChooseBotTactic(grid, Side::White, units, {}, tactics, kMaxElixirPoints));
}

TEST_CASE("bot can approach an occupied supply-drop cell from its capture radius") {
    auto grid = Grid::Initial();
    grid.MarkWeapon(6, 10);
    const auto units = Squad(Side::White, 6, 13);
    const auto tactics = Drop();
    const auto rally = ChooseBotTactic(grid, Side::White, units, {}, tactics, ElixirToPoints(2));
    REQUIRE(rally);
    CHECK(rally->type == TacticType::Rally);
    CHECK_FALSE((rally->col == 6 && rally->row == 10));
    CHECK(ValidateTactic(grid, Side::White, rally->type, rally->col, rally->row, units) == TacticError::Ok);
    const Vec2 pos = CellCenter(rally->col, rally->row);
    const float dx = pos.x - tactics.drop.pos.x, dy = pos.y - tactics.drop.pos.y;
    CHECK(dx * dx + dy * dy <= kDropRadius * kDropRadius);
}

TEST_CASE("bot ignores spent drops and waits for tactic cooldowns") {
    const auto grid = Grid::Initial();
    const auto units = Squad(Side::White, 6, 13);
    for (auto phase : {SupplyDropPhase::Waiting, SupplyDropPhase::Claimed})
        CHECK_FALSE(ChooseBotTactic(grid, Side::White, units, {}, Drop(phase), kMaxElixirPoints));
    auto tactics = Drop();
    tactics.cooldowns[0][(int)TacticType::Rally] = 1;
    CHECK_FALSE(ChooseBotTactic(grid, Side::White, units, {}, tactics, kMaxElixirPoints));
    const auto far = Squad(Side::White, 6, 16);
    CHECK_FALSE(ChooseBotTactic(grid, Side::White, far, {}, Drop(), kMaxElixirPoints));
}

TEST_CASE("bot screens and central drop approaches mirror between sides") {
    const auto grid = Grid::Initial();
    const auto white = Squad(Side::White, 6, 12);
    const auto black = Squad(Side::Black, 6, kRows - 1 - 12);
    const auto white_smoke = ChooseBotTactic(grid, Side::White, white,
        {MakeWeapon(100, WeaponType::SCannon, Side::Black, 6, 8, 0)}, {}, ElixirToPoints(3));
    const auto black_smoke = ChooseBotTactic(grid, Side::Black, black,
        {MakeWeapon(100, WeaponType::SCannon, Side::White, 6, kRows - 1 - 8, 0)}, {}, ElixirToPoints(3));
    REQUIRE(white_smoke);
    REQUIRE(black_smoke);
    CHECK(white_smoke->type == TacticType::Smoke);
    CHECK(black_smoke->type == TacticType::Smoke);
    CHECK(white_smoke->col + black_smoke->col == kCols - 1);
    CHECK(white_smoke->row + black_smoke->row == kRows - 1);
    auto tactics = Drop();
    tactics.drop.pos = {(float)kBoardW / 2, (float)kBoardH / 2};
    const auto white_rally = ChooseBotTactic(grid, Side::White, white, {}, tactics, ElixirToPoints(2));
    const auto black_rally = ChooseBotTactic(grid, Side::Black, black, {}, tactics, ElixirToPoints(2));
    REQUIRE(white_rally);
    REQUIRE(black_rally);
    CHECK(white_rally->col + black_rally->col == kCols - 1);
    CHECK(white_rally->row + black_rally->row == kRows - 1);
}

TEST_CASE("bot taps only one idle occupant and does not mutate the garrison") {
    const auto grid = Grid::Initial();
    std::vector<InfantryState> units;
    const auto trench = Garrison(units);
    const auto release = ChooseBotTrenchRelease(grid, Side::White, units, {}, {trench}, {});
    REQUIRE(release);
    CHECK(release->soldier_id == units[0].id);
    CHECK(release->trench_id == trench.id);
    CHECK(ValidateTrenchRelease(grid, Side::White, release->soldier_id, release->trench_id, units, {trench}) == TrenchReleaseError::Ok);
    for (const auto& unit : units) CHECK(IsInTrench(unit, {trench}));
    CHECK_FALSE(ChooseBotTrenchRelease(grid, Side::Black, units, {}, {trench}, {}));
    units[0].health = 0;
    units[1].pos.y += kTrenchArrivalRadius + 1; // a reservation is not an occupant
    const auto next = ChooseBotTrenchRelease(grid, Side::White, units, {}, {trench}, {});
    REQUIRE(next);
    CHECK(next->soldier_id == units[2].id);
}

TEST_CASE("bot keeps garrisons that can shoot living visible enemies") {
    const auto grid = Grid::Initial();
    std::vector<InfantryState> units;
    const auto trench = Garrison(units);
    InfantryState enemy;
    enemy.id = 200;
    enemy.side = Side::Black;
    enemy.pos = CellCenter(6, 10);
    units.push_back(enemy);
    CHECK_FALSE(ChooseBotTrenchRelease(grid, Side::White, units, {}, {trench}, {}));
    units.back().health = 0;
    CHECK(ChooseBotTrenchRelease(grid, Side::White, units, {}, {trench}, {}));
    const auto gun = MakeWeapon(300, WeaponType::Cannon, Side::Black, 6, 10, 0);
    CHECK_FALSE(ChooseBotTrenchRelease(grid, Side::White, units, {gun}, {trench}, {}));
    TacticsState smoke;
    smoke.smokes.push_back({400, Side::White, CellCenter(6, 11), kSmokeTicks});
    CHECK(ChooseBotTrenchRelease(grid, Side::White, units, {gun}, {trench}, smoke));
}

TEST_CASE("bot preserves a trench at point-blank enemies and either enemy headquarters") {
    const auto grid = Grid::Initial();
    for (Side side : {Side::White, Side::Black}) {
        std::vector<InfantryState> units;
        const auto trench = Garrison(units, side, side == Side::White ? 3 : kRows - 1 - 3);
        CHECK_FALSE(ChooseBotTrenchRelease(grid, side, units, {}, {trench}, {}));
    }
    std::vector<InfantryState> units;
    const auto trench = Garrison(units);
    units.resize(1);
    InfantryState enemy;
    enemy.id = 200;
    enemy.side = Side::Black;
    enemy.pos = {units[0].pos.x, units[0].pos.y - 20};
    units.push_back(enemy);
    TacticsState smoke;
    smoke.smokes.push_back({400, Side::White, units[0].pos, kSmokeTicks});
    CHECK_FALSE(ChooseBotTrenchRelease(grid, Side::White, units, {}, {trench}, smoke));
}

TEST_CASE("bot holds a drop garrison until the supplies are claimed or expire") {
    const auto grid = Grid::Initial();
    std::vector<InfantryState> units;
    const auto trench = Garrison(units, Side::White, 10);
    for (auto phase : {SupplyDropPhase::Incoming, SupplyDropPhase::Available})
        CHECK_FALSE(ChooseBotTrenchRelease(grid, Side::White, units, {}, {trench}, Drop(phase)));
    for (auto phase : {SupplyDropPhase::Claimed, SupplyDropPhase::Waiting})
        CHECK(ChooseBotTrenchRelease(grid, Side::White, units, {}, {trench}, Drop(phase)));
}

TEST_CASE("bot skips a blocked exit instead of repeatedly releasing the same soldier") {
    auto grid = Grid::Initial();
    std::vector<InfantryState> units;
    const auto trench = Garrison(units);
    for (int row = 11; row <= 13; row++)
        for (int col = 4; col <= 6; col++)
            if (!TrenchContainsCell(trench, col, row)) grid.MarkWeapon(col, row);
    CHECK(ValidateTrenchRelease(grid, Side::White, units[0].id, trench.id, units, {trench}) == TrenchReleaseError::Blocked);
    // The middle occupant's diagonal exits also clip the adjacent guns.
    CHECK(ValidateTrenchRelease(grid, Side::White, units[1].id, trench.id, units, {trench}) == TrenchReleaseError::Blocked);
    const auto release = ChooseBotTrenchRelease(grid, Side::White, units, {}, {trench}, {});
    REQUIRE(release);
    CHECK(release->soldier_id == units[2].id);
    CHECK(ValidateTrenchRelease(grid, Side::White, release->soldier_id, trench.id, units, {trench}) == TrenchReleaseError::Ok);
}

TEST_CASE("bot area tactics exclude garrisons, reservations and soldiers climbing out") {
    const auto grid = Grid::Initial();
    std::vector<InfantryState> units;
    const auto trench = Garrison(units);
    const std::vector<WeaponState> guns{MakeWeapon(300, WeaponType::SCannon, Side::Black, 6, 8, 0)};
    CHECK_FALSE(ChooseBotTactic(grid, Side::White, units, guns, {}, kMaxElixirPoints));
    for (auto& unit : units) { unit.trench_id = 0; unit.exiting_trench = true; }
    CHECK_FALSE(ChooseBotTactic(grid, Side::White, units, guns, {}, kMaxElixirPoints));
    for (auto& unit : units) unit.exiting_trench = false;
    units[0].trench_id = trench.id;
    CHECK_FALSE(ChooseBotTactic(grid, Side::White, units, guns, {}, kMaxElixirPoints));
    units = Squad(Side::White, 6, 10);
    for (auto& unit : units) unit.trench_id = trench.id;
    CHECK_FALSE(ChooseBotTactic(grid, Side::White, units, {}, Drop(), kMaxElixirPoints));
    units[0].trench_id = 0; // a nearby mobile ally need not be ordered to an already guarded drop
    CHECK_FALSE(ChooseBotTactic(grid, Side::White, units, {}, Drop(), kMaxElixirPoints));
}
