#include "tt/bot.h"
#include <algorithm>
#include <cstdlib>
#include <vector>

namespace tt {

std::optional<BotResponse> CompanyResponse(Side side, const std::vector<InfantryState>& units,
                                           const std::array<WeaponType, kHandSize>& hand) {
    std::optional<BotResponse> response;
    int best = 0;
    auto consider = [&](WeaponType card, const InfantryState& unit, int priority) {
        if (priority <= best) return;
        const auto slot = std::find(hand.begin(), hand.end(), card);
        if (slot == hand.end()) return;
        best = priority;
        response = BotResponse{(uint8_t)(slot - hand.begin()), std::clamp((int)(unit.pos.x / kCell), 0, kCols - 1)};
    };
    const float splash = Card(WeaponType::DrumTeam).splash_radius;
    for (const auto& unit : units) {
        if (!unit.health) continue;
        if (unit.side == side) {
            if (unit.type == WeaponType::BreachRig) consider(WeaponType::Infantry, unit, 1);
            continue;
        }
        if (unit.type == WeaponType::BreachRig) consider(WeaponType::AxleGuard, unit, 3);
        int nearby = 0;
        for (const auto& other : units) {
            const float dx = other.pos.x - unit.pos.x, dy = other.pos.y - unit.pos.y;
            if (other.side == unit.side && other.health && dx * dx + dy * dy <= splash * splash) ++nearby;
        }
        if (nearby >= 3) consider(WeaponType::DrumTeam, unit, 2);
    }
    return response;
}

std::optional<BotChoice> ChooseSignalTarget(Side side, const std::vector<InfantryState>& units) {
    std::optional<BotChoice> best;
    int best_score = 0;
    for (const auto& attacker : units) {
        int col, row;
        if (attacker.side == side || attacker.phase != InfantryPhase::Attacking || attacker.jam_ticks ||
            !CellAt(attacker.pos, col, row)) continue;
        const Vec2 center = CellCenter(col, row);
        int score = 0;
        for (const auto& other : units) {
            const float dx = other.pos.x - center.x, dy = other.pos.y - center.y;
            if (other.side != side && !other.jam_ticks && dx * dx + dy * dy <= kSignalRadius * kSignalRadius) ++score;
        }
        if (score > best_score) { best = BotChoice{(uint8_t)col, (uint8_t)row}; best_score = score; }
    }
    return best;
}

std::optional<BotChoice> ChooseBotPlacement(const Grid& grid, Side side, std::mt19937_64& rng,
                                            const std::function<bool(int, int)>& allowed, int preferred_col) {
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
    // Favor the requested lane or the central approach when no reaction is needed.
    std::vector<BotChoice> front;
    for (const BotChoice& c : candidates)
        if (forward(c.row) >= best - 2) {
            front.push_back(c);
            if (std::abs(c.col - preferred_col) <= 1) {
                front.push_back(c);
                front.push_back(c);
            }
        }
    if (front.empty()) return std::nullopt;
    return front[rng() % front.size()];
}

} // namespace tt
