#include <algorithm>
#include <cmath>
#include <vector>
#include "doctest/doctest.h"
#include "tt/match.h"

using namespace tt;

namespace {
MatchConfig TacticalConfig(ElixirPoints supplies = kMaxElixirPoints, uint32_t setup = 0) {
    MatchConfig config;
    config.seed = 19;
    config.countdown_ticks = setup;
    config.duration_ticks = 6000;
    config.start_elixir = supplies;
    return config;
}
std::vector<Event> StepBattle(Match& match, int ticks = 1) {
    std::vector<Event> events;
    for (int i = 0; i < ticks; i++) match.Step(events);
    return events;
}
template <typename T> std::vector<T> TacticalEvents(const std::vector<Event>& events) {
    std::vector<T> result;
    for (const auto& event : events)
        if (const auto* value = std::get_if<T>(&event)) result.push_back(*value);
    return result;
}
// Stage an already advanced unit without adding test-only production APIs.
void AddUnit(Match& match, uint32_t id, Side side, Vec2 pos, bool hold = false) {
    InfantryState unit;
    unit.id = id;
    unit.side = side;
    unit.pos = pos;
    if (hold) { unit.order = InfantryOrder::Hold; unit.order_ticks = 3000; unit.order_pos = pos; }
    const_cast<std::vector<InfantryState>&>(match.infantry()).push_back(unit);
}
void AddGun(Match& match, uint32_t id, Side side, int col, int row) {
    const_cast<Grid&>(match.grid()).MarkWeapon(col, row);
    const_cast<std::vector<WeaponState>&>(match.weapons()).push_back(
        MakeWeapon(id, WeaponType::SCannon, side, col, row, match.tick()));
}
void AddCoveredUnit(Match& match, Side side) {
    TrenchState trench;
    trench.id = 3001;
    trench.builder_side = side;
    trench.col = 6;
    trench.row = 12;
    trench.dig_ticks = kTrenchBuildTicks;
    trench.slots[1] = 1001;
    const_cast<std::vector<TrenchState>&>(match.trenches()).push_back(trench);
    auto& grid = const_cast<Grid&>(match.grid());
    for (int col = 5; col <= 7; col++) grid.at(col, 12).control = ControlFor(side);
    AddUnit(match, 1001, side, TrenchSlots(trench)[1]);
    auto& unit = const_cast<std::vector<InfantryState>&>(match.infantry()).back();
    unit.trench_id = trench.id;
    unit.trench_slot = 1;
}
TacticError Use(Match& match, Side side, TacticType type, int col, int row, uint32_t id = 7) {
    match.SubmitTactic(side, id, type, (uint8_t)col, (uint8_t)row);
    const auto results = TacticalEvents<EvTacticResult>(StepBattle(match));
    REQUIRE(results.size() == 1);
    CHECK(results[0].to == side);
    CHECK(results[0].req_id == id);
    return results[0].err;
}
}

TEST_CASE("tactics reject setup and malformed requests without consuming supplies") {
    Match setup(TacticalConfig(ElixirToPoints(5), 120));
    CHECK(Use(setup, Side::White, TacticType::Smoke, 6, 10) == TacticError::NotRunning);
    CHECK(setup.tactics().smokes.empty());
    CHECK(setup.elixir(Side::White) == ElixirToPoints(5));
    CHECK(setup.setup_elixir(Side::White) == ElixirToPoints(6));
    Match combat(TacticalConfig(ElixirToPoints(5)));
    CHECK(Use(combat, Side::White, TacticType::Smoke, kCols, 10) == TacticError::OutOfBounds);
    CHECK(Use(combat, Side::White, TacticType::Count, 6, 10) == TacticError::BadType);
    CHECK(combat.elixir(Side::White) == ElixirToPoints(5) + 2);
    CHECK(combat.tactics().smokes.empty());
    for (uint16_t cooldown : combat.tactics().cooldowns[0]) CHECK(cooldown == 0);
}

TEST_CASE("area orders require friendly troops and reject blocked rally destinations atomically") {
    Match match(TacticalConfig(ElixirToPoints(5)));
    AddUnit(match, 1001, Side::Black, CellCenter(6, 12), true);
    CHECK(Use(match, Side::White, TacticType::Hold, 6, 12) == TacticError::NoTroops);
    AddUnit(match, 1002, Side::White, CellCenter(6, 16), true);
    CHECK(Use(match, Side::White, TacticType::Rally, 6, 18) == TacticError::Blocked);
    CHECK(match.infantry()[0].order == InfantryOrder::Hold);
    CHECK(match.infantry()[1].order == InfantryOrder::Hold);
    CHECK(match.elixir(Side::White) == ElixirToPoints(5) + 2);
}

TEST_CASE("accepted tactics spend once without replacing cards and acknowledge their request") {
    Match match(TacticalConfig(ElixirToPoints(5)));
    const Hand hand = match.hand(Side::White);
    match.SubmitTactic(Side::White, 99, TacticType::Smoke, 6, 10);
    const auto events = StepBattle(match);
    const auto used = TacticalEvents<EvTacticUsed>(events);
    const auto result = TacticalEvents<EvTacticResult>(events);
    REQUIRE(used.size() == 1);
    REQUIRE(result.size() == 1);
    CHECK(used[0].req_id == 99);
    CHECK(used[0].side == Side::White);
    CHECK(used[0].type == TacticType::Smoke);
    CHECK(result[0].err == TacticError::Ok);
    CHECK(result[0].req_id == 99);
    CHECK(match.elixir(Side::White) == ElixirToPoints(3) + 1);
    CHECK(match.hand(Side::White) == hand);
    CHECK(TacticalEvents<EvHandSlot>(events).empty());
    REQUIRE(match.tactics().smokes.size() == 1);
    CHECK(match.tactics().smokes[0].pos.x == CellCenter(6, 10).x);
    CHECK(match.tactics().smokes[0].pos.y == CellCenter(6, 10).y);
}

TEST_CASE("queued duplicate tactics respect cooldown and failed tactics do not charge") {
    Match match(TacticalConfig(ElixirToPoints(5)));
    match.SubmitTactic(Side::White, 1, TacticType::Smoke, 6, 10);
    match.SubmitTactic(Side::White, 2, TacticType::Smoke, 3, 10);
    const auto events = StepBattle(match);
    const auto results = TacticalEvents<EvTacticResult>(events);
    REQUIRE(results.size() == 2);
    CHECK(results[0].err == TacticError::Ok);
    CHECK(results[1].err == TacticError::Cooldown);
    CHECK(TacticalEvents<EvTacticUsed>(events).size() == 1);
    CHECK(match.tactics().smokes.size() == 1);
    CHECK(match.elixir(Side::White) == ElixirToPoints(3) + 1);
    Match broke(TacticalConfig(0));
    CHECK(Use(broke, Side::White, TacticType::Smoke, 6, 10) == TacticError::NotEnoughSupplies);
    CHECK(broke.elixir(Side::White) == 1);
    CHECK(broke.tactics().smokes.empty());
    CHECK(broke.tactics().cooldowns[0][(int)TacticType::Smoke] == 0);
}

TEST_CASE("tactics and card deployment use separate request flows and share a single supply balance") {
    Match match(TacticalConfig(ElixirToPoints(5)));
    match.SubmitTactic(Side::White, 1, TacticType::Smoke, 6, 10);
    match.SubmitPlace(Side::White, 2, 2, 3, 16, WeaponType::Infantry);
    const auto events = StepBattle(match);
    REQUIRE(TacticalEvents<EvTacticResult>(events).size() == 1);
    REQUIRE(TacticalEvents<EvPlaceResult>(events).size() == 1);
    CHECK(TacticalEvents<EvTacticResult>(events)[0].err == TacticError::Ok);
    CHECK(TacticalEvents<EvPlaceResult>(events)[0].err == PlaceError::Ok);
    CHECK(match.infantry().size() == kSquadSize);
    CHECK(match.tactics().smokes.size() == 1);
    CHECK(match.elixir(Side::White) == 1);
}

TEST_CASE("tactic cooldowns are independent between types and players") {
    Match match(TacticalConfig());
    AddUnit(match, 1001, Side::White, CellCenter(3, 12), true);
    AddUnit(match, 1002, Side::Black, CellCenter(9, 7), true);
    match.SubmitTactic(Side::White, 1, TacticType::Hold, 3, 12);
    match.SubmitTactic(Side::White, 2, TacticType::Rally, 3, 11);
    match.SubmitTactic(Side::Black, 3, TacticType::Hold, 9, 7);
    const auto results = TacticalEvents<EvTacticResult>(StepBattle(match));
    REQUIRE(results.size() == 3);
    for (const auto& result : results) CHECK(result.err == TacticError::Ok);
    CHECK(match.infantry()[0].order == InfantryOrder::Rally);
    CHECK(match.infantry()[1].order == InfantryOrder::Hold);
    CHECK(match.elixir(Side::White) == ElixirToPoints(8));
    CHECK(match.elixir(Side::Black) == ElixirToPoints(9));
}

TEST_CASE("smoke blocks rifles for both teams until it expires") {
    Match match(TacticalConfig());
    AddUnit(match, 1001, Side::White, CellCenter(6, 12), true);
    AddUnit(match, 1002, Side::Black, CellCenter(6, 10), true);
    REQUIRE(Use(match, Side::White, TacticType::Smoke, 6, 11) == TacticError::Ok);
    const auto events = StepBattle(match, 30);
    REQUIRE(match.infantry().size() == 2);
    for (const auto& unit : match.infantry()) CHECK(unit.health == kInfantryMaxHealth);
    for (const auto& effect : TacticalEvents<EvCombatFx>(events)) CHECK(effect.kind != CombatFxKind::Rifle);
    StepBattle(match, kSmokeTicks);
    CHECK(match.tactics().smokes.empty());
    REQUIRE(match.infantry().size() == 2);
    for (const auto& unit : match.infantry()) CHECK(unit.health < kInfantryMaxHealth);
}

TEST_CASE("smoke still permits point-blank rifle combat") {
    Match match(TacticalConfig());
    AddUnit(match, 1001, Side::White, {260, 500}, true);
    AddUnit(match, 1002, Side::Black, {260, 480}, true);
    match.SubmitTactic(Side::White, 1, TacticType::Smoke, 6, 12);
    const auto events = StepBattle(match);
    REQUIRE(match.infantry().size() == 2);
    for (const auto& unit : match.infantry()) CHECK(unit.health == kInfantryMaxHealth - kInfantryDamage);
    int shots = 0;
    for (const auto& effect : TacticalEvents<EvCombatFx>(events)) shots += effect.kind == CombatFxKind::Rifle;
    CHECK(shots == 2);
}

TEST_CASE("smoke interrupts an active SCannon target without changing its owner") {
    Match match(TacticalConfig());
    AddGun(match, 3001, Side::White, 3, 13);
    AddUnit(match, 1001, Side::Black, CellCenter(3, 10), true);
    const auto opening = StepBattle(match);
    REQUIRE(TacticalEvents<EvProjSpawned>(opening).size() == 1);
    const_cast<std::vector<ProjectileState>&>(match.projectiles()).clear();
    REQUIRE(Use(match, Side::Black, TacticType::Smoke, 3, 11) == TacticError::Ok);
    const auto covered = StepBattle(match, 60);
    CHECK(TacticalEvents<EvProjSpawned>(covered).empty());
    REQUIRE(match.weapons().size() == 1);
    CHECK_FALSE(match.weapons()[0].active);
    CHECK(match.weapons()[0].side == Side::White);
    CHECK(match.infantry()[0].health == kInfantryMaxHealth);
}

TEST_CASE("shells already in flight cross smoke and still defeat infantry") {
    Match match(TacticalConfig());
    AddUnit(match, 1001, Side::White, {260, 500}, true);
    const_cast<std::vector<InfantryState>&>(match.infantry())[0].health = kProjectileDamage;
    const_cast<std::vector<ProjectileState>&>(match.projectiles()).push_back(
        {4001, 3001, Side::Black, {260, 480}, {0, 800}, 0, kProjectileDamage, 0});
    match.SubmitTactic(Side::White, 1, TacticType::Smoke, 6, 12);
    const auto events = StepBattle(match, 2);
    CHECK(match.infantry().empty());
    CHECK(match.projectiles().empty());
    bool impact = false;
    for (const auto& effect : TacticalEvents<EvCombatFx>(events)) {
        impact |= effect.kind == CombatFxKind::ShellImpact;
    }
    CHECK(impact);
    CHECK_FALSE(match.tactics().smokes.empty());
}

TEST_CASE("Assault accelerates selected troops and keeps unselected allies on their existing orders") {
    Match normal(TacticalConfig()), assault(TacticalConfig());
    AddUnit(normal, 1001, Side::White, CellCenter(3, 12));
    AddUnit(assault, 1001, Side::White, CellCenter(3, 12));
    AddUnit(assault, 1002, Side::White, CellCenter(11, 12), true);
    const float start = assault.infantry()[0].pos.y;
    REQUIRE(Use(assault, Side::White, TacticType::Assault, 3, 12) == TacticError::Ok);
    StepBattle(normal);
    StepBattle(normal, 29);
    StepBattle(assault, 29);
    const float normal_distance = start - normal.infantry()[0].pos.y;
    const float assault_distance = start - assault.infantry()[0].pos.y;
    CHECK(normal_distance > 0);
    CHECK(assault_distance == doctest::Approx(normal_distance * kAssaultSpeedMultiplier).epsilon(0.001));
    CHECK(assault.infantry()[0].order == InfantryOrder::Assault);
    CHECK(assault.infantry()[1].order == InfantryOrder::Hold);
    CHECK(assault.infantry()[1].pos.y == CellCenter(11, 12).y);
}

TEST_CASE("Assault uses a 24-tick rifle cadence while active") {
    Match match(TacticalConfig());
    AddUnit(match, 1001, Side::White, {260, 500});
    AddUnit(match, 1002, Side::Black, {260, 420}, true);
    const_cast<std::vector<InfantryState>&>(match.infantry())[1].cooldown = 1000;
    match.SubmitTactic(Side::White, 1, TacticType::Assault, 6, 12);
    std::vector<uint32_t> shot_ticks;
    for (int i = 0; i < 50; i++) {
        const uint32_t tick = match.tick();
        for (const auto& effect : TacticalEvents<EvCombatFx>(StepBattle(match)))
            if (effect.kind == CombatFxKind::Rifle && effect.side == Side::White) shot_ticks.push_back(tick);
    }
    REQUIRE(shot_ticks.size() == 3);
    CHECK(shot_ticks[1] - shot_ticks[0] == kAssaultAttackTicks);
    CHECK(shot_ticks[2] - shot_ticks[1] == kAssaultAttackTicks);
    REQUIRE(match.infantry().size() == 2);
    CHECK(match.infantry()[1].health == kInfantryMaxHealth - 3 * kInfantryDamage);
}

TEST_CASE("Hold prevents advancing and expires back to the normal march") {
    Match match(TacticalConfig());
    const Vec2 start = CellCenter(3, 12);
    AddUnit(match, 1001, Side::White, start);
    REQUIRE(Use(match, Side::White, TacticType::Hold, 3, 12) == TacticError::Ok);
    StepBattle(match, 30);
    REQUIRE(match.infantry().size() == 1);
    CHECK(match.infantry()[0].pos.x == start.x);
    CHECK(match.infantry()[0].pos.y == start.y);
    CHECK(match.infantry()[0].order == InfantryOrder::Hold);
    StepBattle(match, TacticDuration(TacticType::Hold));
    CHECK(match.infantry()[0].order == InfantryOrder::Advance);
    CHECK(match.infantry()[0].pos.y < start.y);
}

TEST_CASE("orders affect only living friendly troops inside the selected area") {
    Match match(TacticalConfig());
    AddUnit(match, 1001, Side::White, CellCenter(3, 12));
    AddUnit(match, 1002, Side::White, CellCenter(11, 12));
    AddUnit(match, 1003, Side::Black, CellCenter(3, 11));
    REQUIRE(Use(match, Side::White, TacticType::Hold, 3, 12) == TacticError::Ok);
    REQUIRE(match.infantry().size() == 3);
    CHECK(match.infantry()[0].order == InfantryOrder::Hold);
    CHECK(match.infantry()[1].order == InfantryOrder::Advance);
    CHECK(match.infantry()[2].order == InfantryOrder::Advance);
}

TEST_CASE("area orders cannot pull a trench garrison out and do not charge for an empty selection") {
    for (Side side : {Side::White, Side::Black}) {
        for (TacticType tactic : {TacticType::Assault, TacticType::Hold, TacticType::Rally}) {
            Match match(TacticalConfig());
            AddCoveredUnit(match, side);
            const Vec2 start = match.infantry()[0].pos;
            REQUIRE(IsInTrench(match.infantry()[0], match.trenches()));
            CHECK(Use(match, side, tactic, 6, 12) == TacticError::NoTroops);
            CHECK(match.infantry()[0].trench_id == 3001);
            CHECK(match.trenches()[0].slots[1] == 1001);
            CHECK(match.infantry()[0].pos.x == start.x);
            CHECK(match.infantry()[0].pos.y == start.y);
            CHECK(match.elixir(side) == kMaxElixirPoints);
            CHECK(match.tactics().cooldowns[(int)side][(int)tactic] == 0);
        }
    }
}

TEST_CASE("Rally moves a squad to separated destinations and holds after arrival") {
    Match match(TacticalConfig());
    for (int i = 0; i < kSquadSize; i++)
        AddUnit(match, 1001 + i, Side::White, {220.0f + i * 20, 580.0f});
    REQUIRE(Use(match, Side::White, TacticType::Rally, 6, 12) == TacticError::Ok);
    std::vector<Vec2> destinations;
    for (const auto& unit : match.infantry()) {
        CHECK(unit.order == InfantryOrder::Rally);
        destinations.push_back(unit.order_pos);
    }
    for (int i = 0; i < kSquadSize; i++)
        for (int j = 0; j < i; j++)
            CHECK(std::hypot(destinations[i].x - destinations[j].x, destinations[i].y - destinations[j].y) >= 2 * kInfantryRadius);
    StepBattle(match, 240);
    REQUIRE(match.infantry().size() == kSquadSize);
    std::vector<Vec2> settled;
    for (size_t i = 0; i < match.infantry().size(); i++) {
        const auto& unit = match.infantry()[i];
        CHECK(std::hypot(unit.pos.x - destinations[i].x, unit.pos.y - destinations[i].y) <= 8.1f);
        settled.push_back(unit.pos);
    }
    StepBattle(match, 30);
    for (size_t i = 0; i < match.infantry().size(); i++) {
        CHECK(match.infantry()[i].pos.x == doctest::Approx(settled[i].x));
        CHECK(match.infantry()[i].pos.y == doctest::Approx(settled[i].y));
    }
}

TEST_CASE("Rally for free infantry expires back to advancing") {
    Match match(TacticalConfig());
    AddUnit(match, 1001, Side::White, CellCenter(6, 12));
    REQUIRE(Use(match, Side::White, TacticType::Rally, 8, 12) == TacticError::Ok);
    CHECK(match.infantry()[0].order == InfantryOrder::Rally);
    StepBattle(match, TacticDuration(TacticType::Rally) + 1);
    CHECK(match.infantry()[0].order == InfantryOrder::Advance);
}

TEST_CASE("Assault expires after its six-second duration") {
    Match match(TacticalConfig());
    AddUnit(match, 1001, Side::White, CellCenter(3, 16));
    REQUIRE(Use(match, Side::White, TacticType::Assault, 3, 16) == TacticError::Ok);
    StepBattle(match, TacticDuration(TacticType::Assault) + 1);
    CHECK(match.infantry()[0].order == InfantryOrder::Advance);
    CHECK(match.infantry()[0].order_ticks == 0);
}

TEST_CASE("garrisons hold their cover without needing an area Hold command") {
    Match match(TacticalConfig());
    AddCoveredUnit(match, Side::White);
    CHECK(Use(match, Side::White, TacticType::Hold, 6, 12) == TacticError::NoTroops);
    StepBattle(match, TacticDuration(TacticType::Hold) + 30);
    CHECK(IsInTrench(match.infantry()[0], match.trenches()));
    CHECK(match.trenches()[0].slots[1] == match.infantry()[0].id);
}

TEST_CASE("the first supply drop waits through setup then arrives and awards the infantry claimant once") {
    Match match(TacticalConfig(0, 120));
    StepBattle(match, 120);
    CHECK(match.tactics().drop.phase == SupplyDropPhase::Waiting);
    CHECK(match.tactics().drop.ticks_left == kDropFirstDelay);
    StepBattle(match, kDropFirstDelay);
    CHECK(match.tactics().drop.phase == SupplyDropPhase::Incoming);
    AddUnit(match, 1001, Side::White, match.tactics().drop.pos, true);
    const auto incoming = StepBattle(match, kDropIncomingTicks);
    CHECK(TacticalEvents<EvSuppliesGranted>(incoming).empty());
    CHECK(match.tactics().drop.phase == SupplyDropPhase::Available);
    bool awarded = false;
    for (int tick = 0; tick <= kDropCaptureTicks && !awarded; tick++) {
        const ElixirPoints before = match.elixir(Side::White);
        const uint32_t current = match.tick();
        const auto grants = TacticalEvents<EvSuppliesGranted>(StepBattle(match));
        if (grants.empty()) continue;
        REQUIRE(grants.size() == 1);
        CHECK(grants[0].side == Side::White);
        CHECK(grants[0].amount == ElixirToPoints(kDropSupplies));
        CHECK(match.elixir(Side::White) == before + RegenOnTick(current, match.start_tick(), match.end_tick()) + grants[0].amount);
        CHECK(match.tactics().drop.phase == SupplyDropPhase::Claimed);
        awarded = true;
    }
    CHECK(awarded);
    CHECK(TacticalEvents<EvSuppliesGranted>(StepBattle(match, kDropClaimedTicks)).empty());
}

TEST_CASE("supply drop awards are capped and report the actual credited amount") {
    Match match(TacticalConfig(kMaxElixirPoints - 100));
    auto& drop = const_cast<TacticsState&>(match.tactics()).drop;
    drop.phase = SupplyDropPhase::Available;
    drop.ticks_left = kDropAvailableTicks;
    drop.claimant = ControlOwner::White;
    drop.capture_ticks = kDropCaptureTicks - 1;
    AddUnit(match, 1001, Side::White, drop.pos, true);
    const auto grants = TacticalEvents<EvSuppliesGranted>(StepBattle(match));
    REQUIRE(grants.size() == 1);
    CHECK(grants[0].side == Side::White);
    CHECK(grants[0].amount == 99); // normal regeneration credits one point first
    CHECK(match.elixir(Side::White) == kMaxElixirPoints);
    CHECK(match.tactics().drop.phase == SupplyDropPhase::Claimed);
}

TEST_CASE("contested supply drops do not award supplies or advance capture") {
    Match match(TacticalConfig(0));
    auto& drop = const_cast<TacticsState&>(match.tactics()).drop;
    drop.phase = SupplyDropPhase::Available;
    drop.ticks_left = kDropAvailableTicks;
    drop.claimant = ControlOwner::White;
    drop.capture_ticks = kDropCaptureTicks - 1;
    AddUnit(match, 1001, Side::White, {drop.pos.x - 20, drop.pos.y}, true);
    AddUnit(match, 1002, Side::Black, {drop.pos.x + 20, drop.pos.y}, true);
    for (auto& unit : const_cast<std::vector<InfantryState>&>(match.infantry())) unit.cooldown = 1000;
    const auto events = StepBattle(match, 30);
    CHECK(TacticalEvents<EvSuppliesGranted>(events).empty());
    CHECK(match.tactics().drop.phase == SupplyDropPhase::Available);
    CHECK(match.tactics().drop.contested);
    CHECK(match.tactics().drop.capture_ticks == kDropCaptureTicks - 1);
    CHECK(match.elixir(Side::White) == 30);
    CHECK(match.elixir(Side::Black) == 30);
}

TEST_CASE("tactical movement remains mirrored between player perspectives") {
    Match white(TacticalConfig()), black(TacticalConfig());
    AddUnit(white, 1001, Side::White, CellCenter(3, 12));
    AddUnit(black, 1001, Side::Black, CellCenter(9, 7));
    for (int tick = 0; tick < 400; tick++) {
        for (Match* match : {&white, &black}) {
            const Side side = match == &white ? Side::White : Side::Black;
            auto col = [&](int c) { return (uint8_t)(side == Side::White ? c : kCols - 1 - c); };
            auto row = [&](int r) { return (uint8_t)(side == Side::White ? r : kRows - 1 - r); };
            if (tick == 0) match->SubmitTactic(side, 1, TacticType::Assault, col(3), row(12));
            if (tick == 60) match->SubmitTactic(side, 2, TacticType::Hold, col(3), row(11));
            if (tick == 120) match->SubmitTactic(side, 3, TacticType::Rally, col(4), row(10));
            StepBattle(*match);
        }
        REQUIRE(white.infantry().size() == 1);
        REQUIRE(black.infantry().size() == 1);
        const auto& w = white.infantry()[0];
        const auto& b = black.infantry()[0];
        CHECK(w.pos.x + b.pos.x == doctest::Approx(kBoardW).epsilon(0.0001));
        CHECK(w.pos.y + b.pos.y == doctest::Approx(kBoardH).epsilon(0.0001));
        CHECK(w.order == b.order);
        CHECK(w.order_ticks == b.order_ticks);
        CHECK(white.elixir(Side::White) == black.elixir(Side::Black));
    }
}

TEST_CASE("same tactical inputs yield identical orders smoke drops and complete battle checksums") {
    Match first(TacticalConfig()), second(TacticalConfig());
    for (Match* match : {&first, &second}) AddUnit(*match, 1001, Side::White, CellCenter(3, 16));
    for (int tick = 0; tick < 1000; tick++) {
        for (Match* match : {&first, &second}) {
            const auto pos = match->infantry()[0].pos;
            int col, row;
            REQUIRE(CellAt(pos, col, row));
            if (tick == 0) match->SubmitTactic(Side::White, 1, TacticType::Assault, (uint8_t)col, (uint8_t)row);
            if (tick == 20) match->SubmitTactic(Side::White, 2, TacticType::Smoke, 6, 10);
            if (tick == 250) match->SubmitTactic(Side::White, 3, TacticType::Hold, (uint8_t)col, (uint8_t)row);
            if (tick == 400) match->SubmitTactic(Side::White, 4, TacticType::Rally, (uint8_t)col, (uint8_t)std::max(0, row - 1));
            StepBattle(*match);
        }
        CHECK(first.checksum() == second.checksum());
        CHECK(first.elixir(Side::White) == second.elixir(Side::White));
    }
}

TEST_CASE("destroying artillery publishes a structure destruction effect") {
    Match match(TacticalConfig());
    AddGun(match, 3001, Side::White, 3, 12);
    const_cast<std::vector<WeaponState>&>(match.weapons())[0].health = kProjectileDamage;
    const_cast<std::vector<ProjectileState>&>(match.projectiles()).push_back(
        {4001, 3002, Side::Black, {140, 475}, {0, 800}, 0, kProjectileDamage, 0});
    const auto events = StepBattle(match);
    CHECK(match.weapons().empty());
    CHECK_FALSE(match.grid().at(3, 12).occupied);
    bool impact = false, destroyed = false;
    for (const auto& effect : TacticalEvents<EvCombatFx>(events)) {
        impact |= effect.kind == CombatFxKind::ShellImpact;
        if (effect.kind == CombatFxKind::Destroyed) {
            destroyed = true;
            CHECK(effect.side == Side::White);
            CHECK(effect.to.x == CellCenter(3, 12).x);
            CHECK(effect.to.y == CellCenter(3, 12).y);
        }
    }
    CHECK(impact);
    CHECK(destroyed);
}

TEST_CASE("a tactic becomes usable exactly when its cooldown reaches zero") {
    Match match(TacticalConfig(ElixirToPoints(5)));
    REQUIRE(Use(match, Side::White, TacticType::Smoke, 6, 10) == TacticError::Ok);
    CHECK(match.tactics().cooldowns[0][(int)TacticType::Smoke] == TacticCooldown(TacticType::Smoke));
    StepBattle(match, TacticCooldown(TacticType::Smoke) - 2);
    CHECK(Use(match, Side::White, TacticType::Smoke, 3, 10) == TacticError::Cooldown);
    CHECK(match.tactics().cooldowns[0][(int)TacticType::Smoke] == 1);
    CHECK(Use(match, Side::White, TacticType::Smoke, 3, 10) == TacticError::Ok);
    CHECK(match.tactics().smokes.size() == 1);
}

TEST_CASE("Rally near an arena edge and artillery assigns reachable non-overlapping destinations") {
    for (Side side : {Side::White, Side::Black}) {
        Match match(TacticalConfig());
        auto col = [&](int c) { return side == Side::White ? c : kCols - 1 - c; };
        auto row = [&](int r) { return side == Side::White ? r : kRows - 1 - r; };
        AddGun(match, 3001, side, col(1), row(16));
        uint32_t id = 1001;
        for (Vec2 pos : SquadPositions(side, col(0), row(18))) AddUnit(match, id++, side, pos);
        REQUIRE(Use(match, side, TacticType::Rally, col(0), row(16)) == TacticError::Ok);
        REQUIRE(match.infantry().size() == kSquadSize);
        for (int i = 0; i < kSquadSize; i++) {
            const auto target = match.infantry()[i].order_pos;
            CHECK(target.x >= kInfantryRadius);
            CHECK(target.x <= kBoardW - kInfantryRadius);
            for (int j = 0; j < i; j++) {
                const auto other = match.infantry()[j].order_pos;
                CHECK(std::hypot(target.x - other.x, target.y - other.y) >= 2 * kInfantryRadius);
            }
        }
        StepBattle(match, 300);
        for (int i = 0; i < kSquadSize; i++) {
            const auto& unit = match.infantry()[i];
            CHECK(unit.order == InfantryOrder::Rally);
            CHECK(std::hypot(unit.pos.x - unit.order_pos.x, unit.pos.y - unit.order_pos.y) <= 8.1f);
            for (int j = 0; j < i; j++) {
                const auto other = match.infantry()[j].pos;
                CHECK(std::hypot(unit.pos.x - other.x, unit.pos.y - other.y) >= 2 * kInfantryRadius - 0.1f);
            }
        }
    }
}

TEST_CASE("infantry marches through smoke toward a hidden HQ instead of freezing") {
    for (Side side : {Side::White, Side::Black}) {
        for (bool assault : {false, true}) {
            CAPTURE(side);
            CAPTURE(assault);
            Match match(TacticalConfig());
            const float forward = side == Side::White ? -1.0f : 1.0f;
            const Vec2 start{260, side == Side::White ? 500.0f : 300.0f};
            AddUnit(match, 1001, side, start);
            REQUIRE(Use(match, side, TacticType::Smoke, 6, side == Side::White ? 10 : 9) == TacticError::Ok);
            const Vec2 cloud = match.tactics().smokes[0].pos;
            if (assault)
                REQUIRE(Use(match, side, TacticType::Assault, 6, side == Side::White ? 12 : 7) == TacticError::Ok);
            bool advanced_while_blind = false, entered_cloud = false;
            for (int tick = 0; tick < 300; tick++) {
                const Vec2 before = match.infantry()[0].pos;
                const bool blind = !HasVisibility(before, BaseCenter(Opponent(side)), match.tactics().smokes);
                StepBattle(match);
                REQUIRE(match.infantry().size() == 1);
                const Vec2 after = match.infantry()[0].pos;
                advanced_while_blind |= blind && (after.y - before.y) * forward > 0.001f;
                entered_cloud |= std::hypot(after.x - cloud.x, after.y - cloud.y) < kSmokeRadius;
                CHECK(std::hypot(after.x - BaseCenter(Opponent(side)).x,
                                 after.y - BaseCenter(Opponent(side)).y) >= kBaseRadius + kInfantryRadius - 0.01f);
            }
            CHECK_FALSE(match.tactics().smokes.empty());
            CHECK(advanced_while_blind);
            CHECK(entered_cloud);
            CHECK((match.infantry()[0].pos.y - cloud.y) * forward > kSmokeRadius);
        }
    }
}

TEST_CASE("a hidden HQ has a reachable approach outside its physical footprint") {
    for (Side side : {Side::White, Side::Black}) {
        for (bool assault : {false, true}) {
            CAPTURE(side);
            CAPTURE(assault);
            Match match(TacticalConfig());
            const Vec2 base = BaseCenter(Opponent(side));
            const float forward = side == Side::White ? -1.0f : 1.0f;
            AddUnit(match, 1001, side, {base.x, base.y - 80 * forward});
            REQUIRE(Use(match, side, TacticType::Smoke, 6, side == Side::White ? 1 : 18) == TacticError::Ok);
            if (assault)
                REQUIRE(Use(match, side, TacticType::Assault, 6, side == Side::White ? 3 : 16) == TacticError::Ok);
            for (int tick = 0; tick < 120; tick++) {
                StepBattle(match);
                const Vec2 pos = match.infantry()[0].pos;
                CHECK(std::hypot(pos.x - base.x, pos.y - base.y) >= kBaseRadius + kInfantryRadius - 0.01f);
                CHECK_FALSE(HasVisibility(pos, base, match.tactics().smokes));
            }
            const Vec2 approached = match.infantry()[0].pos;
            CHECK(std::hypot(approached.x - base.x, approached.y - base.y) <= kCell);
            CHECK(match.bases()[(int)Opponent(side)].health == kBaseMaxHealth);
            StepBattle(match, kSmokeTicks + 2);
            CHECK(match.tactics().smokes.empty());
            CHECK(match.bases()[(int)Opponent(side)].health < kBaseMaxHealth);
        }
    }
}
