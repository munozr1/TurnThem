#include <algorithm>
#include "doctest/doctest.h"
#include "tt/bot.h"
#include "tt/match_host.h"
#include "tt/match_view.h"

using namespace tt;

TEST_CASE("a complete reinforcement rotation reaches both clients with the correct costs and formations") {
    for (const Side side : {Side::White, Side::Black}) {
        MatchConfig config;
        config.countdown_ticks = 0;
        config.start_elixir = kMaxElixirPoints;
        MatchHost host(1, config);
        MatchView player(0), opponent(0);
        auto deliver = [&](Side recipient, MatchView& view) {
            const double now = host.match().tick() * double(kDt);
            for (const auto& bytes : host.TakeOutbox(recipient)) {
                ServerMsg msg;
                REQUIRE(Decode(bytes.data(), bytes.size(), msg));
                view.OnMessage(msg, now);
            }
            view.Update(now);
        };
        auto step = [&] {
            host.Step();
            deliver(side, player);
            deliver(Opponent(side), opponent);
        };
        deliver(side, player);
        deliver(Opponent(side), opponent);
        step();
        const Hand opening = host.match().hand(side);
        CHECK(opening == host.match().hand(Opponent(side)));
        const WeaponType rotation[]{WeaponType::BreachRig, WeaponType::DrumTeam, WeaponType::RelayPair, WeaponType::AxleGuard, WeaponType::SignalJam};
        for (int i = 0; i < 5; ++i) {
            const auto card = rotation[i];
            const auto next = rotation[(i + 1) % 5];
            while (host.match().elixir(side) < CardCostPoints(card)) step();
            CHECK(player.hand()[3].type == card);
            CHECK(player.next_card() == next);
            const int col = 2 + i * 2;
            const int row = (side == Side::White) != (card == WeaponType::SignalJam) ? 15 : 4;
            const auto place = player.RequestPlace(3, col, row);
            REQUIRE(place.has_value());
            const auto before = host.match().elixir(side);
            const auto tick = host.match().tick();
            host.OnClientMessage(side, *place);
            step();
            CHECK(host.match().elixir(side) == Regenerate(before, tick, 0, config.duration_ticks) - CardCostPoints(card));
            for (int n = 0; n < 7; ++n) step();
            CHECK(player.ghosts().empty());
            CHECK(player.hand()[3].type == next);
            CHECK(opponent.next_card() == WeaponType::DrumTeam);
            CHECK(host.match().hand(Opponent(side)) == opening);
            for (const auto* view : {&player, &opponent}) {
                CHECK(std::count_if(view->infantry().begin(), view->infantry().end(), [&](const InfantryState& u) {
                    return u.side == side && u.type == card && u.health == Card(card).health;
                }) == Card(card).members);
                if (card == WeaponType::SignalJam) {
                    REQUIRE(view->signals().size() == 1);
                    CHECK(view->signals().front().side == side);
                    CHECK(view->signals().front().row == row);
                }
                CHECK(view->checksum_mismatches() == 0);
            }
        }
        CHECK(host.match().hand(side) == opening);
    }
}

TEST_CASE("setup and rejected placements preserve the live reserve") {
    MatchConfig config;
    Match match(config);
    const Hand opening = match.hand(Side::White);
    std::vector<Event> events;
    match.SubmitPlace(Side::White, 1, 3, 3, 15, WeaponType::BreachRig);
    match.Step(events);
    REQUIRE(std::get<EvPlaceResult>(events.front()).err == PlaceError::SetupArtilleryOnly);
    CHECK(match.hand(Side::White) == opening);
    match.SubmitPlace(Side::White, 2, 0, 3, 15, WeaponType::Cannon);
    match.Step(events);
    CHECK(match.weapons().size() == 1);
    CHECK(match.hand(Side::White) == opening);
    CHECK(match.next_card(Side::White) == WeaponType::DrumTeam);
}

TEST_CASE("counter matchups hold when board position and deployment order are reversed") {
    struct Matchup { WeaponType attacker, defender; };
    for (const auto pair : {Matchup{WeaponType::DrumTeam, WeaponType::Infantry},
                            Matchup{WeaponType::Infantry, WeaponType::AxleGuard},
                            Matchup{WeaponType::AxleGuard, WeaponType::BreachRig}}) {
        for (Side side : {Side::White, Side::Black}) {
            MatchConfig config;
            config.countdown_ticks = 0;
            config.start_elixir = kMaxElixirPoints;
            Match match(config);
            for (const Side owner : {Side::White, Side::Black}) {
                const WeaponType card = owner == side ? pair.attacker : pair.defender;
                // Isolate these two cards in legal opening slots for the matchup.
                const_cast<Hand&>(match.hand(owner))[3] = card;
                match.SubmitPlace(owner, 1, 3, 6, owner == Side::White ? 11 : 8, card);
            }
            std::vector<Event> events;
            for (int tick = 0; tick < 400; ++tick) {
                events.clear();
                match.Step(events);
            }
            REQUIRE_FALSE(match.infantry().empty());
            for (const auto& unit : match.infantry()) CHECK(unit.side == side);
            CHECK(match.bases()[(int)side].health == kBaseMaxHealth);
        }
    }
}

TEST_CASE("the rig ignores a closer mobile decoy and shoots the enemy emplacement") {
    MatchConfig config;
    config.countdown_ticks = 0;
    config.place_cooldown_ticks = 0;
    config.start_elixir = kMaxElixirPoints;
    Match match(config);
    match.SubmitPlace(Side::White, 1, 3, 6, 10, WeaponType::BreachRig);
    match.SubmitPlace(Side::Black, 1, 2, 6, 9, WeaponType::Infantry);
    match.SubmitPlace(Side::Black, 2, 1, 8, 9, WeaponType::SCannon);
    std::vector<Event> events;
    match.Step(events);
    REQUIRE(match.infantry().size() == 4);
    REQUIRE(match.weapons().size() == 1);
    const auto id = match.weapons()[0].id;
    CHECK(match.infantry()[0].target_kind == CombatTargetKind::Weapon);
    CHECK(match.infantry()[0].target_id == id);
    for (int i = 0; i < 120; ++i) {
        events.clear();
        match.Step(events);
        if (std::any_of(events.begin(), events.end(), [&](const Event& e) {
            const auto* hit = std::get_if<EvWeaponHit>(&e);
            return hit && !hit->proj_id && hit->weapon_id == id;
        })) return;
    }
    FAIL("rig failed to damage its structure target");
}

TEST_CASE("splash hits each nearby enemy once and spares allies and distant scouts") {
    MatchConfig config;
    config.countdown_ticks = 0;
    Match match(config);
    auto& units = const_cast<std::vector<InfantryState>&>(match.infantry());
    auto add = [&](WeaponType type, Side side, Vec2 pos) {
        InfantryState u;
        u.id = 10 + (uint32_t)units.size();
        u.type = type; u.side = side; u.pos = pos; u.health = Card(type).health;
        u.cooldown = 10;
        units.push_back(u);
    };
    add(WeaponType::DrumTeam, Side::White, {200, 440});
    add(WeaponType::RelayPair, Side::Black, {200, 345});
    add(WeaponType::RelayPair, Side::Black, {219, 345});
    add(WeaponType::Infantry, Side::White, {210, 339});
    add(WeaponType::RelayPair, Side::Black, {250, 345});
    units.front().cooldown = 0;
    std::vector<Event> events;
    match.Step(events);
    REQUIRE(units.size() == 5);
    CHECK(units[1].health == Card(WeaponType::RelayPair).health - Card(WeaponType::DrumTeam).damage);
    CHECK(units[2].health == units[1].health);
    CHECK(units[3].health == Card(WeaponType::Infantry).health);
    CHECK(units[4].health == Card(WeaponType::RelayPair).health);
}

TEST_CASE("mobile formation caps count bodies and the bot can identify an armor counter") {
    const Grid grid = Grid::Initial();
    std::vector<InfantryState> units(kMaxInfantryPerSide - 1);
    for (auto& u : units) u.pos = {65, 710};
    CHECK(ValidateInfantryPlacement(grid, Side::White, 4, 12, units, WeaponType::RelayPair) == PlaceError::UnitLimit);
    CHECK(ValidateInfantryPlacement(grid, Side::White, 4, 12, units, WeaponType::BreachRig) == PlaceError::Ok);
    units.resize(1);
    units[0].type = WeaponType::BreachRig;
    const Hand hand{WeaponType::Infantry,WeaponType::Cannon,WeaponType::DrumTeam,WeaponType::AxleGuard};
    const auto response = CompanyResponse(Side::Black, units, hand);
    REQUIRE(response.has_value());
    CHECK(hand[response->slot] == WeaponType::AxleGuard);
    CHECK(response->col == 1);
}

TEST_CASE("signal markers warn both sides before interrupting enemy fire and have no HQ damage") {
    for (const auto caster : {Side::White, Side::Black}) {
        MatchConfig config;
        config.countdown_ticks = 0;
        Match m(config);
        const auto enemy = Opponent(caster);
        const int row = caster == Side::White ? 17 : 2;
        const auto center = CellCenter(6, row);
        auto& units = const_cast<std::vector<InfantryState>&>(m.infantry());
        for (const auto owner : {enemy, caster, enemy}) {
            InfantryState rig;
            rig.id = 20 + (uint32_t)units.size(); rig.type = WeaponType::BreachRig;
            rig.side = owner; rig.health = Card(rig.type).health;
            rig.pos = center;
            units.push_back(rig);
        }
        units[2].pos.x += 2 * kSignalRadius;  // outside the warning marker
        const_cast<Hand&>(m.hand(caster))[3] = WeaponType::SignalJam;
        m.SubmitPlace(caster, 1, 3, 6, row, WeaponType::SignalJam);
        std::vector<Event> events;
        for (int tick = 0; tick < kSignalDelay; ++tick) {
            events.clear();
            m.Step(events);
            REQUIRE(units[0].jam_ticks == 0);
            const auto& state = std::get<EvBattleState>(events.back());
            REQUIRE(state.signals.size() == 1);
            CHECK(state.signals[0].ticks_left == kSignalDelay - tick);
        }
        const auto protected_health = m.bases()[(int)caster].health;
        // Isolate the ready rig's next shot on the activation tick.
        units[0].cooldown = 0;
        for (int tick = 0; tick < kJamDuration; ++tick) {
            events.clear();
            m.Step(events);
            CHECK(units[0].jam_ticks == kJamDuration - tick - 1);
            CHECK(units[1].jam_ticks == 0);
            CHECK(units[2].jam_ticks == 0);
            CHECK(m.bases()[(int)caster].health == protected_health);
            CHECK(std::get<EvBattleState>(events.back()).signals.empty());
        }
        events.clear();
        m.Step(events);
        CHECK(m.bases()[(int)caster].health == protected_health - Card(WeaponType::BreachRig).damage);
    }
}

TEST_CASE("a signal drop needs a board cell but never needs deployment space") {
    Grid grid = Grid::Initial();
    grid.MarkWeapon(4, 4);
    CHECK(ValidateCardPlacement(grid, Side::White, 4, 4, {}, WeaponType::SignalJam) == PlaceError::Ok);
    CHECK(ValidateCardPlacement(grid, Side::White, kCols, 4, {}, WeaponType::SignalJam) == PlaceError::OutOfBounds);
    auto start = MsgMatchStart{1, Side::White, 120, 600,
        {WeaponType::Cannon, WeaponType::SCannon, WeaponType::SignalJam, WeaponType::BreachRig}};
    MatchView view(0);
    view.OnMessage(start, 0);
    CHECK(view.CheckPlace(2, 4, 4) == PlaceError::SetupArtilleryOnly);
}
