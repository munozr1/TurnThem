#include "tt/grid.h"
#include <math.h>

namespace tt {

Grid Grid::Initial() {
    Grid grid;
    for (int row = 0; row < kRows; row++) {
        for (int col = 0; col < kCols; col++) {
            grid.at(col, row).side = (row >= kRows / 2) ? Side::White : Side::Black;
            if (InRearZone(Side::White, col, row)) grid.at(col, row).control = ControlOwner::White;
            else if (InRearZone(Side::Black, col, row)) grid.at(col, row).control = ControlOwner::Black;
        }
    }
    // The standardized arena reserves both headquarters and their clearance.
    grid.MarkWeapon(kCols / 2, 1);
    grid.MarkWeapon(kCols / 2, kRows - 2);
    RecomputeSupply(grid);
    return grid;
}

void Grid::MarkWeapon(int col, int row) {
    if (!InBounds(col, row)) return;
    at(col, row).occupied = true;
    for (int dr = -1; dr <= 1; dr++) {
        for (int dc = -1; dc <= 1; dc++) {
            if ((dc != 0 || dr != 0) && InBounds(col + dc, row + dr)) {
                at(col + dc, row + dr).padding = true;
            }
        }
    }
}

void Grid::RemoveWeapon(int col, int row) {
    if (!InBounds(col, row)) return;
    at(col, row).occupied = false;
    for (int r = row - 1; r <= row + 1; r++) {
        for (int c = col - 1; c <= col + 1; c++) {
            if (!InBounds(c, r)) continue;
            bool padding = false;
            for (int dr = -1; dr <= 1; dr++) {
                for (int dc = -1; dc <= 1; dc++) {
                    if ((dc != 0 || dr != 0) && InBounds(c + dc, r + dr)) {
                        padding |= at(c + dc, r + dr).occupied;
                    }
                }
            }
            at(c, r).padding = padding;
        }
    }
}

int Grid::Count(Side side) const {
    int count = 0;
    for (const Tile& tile : tiles_) count += tile.control == ControlFor(side);
    return count;
}

uint32_t Grid::Checksum() const {
    uint32_t hash = 2166136261u;
    auto byte = [&](uint8_t value) { hash = (hash ^ value) * 16777619u; };
    for (const Tile& tile : tiles_) {
        byte((uint8_t)tile.side);
        byte(tile.occupied); byte(tile.padding);
        byte((uint8_t)tile.control); byte((uint8_t)tile.challenger);
        byte((uint8_t)tile.capture_ticks); byte((uint8_t)(tile.capture_ticks >> 8));
        byte(tile.contested); byte(tile.supplied);
    }
    return hash;
}

Vec2 CellCenter(int col, int row) {
    return {col * (float)kCell + kCell / 2.0f, row * (float)kCell + kCell / 2.0f};
}

bool CellAt(Vec2 p, int& col, int& row) {
    col = (int)floorf(p.x / kCell);
    row = (int)floorf(p.y / kCell);
    return Grid::InBounds(col, row);
}

const char* PlaceErrorText(PlaceError err) {
    switch (err) {
        case PlaceError::Ok: return "ok";
        case PlaceError::NotRunning: return "match isn't running";
        case PlaceError::BadSlot: return "no such card";
        case PlaceError::HandMismatch: return "card changed";
        case PlaceError::OutOfBounds: return "off the board";
        case PlaceError::NotOwnTile: return "infantry must secure this ground first";
        case PlaceError::Occupied: return "tile occupied";
        case PlaceError::Padding: return "too close to a weapon";
        case PlaceError::RateLimited: return "too fast";
        case PlaceError::NotEnoughElixir: return "not enough supplies";
        case PlaceError::SetupArtilleryOnly: return "artillery only during setup";
        case PlaceError::UnitLimit: return "infantry limit reached";
        case PlaceError::OutsideRearZone: return "deploy infantry in your rear staging area";
        case PlaceError::Contested: return "ground is contested";
        case PlaceError::Unsupplied: return "ground is cut off from headquarters";
        case PlaceError::Count: break;
    }
    return "unknown";
}

PlaceError ValidateControlledGround(const Grid& grid, Side side, int col, int row) {
    if (!Grid::InBounds(col, row)) return PlaceError::OutOfBounds;
    const Tile& tile = grid.at(col, row);
    if (tile.control != ControlFor(side)) return PlaceError::NotOwnTile;
    if (tile.contested) return PlaceError::Contested;
    if (!tile.supplied) return PlaceError::Unsupplied;
    return PlaceError::Ok;
}

PlaceError ValidatePlacement(const Grid& grid, Side side, int col, int row) {
    const PlaceError ground = ValidateControlledGround(grid, side, col, row);
    if (ground != PlaceError::Ok) return ground;
    const Tile& tile = grid.at(col, row);
    if (tile.occupied) return PlaceError::Occupied;
    if (tile.padding) return PlaceError::Padding;
    return PlaceError::Ok;
}

bool InDeploymentZone(Side side, int col, int row) {
    return InRearZone(side, col, row);
}

bool InRearZone(Side side, int col, int row) {
    return Grid::InBounds(col, row) && (side == Side::White ? row >= kRows - kRearZoneRows : row < kRearZoneRows);
}

void RecomputeSupply(Grid& grid) {
    for (int row = 0; row < kRows; row++)
        for (int col = 0; col < kCols; col++) grid.at(col, row).supplied = false;
    for (Side side : {Side::White, Side::Black}) {
        const ControlOwner owner = ControlFor(side);
        const int start_col = kCols / 2, start_row = side == Side::White ? kRows - 2 : 1;
        Tile& start = grid.at(start_col, start_row);
        if (start.control != owner || start.contested) continue;
        std::array<int, kCols * kRows> queue{};
        int read = 0, count = 0;
        queue[count++] = start_row * kCols + start_col;
        start.supplied = true;
        constexpr int dc[4] = {-1, 1, 0, 0};
        constexpr int dr[4] = {0, 0, -1, 1};
        while (read < count) {
            const int cell = queue[read++];
            for (int i = 0; i < 4; i++) {
                const int col = cell % kCols + dc[i], row = cell / kCols + dr[i];
                if (!Grid::InBounds(col, row)) continue;
                Tile& tile = grid.at(col, row);
                if (tile.supplied || tile.contested || tile.control != owner) continue;
                tile.supplied = true;
                queue[count++] = row * kCols + col;
            }
        }
    }
}

} // namespace tt
