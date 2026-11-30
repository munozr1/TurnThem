#include <algorithm>
#include <cmath>
#include <vector>
#include "doctest/doctest.h"
#include "tt/match.h"

using namespace tt;

namespace {
MatchConfig GarrisonConfig(ElixirPoints supplies = ElixirToPoints(5), uint32_t setup = 0) {
    MatchConfig config;
    config.countdown_ticks = setup;
    config.duration_ticks = 6000;
    config.start_elixir = supplies;
    return config;
}
std::vector<Event> StepGarrison(Match& match, int ticks = 1) {
    std::vector<Event> events;
    for (int i = 0; i < ticks; i++) match.Step(events);
    return events;
}
template <typename T> std::vector<T> ReleaseEvents(const std::vector<Event>& events) {
    std::vector<T> values;
    for (const auto& event : events) if (const auto* value = std::get_if<T>(&event)) values.push_back(*value);
    return values;
}
float Distance(Vec2 a, Vec2 b) { return std::hypot(a.x - b.x, a.y - b.y); }
// Focused fixtures represent soldiers who have already reached the front.
void AddEarthwork(Match& match, Side side) {
    TrenchState trench;
    trench.id = 3001;
    trench.builder_side = side;
    trench.col = 6;
    trench.row = side == Side::White ? 12 : 7;
    trench.dig_ticks = kTrenchBuildTicks;
    const_cast<std::vector<TrenchState>&>(match.trenches()).push_back(trench);
    auto& grid = const_cast<Grid&>(match.grid());
    for (int col = 5; col <= 7; col++) grid.at(col, trench.row).control = ControlFor(side);
}
void AddTrooper(Match& match, uint32_t id, Side side, Vec2 pos) {
    InfantryState unit;
    unit.id = id;
    unit.side = side;
    unit.pos = pos;
    const_cast<std::vector<InfantryState>&>(match.infantry()).push_back(unit);
}
void Seat(Match& match, Side side, uint8_t slot, uint32_t id) {
    auto& trench = const_cast<std::vector<TrenchState>&>(match.trenches())[0];
    AddTrooper(match, id, side, TrenchSlots(trench)[slot]);
    auto& unit = const_cast<std::vector<InfantryState>&>(match.infantry()).back();
    unit.trench_id = trench.id;
    unit.trench_slot = slot;
    trench.slots[slot] = id;
}
TrenchReleaseError Tap(Match& match, Side side, uint32_t id = 1001, uint32_t trench = 3001, uint32_t req = 9) {
    match.SubmitTrenchRelease(side, req, id, trench);
    const auto results = ReleaseEvents<EvTrenchReleaseResult>(StepGarrison(match));
    REQUIRE(results.size() == 1);
    CHECK(results[0].req_id == req);
    CHECK(results[0].to == side);
    return results[0].err;
}
}

TEST_CASE("nearby troops enter completed trenches without requiring a visible enemy") {
    for (Side side : {Side::White, Side::Black}) {
        for (int offset : {-40, 40}) {
            for (InfantryOrder order : {InfantryOrder::Advance, InfantryOrder::Assault, InfantryOrder::Hold, InfantryOrder::Rally}) {
                CAPTURE(side);
                CAPTURE(offset);
                CAPTURE(order);
                Match match(GarrisonConfig());
                AddEarthwork(match, side);
                const Vec2 slot = TrenchSlots(match.trenches()[0])[1];
                AddTrooper(match, 1001, side, {slot.x, slot.y + offset});
                auto& unit = const_cast<std::vector<InfantryState>&>(match.infantry())[0];
                unit.order = order;
                unit.order_ticks = order == InfantryOrder::Advance ? 0 : 1000;
                unit.order_pos = {slot.x + 140, slot.y + offset};
                StepGarrison(match);
                CHECK(match.infantry()[0].trench_id == 3001);
                CHECK_FALSE(IsInTrench(match.infantry()[0], match.trenches()));
                CHECK(Distance(match.infantry()[0].pos, slot) < 40);
                StepGarrison(match, 120);
                REQUIRE(IsInTrench(match.infantry()[0], match.trenches()));
                const Vec2 settled = match.infantry()[0].pos;
                StepGarrison(match, 600);
                CHECK(IsInTrench(match.infantry()[0], match.trenches()));
                CHECK(match.infantry()[0].pos.x == settled.x);
                CHECK(match.infantry()[0].pos.y == settled.y);
            }
        }
    }
}

TEST_CASE("smoke does not prevent automatic trench entry") {
    Match match(GarrisonConfig());
    AddEarthwork(match, Side::White);
    const Vec2 slot = TrenchSlots(match.trenches()[0])[1];
    AddTrooper(match, 1001, Side::White, {slot.x, slot.y + 40});
    match.SubmitTactic(Side::White, 1, TacticType::Smoke, 6, 12);
    StepGarrison(match, 120);
    CHECK_FALSE(match.tactics().smokes.empty());
    CHECK(IsInTrench(match.infantry()[0], match.trenches()));
}

TEST_CASE("releasing one friendly occupant is free and leaves the other two in place") {
    for (Side side : {Side::White, Side::Black}) {
        Match match(GarrisonConfig(0));
        AddEarthwork(match, side);
        Seat(match, side, 0, 1001);
        Seat(match, side, 1, 1002);
        Seat(match, side, 2, 1003);
        const auto before = match.infantry();
        const Hand hand = match.hand(side);
        match.SubmitTrenchRelease(side, 77, 1002, 3001);
        const auto events = StepGarrison(match);
        const auto result = ReleaseEvents<EvTrenchReleaseResult>(events);
        const auto released = ReleaseEvents<EvTrenchReleased>(events);
        REQUIRE(result.size() == 1);
        CHECK(result[0].err == TrenchReleaseError::Ok);
        CHECK(result[0].req_id == 77);
        REQUIRE(released.size() == 1);
        CHECK(released[0].req_id == 77);
        CHECK(released[0].side == side);
        CHECK(released[0].soldier_id == 1002);
        CHECK(released[0].trench_id == 3001);
        CHECK(match.elixir(side) == 1); // regeneration only; no release cost
        CHECK(match.hand(side) == hand);
        CHECK(ReleaseEvents<EvHandSlot>(events).empty());
        REQUIRE(match.infantry().size() == 3);
        CHECK(match.infantry()[1].trench_id == 0);
        CHECK(match.infantry()[1].exiting_trench);
        CHECK(match.infantry()[1].dismissed_trench_id == 3001);
        const float movement = Distance(before[1].pos, match.infantry()[1].pos);
        CHECK(movement > 0);
        CHECK(movement <= kInfantrySpeed * kDt + 0.01f);
        CHECK(match.trenches()[0].slots[1] == 0);
        for (int i : {0, 2}) {
            CHECK(IsInTrench(match.infantry()[i], match.trenches()));
            CHECK(match.trenches()[0].slots[i] == before[i].id);
            CHECK(match.infantry()[i].pos.x == before[i].pos.x);
            CHECK(match.infantry()[i].pos.y == before[i].pos.y);
        }
    }
}

TEST_CASE("enemy, missing and stale trench taps reject without releasing a friendly occupant") {
    Match match(GarrisonConfig(0));
    AddEarthwork(match, Side::White);
    Seat(match, Side::White, 1, 1001);
    CHECK(Tap(match, Side::Black) == TrenchReleaseError::NotOwnSoldier);
    CHECK(Tap(match, Side::White, 9999) == TrenchReleaseError::NoSoldier);
    CHECK(Tap(match, Side::White, 1001, 3999) == TrenchReleaseError::StaleTrench);
    CHECK(Tap(match, Side::White, 1001, 0) == TrenchReleaseError::StaleTrench);
    CHECK(IsInTrench(match.infantry()[0], match.trenches()));
    CHECK(match.trenches()[0].slots[1] == 1001);
    CHECK(match.elixir(Side::White) == 4);
    CHECK_FALSE(match.infantry()[0].exiting_trench);
}

TEST_CASE("a soldier still approaching cover cannot be released as an occupant") {
    Match match(GarrisonConfig());
    AddEarthwork(match, Side::White);
    Seat(match, Side::White, 1, 1001);
    auto& unit = const_cast<std::vector<InfantryState>&>(match.infantry())[0];
    unit.pos.y += 40;
    CHECK(Tap(match, Side::White) == TrenchReleaseError::NotInTrench);
    CHECK(match.infantry()[0].trench_id == 3001);
    CHECK_FALSE(match.infantry()[0].exiting_trench);
}

TEST_CASE("trench release requests reject during setup") {
    Match match(GarrisonConfig(0, 120));
    AddEarthwork(match, Side::White);
    Seat(match, Side::White, 1, 1001);
    CHECK(Tap(match, Side::White) == TrenchReleaseError::NotRunning);
    CHECK(IsInTrench(match.infantry()[0], match.trenches()));
    CHECK(match.elixir(Side::White) == 0);
}

TEST_CASE("duplicate taps release a soldier only once") {
    Match match(GarrisonConfig());
    AddEarthwork(match, Side::White);
    Seat(match, Side::White, 1, 1001);
    match.SubmitTrenchRelease(Side::White, 1, 1001, 3001);
    match.SubmitTrenchRelease(Side::White, 2, 1001, 3001);
    const auto events = StepGarrison(match);
    const auto results = ReleaseEvents<EvTrenchReleaseResult>(events);
    REQUIRE(results.size() == 2);
    CHECK(results[0].err == TrenchReleaseError::Ok);
    CHECK(results[1].err == TrenchReleaseError::StaleTrench);
    CHECK(ReleaseEvents<EvTrenchReleased>(events).size() == 1);
}

TEST_CASE("an entirely blocked trench exit keeps the occupant in its slot") {
    Match match(GarrisonConfig());
    AddEarthwork(match, Side::White);
    Seat(match, Side::White, 1, 1001);
    auto& grid = const_cast<Grid&>(match.grid());
    for (int row : {11, 13})
        for (int col = 5; col <= 7; col++) grid.MarkWeapon(col, row);
    CHECK(Tap(match, Side::White) == TrenchReleaseError::Blocked);
    CHECK(IsInTrench(match.infantry()[0], match.trenches()));
    CHECK(match.trenches()[0].slots[1] == 1001);
    CHECK_FALSE(match.infantry()[0].exiting_trench);
}

TEST_CASE("a released soldier physically exits before fighting and does not reenter while nearby") {
    for (Side side : {Side::White, Side::Black}) {
        Match match(GarrisonConfig());
        AddEarthwork(match, side);
        Seat(match, side, 1, 1001);
        const Vec2 start = match.infantry()[0].pos;
        const float forward = side == Side::White ? -1.0f : 1.0f;
        AddTrooper(match, 2001, Opponent(side), {start.x, start.y + 80 * forward});
        auto& enemy = const_cast<std::vector<InfantryState>&>(match.infantry())[1];
        enemy.order = InfantryOrder::Hold;
        enemy.order_ticks = 3000;
        enemy.order_pos = enemy.pos;
        enemy.cooldown = 3000;
        REQUIRE(Tap(match, side) == TrenchReleaseError::Ok);
        bool completed_exit = false;
        for (int tick = 0; tick < 250; tick++) {
            const Vec2 before = match.infantry()[0].pos;
            StepGarrison(match);
            REQUIRE(match.infantry().size() == 2);
            const auto& unit = match.infantry()[0];
            CHECK(unit.trench_id == 0);
            CHECK(unit.dismissed_trench_id == 3001);
            CHECK(Distance(before, unit.pos) <= kInfantrySpeed * kDt + 0.01f);
            if (unit.exiting_trench) {
                CHECK(unit.phase == InfantryPhase::Advancing);
                CHECK(match.infantry()[1].health == kInfantryMaxHealth);
            } else {
                completed_exit = true;
                CHECK(Distance(unit.pos, start) >= kCell - 3.1f);
            }
        }
        CHECK(completed_exit);
        CHECK(match.infantry()[1].health < kInfantryMaxHealth);
    }
}

TEST_CASE("dismissal clears only after a released soldier marches out of the trench vicinity") {
    Match match(GarrisonConfig());
    AddEarthwork(match, Side::White);
    Seat(match, Side::White, 1, 1001);
    REQUIRE(Tap(match, Side::White) == TrenchReleaseError::Ok);
    bool cleared = false;
    for (int tick = 0; tick < 300; tick++) {
        const bool previously_dismissed = match.infantry()[0].dismissed_trench_id != 0;
        StepGarrison(match);
        const auto& unit = match.infantry()[0];
        CHECK(unit.trench_id == 0);
        if (previously_dismissed && unit.dismissed_trench_id == 0) {
            for (Vec2 slot : TrenchSlots(match.trenches()[0]))
                CHECK(Distance(unit.pos, slot) > kTrenchSeekRange);
            cleared = true;
        }
    }
    CHECK(cleared);
    CHECK_FALSE(match.infantry()[0].exiting_trench);
    CHECK(match.infantry()[0].dismissed_trench_id == 0);
}

TEST_CASE("trench exit movement mirrors between players") {
    Match white(GarrisonConfig()), black(GarrisonConfig());
    AddEarthwork(white, Side::White);
    AddEarthwork(black, Side::Black);
    Seat(white, Side::White, 1, 1001);
    Seat(black, Side::Black, 1, 1001);
    REQUIRE(Tap(white, Side::White) == TrenchReleaseError::Ok);
    REQUIRE(Tap(black, Side::Black) == TrenchReleaseError::Ok);
    for (int tick = 0; tick < 240; tick++) {
        StepGarrison(white);
        StepGarrison(black);
        const auto& w = white.infantry()[0];
        const auto& b = black.infantry()[0];
        CHECK(w.pos.x + b.pos.x == doctest::Approx(kBoardW).epsilon(0.0001));
        CHECK(w.pos.y + b.pos.y == doctest::Approx(kBoardH).epsilon(0.0001));
        CHECK(w.exiting_trench == b.exiting_trench);
        CHECK(w.dismissed_trench_id == b.dismissed_trench_id);
        CHECK(w.trench_id == 0);
        CHECK(b.trench_id == 0);
    }
}

TEST_CASE("mixed area orders affect free troops while leaving garrisons and reservations alone") {
    for (TacticType tactic : {TacticType::Assault, TacticType::Hold, TacticType::Rally}) {
        Match match(GarrisonConfig());
        AddEarthwork(match, Side::White);
        Seat(match, Side::White, 1, 1001);
        Seat(match, Side::White, 0, 1002);
        const_cast<std::vector<InfantryState>&>(match.infantry())[1].pos.y += 40;
        const Vec2 anchor = TrenchSlots(match.trenches()[0])[1];
        AddTrooper(match, 1003, Side::White, {anchor.x, anchor.y + 110});
        match.SubmitTactic(Side::White, 7, tactic, 6, 12);
        const auto events = StepGarrison(match);
        REQUIRE(ReleaseEvents<EvTacticResult>(events).size() == 1);
        CHECK(ReleaseEvents<EvTacticResult>(events)[0].err == TacticError::Ok);
        CHECK(match.infantry()[0].trench_id == 3001);
        CHECK(match.infantry()[1].trench_id == 3001);
        CHECK(match.infantry()[0].order == InfantryOrder::Advance);
        CHECK(match.infantry()[1].order == InfantryOrder::Advance);
        CHECK(match.infantry()[2].trench_id == 0);
        CHECK(match.infantry()[2].order == (tactic == TacticType::Assault ? InfantryOrder::Assault :
              tactic == TacticType::Hold ? InfantryOrder::Hold : InfantryOrder::Rally));
        CHECK(match.elixir(Side::White) == ElixirToPoints(4) + 1);
    }
}

TEST_CASE("a deployed squad automatically occupies all three nearby trench slots without enemies") {
    for (Side side : {Side::White, Side::Black}) {
        Match match(GarrisonConfig(kMaxElixirPoints));
        const uint8_t col = side == Side::White ? 3 : 9;
        const uint8_t trench_row = side == Side::White ? 16 : 3;
        const uint8_t spawn_row = side == Side::White ? 17 : 2;
        match.SubmitPlace(side, 1, 3, col, trench_row, WeaponType::Trench);
        auto events = StepGarrison(match);
        REQUIRE(ReleaseEvents<EvPlaceResult>(events).size() == 1);
        REQUIRE(ReleaseEvents<EvPlaceResult>(events)[0].err == PlaceError::Ok);
        StepGarrison(match, kTrenchBuildTicks);
        match.SubmitPlace(side, 2, 2, col, spawn_row, WeaponType::Infantry);
        events = StepGarrison(match);
        REQUIRE(ReleaseEvents<EvPlaceResult>(events).size() == 1);
        REQUIRE(ReleaseEvents<EvPlaceResult>(events)[0].err == PlaceError::Ok);
        StepGarrison(match, 360);
        REQUIRE(match.infantry().size() == kSquadSize);
        REQUIRE(match.trenches().size() == 1);
        for (const auto& unit : match.infantry()) CHECK(IsInTrench(unit, match.trenches()));
        for (uint32_t occupant : match.trenches()[0].slots) CHECK(occupant != 0);
        const auto settled = match.infantry();
        StepGarrison(match, 300);
        for (size_t i = 0; i < settled.size(); i++) {
            CHECK(IsInTrench(match.infantry()[i], match.trenches()));
            CHECK(match.infantry()[i].pos.x == settled[i].pos.x);
            CHECK(match.infantry()[i].pos.y == settled[i].pos.y);
        }
    }
}

TEST_CASE("an exiting soldier reroutes when a friendly body blocks its chosen exit") {
    for (Side side : {Side::White, Side::Black}) {
        Match match(GarrisonConfig());
        AddEarthwork(match, side);
        Seat(match, side, 0, 1001);
        Seat(match, side, 1, 1002);
        Seat(match, side, 2, 1003);
        REQUIRE(Tap(match, side, 1002) == TrenchReleaseError::Ok);
        const Vec2 original_exit = match.infantry()[1].trench_exit_pos;
        AddTrooper(match, 2001, side, original_exit);
        auto& blocker = const_cast<std::vector<InfantryState>&>(match.infantry()).back();
        // This friendly soldier already left the same trench and received Hold.
        blocker.dismissed_trench_id = 3001;
        blocker.order = InfantryOrder::Hold;
        blocker.order_ticks = 3000;
        blocker.order_pos = blocker.pos;
        bool completed = false;
        for (int tick = 0; tick < 240 && !completed; tick++) {
            StepGarrison(match);
            const auto& unit = match.infantry()[1];
            CHECK(unit.trench_id == 0);
            CHECK(Distance(unit.pos, original_exit) >= 2 * kInfantryRadius - 0.1f);
            completed = !unit.exiting_trench;
        }
        CHECK(completed);
        CHECK(Distance(match.infantry()[1].trench_exit_pos, original_exit) >= 2 * kInfantryRadius);
        CHECK(IsInTrench(match.infantry()[0], match.trenches()));
        CHECK(IsInTrench(match.infantry()[2], match.trenches()));
    }
}

TEST_CASE("a release obstructed after acceptance eventually leaves exit mode without reentering cover") {
    Match match(GarrisonConfig());
    AddEarthwork(match, Side::White);
    Seat(match, Side::White, 1, 1001);
    REQUIRE(Tap(match, Side::White) == TrenchReleaseError::Ok);
    auto& grid = const_cast<Grid&>(match.grid());
    for (int row = 11; row <= 13; row++)
        for (int col = 5; col <= 7; col++)
            if (row != 12 || col != 6) grid.MarkWeapon(col, row);
    bool stopped_exiting = false;
    for (int tick = 0; tick < 300 && !stopped_exiting; tick++) {
        StepGarrison(match);
        const auto& unit = match.infantry()[0];
        CHECK(unit.trench_id == 0);
        CHECK(unit.dismissed_trench_id == 3001);
        stopped_exiting = !unit.exiting_trench;
    }
    CHECK(stopped_exiting);
    CHECK(match.trenches()[0].slots[1] == 0);
}
