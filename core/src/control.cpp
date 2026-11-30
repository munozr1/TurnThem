#include "tt/battle.h"

namespace tt {

void StepGroundControl(Grid& grid, const std::vector<InfantryState>& infantry,
                       const std::vector<WeaponState>& weapons,
                       const std::array<HeadquartersState, 2>& bases) {
    // Determine influence for both sides before mutating any cell. Neither
    // soldier count nor array order grants an advantage on contested ground.
    std::array<uint8_t, kCols * kRows> influence{};
    std::array<ControlOwner, kCols * kRows> protected_by{};
    for (const auto& soldier : infantry) {
        if (soldier.health == 0) continue;
        for (int row = 0; row < kRows; row++) {
            for (int col = 0; col < kCols; col++) {
                const Vec2 center = CellCenter(col, row);
                const float dx = soldier.pos.x - center.x, dy = soldier.pos.y - center.y;
                if (dx * dx + dy * dy <= kCaptureRadius * kCaptureRadius)
                    influence[row * kCols + col] |= (uint8_t)(1u << (unsigned)soldier.side);
            }
        }
    }
    for (const auto& weapon : weapons)
        if (weapon.health > 0 && Grid::InBounds(weapon.col, weapon.row))
            protected_by[weapon.row * kCols + weapon.col] = ControlFor(weapon.side);
    for (const auto& base : bases) {
        int col, row;
        if (base.health > 0 && CellAt(base.pos, col, row)) protected_by[row * kCols + col] = ControlFor(base.side);
    }

    for (int row = 0; row < kRows; row++) {
        for (int col = 0; col < kCols; col++) {
            const int index = row * kCols + col;
            const uint8_t present = influence[index];
            Tile& tile = grid.at(col, row);
            tile.contested = present == 3;
            if (tile.contested) continue; // progress freezes until one side leaves
            const ControlOwner challenger = present == 1 ? ControlOwner::White
                                            : present == 2 ? ControlOwner::Black : ControlOwner::Neutral;
            if (challenger == ControlOwner::Neutral || challenger == tile.control ||
                (protected_by[index] != ControlOwner::Neutral && protected_by[index] != challenger)) {
                tile.challenger = ControlOwner::Neutral;
                tile.capture_ticks = 0;
                continue;
            }
            if (tile.challenger != challenger) {
                tile.challenger = challenger;
                tile.capture_ticks = 0;
            }
            if (++tile.capture_ticks >= kCaptureTicks) {
                tile.control = challenger;
                tile.challenger = ControlOwner::Neutral;
                tile.capture_ticks = 0;
            }
        }
    }
    RecomputeSupply(grid);
}

} // namespace tt
