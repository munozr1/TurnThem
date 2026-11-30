#include "tt/match.h"
#include <algorithm>
#include <cmath>
#include <limits>
#include "tt/collision.h"

namespace tt {
namespace {

float DistanceSquared(Vec2 a, Vec2 b) {
    const float dx = a.x - b.x, dy = a.y - b.y;
    return dx * dx + dy * dy;
}

// Test the full swept segment so fast shells cannot skip small infantry.
bool SegmentCircle(Vec2 from, Vec2 to, Vec2 center, float radius, float& t) {
    const Vec2 offset{from.x - center.x, from.y - center.y};
    const Vec2 delta{to.x - from.x, to.y - from.y};
    const float c = offset.x * offset.x + offset.y * offset.y - radius * radius;
    if (c <= 0) { t = 0; return true; }
    const float a = delta.x * delta.x + delta.y * delta.y;
    if (a <= 0) return false;
    const float b = offset.x * delta.x + offset.y * delta.y;
    const float discriminant = b * b - a * c;
    if (discriminant < 0) return false;
    t = (-b - std::sqrt(discriminant)) / a;
    return t >= 0 && t <= 1;
}

bool CanStand(const Grid& grid, Vec2 pos) {
    if (pos.x < kInfantryRadius || pos.x > kBoardW - kInfantryRadius ||
        pos.y < kInfantryRadius || pos.y > kBoardH - kInfantryRadius) return false;
    for (int row = 0; row < kRows; row++) {
        for (int col = 0; col < kCols; col++) {
            if (!grid.at(col, row).occupied) continue;
            const float dx = pos.x - std::clamp(pos.x, (float)col * kCell, (float)(col + 1) * kCell);
            const float dy = pos.y - std::clamp(pos.y, (float)row * kCell, (float)(row + 1) * kCell);
            if (dx * dx + dy * dy < kInfantryRadius * kInfantryRadius) return false;
        }
    }
    for (Side side : {Side::White, Side::Black}) {
        const float r = kBaseRadius + kInfantryRadius;
        if (DistanceSquared(pos, BaseCenter(side)) < r * r) return false;
    }
    return true;
}

Vec2 RallyDestination(const Grid& grid, Vec2 center, Vec2 desired, Vec2 fallback,
                      Side side, const std::vector<Vec2>& assigned) {
    Vec2 best = fallback;
    float nearest = std::numeric_limits<float>::infinity();
    const float facing = side == Side::White ? 1.0f : -1.0f;
    // Near walls or guns, find separate landing spots rather than stacking the
    // entire formation on the anchor. Rotating tie order preserves symmetry.
    for (int row = -4; row <= 4; row++) {
        for (int col = -4; col <= 4; col++) {
            const Vec2 candidate{center.x + col * 18 * facing, center.y + row * 18 * facing};
            const float distance = DistanceSquared(candidate, desired);
            if (distance >= nearest || !CanStand(grid, candidate)) continue;
            bool free = true;
            for (Vec2 other : assigned)
                if (DistanceSquared(candidate, other) < 18 * 18) free = false;
            if (!free) continue;
            best = candidate;
            nearest = distance;
        }
    }
    return best;
}

// BFS over the small existing grid. Neighbour order rotates with the owner.
bool NextWaypoint(const Grid& grid, const InfantryState& soldier, Vec2 target,
                  const std::vector<InfantryState>& infantry, Vec2& waypoint, bool exact = false,
                  float stopping_range = kInfantryRange) {
    int col, row;
    if (!CellAt(soldier.pos, col, row)) return false;
    constexpr int cells = kCols * kRows;
    std::array<int, cells> previous;
    previous.fill(-1);
    std::array<int, cells> queue{};
    const int start = row * kCols + col;
    int read = 0, count = 0, goal = -1;
    queue[count++] = start;
    previous[start] = start;
    const int forward = soldier.side == Side::White ? -1 : 1;
    const int dc[4] = {0, forward, -forward, 0};
    const int dr[4] = {forward, 0, 0, -forward};
    // A soldier already firing holds its position. Route around that cell
    // rather than queue forever outside attack range behind a stationary ally.
    auto held = [&](int c, int r) {
        for (const auto& other : infantry) {
            if (other.id == soldier.id || other.side != soldier.side || other.health == 0 ||
                other.phase != InfantryPhase::Attacking) continue;
            if (exact && soldier.order == InfantryOrder::Rally && other.order == InfantryOrder::Rally) continue;
            int oc, orow;
            if (CellAt(other.pos, oc, orow) && oc == c && orow == r) return true;
        }
        return false;
    };
    Vec2 goal_position{};
    while (read < count) {
        const int cell = queue[read++], c = cell % kCols, r = cell / kCols;
        Vec2 candidate = exact ? target : CellCenter(c, r);
        if (!exact && stopping_range < kCell) {
            // In smoke, infantry must approach to point-blank distance. The
            // near edge of a passable cell may be closer than its center.
            candidate = {std::clamp(target.x, c * kCell + kInfantryRadius, (c + 1) * kCell - kInfantryRadius),
                         std::clamp(target.y, r * kCell + kInfantryRadius, (r + 1) * kCell - kInfantryRadius)};
            if (!CanStand(grid, candidate)) {
                const Vec2 center = CellCenter(c, r);
                const float length = std::hypot(center.x - target.x, center.y - target.y);
                if (length > 0) {
                    candidate = {target.x + (center.x - target.x) * stopping_range / length,
                                 target.y + (center.y - target.y) * stopping_range / length};
                    candidate.x = std::clamp(candidate.x, c * kCell + kInfantryRadius, (c + 1) * kCell - kInfantryRadius);
                    candidate.y = std::clamp(candidate.y, r * kCell + kInfantryRadius, (r + 1) * kCell - kInfantryRadius);
                }
            }
        }
        const bool reached = exact ? c == (int)(target.x / kCell) && r == (int)(target.y / kCell)
                                   : DistanceSquared(candidate, target) <= stopping_range * stopping_range && CanStand(grid, candidate);
        if (!held(c, r) && reached) {
            goal = cell;
            goal_position = candidate;
            break;
        }
        for (int i = 0; i < 4; i++) {
            const int nc = c + dc[i], nr = r + dr[i];
            if (!Grid::InBounds(nc, nr) || grid.at(nc, nr).occupied || held(nc, nr)) continue;
            // If we share the firing ally's cell, exit sideways or retreat
            // around it. Advancing to the next row would walk through it.
            if (cell == start && held(c, r) && nc == c && nr == r + forward) continue;
            const int next = nr * kCols + nc;
            if (previous[next] >= 0) continue;
            previous[next] = cell;
            queue[count++] = next;
        }
    }
    if (goal < 0) return false;
    const int destination = goal;
    while (previous[goal] != start && goal != start) goal = previous[goal];
    waypoint = CellCenter(goal % kCols, goal / kCols);
    if (goal == destination) waypoint = goal_position;
    if (held(col, row) && goal % kCols != col) waypoint.y = soldier.pos.y;
    return true;
}

void AdvanceInfantry(InfantryState& soldier, Vec2 waypoint, const Grid& grid,
                     const std::vector<InfantryState>& infantry) {
    Vec2 move{waypoint.x - soldier.pos.x, waypoint.y - soldier.pos.y};
    const float length = std::hypot(move.x, move.y);
    const float step = kInfantrySpeed * kDt * (soldier.order == InfantryOrder::Assault ? kAssaultSpeedMultiplier : 1.0f);
    if (length > step) { move.x *= step / length; move.y *= step / length; }
    Vec2 next{soldier.pos.x + move.x, soldier.pos.y + move.y};
    // Local separation preserves formation readability without moving others.
    for (int pass = 0; pass < 2; pass++) {
        for (const auto& other : infantry) {
            if (other.id == soldier.id || other.health == 0) continue;
            Vec2 apart{next.x - other.pos.x, next.y - other.pos.y};
            float distance = std::hypot(apart.x, apart.y);
            const float separation = 2.0f * kInfantryRadius;
            if (distance >= separation) continue;
            if (distance < 0.001f) { apart = {soldier.id < other.id ? -1.0f : 1.0f, 0}; distance = 1; }
            const float push = std::min(step, separation - distance);
            next.x += apart.x * push / distance;
            next.y += apart.y * push / distance;
        }
    }
    if (CanStand(grid, next)) soldier.pos = next;
    else if (CanStand(grid, {next.x, soldier.pos.y})) soldier.pos.x = next.x;
    else if (CanStand(grid, {soldier.pos.x, next.y})) soldier.pos.y = next.y;
}

} // namespace

bool OutOfBounds(Vec2 p) {
    return p.x < -kOutOfBoundsMargin || p.x > kBoardW + kOutOfBoundsMargin ||
           p.y < -kOutOfBoundsMargin || p.y > kBoardH + kOutOfBoundsMargin;
}

Match::Match(const MatchConfig& config) : config_(config), grid_(Grid::Initial()), rng_(config.seed) {
    config_.start_elixir = std::clamp(config.start_elixir, ElixirPoints{0}, kMaxElixirPoints);
    config_.setup_elixir = std::clamp(config.setup_elixir, ElixirPoints{0}, kMaxElixirPoints);
    elixir_ = {config_.start_elixir, config_.start_elixir};
    setup_elixir_ = {config_.setup_elixir, config_.setup_elixir};
    for (Hand& hand : hands_) hand = {WeaponType::Cannon, WeaponType::SCannon, WeaponType::Infantry, WeaponType::Trench};
}

WeaponType Match::DrawCard(bool setup) {
    if (setup) {
        constexpr WeaponType cards[] = {WeaponType::Cannon, WeaponType::SCannon, WeaponType::Trench};
        return cards[rng_() % 3];
    }
    return (WeaponType)(rng_() % (uint64_t)WeaponType::Count);
}

void Match::SubmitPlace(Side side, uint32_t req_id, uint8_t slot, uint8_t col, uint8_t row,
                        WeaponType expected, std::optional<bool> setup) {
    pending_.push_back({side, req_id, slot, col, row, expected, setup.value_or(tick_ < start_tick())});
}

void Match::Forfeit(Side side) {
    if (!ended_ && forfeit_side_ < 0) forfeit_side_ = (int)side;
}

void Match::SubmitTactic(Side side, uint32_t req_id, TacticType type, uint8_t col, uint8_t row) {
    pending_tactics_.push_back({side, req_id, type, col, row});
}

void Match::SubmitTrenchRelease(Side side, uint32_t req_id, uint32_t soldier_id, uint32_t trench_id) {
    pending_trench_releases_.push_back({side, req_id, soldier_id, trench_id});
}

void Match::ApplyTrenchReleases(std::vector<Event>& events) {
    for (const auto& request : pending_trench_releases_) {
        const TrenchReleaseError error = phase() == MatchPhase::Combat
            ? ValidateTrenchRelease(grid_, request.side, request.soldier_id, request.trench_id, infantry_, trenches_)
            : TrenchReleaseError::NotRunning;
        if (error == TrenchReleaseError::Ok) {
            auto unit = std::find_if(infantry_.begin(), infantry_.end(),
                [&](const InfantryState& soldier) { return soldier.id == request.soldier_id; });
            const Vec2 exit = *TrenchExitPosition(grid_, *unit, request.trench_id, trenches_, infantry_);
            ReleaseTrench(*unit, trenches_);
            unit->dismissed_trench_id = request.trench_id;
            unit->exiting_trench = true;
            unit->trench_exit_pos = exit;
            unit->trench_reentry_ticks = 0; // the dismissed trench, rather than all cover, is bypassed
            unit->order = InfantryOrder::Advance;
            unit->order_ticks = 0;
            unit->phase = InfantryPhase::Advancing;
            unit->target_kind = CombatTargetKind::None;
            unit->target_id = 0;
            events.push_back(EvTrenchReleased{request.req_id, request.side, request.soldier_id, request.trench_id});
        }
        events.push_back(EvTrenchReleaseResult{request.side, request.req_id, error});
    }
    pending_trench_releases_.clear();
}

void Match::ApplyTactics(std::vector<Event>& events) {
    for (const auto& request : pending_tactics_) {
        TacticError error = phase() == MatchPhase::Combat
            ? ValidateTactic(grid_, request.side, request.type, request.col, request.row, infantry_)
            : TacticError::NotRunning;
        const int owner = (int)request.side, type = (int)request.type;
        if (error == TacticError::Ok && tactics_.cooldowns[owner][type] > 0) error = TacticError::Cooldown;
        const ElixirPoints cost = ElixirToPoints(TacticCost(request.type));
        if (error == TacticError::Ok && elixir_[owner] < cost) error = TacticError::NotEnoughSupplies;
        if (error == TacticError::Ok) {
            const Vec2 point = CellCenter(request.col, request.row);
            elixir_[owner] -= cost;
            tactics_.cooldowns[owner][type] = TacticCooldown(request.type);
            if (request.type == TacticType::Smoke) {
                tactics_.smokes.push_back({next_weapon_id_++, request.side, point, kSmokeTicks});
            } else {
                std::vector<InfantryState*> selected;
                const float radius = TacticRadius(request.type);
                for (auto& soldier : infantry_)
                    if (soldier.side == request.side && soldier.health > 0 && soldier.trench_id == 0 &&
                        !soldier.exiting_trench && DistanceSquared(point, soldier.pos) <= radius * radius)
                        selected.push_back(&soldier);
                const int width = std::min(5, (int)selected.size());
                const int rows = ((int)selected.size() + 4) / 5;
                const float facing = request.side == Side::White ? 1.0f : -1.0f;
                std::vector<Vec2> destinations;
                for (size_t i = 0; i < selected.size(); i++) {
                    auto& soldier = *selected[i];
                    soldier.order = request.type == TacticType::Assault ? InfantryOrder::Assault
                                  : request.type == TacticType::Hold ? InfantryOrder::Hold : InfantryOrder::Rally;
                    soldier.order_ticks = TacticDuration(request.type);
                    soldier.order_pos = soldier.pos;
                    if (soldier.order == InfantryOrder::Assault || soldier.order == InfantryOrder::Rally) {
                        soldier.target_kind = CombatTargetKind::None;
                        soldier.target_id = 0;
                        soldier.phase = InfantryPhase::Advancing;
                    }
                    if (soldier.order == InfantryOrder::Rally) {
                        const Vec2 destination{point.x + ((int)i % 5 - (width - 1) * 0.5f) * 18 * facing,
                                               point.y + ((int)i / 5 - (rows - 1) * 0.5f) * 18 * facing};
                        soldier.order_pos = RallyDestination(grid_, point, destination, soldier.pos, request.side, destinations);
                        destinations.push_back(soldier.order_pos);
                    }
                    if (soldier.order == InfantryOrder::Assault)
                        soldier.cooldown = std::min(soldier.cooldown, kAssaultAttackTicks);
                }
            }
            events.push_back(EvTacticUsed{request.req_id, request.side, request.type, request.col, request.row});
        }
        events.push_back(EvTacticResult{request.side, request.req_id, error});
    }
    pending_tactics_.clear();
}

PlaceError Match::CheckPlace(const PendingPlace& place) const {
    const bool setup = tick_ < start_tick();
    if (place.setup != setup) return PlaceError::NotRunning;
    if (place.slot >= kHandSize) return PlaceError::BadSlot;
    if (hand(place.side)[place.slot] != place.expected) return PlaceError::HandMismatch;
    if (setup && place.expected == WeaponType::Infantry) return PlaceError::SetupArtilleryOnly;
    const int64_t last = last_place_tick_[(int)place.side];
    if (last >= 0 && (int64_t)tick_ - last < (int64_t)config_.place_cooldown_ticks) return PlaceError::RateLimited;
    const PlaceError err = place.expected == WeaponType::Infantry
        ? ValidateInfantryPlacement(grid_, place.side, place.col, place.row, infantry_)
        : place.expected == WeaponType::Trench
        ? ValidateTrenchPlacement(grid_, place.side, place.col, place.row, infantry_, trenches_)
        : ValidateArtilleryPlacement(grid_, place.side, place.col, place.row, infantry_, trenches_);
    if (err != PlaceError::Ok) return err;
    const ElixirPoints available = setup ? setup_elixir(place.side) : elixir(place.side);
    if (available < CardCostPoints(place.expected)) return PlaceError::NotEnoughElixir;
    return PlaceError::Ok;
}

void Match::End(EndReason reason, Winner winner, std::vector<Event>& events) {
    ended_ = true;
    pending_.clear();
    pending_tactics_.clear();
    pending_trench_releases_.clear();
    events.push_back(EvMatchEnded{reason, winner, bases_[0].health, bases_[1].health});
}

void Match::StepInfantry(std::vector<Event>& events) {
    // Resolve stable IDs each time; erasure cannot leave a dangling target.
    auto target_position = [&](const InfantryState& soldier, Vec2& pos) {
        if (soldier.target_kind == CombatTargetKind::Weapon) {
            for (const auto& weapon : weapons_) {
                if (weapon.id == soldier.target_id && weapon.side != soldier.side && weapon.health > 0) {
                    pos = CellCenter(weapon.col, weapon.row); return true;
                }
            }
        } else if (soldier.target_kind == CombatTargetKind::Infantry) {
            for (const auto& other : infantry_) {
                if (other.id == soldier.target_id && other.side != soldier.side && other.health > 0) {
                    pos = other.pos; return true;
                }
            }
        } else if (soldier.target_kind == CombatTargetKind::Headquarters) {
            for (const auto& base : bases_) {
                if (base.id == soldier.target_id && base.side != soldier.side && base.health > 0) {
                    pos = base.pos; return true;
                }
            }
        }
        return false;
    };
    for (auto& soldier : infantry_) {
        if (soldier.health == 0) continue;
        if (soldier.cooldown > 0) soldier.cooldown--;
        if (soldier.order_ticks > 0 && --soldier.order_ticks == 0) soldier.order = InfantryOrder::Advance;
        if (soldier.trench_reentry_ticks > 0) soldier.trench_reentry_ticks--;
        if (soldier.dismissed_trench_id != 0) {
            bool nearby = false;
            for (const auto& trench : trenches_) {
                if (trench.id != soldier.dismissed_trench_id) continue;
                for (Vec2 slot : TrenchSlots(trench))
                    nearby |= DistanceSquared(soldier.pos, slot) <= kTrenchSeekRange * kTrenchSeekRange;
            }
            if (!nearby && !soldier.exiting_trench) soldier.dismissed_trench_id = 0;
        }
        if (soldier.exiting_trench) {
            soldier.phase = InfantryPhase::Advancing;
            if (const auto exit = TrenchExitPosition(grid_, soldier, soldier.dismissed_trench_id, trenches_, infantry_))
                soldier.trench_exit_pos = *exit;
            const Vec2 previous = soldier.pos;
            // The exit is a neighbouring cell. Walk directly over its lip so
            // a diagonal exit does not route back through a blocked front cell.
            AdvanceInfantry(soldier, soldier.trench_exit_pos, grid_, infantry_);
            if (DistanceSquared(soldier.pos, previous) < 0.0001f) soldier.trench_idle_ticks++;
            else soldier.trench_idle_ticks = 0;
            if (DistanceSquared(soldier.pos, soldier.trench_exit_pos) <= kTrenchArrivalRadius * kTrenchArrivalRadius ||
                soldier.trench_idle_ticks >= kTrenchIdleTicks) {
                soldier.exiting_trench = false;
                soldier.trench_idle_ticks = 0;
            }
            continue;
        }
        if (soldier.trench_id != 0) {
            const auto trench = std::find_if(trenches_.begin(), trenches_.end(),
                [&](const TrenchState& t) { return t.id == soldier.trench_id; });
            if (trench == trenches_.end() || trench->dig_ticks < kTrenchBuildTicks ||
                soldier.trench_slot >= kTrenchCapacity || trench->slots[soldier.trench_slot] != soldier.id ||
                grid_.at(trench->col, trench->row).control != ControlFor(soldier.side))
                ReleaseTrench(soldier, trenches_);
        }
        if (soldier.trench_id == 0) {
            if (const auto slot = FindTrenchSlot(grid_, soldier, trenches_, infantry_)) {
                auto trench = std::find_if(trenches_.begin(), trenches_.end(),
                    [&](const TrenchState& t) { return t.id == slot->id; });
                trench->slots[slot->slot] = soldier.id;
                soldier.trench_id = slot->id;
                soldier.trench_slot = slot->slot;
                soldier.trench_idle_ticks = 0;
                soldier.order = InfantryOrder::Advance;
                soldier.order_ticks = 0;
            }
        }
        // Rally is a movement order: squads can flank or withdraw under fire,
        // then defend the destination until the short order expires.
        if (soldier.order == InfantryOrder::Rally && DistanceSquared(soldier.pos, soldier.order_pos) > 8 * 8) {
            soldier.phase = InfantryPhase::Advancing;
            soldier.target_kind = CombatTargetKind::None;
            soldier.target_id = 0;
            Vec2 waypoint;
            if (NextWaypoint(grid_, soldier, soldier.order_pos, infantry_, waypoint, true))
                AdvanceInfantry(soldier, waypoint, grid_, infantry_);
            continue;
        }
        const bool hold_position = soldier.order == InfantryOrder::Hold || soldier.order == InfantryOrder::Rally ||
                                   IsInTrench(soldier, trenches_);
        Vec2 target{};
        bool valid = target_position(soldier, target);
        if (valid && !HasVisibility(soldier.pos, target, tactics_.smokes)) valid = false;
        if (valid && hold_position && DistanceSquared(soldier.pos, target) > kInfantryRange * kInfantryRange) valid = false;
        if (valid && soldier.target_kind != CombatTargetKind::Headquarters &&
            DistanceSquared(soldier.pos, target) > 4 * kInfantryAcquireRange * kInfantryAcquireRange) valid = false;
        // HQ is the march objective until a local enemy is encountered. An
        // engaged soldier/gun stays targeted until dead or beyond pursuit range.
        if (!valid || (soldier.trench_id != 0 && IsInTrench(soldier, trenches_) &&
                       DistanceSquared(soldier.pos, target) > kInfantryRange * kInfantryRange) ||
                      (soldier.target_kind == CombatTargetKind::Headquarters &&
                        DistanceSquared(soldier.pos, target) > kInfantryRange * kInfantryRange)) {
            const float acquire = hold_position ? kInfantryRange : kInfantryAcquireRange;
            float nearest = acquire * acquire;
            CombatTargetKind kind = CombatTargetKind::None;
            uint32_t id = std::numeric_limits<uint32_t>::max();
            auto consider = [&](CombatTargetKind candidate_kind, uint32_t candidate_id, Vec2 pos) {
                if (!HasVisibility(soldier.pos, pos, tactics_.smokes)) return;
                const float distance = DistanceSquared(soldier.pos, pos);
                if (distance < nearest || (distance == nearest && candidate_id < id)) {
                    nearest = distance; kind = candidate_kind; id = candidate_id; target = pos;
                }
            };
            for (const auto& weapon : weapons_)
                if (weapon.side != soldier.side && weapon.health > 0)
                    consider(CombatTargetKind::Weapon, weapon.id, CellCenter(weapon.col, weapon.row));
            for (const auto& other : infantry_)
                if (other.side != soldier.side && other.health > 0)
                    consider(CombatTargetKind::Infantry, other.id, other.pos);
            if (kind == CombatTargetKind::None) {
                const auto& base = bases_[(int)Opponent(soldier.side)];
                kind = CombatTargetKind::Headquarters; id = base.id; target = base.pos;
            }
            soldier.target_kind = kind;
            soldier.target_id = id;
        }
        const bool visible = HasVisibility(soldier.pos, target, tactics_.smokes);
        if (soldier.trench_id != 0) {
            const auto trench = std::find_if(trenches_.begin(), trenches_.end(),
                [&](const TrenchState& t) { return t.id == soldier.trench_id; });
            const Vec2 slot = TrenchSlots(*trench)[soldier.trench_slot];
            if (DistanceSquared(soldier.pos, slot) > 0.001f) {
                // Reservations expire if crowding or obstacles stop the approach.
                soldier.phase = InfantryPhase::Advancing;
                Vec2 waypoint;
                if (++soldier.trench_idle_ticks >= kTrenchIdleTicks ||
                    !NextWaypoint(grid_, soldier, slot, infantry_, waypoint, true)) {
                    ReleaseTrench(soldier, trenches_);
                } else {
                    AdvanceInfantry(soldier, waypoint, grid_, infantry_);
                    if (DistanceSquared(soldier.pos, slot) <= 0.001f) soldier.trench_idle_ticks = 0;
                    continue;
                }
            } else if (!visible || DistanceSquared(soldier.pos, target) > kInfantryRange * kInfantryRange) {
                soldier.phase = InfantryPhase::Attacking; // hold the slot while scanning
                soldier.trench_idle_ticks = 0;
                continue; // occupied trenches are held until their soldier is tapped
            } else {
                soldier.trench_idle_ticks = 0;
            }
        }
        if (!visible || DistanceSquared(soldier.pos, target) > kInfantryRange * kInfantryRange) {
            if (hold_position) {
                soldier.phase = InfantryPhase::Attacking;
                continue;
            }
            soldier.phase = InfantryPhase::Advancing;
            Vec2 waypoint;
            // March through smoke toward a reachable HQ perimeter. Its body is
            // larger than the point-blank reveal radius; aiming for its center
            // would make the entire path search fail even from across the map.
            const float close_range = soldier.target_kind == CombatTargetKind::Headquarters
                ? std::max(kSmokeCloseRange, kBaseRadius + kInfantryRadius + 2) : kSmokeCloseRange;
            if (NextWaypoint(grid_, soldier, target, infantry_, waypoint, false, visible ? kInfantryRange : close_range))
                AdvanceInfantry(soldier, waypoint, grid_, infantry_);
            else { soldier.target_kind = CombatTargetKind::None; soldier.target_id = 0; }
            continue;
        }
        soldier.phase = InfantryPhase::Attacking;
        if (soldier.cooldown != 0) continue;
        soldier.cooldown = soldier.order == InfantryOrder::Assault ? kAssaultAttackTicks : kInfantryAttackTicks;
        events.push_back(EvCombatFx{CombatFxKind::Rifle, soldier.side, soldier.pos, target});
        if (soldier.target_kind == CombatTargetKind::Weapon) {
            auto weapon = std::find_if(weapons_.begin(), weapons_.end(), [&](const WeaponState& w) { return w.id == soldier.target_id; });
            if (weapon == weapons_.end()) continue;
            weapon->health = (uint16_t)std::max(0, (int)weapon->health - kInfantryDamage);
            events.push_back(EvWeaponHit{0, weapon->id, weapon->health, target});
            if (weapon->health == 0) {
                events.push_back(EvCombatFx{CombatFxKind::Destroyed, weapon->side, target, target});
                grid_.RemoveWeapon(weapon->col, weapon->row); weapons_.erase(weapon);
            }
        } else if (soldier.target_kind == CombatTargetKind::Infantry) {
            auto other = std::find_if(infantry_.begin(), infantry_.end(), [&](const InfantryState& u) { return u.id == soldier.target_id; });
            if (other != infantry_.end()) {
                const uint16_t damage = IsInTrench(*other, trenches_)
                    ? CoverDamage(kInfantryDamage, false, other->side, other->pos, soldier.pos) : kInfantryDamage;
                other->health = (uint16_t)std::max(0, (int)other->health - damage);
            }
        } else if (soldier.target_kind == CombatTargetKind::Headquarters) {
            auto& base = bases_[(int)Opponent(soldier.side)];
            base.health = (uint16_t)std::max(0, (int)base.health - kInfantryDamage);
        }
    }
    // A later soldier may kill a target an earlier soldier used this tick.
    // Publish only live locks, rather than exposing stale IDs for one frame.
    for (auto& soldier : infantry_) {
        Vec2 target;
        if (soldier.health > 0 && !target_position(soldier, target)) {
            soldier.target_kind = CombatTargetKind::None;
            soldier.target_id = 0;
            soldier.phase = InfantryPhase::Advancing;
        }
    }
    for (auto& soldier : infantry_)
        if (soldier.health == 0 && soldier.trench_id != 0) ReleaseTrench(soldier, trenches_);
    infantry_.erase(std::remove_if(infantry_.begin(), infantry_.end(), [](const InfantryState& u) { return u.health == 0; }), infantry_.end());
}

void Match::Step(std::vector<Event>& events) {
    if (ended_) return;
    for (ElixirPoints& points : elixir_) points = Regenerate(points, tick_, start_tick(), end_tick());
    if (forfeit_side_ >= 0) {
        if (tick_ < start_tick()) End(EndReason::Cancelled, Winner::Draw, events);
        else End(EndReason::Forfeit, Opponent((Side)forfeit_side_) == Side::White ? Winner::White : Winner::Black, events);
        tick_++;
        return;
    }
    if (tick_ >= end_tick()) {
        End(EndReason::Timer, Winner::Draw, events);
        tick_++;
        return;
    }
    if (tick_ >= start_tick()) {
        if (const auto claimant = StepTactics(tactics_, infantry_)) {
            auto& balance = elixir_[(int)*claimant];
            const ElixirPoints grant = std::min(ElixirToPoints(kDropSupplies), kMaxElixirPoints - balance);
            balance += grant;
            events.push_back(EvSuppliesGranted{*claimant, grant});
        }
    }
    // 1. Deployments are atomic and processed in arrival order.
    for (const PendingPlace& place : pending_) {
        const PlaceError err = CheckPlace(place);
        uint32_t deployment_id = 0;
        if (err == PlaceError::Ok) {
            deployment_id = next_weapon_id_++;
            if (place.expected == WeaponType::Infantry) {
                for (Vec2 pos : SquadPositions(place.side, place.col, place.row)) {
                    InfantryState soldier;
                    soldier.id = next_weapon_id_++;
                    soldier.side = place.side;
                    soldier.pos = pos;
                    infantry_.push_back(soldier);
                }
                events.push_back(EvSquadPlaced{deployment_id, place.side, place.col, place.row});
            } else if (place.expected == WeaponType::Trench) {
                TrenchState trench;
                trench.id = deployment_id;
                trench.builder_side = place.side;
                trench.col = place.col;
                trench.row = place.row;
                trenches_.push_back(trench);
                events.push_back(EvTrenchPlaced{deployment_id, place.side, place.col, place.row});
            } else {
                grid_.MarkWeapon(place.col, place.row);
                weapons_.push_back(MakeWeapon(deployment_id, place.expected, place.side, place.col, place.row, std::max(tick_, start_tick())));
                events.push_back(EvWeaponPlaced{deployment_id, place.expected, place.side, place.col, place.row});
            }
            last_place_tick_[(int)place.side] = tick_;
            (place.setup ? setup_elixir_ : elixir_)[(int)place.side] -= CardCostPoints(place.expected);
        }
        events.push_back(EvPlaceResult{place.side, place.req_id, err, deployment_id});
        if (err == PlaceError::Ok) {
            WeaponType& card = hands_[(int)place.side][place.slot];
            card = DrawCard(place.setup);
            events.push_back(EvHandSlot{place.side, place.slot, card});
        }
    }
    pending_.clear();
    ApplyTactics(events);
    ApplyTrenchReleases(events);
    if (tick_ < start_tick()) {
        StepTrenches(grid_, trenches_, infantry_);
        events.push_back(EvBattleState{bases_, infantry_, weapons_, trenches_, grid_, tactics_});
        tick_++;
        return;
    }
    // 2. Shells sweep in spawn order; empty ground never absorbs them.
    size_t keep = 0;
    for (const auto& projectile : projectiles_) {
        ProjectileState p = projectile;
        const Vec2 prev = p.pos;
        const float step = std::hypot(p.vel.x, p.vel.y) * kDt;
        const bool limited = p.remaining_range > 0;
        const float fraction = limited && step > 0 ? std::min(1.0f, p.remaining_range / step) : 1.0f;
        p.pos = {p.pos.x + p.vel.x * kDt * fraction, p.pos.y + p.vel.y * kDt * fraction};
        if (limited) p.remaining_range = std::max(0.0f, p.remaining_range - step);
        CombatTargetKind kind = CombatTargetKind::None;
        uint32_t target_id = 0;
        float nearest = 2.0f;
        TileHit artillery;
        if (DetectTileCollision(grid_, prev, p.pos, p.side, artillery, weapons_)) {
            const float length = std::sqrt(DistanceSquared(prev, p.pos));
            nearest = length > 0 ? std::sqrt(DistanceSquared(prev, artillery.point)) / length : 0;
            kind = CombatTargetKind::Weapon;
            target_id = artillery.weapon_id;
        }
        auto check_circle = [&](CombatTargetKind candidate, uint32_t id, Vec2 pos, float radius) {
            float t;
            if (SegmentCircle(prev, p.pos, pos, radius, t) && t < nearest) {
                nearest = t; kind = candidate; target_id = id;
            }
        };
        for (const auto& soldier : infantry_)
            if (soldier.side != p.side && soldier.health > 0)
                check_circle(CombatTargetKind::Infantry, soldier.id, soldier.pos, kInfantryRadius);
        for (const auto& base : bases_)
            if (base.side != p.side && base.health > 0)
                check_circle(CombatTargetKind::Headquarters, base.id, base.pos, kBaseRadius);
        if (kind != CombatTargetKind::None) {
            const Vec2 point{prev.x + (p.pos.x - prev.x) * nearest, prev.y + (p.pos.y - prev.y) * nearest};
            events.push_back(EvCombatFx{CombatFxKind::ShellImpact, p.side, prev, point});
            if (kind == CombatTargetKind::Weapon) {
                auto weapon = std::find_if(weapons_.begin(), weapons_.end(), [&](const WeaponState& w) { return w.id == target_id; });
                weapon->health = (uint16_t)std::max(0, (int)weapon->health - p.damage);
                events.push_back(EvWeaponHit{p.id, weapon->id, weapon->health, point});
                if (weapon->health == 0) {
                    const Vec2 center = CellCenter(weapon->col, weapon->row);
                    events.push_back(EvCombatFx{CombatFxKind::Destroyed, weapon->side, center, center});
                    grid_.RemoveWeapon(weapon->col, weapon->row); weapons_.erase(weapon);
                }
            } else {
                if (kind == CombatTargetKind::Infantry) {
                    auto soldier = std::find_if(infantry_.begin(), infantry_.end(), [&](const InfantryState& u) { return u.id == target_id; });
                    const Vec2 incoming{soldier->pos.x - p.vel.x, soldier->pos.y - p.vel.y};
                    const uint16_t damage = IsInTrench(*soldier, trenches_)
                        ? CoverDamage(p.damage, true, soldier->side, soldier->pos, incoming) : p.damage;
                    soldier->health = (uint16_t)std::max(0, (int)soldier->health - damage);
                } else {
                    auto& base = bases_[(int)Opponent(p.side)];
                    base.health = (uint16_t)std::max(0, (int)base.health - p.damage);
                }
                int col, row;
                CellAt(point, col, row);
                events.push_back(EvProjHit{p.id, (uint8_t)col, (uint8_t)row, point});
            }
            continue;
        }
        if ((!limited || p.remaining_range > 0) && !OutOfBounds(p.pos)) projectiles_[keep++] = p;
    }
    projectiles_.resize(keep);
    // 3. Infantry fights before surviving guns fire; dead entities never act.
    StepInfantry(events);
    StepGroundControl(grid_, infantry_, weapons_, bases_);
    StepTrenches(grid_, trenches_, infantry_);
    if (bases_[0].health == 0 || bases_[1].health == 0) {
        for (const auto& base : bases_)
            if (base.health == 0) events.push_back(EvCombatFx{CombatFxKind::Destroyed, base.side, base.pos, base.pos});
        events.push_back(EvBattleState{bases_, infantry_, weapons_, trenches_, grid_, tactics_});
        const Winner winner = bases_[0].health == 0 && bases_[1].health == 0 ? Winner::Draw
                            : bases_[0].health == 0 ? Winner::Black : Winner::White;
        End(EndReason::BaseDestroyed, winner, events);
        tick_++;
        return;
    }
    // 4. SCannon is a passive sentry; Cannon retains its straight firing cycle.
    for (WeaponState& weapon : weapons_) {
        if (weapon.type == WeaponType::SCannon) {
            weapon.active = false;
            float nearest = kSCannonRange * kSCannonRange;
            uint32_t target_id = std::numeric_limits<uint32_t>::max();
            const Vec2 center = CellCenter(weapon.col, weapon.row);
            auto consider = [&](uint32_t id, Vec2 pos) {
                if (!HasVisibility(center, pos, tactics_.smokes)) return;
                const float distance = DistanceSquared(center, pos);
                if (distance > nearest || (distance == nearest && id >= target_id)) return;
                nearest = distance;
                target_id = id;
                weapon.active = true;
                const float angle = std::atan2(pos.y - center.y, pos.x - center.x) * 180.0f / 3.14159265358979323846f;
                weapon.aim_deg = ((int)std::lround(angle + (weapon.side == Side::White ? 90 : -90)) + 360) % 360;
            };
            for (const auto& target : infantry_)
                if (target.side != weapon.side && target.health > 0) consider(target.id, target.pos);
            for (const auto& target : weapons_)
                if (target.side != weapon.side && target.health > 0) consider(target.id, CellCenter(target.col, target.row));
            const auto& base = bases_[(int)Opponent(weapon.side)];
            if (base.health > 0) consider(base.id, base.pos);
        }
        Shot shot;
        if (StepWeapon(weapon, &shot)) {
            const bool sentry = weapon.type == WeaponType::SCannon;
            const float range = sentry ? std::max(0.0f, kSCannonRange - std::sqrt(DistanceSquared(shot.pos, CellCenter(weapon.col, weapon.row)))) : 0;
            const ProjectileState p{next_proj_id_++, weapon.id, weapon.side, shot.pos, shot.vel, tick_,
                                    sentry ? kSCannonDamage : kProjectileDamage, range};
            projectiles_.push_back(p);
            events.push_back(EvProjSpawned{p.id, p.weapon_id, p.pos, p.vel, range});
        }
    }
    events.push_back(EvBattleState{bases_, infantry_, weapons_, trenches_, grid_, tactics_});
    tick_++;
}

} // namespace tt
