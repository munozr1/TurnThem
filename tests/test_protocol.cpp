#include <math.h>
#include <random>
#include "doctest/doctest.h"
#include "tt/protocol.h"

using namespace tt;

namespace {

template <typename Msg>
Msg RoundTrip(const Msg& msg) {
    const auto bytes = Encode(msg);
    Msg out;
    REQUIRE(Decode(bytes.data(), bytes.size(), out));
    CHECK(Encode(out) == bytes); // nothing lost or reinterpreted
    // any truncation or trailing garbage is rejected
    for (size_t n = 0; n < bytes.size(); n++) {
        Msg cut;
        CHECK_FALSE(Decode(bytes.data(), n, cut));
    }
    auto longer = bytes;
    longer.push_back(0);
    Msg extra;
    CHECK_FALSE(Decode(longer.data(), longer.size(), extra));
    return out;
}

MsgTick SampleTick() {
    MsgTick tick;
    tick.tick = 123456;
    tick.has_checksum = true;
    tick.checksum = 0xDEADBEEF;
    tick.events.push_back(EvWeaponPlaced{7, WeaponType::SCannon, Side::Black, 12, 19});
    tick.events.push_back(EvProjSpawned{9, 7, {260.5f, -12.25f}, {-353.55f, 353.55f}});
    tick.events.push_back(EvProjHit{9, 0, 0, {1.5f, 39.75f}});
    tick.events.push_back(EvWeaponHit{10, 7, 65, {480.0f, 760.0f}});
    tick.events.push_back(EvWeaponHit{11, 7, 0, {480.0f, 760.0f}});
    tick.events.push_back(EvSquadPlaced{12, Side::White, 4, 12});
    InfantryState infantry;
    infantry.id = 13;
    infantry.pos = {180, 500};
    infantry.trench_id = 20;
    infantry.trench_idle_ticks = 40;
    EvBattleState state{MakeHeadquarters(), {infantry}, {}, {}};
    WeaponState sentry = MakeWeapon(7, WeaponType::SCannon, Side::Black, 12, 19, 10);
    sentry.active = true; sentry.aim_deg = 359; sentry.angle_deg = 2;
    sentry.burst_shots = 2; sentry.cooldown = kSCannonRecovery; sentry.shot_age = 12;
    sentry.age = 120; sentry.anim_frame = 2;
    state.weapons.push_back(sentry);
    state.trenches.push_back(TrenchState{20, Side::White, 3, 16, 179, {13, 0, 0}});
    Tile& cell = state.grid.at(5, 10);
    cell.control = ControlOwner::White; cell.challenger = ControlOwner::Black;
    cell.capture_ticks = 119; cell.contested = true; cell.supplied = false;
    tick.events.push_back(state);
    tick.events.push_back(EvTrenchPlaced{20, Side::White, 3, 16});
    return tick;
}

} // namespace

TEST_CASE("client messages round-trip") {
    CHECK(std::holds_alternative<MsgFindMatch>(RoundTrip(ClientMsg{MsgFindMatch{}})));
    CHECK(std::holds_alternative<MsgCancelFind>(RoundTrip(ClientMsg{MsgCancelFind{}})));
    CHECK(std::holds_alternative<MsgLeaveMatch>(RoundTrip(ClientMsg{MsgLeaveMatch{}})));
    const auto place = std::get<MsgPlaceRequest>(RoundTrip(ClientMsg{MsgPlaceRequest{0xA1B2C3D4, 3, 12, 19, WeaponType::SCannon}}));
    CHECK(place.req_id == 0xA1B2C3D4);
    CHECK(place.slot == 3);
    CHECK(place.col == 12);
    CHECK(place.row == 19);
    CHECK(place.expected == WeaponType::SCannon);
    CHECK_FALSE(place.setup);
    CHECK(std::get<MsgPlaceRequest>(RoundTrip(ClientMsg{MsgPlaceRequest{1, 0, 3, 15, WeaponType::Cannon, true}})).setup);
    CHECK(std::get<MsgPlaceRequest>(RoundTrip(ClientMsg{MsgPlaceRequest{1, 0, 3, 15, WeaponType::Infantry}})).expected == WeaponType::Infantry);
}

TEST_CASE("server messages round-trip") {
    RoundTrip(ServerMsg{MsgQueued{}});
    const auto start = std::get<MsgMatchStart>(RoundTrip(ServerMsg{MsgMatchStart{
        5, Side::Black, 180, 10980, {WeaponType::Cannon, WeaponType::SCannon, WeaponType::SCannon, WeaponType::Cannon}}}));
    CHECK(start.your_side == Side::Black);
    CHECK(start.end_tick == 10980);
    CHECK(start.hand[1] == WeaponType::SCannon);
    CHECK(start.setup_elixir == ElixirToPoints(6));

    const auto tick = std::get<MsgTick>(RoundTrip(ServerMsg{SampleTick()}));
    REQUIRE(tick.events.size() == 8);
    CHECK(tick.checksum == 0xDEADBEEF);
    CHECK(std::get<EvProjSpawned>(tick.events[1]).vel.x == -353.55f);
    CHECK(std::get<EvProjHit>(tick.events[2]).point.y == 39.75f);
    const auto damaged = std::get<EvWeaponHit>(tick.events[3]);
    CHECK(damaged.proj_id == 10);
    CHECK(damaged.weapon_id == 7);
    CHECK(damaged.health == 65);
    CHECK(damaged.point.x == 480.0f);
    CHECK(std::get<EvWeaponHit>(tick.events[4]).health == 0);
    CHECK(std::get<EvSquadPlaced>(tick.events[5]).squad_id == 12);
    const auto& state = std::get<EvBattleState>(tick.events[6]);
    CHECK(state.infantry[0].id == 13);
    CHECK(state.infantry[0].trench_id == 20);
    CHECK(state.weapons[0].active);
    CHECK(state.weapons[0].aim_deg == 359);
    CHECK(state.weapons[0].burst_shots == 2);
    CHECK(state.trenches[0].slots[0] == 13);
    CHECK(state.grid.at(5, 10).capture_ticks == 119);
    CHECK(state.grid.at(5, 10).contested);
    CHECK(std::get<EvTrenchPlaced>(tick.events[7]).trench_id == 20);

    MsgTick empty;
    empty.tick = 1;
    CHECK(std::get<MsgTick>(RoundTrip(ServerMsg{empty})).events.empty());

    const auto result = std::get<MsgPlaceResult>(RoundTrip(ServerMsg{MsgPlaceResult{4, PlaceError::Padding, 0}}));
    CHECK(result.err == PlaceError::Padding);
    CHECK(std::get<MsgHandSlot>(RoundTrip(ServerMsg{MsgHandSlot{2, WeaponType::Cannon}})).slot == 2);
    const auto end = std::get<MsgMatchEnd>(RoundTrip(ServerMsg{MsgMatchEnd{EndReason::Forfeit, Winner::Black, 100, 160, 999}}));
    CHECK(end.winner == Winner::Black);
    CHECK(end.black == 160);
    const auto destroyed = std::get<MsgMatchEnd>(RoundTrip(ServerMsg{MsgMatchEnd{EndReason::BaseDestroyed, Winner::White, 1000, 0, 60}}));
    CHECK(destroyed.reason == EndReason::BaseDestroyed);
}

TEST_CASE("out-of-range values are rejected") {
    auto rejects_client = [](std::vector<uint8_t> bytes) {
        ClientMsg msg;
        return !Decode(bytes.data(), bytes.size(), msg);
    };
    auto rejects_server = [](std::vector<uint8_t> bytes) {
        ServerMsg msg;
        return !Decode(bytes.data(), bytes.size(), msg);
    };
    CHECK(rejects_client({}));
    CHECK(rejects_client({0x7F}));
    CHECK(rejects_client({0x03, 1, 0, 0, 0, 0, 6, 15, 4, 0})); // unknown card
    CHECK(rejects_client({0x03, 1, 0, 0, 0, 0, 6, 15, 0, 2})); // invalid phase flag
    CHECK(rejects_server({0x82, 1, 0, 0, 0, 2, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0})); // side 2
    CHECK(rejects_server({0x85, 4, 0}));                     // hand slot 4
    CHECK(rejects_server({0x84, 1, 0, 0, 0, 99, 0, 0, 0, 0})); // unknown PlaceError
    CHECK(rejects_server({0x83, 1, 0, 0, 0, 2, 0, 0}));      // unknown flag bit

    MsgTick tick = SampleTick();
    tick.events = {EvProjHit{1, 13, 0, {0, 0}}}; // column 13 doesn't exist
    CHECK(rejects_server(Encode(ServerMsg{tick})));
    tick.events = {EvProjSpawned{1, 1, {NAN, 0}, {0, 0}}};
    CHECK(rejects_server(Encode(ServerMsg{tick})));
    tick.events = {EvWeaponHit{1, 1, kWeaponMaxHealth + 1, {0, 0}}};
    CHECK(rejects_server(Encode(ServerMsg{tick})));
    tick.events = {EvWeaponHit{1, 1, 65, {NAN, 0}}};
    CHECK(rejects_server(Encode(ServerMsg{tick})));
    tick.events = {EvWeaponHit{1, 1, 65, {0, INFINITY}}};
    CHECK(rejects_server(Encode(ServerMsg{tick})));
}

TEST_CASE("battle snapshots reject invalid health, positions, identities and excessive units") {
    auto rejects = [](EvBattleState state) {
        MsgTick tick;
        tick.events.push_back(std::move(state));
        const auto bytes = Encode(ServerMsg{tick});
        ServerMsg decoded;
        return !Decode(bytes.data(), bytes.size(), decoded);
    };
    InfantryState soldier;
    soldier.id = 10;
    soldier.pos = {120, 600};
    EvBattleState valid{MakeHeadquarters(), {soldier}, {}, {}};
    CHECK_FALSE(rejects(valid));
    auto bad = valid;
    bad.bases[0].health = kBaseMaxHealth + 1;
    CHECK(rejects(bad));
    bad = valid;
    bad.infantry[0].pos.x = NAN;
    CHECK(rejects(bad));
    bad.infantry[0].pos.x = kBoardW + 1;
    CHECK(rejects(bad));
    bad = valid;
    bad.infantry[0].target_kind = CombatTargetKind::Count;
    CHECK(rejects(bad));
    bad = valid;
    bad.infantry[0].health = 0;
    CHECK(rejects(bad));
    bad = valid;
    bad.infantry.push_back(soldier);
    CHECK(rejects(bad));
    bad = valid;
    bad.infantry.clear();
    for (int i = 0; i <= 2 * kMaxInfantryPerSide; i++) {
        soldier.id = (uint32_t)i + 10;
        soldier.side = i % 2 ? Side::White : Side::Black;
        bad.infantry.push_back(soldier);
    }
    CHECK(rejects(bad));
}

TEST_CASE("a full infantry field has bounded snapshot size including ground control") {
    EvBattleState state{MakeHeadquarters(), {}, {}, {}};
    for (int i = 0; i < 2 * kMaxInfantryPerSide; i++) {
        InfantryState soldier;
        soldier.id = (uint32_t)i + 10;
        soldier.side = i % 2 ? Side::White : Side::Black;
        soldier.pos = {100.0f + (float)i, 500};
        state.infantry.push_back(soldier);
    }
    MsgTick tick{60, true, 123, {state}};
    CHECK(Encode(ServerMsg{tick}).size() < 4096); // reliable ENet may fragment control snapshots
    const auto decoded = std::get<MsgTick>(RoundTrip(ServerMsg{tick}));
    CHECK(std::get<EvBattleState>(decoded.events[0]).infantry.size() == 2 * kMaxInfantryPerSide);
}

TEST_CASE("random and mutated input never crashes the decoders") {
    std::mt19937_64 rng(99);
    const std::vector<std::vector<uint8_t>> seeds = {
        Encode(ServerMsg{SampleTick()}),
        Encode(ServerMsg{MsgMatchStart{1, Side::White, 1, 2, {}}}),
        Encode(ClientMsg{MsgPlaceRequest{1, 0, 6, 15, WeaponType::Cannon}}),
        Encode(ClientMsg{MsgTacticRequest{1, TacticType::Rally, 3, 16}}),
        Encode(ClientMsg{MsgTrenchReleaseRequest{1, 7, 9}}),
    };
    int decoded = 0;
    for (int i = 0; i < 200000; i++) {
        std::vector<uint8_t> bytes;
        if (i % 2) {
            bytes.resize(rng() % 48);
            for (auto& b : bytes) b = (uint8_t)rng();
        } else {
            bytes = seeds[rng() % seeds.size()];
            for (int flips = 1 + rng() % 3; flips > 0; flips--) bytes[rng() % bytes.size()] = (uint8_t)rng();
        }
        ClientMsg c;
        ServerMsg s;
        decoded += Decode(bytes.data(), bytes.size(), c);
        decoded += Decode(bytes.data(), bytes.size(), s);
    }
    CHECK(decoded > 0); // some mutations are still valid messages; the point is no crash
}

TEST_CASE("sentry range, activity and trench snapshots validate their bounds") {
    auto rejects = [](EvBattleState state) {
        const auto bytes = Encode(ServerMsg{MsgTick{0, false, 0, {state}}});
        ServerMsg decoded;
        return !Decode(bytes.data(), bytes.size(), decoded);
    };
    EvBattleState state{MakeHeadquarters(), {}, {}, {}};
    state.weapons.push_back(MakeWeapon(1, WeaponType::SCannon, Side::White, 3, 16, 0));
    state.trenches.push_back(TrenchState{2, Side::White, 8, 16});
    CHECK_FALSE(rejects(state));
    auto bad = state;
    bad.weapons[0].aim_deg = 360;
    CHECK(rejects(bad));
    bad = state;
    bad.weapons[0].burst_shots = kSCannonBurstSize;
    CHECK(rejects(bad));
    bad = state;
    bad.weapons[0].shot_age = 13;
    CHECK(rejects(bad));
    bad = state;
    bad.weapons.push_back(bad.weapons[0]);
    CHECK(rejects(bad));
    bad = state;
    bad.weapons.resize(kCols * kRows + 1);
    CHECK(rejects(bad));
    bad = state;
    bad.trenches[0].col = 0;
    CHECK(rejects(bad));
    bad = state;
    bad.trenches[0].dig_ticks = kTrenchBuildTicks + 1;
    CHECK(rejects(bad));
    bad = state;
    bad.trenches[0].slots = {8, 8, 0};
    CHECK(rejects(bad));
    bad = state;
    bad.trenches[0].slots = {8, 0, 0};
    bad.trenches.push_back(TrenchState{3, Side::Black, 3, 3, kTrenchBuildTicks, {8, 0, 0}});
    CHECK(rejects(bad));
    bad = state;
    bad.grid.at(3, 10).capture_ticks = kCaptureTicks + 1;
    CHECK(rejects(bad));
    bad = state;
    bad.grid.at(3, 10).control = ControlOwner::Count;
    CHECK(rejects(bad));
    ServerMsg decoded;
    auto duplicate = Encode(ServerMsg{MsgTick{0, false, 0, {state, state}}});
    CHECK_FALSE(Decode(duplicate.data(), duplicate.size(), decoded));
    std::vector<uint8_t> oversized(64 * 1024 + 1);
    CHECK_FALSE(Decode(oversized.data(), oversized.size(), decoded));
    MsgTick ranged{1, false, 0, {EvProjSpawned{1, 1, {140, 642}, {0, -500}, 182}}};
    CHECK(std::get<EvProjSpawned>(std::get<MsgTick>(RoundTrip(ServerMsg{ranged})).events[0]).max_distance == 182);
    std::get<EvProjSpawned>(ranged.events[0]).max_distance = -1;
    const auto invalid_range = Encode(ServerMsg{ranged});
    CHECK_FALSE(Decode(invalid_range.data(), invalid_range.size(), decoded));
}

TEST_CASE("tactical requests, results, smoke, supply drops and combat effects round-trip") {
    for (int i = 0; i < kTacticCount; i++) {
        const auto request = std::get<MsgTacticRequest>(RoundTrip(ClientMsg{MsgTacticRequest{42, (TacticType)i, 6, 10}}));
        CHECK(request.type == (TacticType)i);
        CHECK(request.req_id == 42);
    }
    const auto rejected = std::get<MsgTacticResult>(RoundTrip(ServerMsg{MsgTacticResult{42, TacticError::Cooldown}}));
    CHECK(rejected.err == TacticError::Cooldown);
    InfantryState soldier;
    soldier.id = 5; soldier.pos = {100, 500};
    soldier.order = InfantryOrder::Rally; soldier.order_ticks = 100; soldier.order_pos = {120, 620};
    EvBattleState state{MakeHeadquarters(), {soldier}};
    state.tactics.cooldowns[0][0] = TacticCooldown(TacticType::Smoke);
    state.tactics.smokes.push_back(SmokeState{77, Side::White, {260, 400}, kSmokeTicks});
    state.tactics.drop = SupplyDropState{7, {260, 400}, SupplyDropPhase::Available, 300, ControlOwner::White, 42, true};
    MsgTick tick{9, false, 0, {EvTacticUsed{42, Side::White, TacticType::Smoke, 6, 10},
        EvSuppliesGranted{Side::Black, 200}, EvCombatFx{CombatFxKind::Rifle, Side::White, {100, 500}, {100, 450}}, state}};
    const auto copy = std::get<MsgTick>(RoundTrip(ServerMsg{tick}));
    CHECK(std::get<EvTacticUsed>(copy.events[0]).req_id == 42);
    CHECK(std::get<EvSuppliesGranted>(copy.events[1]).amount == 200);
    CHECK(std::get<EvCombatFx>(copy.events[2]).kind == CombatFxKind::Rifle);
    const auto& snapshot = std::get<EvBattleState>(copy.events[3]);
    CHECK(snapshot.infantry[0].order == InfantryOrder::Rally);
    CHECK(snapshot.infantry[0].order_pos.y == 620);
    CHECK(snapshot.tactics.smokes[0].id == 77);
    CHECK(snapshot.tactics.drop.contested);
    CHECK(snapshot.tactics.drop.capture_ticks == 42);
}

TEST_CASE("tactical message and snapshot bounds reject malformed input") {
    auto rejects_state = [](EvBattleState state) {
        const auto bytes = Encode(ServerMsg{MsgTick{0, false, 0, {state}}});
        ServerMsg message;
        return !Decode(bytes.data(), bytes.size(), message);
    };
    EvBattleState state{MakeHeadquarters(), {}};
    state.tactics.smokes.push_back(SmokeState{1, Side::White, {100, 100}, kSmokeTicks});
    CHECK_FALSE(rejects_state(state));
    auto bad = state;
    bad.tactics.smokes[0].ticks_left = 0;
    CHECK(rejects_state(bad));
    bad = state;
    bad.tactics.smokes.push_back(bad.tactics.smokes[0]);
    CHECK(rejects_state(bad));
    bad = state;
    bad.tactics.smokes.resize(17);
    CHECK(rejects_state(bad));
    bad = state;
    bad.tactics.cooldowns[1][1] = TacticCooldown(TacticType::Assault) + 1;
    CHECK(rejects_state(bad));
    bad = state;
    bad.tactics.drop.phase = SupplyDropPhase::Count;
    CHECK(rejects_state(bad));
    bad = state;
    bad.tactics.drop.capture_ticks = kDropCaptureTicks + 1;
    CHECK(rejects_state(bad));
    bad = state;
    InfantryState soldier;
    soldier.id = 5; soldier.order = InfantryOrder::Count;
    bad.infantry.push_back(soldier);
    CHECK(rejects_state(bad));
    const auto invalid_type = Encode(ClientMsg{MsgTacticRequest{1, TacticType::Count, 0, 0}});
    ClientMsg request;
    CHECK_FALSE(Decode(invalid_type.data(), invalid_type.size(), request));
    const auto invalid_error = Encode(ServerMsg{MsgTacticResult{1, TacticError::Count}});
    ServerMsg result;
    CHECK_FALSE(Decode(invalid_error.data(), invalid_error.size(), result));
    auto invalid_award = Encode(ServerMsg{MsgTick{0, false, 0, {EvSuppliesGranted{Side::White, -1}}}});
    CHECK_FALSE(Decode(invalid_award.data(), invalid_award.size(), result));
    const auto invalid_fx = Encode(ServerMsg{MsgTick{0, false, 0, {EvCombatFx{CombatFxKind::Count, Side::White, {}, {}}}}});
    CHECK_FALSE(Decode(invalid_fx.data(), invalid_fx.size(), result));
}

TEST_CASE("individual trench release and authoritative exit state round-trip") {
    const auto request = std::get<MsgTrenchReleaseRequest>(RoundTrip(ClientMsg{MsgTrenchReleaseRequest{42, 7, 9}}));
    CHECK(request.req_id == 42);
    CHECK(request.soldier_id == 7);
    CHECK(request.trench_id == 9);
    const auto result = std::get<MsgTrenchReleaseResult>(RoundTrip(ServerMsg{MsgTrenchReleaseResult{42, TrenchReleaseError::StaleTrench}}));
    CHECK(result.err == TrenchReleaseError::StaleTrench);
    InfantryState soldier;
    soldier.id = 7; soldier.pos = {100, 620};
    soldier.dismissed_trench_id = 9; soldier.exiting_trench = true; soldier.trench_exit_pos = {100, 580};
    EvBattleState state{MakeHeadquarters(), {soldier}};
    const auto tick = std::get<MsgTick>(RoundTrip(ServerMsg{MsgTick{10, false, 0, {
        EvTrenchReleased{42, Side::White, 7, 9}, state}}}));
    const auto& release = std::get<EvTrenchReleased>(tick.events[0]);
    CHECK(release.req_id == 42);
    CHECK(release.side == Side::White);
    CHECK(release.soldier_id == 7);
    CHECK(release.trench_id == 9);
    const auto& copy = std::get<EvBattleState>(tick.events[1]).infantry[0];
    CHECK(copy.dismissed_trench_id == 9);
    CHECK(copy.exiting_trench);
    CHECK(copy.trench_exit_pos.y == 580);
}

TEST_CASE("trench release decoder rejects invalid acknowledgement and exit state") {
    ServerMsg message;
    auto bytes = Encode(ServerMsg{MsgTrenchReleaseResult{1, TrenchReleaseError::Count}});
    CHECK_FALSE(Decode(bytes.data(), bytes.size(), message));
    bytes = Encode(ServerMsg{MsgTick{0, false, 0, {EvTrenchReleased{1, Side::White, 0, 5}}}});
    CHECK_FALSE(Decode(bytes.data(), bytes.size(), message));
    bytes = Encode(ServerMsg{MsgTick{0, false, 0, {EvTrenchReleased{1, Side::White, 5, 0}}}});
    CHECK_FALSE(Decode(bytes.data(), bytes.size(), message));
    InfantryState soldier;
    soldier.id = 7; soldier.exiting_trench = true; soldier.trench_exit_pos = {NAN, 100};
    bytes = Encode(ServerMsg{MsgTick{0, false, 0, {EvBattleState{MakeHeadquarters(), {soldier}}}}});
    CHECK_FALSE(Decode(bytes.data(), bytes.size(), message));
}
