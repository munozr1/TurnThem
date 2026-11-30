#pragma once
#include <array>
#include "tt/types.h"

namespace tt {

enum class ControlOwner : uint8_t { Neutral, White, Black, Count };
constexpr ControlOwner ControlFor(Side side) {
    return side == Side::White ? ControlOwner::White : ControlOwner::Black;
}
constexpr int kRearZoneRows = 4;

struct Tile {
    // Original half is retained for map presentation; deployment uses control.
    Side side = Side::White;
    bool occupied = false; // a weapon sits here
    bool padding = false;  // clearance around a weapon
    ControlOwner control = ControlOwner::Neutral;
    ControlOwner challenger = ControlOwner::Neutral;
    uint16_t capture_ticks = 0;
    bool contested = false;
    bool supplied = false; // current owner has an uncontested route to its HQ
};

class Grid {
public:
    // Four controlled rear rows per side, neutral middle, and reserved HQs.
    static Grid Initial();
    static bool InBounds(int col, int row) {
        return (unsigned)col < (unsigned)kCols && (unsigned)row < (unsigned)kRows;
    }

    Tile& at(int col, int row) { return tiles_[row * kCols + col]; }
    const Tile& at(int col, int row) const { return tiles_[row * kCols + col]; }

    // occupy (col,row) and pad its 8 neighbours
    void MarkWeapon(int col, int row);
    // release its cell and clearance, retaining padding shared by other weapons
    void RemoveWeapon(int col, int row);
    int Count(Side side) const;
    // FNV-1a over static placement and dynamic control state.
    uint32_t Checksum() const;

private:
    std::array<Tile, kCols * kRows> tiles_{};
};

Vec2 CellCenter(int col, int row);
// cell containing p; false if p is off the board (no clamping)
bool CellAt(Vec2 p, int& col, int& row);

enum class PlaceError : uint8_t {
    Ok,
    NotRunning,   // stale phase request or match over
    BadSlot,
    HandMismatch, // client's idea of the card in that slot is stale
    OutOfBounds,
    NotOwnTile,
    Occupied,
    Padding,
    RateLimited,
    NotEnoughElixir,
    SetupArtilleryOnly,
    UnitLimit,
    OutsideRearZone,
    Contested,
    Unsupplied,
    Count
};
const char* PlaceErrorText(PlaceError err);

// Shared ground permission; does not check structures or infantry occupancy.
PlaceError ValidateControlledGround(const Grid& grid, Side side, int col, int row);
// Board rules only (hand, timing and rate limits are the Match's job).
PlaceError ValidatePlacement(const Grid& grid, Side side, int col, int row);
bool InRearZone(Side side, int col, int row);
// Infantry reinforcements remain restricted to the four rear staging rows.
bool InDeploymentZone(Side side, int col, int row);
// Four-neighbour connectivity from each HQ through owned uncontested ground.
void RecomputeSupply(Grid& grid);

} // namespace tt
