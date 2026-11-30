#pragma once
#include <functional>
#include <optional>
#include <random>
#include "tt/battle.h"

namespace tt {

struct BotChoice {
    uint8_t col, row;
};

struct BotResponse {
    uint8_t slot;
    int col;
};
// Respond to a visible formation or escort an allied rig in its lane.
std::optional<BotResponse> CompanyResponse(Side side, const std::vector<InfantryState>& units,
                                           const std::array<WeaponType, kHandSize>& hand);

std::optional<BotChoice> ChooseSignalTarget(Side side, const std::vector<InfantryState>& units);

// A legal deployment near the fixed front line. When supplied, `allowed` is
// the card-specific validator (infantry need no artillery clearance).
// Used for practice-mode opponents and the headless test bot.
std::optional<BotChoice> ChooseBotPlacement(const Grid& grid, Side side, std::mt19937_64& rng,
                                            const std::function<bool(int, int)>& allowed = {},
                                            int preferred_col = kCols / 2);

} // namespace tt
