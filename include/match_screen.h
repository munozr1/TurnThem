#pragma once
#include <optional>
#include <string>
#include "raylib.h"
#include "board_render.h"
#include "deck.h"
#include "tt/link.h"
#include "tt/match_view.h"

// One match on screen: plays back the server's messages, lets the player drag
// cards onto the board or target support commands, and draws the battle HUD. The black
// player sees the board rotated 180 degrees so their side is always at the bottom.
class MatchScreen {
public:
    MatchScreen(const GameSprites& sprites, double delay_ticks);

    void OnMessage(const tt::ServerMsg& msg, double now_s);
    void Update(double now_s, tt::Link& link);
    void Draw() const;

    void SetConnectionLost(const std::string& reason);
    bool Over() const;        // result shown or connection lost
    bool WantsMenu() const { return wants_menu_; }

private:
    Rectangle MenuButton() const;
    void DrawHud() const;
    void DrawSupplies() const;
    void DrawOverlay(const char* title, const std::string& detail) const;
    tt::Vec2 InfantryAim(const tt::InfantryState& unit) const;
    void SelectTactic(tt::TacticType type);
    void UpdateTacticTarget(Vector2 mouse, tt::Link& link);
    void DrawTacticTarget() const;
    const tt::InfantryState* TrenchOccupantAt(Vector2 screen_point) const;
    void UpdateTrenchTap(double now_s, Vector2 mouse, tt::Link& link);

    struct FallenInfantry {
        tt::InfantryState unit;
        tt::Vec2 position;
        tt::Vec2 aim;
        double fallen_at;
    };
    struct TrenchTap {
        uint32_t soldier_id, trench_id;
        Vector2 start, last; // physical window coordinates, independent of render scale
        double began_at;
        int touch_id;
        bool touch;
    };

    const GameSprites& sprites_;
    tt::MatchView view_;
    std::vector<FallenInfantry> fallen_;
    Deck deck_;
    Camera2D camera_{};
    std::optional<TrenchTap> trench_tap_;
    int previous_touch_count_ = 0;
    double ignore_mouse_until_ = 0;
    bool trench_hint_dismissed_ = false;
    int drag_slot_ = -1;
    std::optional<tt::TacticType> selected_tactic_;
    bool tactic_keyboard_target_ = false;
    bool hover_ = false;
    int hover_col_ = 0, hover_row_ = 0;
    bool hover_valid_ = false;
    std::string toast_;
    double toast_until_ = 0;
    double now_ = 0;
    int rtt_ms_ = 0;
    std::string lost_reason_;
    bool lost_ = false;
    bool wants_menu_ = false;
};
