#include <algorithm>
#include <cmath>
#include <set>
#include <vector>
#include "doctest/doctest.h"
#include "tt/match.h"

using namespace tt;

namespace {
MatchConfig Quick(uint32_t setup = 2, uint32_t duration = 600) {
    MatchConfig config;
    config.seed = 42;
    config.countdown_ticks = setup;
    config.duration_ticks = duration;
    return config;
}
std::vector<Event> StepN(Match& match, int n) {
    std::vector<Event> events;
    for (int i = 0; i < n; i++) match.Step(events);
    return events;
}
void StepTo(Match& match, uint32_t tick) {
    while (match.tick() < tick && !match.ended()) StepN(match, 1);
}
template <typename T> std::vector<T> Only(const std::vector<Event>& events) {
    std::vector<T> out;
    for (const Event& e : events) if (auto* v = std::get_if<T>(&e)) out.push_back(*v);
    return out;
}
PlaceError Place(Match& match, Side side, int col, int row, uint8_t slot = 0) {
    match.SubmitPlace(side, 7, slot, (uint8_t)col, (uint8_t)row, match.hand(side)[slot % kHandSize]);
    const auto results = Only<EvPlaceResult>(StepN(match, 1));
    REQUIRE(results.size() == 1);
    return results[0].err;
}
// Focused combat fixtures stage units that already advanced from the rear.
// The Match itself is mutable; these helpers avoid adding production-only test APIs.
void StageGun(Match& match, uint32_t id, WeaponType type, Side side, int col, int row) {
    auto& grid = const_cast<Grid&>(match.grid());
    grid.MarkWeapon(col, row);
    auto& weapons = const_cast<std::vector<WeaponState>&>(match.weapons());
    weapons.push_back(MakeWeapon(id, type, side, col, row, match.tick()));
}
void StageSquad(Match& match, uint32_t first_id, Side side, int col, int row) {
    auto& infantry = const_cast<std::vector<InfantryState>&>(match.infantry());
    for (Vec2 pos : SquadPositions(side, col, row)) {
        InfantryState soldier;
        soldier.id = first_id++;
        soldier.side = side;
        soldier.pos = pos;
        infantry.push_back(soldier);
    }
}
}

TEST_CASE("setup allows two artillery placements without firing or spending battle supplies") {
    Match match(Quick(60, 6000));
    CHECK(match.phase() == MatchPhase::Setup);
    CHECK(match.setup_elixir(Side::White) == ElixirToPoints(6));
    REQUIRE(Place(match, Side::White, 3, 16) == PlaceError::Ok);
    StepTo(match, 10);
    REQUIRE(Place(match, Side::White, 9, 16, 1) == PlaceError::Ok);
    StepTo(match, 20);
    CHECK(Place(match, Side::White, 6, 16) == PlaceError::NotEnoughElixir);
    CHECK(match.setup_elixir(Side::White) == 0);
    CHECK(match.elixir(Side::White) == kStartElixirPoints);
    StepTo(match, match.start_tick());
    REQUIRE(match.weapons().size() == 2);
    for (const auto& weapon : match.weapons()) CHECK(weapon.age == 0);
    CHECK(match.projectiles().empty());
    for (const auto& base : match.bases()) CHECK(base.health == kBaseMaxHealth);
    CHECK(match.phase() == MatchPhase::Combat);
    const auto events = StepN(match, 1);
    CHECK_FALSE(Only<EvProjSpawned>(events).empty());
    CHECK(match.elixir(Side::White) == kStartElixirPoints + 1);
    for (const auto& weapon : match.weapons()) CHECK(weapon.age == 1);
}

TEST_CASE("infantry is reserved for combat and rejected setup costs nothing") {
    Match match(Quick(30));
    const Hand hand = match.hand(Side::White);
    REQUIRE(hand[2] == WeaponType::Infantry);
    CHECK(Place(match, Side::White, 6, 16, 2) == PlaceError::SetupArtilleryOnly);
    CHECK(match.hand(Side::White) == hand);
    CHECK(match.infantry().empty());
    CHECK(match.setup_elixir(Side::White) == ElixirToPoints(6));
    CHECK(match.elixir(Side::White) == kStartElixirPoints);
}

TEST_CASE("stale setup deployment cannot spend combat supplies") {
    Match match(Quick(1));
    StepTo(match, match.start_tick());
    match.SubmitPlace(Side::White, 99, 0, 6, 16, WeaponType::Cannon, true);
    const auto events = StepN(match, 1);
    const auto results = Only<EvPlaceResult>(events);
    REQUIRE(results.size() == 1);
    CHECK(results[0].err == PlaceError::NotRunning);
    CHECK(match.weapons().empty());
    CHECK(match.elixir(Side::White) == kStartElixirPoints + 2); // final-minute bonus in short match
    CHECK(match.setup_elixir(Side::White) == ElixirToPoints(6));
}

TEST_CASE("an artillery placement spends once and refills its slot") {
    Match match(Quick());
    StepTo(match, match.start_tick());
    match.SubmitPlace(Side::White, 99, 0, 6, 16, WeaponType::Cannon);
    const auto events = StepN(match, 1);
    const auto placed = Only<EvWeaponPlaced>(events);
    const auto result = Only<EvPlaceResult>(events);
    const auto refill = Only<EvHandSlot>(events);
    REQUIRE(placed.size() == 1);
    REQUIRE(result.size() == 1);
    REQUIRE(refill.size() == 1);
    CHECK(placed[0].type == WeaponType::Cannon);
    CHECK(result[0].req_id == 99);
    CHECK(result[0].err == PlaceError::Ok);
    CHECK(result[0].weapon_id == placed[0].weapon_id);
    CHECK(refill[0].slot == 0);
    CHECK(refill[0].type == match.hand(Side::White)[0]);
    CHECK(match.grid().at(6, 16).occupied);
    CHECK(match.elixir(Side::White) == kStartElixirPoints + 2 - CardCostPoints(WeaponType::Cannon));
}

TEST_CASE("deployment enforces fixed zones, occupied cells, spacing, slots and hand state") {
    Match match(Quick());
    StepTo(match, match.start_tick());
    CHECK(Place(match, Side::White, 6, 5) == PlaceError::NotOwnTile);
    CHECK(Place(match, Side::Black, 6, 16) == PlaceError::NotOwnTile);
    CHECK(Place(match, Side::White, 13, 16) == PlaceError::OutOfBounds);
    match.SubmitPlace(Side::White, 1, 4, 6, 16, WeaponType::Cannon);
    CHECK(Only<EvPlaceResult>(StepN(match, 1))[0].err == PlaceError::BadSlot);
    match.SubmitPlace(Side::White, 1, 0, 6, 16, WeaponType::SCannon);
    CHECK(Only<EvPlaceResult>(StepN(match, 1))[0].err == PlaceError::HandMismatch);
    CHECK(Place(match, Side::White, 6, 16) == PlaceError::Ok);
    StepN(match, 10);
    CHECK(Place(match, Side::White, 6, 16, 1) == PlaceError::Occupied);
    StepN(match, 10);
    CHECK(Place(match, Side::White, 7, 16, 1) == PlaceError::Padding);
}

TEST_CASE("placements are rate limited independently for each player") {
    auto config = Quick();
    config.start_elixir = kMaxElixirPoints;
    Match match(config);
    StepTo(match, match.start_tick());
    CHECK(Place(match, Side::White, 2, 16) == PlaceError::Ok);
    CHECK(Place(match, Side::White, 6, 16, 1) == PlaceError::RateLimited);
    CHECK(Place(match, Side::Black, 6, 3) == PlaceError::Ok);
    StepN(match, 5);
    CHECK(Place(match, Side::White, 6, 16, 1) == PlaceError::Ok);
}

TEST_CASE("one squad card deploys three distinct soldiers and spends only once") {
    Match match(Quick(0, 6000));
    const Grid before = match.grid();
    match.SubmitPlace(Side::White, 55, 2, 6, 16, WeaponType::Infantry);
    const auto events = StepN(match, 1);
    REQUIRE(Only<EvPlaceResult>(events).size() == 1);
    CHECK(Only<EvPlaceResult>(events)[0].err == PlaceError::Ok);
    REQUIRE(Only<EvSquadPlaced>(events).size() == 1);
    CHECK(Only<EvPlaceResult>(events)[0].weapon_id == Only<EvSquadPlaced>(events)[0].squad_id);
    CHECK(Only<EvHandSlot>(events).size() == 1);
    CHECK(Only<EvWeaponPlaced>(events).empty());
    REQUIRE(match.infantry().size() == kSquadSize);
    std::set<uint32_t> ids;
    for (const auto& soldier : match.infantry()) {
        ids.insert(soldier.id);
        CHECK(soldier.side == Side::White);
        CHECK(soldier.health == kInfantryMaxHealth);
    }
    CHECK(ids.size() == kSquadSize);
    CHECK(match.elixir(Side::White) == kStartElixirPoints + 1 - CardCostPoints(WeaponType::Infantry));
    for (int row = 0; row < kRows; row++)
        for (int col = 0; col < kCols; col++)
            CHECK(match.grid().at(col, row).occupied == before.at(col, row).occupied);
}

TEST_CASE("failed squad placement leaves no partial soldiers or resource charge") {
    Match match(Quick(0, 6000));
    const auto before = match.hand(Side::White);
    match.SubmitPlace(Side::White, 55, 2, 6, 18, WeaponType::Infantry); // headquarters
    const auto events = StepN(match, 1);
    REQUIRE(Only<EvPlaceResult>(events).size() == 1);
    CHECK(Only<EvPlaceResult>(events)[0].err != PlaceError::Ok);
    CHECK(Only<EvSquadPlaced>(events).empty());
    CHECK(Only<EvHandSlot>(events).empty());
    CHECK(match.infantry().empty());
    CHECK(match.hand(Side::White) == before);
    CHECK(match.elixir(Side::White) == kStartElixirPoints + 1);
}

TEST_CASE("artillery shells cross empty enemy ground and destroy the enemy headquarters") {
    for (Side side : {Side::White, Side::Black}) {
        Match match(Quick(0, 3600));
        REQUIRE(Place(match, side, 6, side == Side::White ? 16 : 3) == PlaceError::Ok);
        const auto events = StepN(match, 3601);
        const auto end = Only<EvMatchEnded>(events);
        REQUIRE(end.size() == 1);
        CHECK(end[0].reason == EndReason::BaseDestroyed);
        CHECK(end[0].winner == (side == Side::White ? Winner::White : Winner::Black));
        CHECK(match.bases()[(int)Opponent(side)].health == 0);
        CHECK(match.bases()[(int)side].health == kBaseMaxHealth);
        CHECK(match.grid().Count(Side::White) == kCols * kRearZoneRows);
        CHECK(match.grid().Count(Side::Black) == kCols * kRearZoneRows);
        CHECK(StepN(match, 5).empty());
    }
}

TEST_CASE("surviving headquarters draw at timeout even when their health differs") {
    Match match(Quick(0, 300));
    REQUIRE(Place(match, Side::White, 6, 16) == PlaceError::Ok);
    const auto end = Only<EvMatchEnded>(StepN(match, 400));
    REQUIRE(end.size() == 1);
    CHECK(end[0].reason == EndReason::Timer);
    CHECK(end[0].winner == Winner::Draw);
    CHECK(end[0].white == kBaseMaxHealth);
    CHECK(end[0].black > 0);
    CHECK(end[0].black < end[0].white);
}

TEST_CASE("infantry advances to the enemy base, stops in range and fires") {
    for (Side side : {Side::White, Side::Black}) {
        Match match(Quick(0, 6000));
        REQUIRE(Place(match, side, 6, side == Side::White ? 16 : 3, 2) == PlaceError::Ok);
        const float initial_y = match.infantry()[0].pos.y;
        StepN(match, 60);
        REQUIRE(match.infantry().size() == kSquadSize);
        CHECK((side == Side::White ? match.infantry()[0].pos.y < initial_y : match.infantry()[0].pos.y > initial_y));
        for (int t = 0; t < 1500 && match.bases()[(int)Opponent(side)].health == kBaseMaxHealth; t++) StepN(match, 1);
        REQUIRE(match.bases()[(int)Opponent(side)].health < kBaseMaxHealth);
        REQUIRE(match.infantry().size() == kSquadSize);
        const auto soldier = match.infantry()[0];
        CHECK(soldier.phase == InfantryPhase::Attacking);
        CHECK(soldier.target_kind == CombatTargetKind::Headquarters);
        StepN(match, 5);
        CHECK(match.infantry()[0].pos.x == doctest::Approx(soldier.pos.x));
        CHECK(match.infantry()[0].pos.y == doctest::Approx(soldier.pos.y));
        CHECK(match.bases()[(int)side].health == kBaseMaxHealth);
    }
}

TEST_CASE("quitting cancels setup and forfeits combat") {
    Match early(Quick(30));
    REQUIRE(Place(early, Side::White, 3, 16) == PlaceError::Ok);
    early.Forfeit(Side::White);
    auto ended = Only<EvMatchEnded>(StepN(early, 1));
    REQUIRE(ended.size() == 1);
    CHECK(ended[0].reason == EndReason::Cancelled);
    CHECK(ended[0].winner == Winner::Draw);
    Match late(Quick(2));
    StepN(late, 20);
    late.Forfeit(Side::Black);
    ended = Only<EvMatchEnded>(StepN(late, 1));
    REQUIRE(ended.size() == 1);
    CHECK(ended[0].reason == EndReason::Forfeit);
    CHECK(ended[0].winner == Winner::White);
}

TEST_CASE("same seed and deployment inputs produce identical complete battle state") {
    Match a(Quick(20, 1600)), b(Quick(20, 1600));
    for (int tick = 0; tick < 1300; tick++) {
        for (Match* match : {&a, &b}) {
            if (tick == 1) match->SubmitPlace(Side::White, 1, 0, 3, 16, WeaponType::Cannon);
            if (tick == 9) match->SubmitPlace(Side::Black, 2, 1, 9, 3, WeaponType::SCannon);
            if (tick == 30) match->SubmitPlace(Side::White, 3, 2, 6, 16, WeaponType::Infantry);
            if (tick == 40) match->SubmitPlace(Side::Black, 4, 2, 6, 3, WeaponType::Infantry);
            StepN(*match, 1);
        }
        CHECK(a.checksum() == b.checksum());
        CHECK(a.projectiles().size() == b.projectiles().size());
        CHECK(a.elixir(Side::White) == b.elixir(Side::White));
        CHECK(a.elixir(Side::Black) == b.elixir(Side::Black));
        CHECK(a.hand(Side::White) == b.hand(Side::White));
        CHECK(a.ended() == b.ended());
    }
}

TEST_CASE("infantry engages encountered enemy soldiers and releases dead targets") {
    Match match(Quick(0, 6000));
    match.SubmitPlace(Side::White, 1, 2, 6, 16, WeaponType::Infantry);
    match.SubmitPlace(Side::Black, 2, 2, 6, 3, WeaponType::Infantry);
    StepN(match, 1);
    REQUIRE(match.infantry().size() == 2 * kSquadSize);
    bool engaged = false, damaged = false, died = false;
    std::vector<InfantryState> previous;
    for (int t = 0; t < 1500 && !match.ended(); t++) {
        previous = match.infantry();
        StepN(match, 1);
        died |= match.infantry().size() < 2 * kSquadSize;
        for (const auto& soldier : match.infantry()) {
            CHECK(soldier.health > 0);
            damaged |= soldier.health < kInfantryMaxHealth;
            if (soldier.phase != InfantryPhase::Attacking || soldier.target_kind != CombatTargetKind::Infantry) continue;
            engaged = true;
            const auto target = std::find_if(previous.begin(), previous.end(), [&](const InfantryState& unit) {
                return unit.id == soldier.target_id;
            });
            // A target killed this tick may be removed before the state is published.
            if (target != previous.end()) CHECK(target->side != soldier.side);
        }
    }
    CHECK(engaged);
    CHECK(damaged);
    CHECK(died);
    // Survivors must eventually resume marching, not stay locked to erased entities.
    StepN(match, 160);
    for (const auto& soldier : match.infantry()) {
        if (soldier.target_kind != CombatTargetKind::Infantry) continue;
        CHECK(std::any_of(match.infantry().begin(), match.infantry().end(), [&](const InfantryState& other) {
            return other.id == soldier.target_id && other.side != soldier.side && other.health > 0;
        }));
    }
}

TEST_CASE("advancing infantry routes around allied artillery without walking through it") {
    Match match(Quick(0, 6000));
    StageGun(match, 1001, WeaponType::Cannon, Side::White, 6, 11);
    StageSquad(match, 2001, Side::White, 6, 14);
    bool passed = false;
    for (int tick = 0; tick < 600 && !match.ended(); tick++) {
        StepN(match, 1);
        for (const auto& soldier : match.infantry()) {
            const float closest_x = std::clamp(soldier.pos.x, 6.0f * kCell, 7.0f * kCell);
            const float closest_y = std::clamp(soldier.pos.y, 11.0f * kCell, 12.0f * kCell);
            const float dx = soldier.pos.x - closest_x, dy = soldier.pos.y - closest_y;
            CHECK(dx * dx + dy * dy >= kInfantryRadius * kInfantryRadius - 0.01f);
            passed |= soldier.pos.y < 11 * kCell - kInfantryRadius;
        }
    }
    CHECK(passed);
    REQUIRE(match.weapons().size() == 1);
    CHECK(match.weapons()[0].health == kWeaponMaxHealth);
}

TEST_CASE("mirrored infantry deployments advance and fight symmetrically for either side") {
    Match white(Quick(0, 6000)), black(Quick(0, 6000));
    REQUIRE(Place(white, Side::White, 3, 16, 2) == PlaceError::Ok);
    REQUIRE(Place(black, Side::Black, kCols - 1 - 3, kRows - 1 - 16, 2) == PlaceError::Ok);
    for (int tick = 0; tick < 1200; tick++) {
        StepN(white, 1);
        StepN(black, 1);
        REQUIRE(white.infantry().size() == black.infantry().size());
        for (size_t i = 0; i < white.infantry().size(); i++) {
            const auto& w = white.infantry()[i];
            const auto& b = black.infantry()[i];
            CHECK(w.pos.x + b.pos.x == doctest::Approx(kBoardW).epsilon(0.0001));
            CHECK(w.pos.y + b.pos.y == doctest::Approx(kBoardH).epsilon(0.0001));
            CHECK(w.health == b.health);
            CHECK(w.phase == b.phase);
        }
        CHECK(white.bases()[(int)Side::Black].health == black.bases()[(int)Side::White].health);
    }
}

TEST_CASE("every squad member flanks firing allies instead of queuing outside HQ range") {
    for (Side side : {Side::White, Side::Black}) {
        Match match(Quick(0, 6000));
        auto col = [&](int c) { return side == Side::White ? c : kCols - 1 - c; };
        auto row = [&](int r) { return side == Side::White ? r : kRows - 1 - r; };
        StageGun(match, 1001, WeaponType::Cannon, side, col(4), row(14));
        StageGun(match, 1002, WeaponType::SCannon, side, col(1), row(13));
        StageGun(match, 1003, WeaponType::Cannon, side, col(8), row(15));
        StageSquad(match, 2001, side, col(4), row(17));
        StepN(match, 1600);
        REQUIRE(match.infantry().size() == kSquadSize);
        for (const auto& soldier : match.infantry()) {
            CHECK(soldier.phase == InfantryPhase::Attacking);
            CHECK(soldier.target_kind == CombatTargetKind::Headquarters);
            CHECK(soldier.target_id == match.bases()[(int)Opponent(side)].id);
        }
    }
}

TEST_CASE("a soldier can retreat from a narrow corridor to flank firing allies") {
    for (Side side : {Side::White, Side::Black}) {
        Match match(Quick(0, 6000));
        auto col = [&](int c) { return side == Side::White ? c : kCols - 1 - c; };
        auto row = [&](int r) { return side == Side::White ? r : kRows - 1 - r; };
        StageGun(match, 1001, WeaponType::Cannon, side, col(5), row(11));
        StageGun(match, 1002, WeaponType::SCannon, side, col(7), row(11));
        StageGun(match, 1003, WeaponType::Cannon, Opponent(side), col(6), row(9));
        StageSquad(match, 2001, side, col(6), row(11));
        const float rear_start = match.infantry()[2].pos.y;
        StepN(match, 1);
        REQUIRE(match.infantry().size() == kSquadSize);
        CHECK(match.infantry()[0].phase == InfantryPhase::Attacking);
        CHECK(match.infantry()[1].phase == InfantryPhase::Attacking);
        const auto& rear = match.infantry()[2];
        CHECK(rear.phase == InfantryPhase::Advancing);
        CHECK((side == Side::White ? rear.pos.y > rear_start : rear.pos.y < rear_start));
    }
}

TEST_CASE("starting hand exposes artillery, rifle squad and trench cards") {
    Match match(Quick());
    for (Side side : {Side::White, Side::Black}) {
        CHECK(match.hand(side)[0] == WeaponType::Cannon);
        CHECK(match.hand(side)[1] == WeaponType::SCannon);
        CHECK(match.hand(side)[2] == WeaponType::Infantry);
        CHECK(match.hand(side)[3] == WeaponType::Trench);
    }
}

TEST_CASE("advancing infantry captures supplied land where artillery can reinforce") {
    Match match(Quick(0, 6000));
    CHECK(match.grid().at(6, 15).control == ControlOwner::Neutral);
    CHECK(Place(match, Side::White, 6, 15) == PlaceError::NotOwnTile);
    REQUIRE(Place(match, Side::White, 6, 16, 2) == PlaceError::Ok);
    StepN(match, 220);
    CHECK(match.grid().at(6, 15).control == ControlOwner::White);
    CHECK(match.grid().at(6, 15).supplied);
    REQUIRE(Place(match, Side::White, 6, 15, 0) == PlaceError::Ok);
    CHECK(match.grid().at(6, 15).occupied);
}

TEST_CASE("infantry reinforcements cannot spawn in captured forward territory") {
    Match match(Quick(0, 6000));
    auto& grid = const_cast<Grid&>(match.grid());
    grid.at(6, 15).control = ControlOwner::White;
    RecomputeSupply(grid);
    CHECK(grid.at(6, 15).supplied);
    const auto hand = match.hand(Side::White);
    CHECK(Place(match, Side::White, 6, 15, 2) == PlaceError::OutsideRearZone);
    CHECK(match.infantry().empty());
    CHECK(match.hand(Side::White) == hand);
    CHECK(match.elixir(Side::White) == kStartElixirPoints + 1);
}

TEST_CASE("artillery deployment rejects disconnected or contested controlled land") {
    Match match(Quick(0, 6000));
    auto& grid = const_cast<Grid&>(match.grid());
    grid.at(6, 13).control = ControlOwner::White;
    RecomputeSupply(grid);
    CHECK(Place(match, Side::White, 6, 13) == PlaceError::Unsupplied);
    grid.at(6, 14).control = ControlOwner::White;
    grid.at(6, 15).control = ControlOwner::White;
    grid.at(6, 13).contested = true;
    RecomputeSupply(grid);
    CHECK(Place(match, Side::White, 6, 13) == PlaceError::Contested);
    CHECK(match.weapons().empty());
}

TEST_CASE("SCannon stays passive without a nearby enemy and ignores allies") {
    Match match(Quick(0, 6000));
    REQUIRE(Place(match, Side::White, 3, 16, 1) == PlaceError::Ok);
    StageSquad(match, 1001, Side::White, 3, 15);
    const auto events = StepN(match, 120);
    CHECK(Only<EvProjSpawned>(events).empty());
    CHECK(match.projectiles().empty());
    REQUIRE(match.weapons().size() == 1);
    CHECK_FALSE(match.weapons()[0].active);
}

TEST_CASE("SCannon acquires a nearby enemy and releases its lock when that enemy dies") {
    Match match(Quick(0, 6000));
    REQUIRE(Place(match, Side::White, 3, 16, 1) == PlaceError::Ok);
    auto& infantry = const_cast<std::vector<InfantryState>&>(match.infantry());
    InfantryState enemy;
    enemy.id = 1001;
    enemy.side = Side::Black;
    enemy.pos = CellCenter(3, 12); // 160 px from sentry, outside rifle range
    enemy.health = kInfantryMaxHealth;
    infantry.push_back(enemy);
    bool fired = false, saw_25_damage = false;
    for (int i = 0; i < 300 && !match.infantry().empty(); i++) {
        const auto events = StepN(match, 1);
        fired |= !Only<EvProjSpawned>(events).empty();
        for (const auto& unit : match.infantry()) saw_25_damage |= unit.health == kInfantryMaxHealth - kSCannonDamage;
        for (const auto& projectile : match.projectiles()) {
            CHECK(projectile.damage == kSCannonDamage);
            CHECK(projectile.remaining_range <= kSCannonRange);
        }
    }
    CHECK(fired);
    CHECK(saw_25_damage);
    CHECK(match.infantry().empty());
    REQUIRE(match.weapons().size() == 1);
    const auto events = StepN(match, 120);
    CHECK(Only<EvProjSpawned>(events).empty());
    CHECK_FALSE(match.weapons()[0].active);
}

TEST_CASE("a trench deployment spends two supplies once and reserves a three-cell footprint") {
    Match match(Quick(0, 6000));
    const auto events_before = match.tick();
    CHECK(events_before == 0);
    match.SubmitPlace(Side::White, 55, 3, 3, 16, WeaponType::Trench);
    const auto events = StepN(match, 1);
    REQUIRE(Only<EvPlaceResult>(events).size() == 1);
    CHECK(Only<EvPlaceResult>(events)[0].err == PlaceError::Ok);
    REQUIRE(Only<EvTrenchPlaced>(events).size() == 1);
    CHECK(Only<EvPlaceResult>(events)[0].weapon_id == Only<EvTrenchPlaced>(events)[0].trench_id);
    CHECK(Only<EvHandSlot>(events).size() == 1);
    REQUIRE(match.trenches().size() == 1);
    CHECK(match.elixir(Side::White) == kStartElixirPoints + 1 - ElixirToPoints(2));
    CHECK(match.weapons().empty());
    CHECK(match.infantry().empty());
    StepN(match, 6);
    for (int col = 2; col <= 4; col++) {
        CHECK(Place(match, Side::White, col, 16, 0) == PlaceError::Occupied);
    }
}

TEST_CASE("an invalid trench footprint rejects the whole card without spending supplies") {
    Match match(Quick(0, 6000));
    const auto hand = match.hand(Side::White);
    CHECK(Place(match, Side::White, 0, 16, 3) == PlaceError::OutOfBounds);
    CHECK(match.trenches().empty());
    CHECK(match.hand(Side::White) == hand);
    CHECK(match.elixir(Side::White) == kStartElixirPoints + 1);
}

TEST_CASE("a supplied trench finishes digging in 180 setup ticks without starting combat") {
    Match match(Quick(300, 6000));
    REQUIRE(Place(match, Side::White, 3, 16, 3) == PlaceError::Ok);
    REQUIRE(match.trenches().size() == 1);
    CHECK(match.trenches()[0].dig_ticks == 1);
    StepN(match, kTrenchBuildTicks - 2);
    CHECK(match.trenches()[0].dig_ticks == kTrenchBuildTicks - 1);
    StepN(match, 1);
    CHECK(match.trenches()[0].dig_ticks == kTrenchBuildTicks);
    StepN(match, 10);
    CHECK(match.trenches()[0].dig_ticks == kTrenchBuildTicks);
    CHECK(match.phase() == MatchPhase::Setup);
    CHECK(match.infantry().empty());
    CHECK(match.projectiles().empty());
    CHECK(match.elixir(Side::White) == kStartElixirPoints);
}

namespace {
void StageCoveredSoldier(Match& match, Side side = Side::White) {
    TrenchState trench;
    trench.id = 3001;
    trench.builder_side = side;
    trench.col = 6;
    trench.row = 12;
    trench.dig_ticks = kTrenchBuildTicks;
    trench.slots[1] = 2001;
    const_cast<std::vector<TrenchState>&>(match.trenches()).push_back(trench);
    auto& grid = const_cast<Grid&>(match.grid());
    for (int c = 5; c <= 7; c++) grid.at(c, 12).control = ControlFor(side);
    InfantryState soldier;
    soldier.id = 2001;
    soldier.side = side;
    soldier.pos = TrenchSlots(trench)[1];
    soldier.trench_id = trench.id;
    soldier.trench_slot = 1;
    soldier.cooldown = 1000; // keep the focus on incoming damage
    const_cast<std::vector<InfantryState>&>(match.infantry()).push_back(soldier);
}
}

TEST_CASE("trench cover reduces frontal rifle damage but not a shot from behind") {
    for (bool frontal : {true, false}) {
        Match match(Quick(0, 6000));
        StageCoveredSoldier(match);
        InfantryState attacker;
        attacker.id = 2002;
        attacker.side = Side::Black;
        attacker.pos = match.infantry()[0].pos;
        attacker.pos.y += frontal ? -80.0f : 80.0f;
        const_cast<std::vector<InfantryState>&>(match.infantry()).push_back(attacker);
        StepN(match, 1);
        REQUIRE(match.infantry().size() == 2);
        CHECK(IsInTrench(match.infantry()[0], match.trenches()));
        CHECK(match.infantry()[0].health == kInfantryMaxHealth - (frontal ? 5 : 10));
    }
}

TEST_CASE("trench cover reduces frontal shell damage and ignores a rear impact") {
    for (bool frontal : {true, false}) {
        Match match(Quick(0, 6000));
        StageCoveredSoldier(match);
        Vec2 source = match.infantry()[0].pos;
        source.y += frontal ? -10.0f : 10.0f;
        const Vec2 velocity{0, frontal ? 800.0f : -800.0f};
        const_cast<std::vector<ProjectileState>&>(match.projectiles()).push_back(
            {4001, 4002, Side::Black, source, velocity, 0, kProjectileDamage, 0});
        StepN(match, 1);
        REQUIRE(match.infantry().size() == 1);
        CHECK(match.infantry()[0].health == kInfantryMaxHealth - (frontal ? 27 : 35));
        CHECK(match.projectiles().empty());
    }
}

TEST_CASE("an idle trench occupant stays in place until explicitly released") {
    Match match(Quick(0, 6000));
    StageCoveredSoldier(match);
    const Vec2 position = match.infantry()[0].pos;
    StepN(match, 900);
    REQUIRE(match.infantry().size() == 1);
    CHECK(match.infantry()[0].trench_id == 3001);
    CHECK(match.trenches()[0].slots[1] == 2001);
    CHECK(IsInTrench(match.infantry()[0], match.trenches()));
    CHECK(match.infantry()[0].pos.x == position.x);
    CHECK(match.infantry()[0].pos.y == position.y);
}

TEST_CASE("a completed trench can shelter the opponent after its anchor changes control") {
    Match match(Quick(0, 6000));
    StageCoveredSoldier(match);
    auto& infantry = const_cast<std::vector<InfantryState>&>(match.infantry());
    infantry.clear(); // previous occupants have been defeated
    auto& grid = const_cast<Grid&>(match.grid());
    for (int c = 5; c <= 7; c++) grid.at(c, 12).control = ControlOwner::Black;
    auto& trenches = const_cast<std::vector<TrenchState>&>(match.trenches());
    trenches[0].slots = {};
    InfantryState replacement;
    replacement.id = 2002;
    replacement.side = Side::Black;
    replacement.pos = TrenchSlots(trenches[0])[1];
    replacement.pos.y -= 10;
    replacement.cooldown = 1000;
    InfantryState enemy;
    enemy.id = 2003;
    enemy.side = Side::White;
    enemy.pos = TrenchSlots(trenches[0])[1];
    enemy.pos.y += 80;
    enemy.cooldown = 1000;
    infantry = {replacement, enemy};
    StepN(match, 40);
    REQUIRE(match.trenches().size() == 1);
    CHECK(match.trenches()[0].builder_side == Side::White);
    CHECK(match.trenches()[0].dig_ticks == kTrenchBuildTicks);
    CHECK(match.infantry()[0].side == Side::Black);
    CHECK(IsInTrench(match.infantry()[0], match.trenches()));
}

TEST_CASE("an unreachable trench reservation is released without leaving a stale slot") {
    Match match(Quick(0, 6000));
    StageCoveredSoldier(match);
    auto& soldier = const_cast<std::vector<InfantryState>&>(match.infantry())[0];
    soldier.pos = CellCenter(6, 14);
    // An already reserved approach becomes blocked by a building.
    StageGun(match, 1001, WeaponType::SCannon, Side::White, 6, 12);
    StepN(match, 1);
    REQUIRE(match.infantry().size() == 1);
    CHECK(match.infantry()[0].trench_id == 0);
    CHECK(match.infantry()[0].trench_reentry_ticks == kTrenchReentryTicks);
    CHECK(match.trenches()[0].slots[1] == 0);
}

TEST_CASE("soldiers physically approach trench cover and gain protection only after arrival") {
    for (Side side : {Side::White, Side::Black}) {
        Match match(Quick(0, 6000));
        StageCoveredSoldier(match, side);
        auto& infantry = const_cast<std::vector<InfantryState>&>(match.infantry());
        auto& trenches = const_cast<std::vector<TrenchState>&>(match.trenches());
        const Vec2 slot = TrenchSlots(trenches[0])[1];
        const float forward = side == Side::White ? -1.0f : 1.0f;
        infantry[0].trench_id = 0;
        infantry[0].pos.y = slot.y - 40 * forward;
        trenches[0].slots = {};
        InfantryState enemy;
        enemy.id = 2002;
        enemy.side = Opponent(side);
        enemy.pos = {slot.x, slot.y + 80 * forward};
        infantry.push_back(enemy);
        StepN(match, 1);
        REQUIRE(match.infantry().size() == 2);
        CHECK(match.infantry()[0].trench_id == trenches[0].id);
        CHECK_FALSE(IsInTrench(match.infantry()[0], match.trenches()));
        CHECK(std::abs(match.infantry()[0].pos.y - slot.y) < 40);
        bool damaged_during_approach = false, damaged_in_cover = false;
        for (int tick = 0; tick < 150; tick++) {
            const uint16_t before = match.infantry()[0].health;
            StepN(match, 1);
            REQUIRE(match.infantry().size() == 2);
            const auto& soldier = match.infantry()[0];
            if (soldier.health == before) continue;
            if (IsInTrench(soldier, match.trenches())) {
                damaged_in_cover = true;
                CHECK(before - soldier.health == 5);
            } else {
                damaged_during_approach = true;
                CHECK(before - soldier.health == 10);
            }
        }
        CHECK(damaged_during_approach);
        CHECK(damaged_in_cover);
        CHECK(IsInTrench(match.infantry()[0], match.trenches()));
    }
}

TEST_CASE("grazing shell cover follows incoming direction rather than the last sampled position") {
    for (bool frontal : {true, false}) {
        Match match(Quick(0, 6000));
        StageCoveredSoldier(match);
        Vec2 source = match.infantry()[0].pos;
        // The sampled point lies across the 45-degree cover boundary from the
        // actual flight direction. A body-radius grazing hit still uses flight.
        source.x -= frontal ? 6.0f : 4.0f;
        source.y -= frontal ? 4.0f : 6.0f;
        const Vec2 velocity = frontal ? Vec2{400, 800} : Vec2{800, 400};
        const_cast<std::vector<ProjectileState>&>(match.projectiles()).push_back(
            {4001, 4002, Side::Black, source, velocity, 0, kProjectileDamage, 0});
        StepN(match, 1);
        REQUIRE(match.infantry().size() == 1);
        CHECK(match.infantry()[0].health == kInfantryMaxHealth - (frontal ? 27 : 35));
        CHECK(match.projectiles().empty());
    }
}
