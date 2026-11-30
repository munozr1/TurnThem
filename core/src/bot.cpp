#include "tt/bot.h"
#include <cmath>
#include <limits>
#include <vector>

namespace tt {
namespace {

float DistanceSquared(Vec2 a, Vec2 b) {
    const float dx = a.x - b.x, dy = a.y - b.y;
    return dx * dx + dy * dy;
}

} // namespace

std::optional<BotChoice> ChooseBotPlacement(const Grid& grid, Side side, std::mt19937_64& rng,
                                            const std::function<bool(int, int)>& allowed) {
    // how far toward the enemy a row is, from this side's point of view
    auto forward = [side](int row) { return side == Side::White ? kRows - 1 - row : row; };

    std::vector<BotChoice> candidates;
    int best = -1;
    for (int row = 0; row < kRows; row++) {
        for (int col = 0; col < kCols; col++) {
            if (allowed ? !allowed(col, row) : ValidatePlacement(grid, side, col, row) != PlaceError::Ok) continue;
            candidates.push_back({(uint8_t)col, (uint8_t)row});
            if (forward(row) > best) best = forward(row);
        }
    }
    // Favor central firing lanes so artillery can threaten the opposing HQ.
    std::vector<BotChoice> front;
    for (const BotChoice& c : candidates)
        if (forward(c.row) >= best - 2) {
            front.push_back(c);
            if (c.col >= kCols / 2 - 1 && c.col <= kCols / 2 + 1) {
                front.push_back(c);
                front.push_back(c);
            }
        }
    if (front.empty()) return std::nullopt;
    return front[rng() % front.size()];
}

std::optional<BotTacticChoice> ChooseBotTactic(const Grid& grid, Side side,
    const std::vector<InfantryState>& infantry, const std::vector<WeaponState>& weapons,
    const TacticsState& tactics, ElixirPoints available) {
    auto can_command = [side](const InfantryState& unit) {
        return unit.side == side && unit.health > 0 && unit.trench_id == 0 && !unit.exiting_trench;
    };
    int allies = 0, mobile = 0;
    for (const auto& unit : infantry) {
        allies += unit.side == side && unit.health > 0;
        mobile += can_command(unit);
    }
    if (!mobile) return std::nullopt;
    // A depleted force saves enough for another squad. An established squad
    // may buy a timely maneuver, but never spends its final supply point.
    const int reserve = allies < kSquadSize ? CardCost(WeaponType::Infantry) : 1;
    auto ready = [&](TacticType type) {
        return tactics.cooldowns[(int)side][(int)type] == 0 &&
               available >= ElixirToPoints(TacticCost(type) + reserve);
    };
    auto choice = [&](TacticType type, Vec2 pos) -> std::optional<BotTacticChoice> {
        int col, row;
        if (!ready(type) || !CellAt(pos, col, row)) return std::nullopt;
        // At an exact cell boundary, break the tie in the owner's frame so
        // opposing squads place equivalent screens on the mirrored field.
        if (side == Side::White) {
            if (col > 0 && pos.x == col * kCell) --col;
            if (row > 0 && pos.y == row * kCell) --row;
        }
        if (ValidateTactic(grid, side, type, col, row, infantry) != TacticError::Ok) return std::nullopt;
        return BotTacticChoice{type, (uint8_t)col, (uint8_t)row};
    };
    auto active_order = [](const InfantryState& unit, InfantryOrder order) {
        return unit.order == order && unit.order_ticks > 0;
    };

    const auto& drop = tactics.drop;
    if (drop.phase == SupplyDropPhase::Available || drop.phase == SupplyDropPhase::Incoming) {
        bool assigned = false, passing_through = false, assaulting = false;
        for (const auto& unit : infantry) {
            if (unit.side != side || unit.health == 0) continue;
            const bool inside = DistanceSquared(unit.pos, drop.pos) <= kDropRadius * kDropRadius;
            // A garrison already in the capture circle needs no area command.
            if (unit.trench_id != 0) { assigned |= inside; continue; }
            if (unit.exiting_trench) continue;
            assigned |= active_order(unit, InfantryOrder::Rally) &&
                        DistanceSquared(unit.order_pos, drop.pos) <= kDropRadius * kDropRadius;
            assigned |= inside && active_order(unit, InfantryOrder::Hold);
            passing_through |= inside && unit.order_ticks == 0;
            assaulting |= DistanceSquared(unit.pos, drop.pos) <= kRallyRadius * kRallyRadius &&
                          active_order(unit, InfantryOrder::Assault);
        }
        // Rally already keeps its recipients at the destination long enough
        // to claim. Do not replace it every decision or cancel an active push.
        if (!assigned && !assaulting) {
            if (passing_through && drop.phase == SupplyDropPhase::Available)
                if (auto hold = choice(TacticType::Hold, drop.pos)) return hold;
            std::optional<BotTacticChoice> rally;
            float nearest = std::numeric_limits<float>::infinity();
            float shortest_approach = nearest;
            for (int row = 0; row < kRows; row++) {
                for (int col = 0; col < kCols; col++) {
                    const Vec2 pos = CellCenter(col, row);
                    const float distance = DistanceSquared(pos, drop.pos);
                    // An occupied drop cell can still be reached from its edge.
                    if (distance > (kDropRadius - kInfantryRadius) * (kDropRadius - kInfantryRadius) ||
                        distance > nearest) continue;
                    float approach = std::numeric_limits<float>::infinity();
                    for (const auto& unit : infantry)
                        if (can_command(unit))
                            approach = std::min(approach, DistanceSquared(unit.pos, pos));
                    if (distance == nearest && approach >= shortest_approach) continue;
                    if (auto candidate = choice(TacticType::Rally, pos)) {
                        nearest = distance;
                        shortest_approach = approach;
                        rally = candidate;
                    }
                }
            }
            if (rally) return rally;
        }
    }

    std::optional<BotTacticChoice> best;
    float best_score = -1;
    for (const auto& anchor : infantry) {
        if (!can_command(anchor) || anchor.order_ticks != 0) continue;
        int col, row;
        if (!CellAt(anchor.pos, col, row)) continue;
        const Vec2 center = CellCenter(col, row);
        int group = 0;
        bool commanded = false;
        for (const auto& unit : infantry) {
            if (!can_command(unit) || DistanceSquared(unit.pos, center) > kOrderRadius * kOrderRadius) continue;
            group++;
            commanded |= unit.order_ticks > 0;
        }
        if (group < kSquadSize || commanded) continue;
        Vec2 enemy{};
        float threat_distance = std::numeric_limits<float>::infinity();
        auto consider = [&](Vec2 pos, float range) {
            const float distance = DistanceSquared(center, pos);
            if (distance <= range * range && distance < threat_distance) {
                threat_distance = distance;
                enemy = pos;
            }
        };
        for (const auto& unit : infantry)
            if (unit.side != side && unit.health > 0) consider(unit.pos, kInfantryAcquireRange);
        // Smoke interrupts sentry targeting. A dumb Cannon keeps firing blind,
        // so it alone is not a reason to spend supplies on a smoke screen.
        for (const auto& weapon : weapons)
            if (weapon.side != side && weapon.health > 0 && weapon.type == WeaponType::SCannon)
                consider(CellCenter(weapon.col, weapon.row), kSCannonRange);
        if (!std::isfinite(threat_distance)) continue;

        std::optional<BotTacticChoice> candidate;
        if (!HasVisibility(center, enemy, tactics.smokes)) {
            candidate = choice(TacticType::Assault, center);
        } else if (ready(TacticType::Smoke)) {
            const float distance = std::sqrt(threat_distance);
            const float advance = std::min(60.0f, distance * 0.5f);
            if (distance > kSmokeCloseRange) {
                const Vec2 smoke{center.x + (enemy.x - center.x) * advance / distance,
                                 center.y + (enemy.y - center.y) * advance / distance};
                candidate = choice(TacticType::Smoke, smoke);
            }
        }
        if (!candidate && threat_distance <= kOrderRadius * kOrderRadius)
            candidate = choice(TacticType::Assault, center);
        const float forward = side == Side::White ? kBoardH - center.y : center.y;
        const float score = group * 1000.0f + forward - std::sqrt(threat_distance);
        if (candidate && score > best_score) { best = candidate; best_score = score; }
    }
    return best;
}

std::optional<BotTrenchReleaseChoice> ChooseBotTrenchRelease(const Grid& grid, Side side,
    const std::vector<InfantryState>& infantry, const std::vector<WeaponState>& weapons,
    const std::vector<TrenchState>& trenches, const TacticsState& tactics) {
    for (const auto& soldier : infantry) {
        if (soldier.side != side || soldier.health == 0 || soldier.exiting_trench ||
            !IsInTrench(soldier, trenches)) continue;
        const auto& drop = tactics.drop;
        if ((drop.phase == SupplyDropPhase::Incoming || drop.phase == SupplyDropPhase::Available) &&
            DistanceSquared(soldier.pos, drop.pos) <= kDropRadius * kDropRadius) continue;
        auto can_attack = [&](Vec2 enemy) {
            return DistanceSquared(soldier.pos, enemy) <= kInfantryRange * kInfantryRange &&
                   HasVisibility(soldier.pos, enemy, tactics.smokes);
        };
        bool engaged = can_attack(BaseCenter(Opponent(side)));
        for (const auto& other : infantry)
            if (other.side != side && other.health > 0 && can_attack(other.pos)) engaged = true;
        for (const auto& weapon : weapons)
            if (weapon.side != side && weapon.health > 0 && can_attack(CellCenter(weapon.col, weapon.row))) engaged = true;
        if (engaged || ValidateTrenchRelease(grid, side, soldier.id, soldier.trench_id, infantry, trenches) !=
                       TrenchReleaseError::Ok) continue;
        return BotTrenchReleaseChoice{soldier.id, soldier.trench_id};
    }
    return std::nullopt;
}

} // namespace tt
