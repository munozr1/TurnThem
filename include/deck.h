#ifndef DECK_H
#define DECK_H

#include <array>
#include <optional>
#include "raylib.h"
#include "board_render.h"

// Four dealt deployment cards and four fixed support commands below the board.
// Availability, resource reservations and cooldowns come from MatchView.
class Deck {
public:
    using Hand = std::array<tt::HandSlotView, tt::kHandSize>;

    Deck(const GameSprites& sprites, float y);

    bool Contains(Vector2 point) const;
    // slot under `point` holding a card that can be played, or -1
    int SlotAt(Vector2 point, const Hand& hand) const;
    std::optional<tt::TacticType> TacticAt(Vector2 point) const;
    // `dragging` is drawn at the mouse instead (DrawDragged); cards costing more
    // than `available` supplies are dimmed
    void Draw(const Hand& hand, int dragging, tt::ElixirPoints available, bool setup) const;
    void DrawDragged(tt::WeaponType type, Vector2 mouse) const;
    void DrawTactics(const tt::MatchView& view, std::optional<tt::TacticType> selected) const;

private:
    Rectangle SlotRect(int slot) const;
    Rectangle TacticRect(int slot) const;

    const GameSprites& sprites_;
    Vector2 position_;
};

#endif
