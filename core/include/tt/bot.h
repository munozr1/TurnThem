#pragma once
#include <functional>
#include <optional>
#include <random>
#include "tt/battle.h"
#include "tt/elixir.h"

namespace tt {

struct BotChoice {
    uint8_t col, row;
};

// A legal deployment near the fixed front line. When supplied, `allowed` is
// the card-specific validator (infantry need no artillery clearance).
// Used for practice-mode opponents and the headless test bot.
std::optional<BotChoice> ChooseBotPlacement(const Grid& grid, Side side, std::mt19937_64& rng,
                                            const std::function<bool(int, int)>& allowed = {});

struct BotTacticChoice {
    TacticType type;
    uint8_t col, row;
};

// Shared practice/network policy. Call only during combat and pace successful
// choices a few seconds apart; current orders/cooldowns prevent repeated resets.
std::optional<BotTacticChoice> ChooseBotTactic(const Grid& grid, Side side,
    const std::vector<InfantryState>& infantry, const std::vector<WeaponState>& weapons,
    const TacticsState& tactics, ElixirPoints available);

struct BotTrenchReleaseChoice { uint32_t soldier_id, trench_id; };

// Simulates one tap on an idle occupant. Engaged defenders and soldiers holding
// an active supply drop stay put; release still goes through normal validation.
std::optional<BotTrenchReleaseChoice> ChooseBotTrenchRelease(const Grid& grid, Side side,
    const std::vector<InfantryState>& infantry, const std::vector<WeaponState>& weapons,
    const std::vector<TrenchState>& trenches, const TacticsState& tactics);

} // namespace tt
