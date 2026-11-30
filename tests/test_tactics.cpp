#include <algorithm>
#include "doctest/doctest.h"
#include "tt/battle.h"

using namespace tt;

namespace {
InfantryState Trooper(uint32_t id, Side side, Vec2 pos) {
    InfantryState soldier;
    soldier.id = id;
    soldier.side = side;
    soldier.pos = pos;
    return soldier;
}
TacticsState AvailableDrop() {
    TacticsState state;
    state.drop.id = 1;
    state.drop.phase = SupplyDropPhase::Available;
    state.drop.ticks_left = kDropAvailableTicks;
    return state;
}
void TickWithoutAward(TacticsState& state, int count, const std::vector<InfantryState>& infantry = {}) {
    for (int i = 0; i < count; i++) CHECK_FALSE(StepTactics(state, infantry).has_value());
}
}

TEST_CASE("smoke blocks crossing and tangent sight lines symmetrically for both teams") {
    SmokeState smoke;
    smoke.id = 1;
    smoke.pos = {100, 100};
    CHECK_FALSE(HasVisibility({0, 100}, {200, 100}, {smoke}));
    CHECK_FALSE(HasVisibility({200, 100}, {0, 100}, {smoke}));
    smoke.side = Side::Black;
    CHECK_FALSE(HasVisibility({0, 100}, {200, 100}, {smoke}));
    CHECK(HasVisibility({0, 0}, {200, 0}, {smoke}));
    smoke.pos = {100, kSmokeRadius};
    CHECK_FALSE(HasVisibility({0, 0}, {200, 0}, {smoke}));
    smoke.pos.y += 0.1f;
    CHECK(HasVisibility({0, 0}, {200, 0}, {smoke}));
}

TEST_CASE("smoke geometry respects segment endpoints and point blank visibility") {
    SmokeState smoke;
    smoke.pos = {100, 100};
    CHECK_FALSE(HasVisibility({100, 100}, {300, 100}, {smoke}));
    CHECK_FALSE(HasVisibility({300, 100}, {100, 100}, {smoke}));
    CHECK(HasVisibility({100, 100}, {100 + kSmokeCloseRange, 100}, {smoke}));
    CHECK_FALSE(HasVisibility({100, 100}, {101 + kSmokeCloseRange, 100}, {smoke}));
    CHECK(HasVisibility({100, 100}, {100, 100}, {smoke}));
    smoke.pos = {300, 100};
    CHECK(HasVisibility({0, 100}, {200, 100}, {smoke}));
    smoke.pos = {100, 100};
    smoke.ticks_left = 0;
    CHECK(HasVisibility({0, 100}, {200, 100}, {smoke}));
}

TEST_CASE("tactic validation rejects malformed coordinates and requires nearby living friendly troops") {
    const Grid grid = Grid::Initial();
    const Vec2 center = CellCenter(6, 10);
    auto friendly = Trooper(1, Side::White, center);
    auto enemy = Trooper(2, Side::Black, center);
    CHECK(ValidateTactic(grid, Side::White, (TacticType)255, 6, 10, {}) == TacticError::BadType);
    CHECK(ValidateTactic(grid, Side::White, TacticType::Smoke, -1, 10, {}) == TacticError::OutOfBounds);
    CHECK(ValidateTactic(grid, Side::White, TacticType::Smoke, kCols, 10, {}) == TacticError::OutOfBounds);
    CHECK(ValidateTactic(grid, Side::White, TacticType::Smoke, 6, 10, {}) == TacticError::Ok);
    for (TacticType type : {TacticType::Assault, TacticType::Hold, TacticType::Rally}) {
        CHECK(ValidateTactic(grid, Side::White, type, 6, 10, {}) == TacticError::NoTroops);
        CHECK(ValidateTactic(grid, Side::White, type, 6, 10, {enemy}) == TacticError::NoTroops);
        CHECK(ValidateTactic(grid, Side::White, type, 6, 10, {friendly}) == TacticError::Ok);
    }
    friendly.health = 0;
    CHECK(ValidateTactic(grid, Side::White, TacticType::Hold, 6, 10, {friendly}) == TacticError::NoTroops);
}

TEST_CASE("rally has a wider command radius and excludes buildings without restricting ground ownership") {
    Grid grid = Grid::Initial();
    const Vec2 center = CellCenter(6, 10);
    auto soldier = Trooper(1, Side::White, {center.x + 150, center.y});
    CHECK(ValidateTactic(grid, Side::White, TacticType::Hold, 6, 10, {soldier}) == TacticError::NoTroops);
    CHECK(ValidateTactic(grid, Side::White, TacticType::Rally, 6, 10, {soldier}) == TacticError::Ok);
    soldier.pos = {center.x + kOrderRadius, center.y};
    CHECK(ValidateTactic(grid, Side::White, TacticType::Assault, 6, 10, {soldier}) == TacticError::Ok);
    grid.MarkWeapon(6, 10);
    CHECK(ValidateTactic(grid, Side::White, TacticType::Rally, 6, 10, {soldier}) == TacticError::Blocked);
    CHECK(ValidateTactic(grid, Side::White, TacticType::Hold, 6, 10, {soldier}) == TacticError::Ok);
    grid.RemoveWeapon(6, 18); // HQ geometry is protected even if occupancy is absent
    CHECK(ValidateRallyPoint(grid, 6, 18) == PlaceError::Occupied);
    CHECK(ValidateRallyPoint(grid, -1, 10) == PlaceError::OutOfBounds);
}

TEST_CASE("area orders leave entrenched and exiting soldiers to their individual release commands") {
    const Grid grid = Grid::Initial();
    const Vec2 center = CellCenter(6, 10);
    auto soldier = Trooper(1, Side::White, center);
    soldier.trench_id = 40;
    for (TacticType type : {TacticType::Assault, TacticType::Hold, TacticType::Rally})
        CHECK(ValidateTactic(grid, Side::White, type, 6, 10, {soldier}) == TacticError::NoTroops);
    CHECK(ValidateTactic(grid, Side::White, TacticType::Smoke, 6, 10, {soldier}) == TacticError::Ok);
    const auto free_soldier = Trooper(2, Side::White, center);
    CHECK(ValidateTactic(grid, Side::White, TacticType::Assault, 6, 10, {soldier, free_soldier}) == TacticError::Ok);
    soldier.trench_id = 0;
    soldier.exiting_trench = true;
    for (TacticType type : {TacticType::Assault, TacticType::Hold, TacticType::Rally})
        CHECK(ValidateTactic(grid, Side::White, type, 6, 10, {soldier}) == TacticError::NoTroops);
}

TEST_CASE("battle synchronization detects dismissed trenches and physical exit state") {
    const Grid grid = Grid::Initial();
    const auto bases = MakeHeadquarters();
    const auto original = Trooper(1, Side::White, CellCenter(3, 16));
    const uint32_t initial = BattleChecksum(grid, {}, bases, {original});
    auto soldier = original;
    soldier.dismissed_trench_id = 40;
    CHECK(BattleChecksum(grid, {}, bases, {soldier}) != initial);
    soldier = original;
    soldier.exiting_trench = true;
    CHECK(BattleChecksum(grid, {}, bases, {soldier}) != initial);
    soldier = original;
    soldier.trench_exit_pos = CellCenter(3, 15);
    CHECK(BattleChecksum(grid, {}, bases, {soldier}) != initial);
}

TEST_CASE("tactical cooldowns expire independently and old smoke is removed") {
    TacticsState state;
    state.cooldowns[0][0] = 1;
    state.cooldowns[1][0] = 3;
    SmokeState first, second, expired;
    first.id = 1; first.ticks_left = 1;
    second.id = 2; second.ticks_left = 3;
    expired.id = 3; expired.ticks_left = 0;
    state.smokes = {first, second, expired};
    TickWithoutAward(state, 1);
    CHECK(state.cooldowns[0][0] == 0);
    CHECK(state.cooldowns[1][0] == 2);
    REQUIRE(state.smokes.size() == 1);
    CHECK(state.smokes[0].id == 2);
    CHECK(state.smokes[0].ticks_left == 2);
    TickWithoutAward(state, 2);
    CHECK(state.smokes.empty());
    CHECK(state.cooldowns[0][0] == 0);
    CHECK(state.cooldowns[1][0] == 0);
}

TEST_CASE("supply drops announce arrival then expire and rotate their battlefield position") {
    TacticsState state;
    TickWithoutAward(state, kDropFirstDelay - 1);
    CHECK(state.drop.phase == SupplyDropPhase::Waiting);
    CHECK(state.drop.ticks_left == 1);
    TickWithoutAward(state, 1);
    CHECK(state.drop.phase == SupplyDropPhase::Incoming);
    CHECK(state.drop.id == 1);
    CHECK(state.drop.pos.x == 260);
    CHECK(state.drop.pos.y == 400);
    TickWithoutAward(state, kDropIncomingTicks - 1);
    CHECK(state.drop.phase == SupplyDropPhase::Incoming);
    TickWithoutAward(state, 1);
    CHECK(state.drop.phase == SupplyDropPhase::Available);
    CHECK(state.drop.ticks_left == kDropAvailableTicks);
    TickWithoutAward(state, kDropAvailableTicks);
    CHECK(state.drop.phase == SupplyDropPhase::Waiting);
    CHECK(state.drop.ticks_left == kDropIntervalTicks);
    TickWithoutAward(state, kDropIntervalTicks);
    CHECK(state.drop.id == 2);
    CHECK(state.drop.pos.x == 140);
    TickWithoutAward(state, kDropIncomingTicks + kDropAvailableTicks + kDropIntervalTicks);
    CHECK(state.drop.id == 3);
    CHECK(state.drop.pos.x == 380);
}

TEST_CASE("a supply crate awards exactly once after three seconds of uncontested infantry presence") {
    for (Side side : {Side::White, Side::Black}) {
        TacticsState state = AvailableDrop();
        const auto soldier = Trooper(1, side, state.drop.pos);
        TickWithoutAward(state, kDropCaptureTicks - 1, {soldier});
        CHECK(state.drop.capture_ticks == kDropCaptureTicks - 1);
        const auto award = StepTactics(state, {soldier});
        REQUIRE(award.has_value());
        CHECK(*award == side);
        CHECK(state.drop.phase == SupplyDropPhase::Claimed);
        CHECK(state.drop.claimant == ControlFor(side));
        CHECK(state.drop.capture_ticks == kDropCaptureTicks);
        CHECK(state.drop.ticks_left == kDropClaimedTicks);
        TickWithoutAward(state, kDropClaimedTicks, {soldier});
        CHECK(state.drop.phase == SupplyDropPhase::Waiting);
        CHECK(state.drop.claimant == ControlOwner::Neutral);
        CHECK(state.drop.capture_ticks == 0);
    }
}

TEST_CASE("supply capture freezes when contested and resets when abandoned or taken over") {
    TacticsState state = AvailableDrop();
    const auto white = Trooper(1, Side::White, state.drop.pos);
    const auto black = Trooper(2, Side::Black, state.drop.pos);
    TickWithoutAward(state, 60, {white});
    TickWithoutAward(state, 60, {white, black});
    CHECK(state.drop.contested);
    CHECK(state.drop.claimant == ControlOwner::White);
    CHECK(state.drop.capture_ticks == 60);
    TickWithoutAward(state, 1, {black});
    CHECK_FALSE(state.drop.contested);
    CHECK(state.drop.claimant == ControlOwner::Black);
    CHECK(state.drop.capture_ticks == 1);
    TickWithoutAward(state, 1);
    CHECK(state.drop.claimant == ControlOwner::Neutral);
    CHECK(state.drop.capture_ticks == 0);
}

TEST_CASE("extra soldiers do not speed supply capture and dead or distant soldiers do not participate") {
    TacticsState single = AvailableDrop(), squad = AvailableDrop();
    auto first = Trooper(1, Side::White, single.drop.pos);
    auto second = Trooper(2, Side::White, single.drop.pos);
    auto third = Trooper(3, Side::White, single.drop.pos);
    TickWithoutAward(single, 90, {first});
    TickWithoutAward(squad, 90, {first, second, third});
    CHECK(single.drop.capture_ticks == squad.drop.capture_ticks);
    CHECK(single.drop.ticks_left == squad.drop.ticks_left);
    first.health = 0;
    second.pos.x += kDropRadius + 0.1f;
    TickWithoutAward(single, 1, {first, second});
    CHECK(single.drop.capture_ticks == 0);
    CHECK(single.drop.claimant == ControlOwner::Neutral);
}

TEST_CASE("supply claim can finish on the final available tick but contested crates expire") {
    TacticsState claimed = AvailableDrop();
    claimed.drop.ticks_left = 1;
    claimed.drop.capture_ticks = kDropCaptureTicks - 1;
    claimed.drop.claimant = ControlOwner::White;
    const auto white = Trooper(1, Side::White, claimed.drop.pos);
    const auto black = Trooper(2, Side::Black, claimed.drop.pos);
    TacticsState contested = claimed;
    CHECK(StepTactics(claimed, {white}) == std::optional<Side>{Side::White});
    CHECK(claimed.drop.phase == SupplyDropPhase::Claimed);
    CHECK_FALSE(StepTactics(contested, {white, black}).has_value());
    CHECK(contested.drop.phase == SupplyDropPhase::Waiting);
    CHECK_FALSE(contested.drop.contested);
}

TEST_CASE("battle synchronization includes orders smoke cooldowns and supply claim progress") {
    const Grid grid = Grid::Initial();
    const auto bases = MakeHeadquarters();
    InfantryState soldier = Trooper(1, Side::White, CellCenter(3, 16));
    TacticsState state;
    const uint32_t initial = BattleChecksum(grid, {}, bases, {soldier}, {}, state);
    soldier.order = InfantryOrder::Hold;
    soldier.order_ticks = 20;
    soldier.order_pos = soldier.pos;
    CHECK(BattleChecksum(grid, {}, bases, {soldier}, {}, state) != initial);
    soldier = Trooper(1, Side::White, CellCenter(3, 16));
    state.cooldowns[1][(int)TacticType::Smoke] = 1;
    CHECK(BattleChecksum(grid, {}, bases, {soldier}, {}, state) != initial);
    state = TacticsState{};
    state.smokes.push_back(SmokeState{1, Side::Black, {260, 400}, kSmokeTicks});
    CHECK(BattleChecksum(grid, {}, bases, {soldier}, {}, state) != initial);
    state = TacticsState{};
    state.drop.capture_ticks = 1;
    state.drop.claimant = ControlOwner::White;
    CHECK(BattleChecksum(grid, {}, bases, {soldier}, {}, state) != initial);
}
