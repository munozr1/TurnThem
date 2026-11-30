#include "match_screen.h"
#include "supply_theme.h"
#include <algorithm>
#include <math.h>

namespace {

void DrawCentered(const char* text, int y, int size, Color color) {
    DrawText(text, (kScreenW - MeasureText(text, size)) / 2, y, size, color);
}

} // namespace

MatchScreen::MatchScreen(const GameSprites& sprites, double delay_ticks)
    : sprites_(sprites), view_(delay_ticks), deck_(sprites, (float)kDeckY) {
    camera_.zoom = 1.0f;
}

void MatchScreen::OnMessage(const tt::ServerMsg& msg, double now_s) {
    if (std::holds_alternative<tt::MsgMatchStart>(msg)) {
        fallen_.clear();
        selected_tactic_.reset();
        drag_slot_ = -1;
        hover_ = false;
        trench_tap_.reset();
        previous_touch_count_ = 0;
        ignore_mouse_until_ = 0;
        trench_hint_dismissed_ = false;
    }
    view_.OnMessage(msg, now_s);
}

tt::Vec2 MatchScreen::InfantryAim(const tt::InfantryState& unit) const {
    if (unit.target_kind == tt::CombatTargetKind::Weapon) {
        for (const auto& weapon : view_.weapons())
            if (weapon.id == unit.target_id) return tt::CellCenter(weapon.col, weapon.row);
    } else if (unit.target_kind == tt::CombatTargetKind::Infantry) {
        for (const auto& soldier : view_.infantry())
            if (soldier.id == unit.target_id) return view_.InfantryPos(soldier);
    } else if (unit.target_kind == tt::CombatTargetKind::Headquarters) {
        for (const auto& base : view_.bases())
            if (base.id == unit.target_id) return base.pos;
    }
    return {unit.pos.x, unit.pos.y + (unit.side == tt::Side::White ? -1.0f : 1.0f)};
}

bool MatchScreen::Over() const {
    return lost_ || view_.phase() == tt::MatchView::Phase::Ended;
}

void MatchScreen::SetConnectionLost(const std::string& reason) {
    lost_ = true;
    lost_reason_ = reason;
}

Rectangle MatchScreen::MenuButton() const {
    return {(kScreenW - 200) / 2.0f, 470, 200, 56};
}

void MatchScreen::SelectTactic(tt::TacticType type) {
    drag_slot_ = -1;
    hover_ = false;
    if (selected_tactic_ == type) {
        selected_tactic_.reset();
        return;
    }
    selected_tactic_ = type;
    tactic_keyboard_target_ = true;
    hover_col_ = tt::kCols / 2;
    hover_row_ = tt::kRows / 2;
    const Vector2 mouse = GetMousePosition();
    if (mouse.x >= 0 && mouse.x < kScreenW && mouse.y >= 0 && mouse.y < kHudY) {
        const Vector2 world = GetScreenToWorld2D(mouse, camera_);
        tt::CellAt({world.x, world.y}, hover_col_, hover_row_);
    }
}

void MatchScreen::UpdateTacticTarget(Vector2 mouse, tt::Link& link) {
    const bool on_board = mouse.x >= 0 && mouse.x < kScreenW && mouse.y >= 0 && mouse.y < kHudY;
    const Vector2 delta = GetMouseDelta();
    if (delta.x != 0 || delta.y != 0) tactic_keyboard_target_ = false;
    const int screen_dx = (IsKeyPressed(KEY_RIGHT) ? 1 : 0) - (IsKeyPressed(KEY_LEFT) ? 1 : 0);
    const int screen_dy = (IsKeyPressed(KEY_DOWN) ? 1 : 0) - (IsKeyPressed(KEY_UP) ? 1 : 0);
    if (screen_dx || screen_dy) {
        tactic_keyboard_target_ = true;
        const int facing = view_.side() == tt::Side::White ? 1 : -1;
        hover_col_ = std::clamp(hover_col_ + screen_dx * facing, 0, tt::kCols - 1);
        hover_row_ = std::clamp(hover_row_ + screen_dy * facing, 0, tt::kRows - 1);
    }
    const bool clicked_target = IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && on_board;
    if (!tactic_keyboard_target_ || clicked_target) {
        hover_ = on_board;
        if (on_board) {
            const Vector2 world = GetScreenToWorld2D(mouse, camera_);
            hover_ = tt::CellAt({world.x, world.y}, hover_col_, hover_row_);
        }
    } else {
        hover_ = true;
    }
    hover_valid_ = hover_ && view_.CheckTactic(*selected_tactic_, hover_col_, hover_row_) == tt::TacticError::Ok;
    if (!hover_ || (!clicked_target && !IsKeyPressed(KEY_ENTER))) return;
    if (auto request = view_.RequestTactic(*selected_tactic_, hover_col_, hover_row_)) {
        link.Send(*request);
        selected_tactic_.reset();
        hover_ = false;
    } else {
        toast_ = tt::TacticErrorText(view_.CheckTactic(*selected_tactic_, hover_col_, hover_row_));
        toast_until_ = now_ + 1.5;
    }
}

void MatchScreen::DrawTacticTarget() const {
    for (const auto& ghost : view_.tactic_ghosts()) {
        const Vector2 center = ToRay(tt::CellCenter(ghost.col, ghost.row));
        DrawCircleLinesV(center, tt::TacticRadius(ghost.type), Fade(supply_ui::kKhaki, 0.5f));
        DrawCircleV(center, 4, Fade(supply_ui::kKhaki, 0.8f));
    }
    if (!selected_tactic_ || !hover_) return;
    const Vector2 center = ToRay(tt::CellCenter(hover_col_, hover_row_));
    const float radius = tt::TacticRadius(*selected_tactic_);
    const Color color = hover_valid_ ? Color{150, 210, 255, 255} : Color{239, 136, 108, 255};
    DrawCircleV(center, radius, Fade(color, 0.09f));
    DrawCircleLinesV(center, radius, Fade(color, 0.85f));
    DrawLineEx({center.x - 9, center.y}, {center.x + 9, center.y}, 2, color);
    DrawLineEx({center.x, center.y - 9}, {center.x, center.y + 9}, 2, color);
    if (*selected_tactic_ != tt::TacticType::Smoke) {
        for (const auto& unit : view_.infantry()) {
            if (unit.side != view_.side() || unit.trench_id != 0 || unit.exiting_trench) continue;
            const Vector2 pos = ToRay(view_.InfantryPos(unit));
            if (CheckCollisionPointCircle(pos, center, radius)) DrawCircleLinesV(pos, 11, color);
        }
    }
}

const tt::InfantryState* MatchScreen::TrenchOccupantAt(Vector2 screen_point) const {
    const float width = (float)std::max(1, GetScreenWidth());
    const float height = (float)std::max(1, GetScreenHeight());
    if (screen_point.x < 0 || screen_point.x >= width || screen_point.y < 0 ||
        screen_point.y >= kHudY * height / kScreenH) return nullptr;
    const tt::InfantryState* nearest = nullptr;
    float best_distance = 22.0f * 22.0f; // 44-pixel touch target, even on small windows
    for (const auto& unit : view_.infantry()) {
        if (unit.health == 0) continue;
        const Vector2 logical = GetWorldToScreen2D(ToRay(view_.InfantryPos(unit)), camera_);
        const Vector2 center = {logical.x * width / kScreenW, logical.y * height / kScreenH};
        const float dx = screen_point.x - center.x, dy = screen_point.y - center.y;
        const float distance = dx * dx + dy * dy;
        // All live bodies occlude taps. Pending, approaching or already exiting
        // soldiers must not cause another tap to select a neighbouring occupant.
        if (distance < best_distance || (distance == best_distance && (!nearest || unit.id < nearest->id))) {
            nearest = &unit;
            best_distance = distance;
        }
    }
    return nearest && nearest->side == view_.side() && tt::IsInTrench(*nearest, view_.trenches()) ? nearest : nullptr;
}

void MatchScreen::UpdateTrenchTap(double now_s, Vector2 mouse, tt::Link& link) {
    const int touches = GetTouchPointCount();
    const int previous_touches = previous_touch_count_;
    previous_touch_count_ = touches;
    const bool choosing_tactic = IsKeyPressed(KEY_Q) || IsKeyPressed(KEY_W) || IsKeyPressed(KEY_E) || IsKeyPressed(KEY_R);
    const bool enabled = !Over() && IsWindowFocused() && view_.phase() == tt::MatchView::Phase::Running &&
                         drag_slot_ < 0 && !selected_tactic_ && !choosing_tactic && !IsMouseButtonPressed(MOUSE_BUTTON_RIGHT);
    if (!enabled) trench_tap_.reset();

    const auto begin = [&](Vector2 point, bool touch, int touch_id) {
        if (!enabled) return;
        if (const auto* unit = TrenchOccupantAt(point))
            trench_tap_ = TrenchTap{unit->id, unit->trench_id, point, point, now_s, touch_id, touch};
    };
    const auto move = [&](Vector2 point) {
        if (!trench_tap_) return;
        trench_tap_->last = point;
        const float dx = point.x - trench_tap_->start.x, dy = point.y - trench_tap_->start.y;
        if (dx * dx + dy * dy > 12.0f * 12.0f || now_s - trench_tap_->began_at > 0.55)
            trench_tap_.reset(); // a drag or long press never becomes a tap later
    };
    const auto finish = [&] {
        if (!trench_tap_) return;
        const TrenchTap tap = *trench_tap_;
        trench_tap_.reset();
        if (!enabled || now_s - tap.began_at > 0.55) return;
        const auto* unit = TrenchOccupantAt(tap.last);
        if (!unit || unit->id != tap.soldier_id || unit->trench_id != tap.trench_id ||
            view_.TrenchReleasePending(tap.soldier_id)) return;
        if (auto request = view_.RequestTrenchRelease(tap.soldier_id, tap.trench_id)) {
            link.Send(*request);
            trench_hint_dismissed_ = true;
        } else {
            toast_ = tt::TrenchReleaseErrorText(view_.CheckTrenchRelease(tap.soldier_id, tap.trench_id));
            toast_until_ = now_s + 1.5;
        }
    };

    // Raylib's mouse button helpers include emulated touch. Handle a native touch
    // once, and suppress its mouse counterpart through the end of the gesture.
    if (touches > 0) {
        ignore_mouse_until_ = now_s + 0.25;
        if (touches != 1) { trench_tap_.reset(); return; }
        const int id = GetTouchPointId(0);
        const Vector2 point = GetTouchPosition(0); // raw window coordinates; SetMouseScale does not apply
        if (previous_touches == 0) begin(point, true, id);
        if (trench_tap_ && (!trench_tap_->touch || trench_tap_->touch_id != id)) trench_tap_.reset();
        move(point);
        return;
    }
    if (previous_touches > 0) {
        ignore_mouse_until_ = now_s + 0.25;
        // Touch positions are no longer valid after release, so use the last sampled point.
        if (trench_tap_ && trench_tap_->touch) finish();
        else trench_tap_.reset();
        return;
    }
    if (now_s < ignore_mouse_until_) { trench_tap_.reset(); return; }

    // App applies a width-based mouse scale. Undo that before physical-pixel hit
    // testing; rendered positions above use each window axis independently.
    const float mouse_scale = (float)std::max(1, GetScreenWidth()) / kScreenW;
    const Vector2 point = {mouse.x * mouse_scale, mouse.y * mouse_scale};
    if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) begin(point, false, -1);
    move(point);
    if (trench_tap_ && !trench_tap_->touch && !IsMouseButtonDown(MOUSE_BUTTON_LEFT)) finish();
}

void MatchScreen::Update(double now_s, tt::Link& link) {
    now_ = now_s;
    rtt_ms_ = link.rtt_ms();
    const auto previous_infantry = view_.infantry();
    view_.Update(now_s);
    for (const auto& unit : previous_infantry) {
        const bool alive = std::any_of(view_.infantry().begin(), view_.infantry().end(),
                                      [&](const auto& other) { return unit.id == other.id; });
        if (!alive) fallen_.push_back({unit, unit.pos, InfantryAim(unit), now_s});
    }
    fallen_.erase(std::remove_if(fallen_.begin(), fallen_.end(),
                                [&](const auto& unit) { return now_s - unit.fallen_at >= 0.65; }), fallen_.end());
    if (auto rejection = view_.TakeRejection()) {
        toast_ = tt::PlaceErrorText(*rejection);
        toast_until_ = now_s + 1.5;
    }
    if (auto rejection = view_.TakeTacticRejection()) {
        toast_ = tt::TacticErrorText(*rejection);
        toast_until_ = now_s + 1.5;
    }
    if (auto rejection = view_.TakeTrenchReleaseRejection()) {
        toast_ = tt::TrenchReleaseErrorText(*rejection);
        toast_until_ = now_s + 1.5;
    }

    // black sees the board turned around so their side is at the bottom
    if (view_.side() == tt::Side::Black) {
        camera_.offset = {(float)tt::kBoardW, (float)tt::kBoardH};
        camera_.rotation = 180.0f;
    } else {
        camera_.offset = {0, 0};
        camera_.rotation = 0.0f;
    }

    const Vector2 mouse = GetMousePosition();
    UpdateTrenchTap(now_s, mouse, link);
    if (Over()) {
        drag_slot_ = -1;
        selected_tactic_.reset();
        hover_ = false;
        if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && CheckCollisionPointRec(mouse, MenuButton())) wants_menu_ = true;
        return;
    }

    const auto& hand = view_.hand();
    if (IsMouseButtonPressed(MOUSE_BUTTON_RIGHT)) {
        selected_tactic_.reset();
        drag_slot_ = -1;
        hover_ = false;
        return;
    }
    constexpr int keys[] = {KEY_Q, KEY_W, KEY_E, KEY_R};
    for (int i = 0; i < tt::kTacticCount; i++) {
        if (IsKeyPressed(keys[i])) SelectTactic((tt::TacticType)i);
    }
    if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
        if (auto type = deck_.TacticAt(mouse)) {
            SelectTactic(*type);
            return;
        }
        if (deck_.SlotAt(mouse, hand) >= 0) selected_tactic_.reset();
    }
    if (selected_tactic_) {
        UpdateTacticTarget(mouse, link);
        return;
    }
    if (drag_slot_ < 0) {
        if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) drag_slot_ = deck_.SlotAt(mouse, hand);
        if (drag_slot_ < 0) return;
    }
    if (!hand[drag_slot_].type || hand[drag_slot_].pending) { // the slot changed under us
        drag_slot_ = -1;
        hover_ = false;
        return;
    }

    hover_ = false;
    if (mouse.x >= 0 && mouse.x < kScreenW && mouse.y >= 0 && mouse.y < kHudY) {
        // the screen cell, turned around for black (the camera rotates the board 180 degrees)
        hover_col_ = (int)(mouse.x / tt::kCell);
        hover_row_ = (int)(mouse.y / tt::kCell);
        if (view_.side() == tt::Side::Black) {
            hover_col_ = tt::kCols - 1 - hover_col_;
            hover_row_ = tt::kRows - 1 - hover_row_;
        }
        hover_ = true;
        hover_valid_ = view_.CheckPlace((uint8_t)drag_slot_, hover_col_, hover_row_) == tt::PlaceError::Ok;
    }

    // released (checking "not down" also catches a release that happened between frames)
    if (!IsMouseButtonDown(MOUSE_BUTTON_LEFT)) {
        if (hover_ && hover_valid_) {
            if (auto request = view_.RequestPlace((uint8_t)drag_slot_, hover_col_, hover_row_)) link.Send(*request);
        } else if (hover_) {
            toast_ = tt::PlaceErrorText(view_.CheckPlace((uint8_t)drag_slot_, hover_col_, hover_row_));
            toast_until_ = now_s + 1.5;
        }
        drag_slot_ = -1;
        hover_ = false;
    }
}

void MatchScreen::Draw() const {
    const bool setup = view_.phase() == tt::MatchView::Phase::Setup;
    const auto selected = drag_slot_ >= 0 ? view_.hand()[drag_slot_].type : std::nullopt;
    BeginMode2D(camera_);
    DrawBoard(view_.grid(), view_.side(), setup || selected.has_value(), selected.value_or(tt::WeaponType::Cannon));
    const Vector2 world_mouse = GetScreenToWorld2D(GetMousePosition(), camera_);
    for (const auto& weapon : view_.weapons()) {
        if (weapon.type != tt::WeaponType::SCannon || selected) continue;
        const auto center = tt::CellCenter(weapon.col, weapon.row);
        if (CheckCollisionPointCircle(world_mouse, ToRay(center), tt::kCell / 2.0f))
            DrawWeaponRange(center, weapon.side == view_.side());
    }
    if (selected == tt::WeaponType::SCannon && hover_)
        DrawWeaponRange(tt::CellCenter(hover_col_, hover_row_), true, hover_valid_);
    for (const auto& effect : view_.combat_fx()) DrawBattleEffect(effect, view_.playback(), true);
    for (const auto& trench : view_.trenches()) DrawTrench(trench);
    DrawSupplyDrop(view_.tactics().drop, view_.playback(), view_.side());
    for (const auto& base : view_.bases()) DrawHeadquarters(base, view_.side());
    for (const auto& fallen : fallen_) {
        DrawInfantry(fallen.unit, fallen.position, fallen.aim, view_.side(), view_.playback(),
                     (float)(1 - (now_ - fallen.fallen_at) / 0.65), true);
    }
    if (selected && hover_) DrawHover(hover_col_, hover_row_, hover_valid_, *selected);
    for (const tt::Ghost& ghost : view_.ghosts()) DrawGhost(sprites_, ghost, view_.side());
    for (const tt::WeaponState& weapon : view_.weapons()) DrawWeapon(sprites_, weapon, view_.side());
    for (const auto& unit : view_.infantry())
        DrawInfantry(unit, view_.InfantryPos(unit), InfantryAim(unit), view_.side(), view_.playback(),
                     1.0f, false, tt::IsInTrench(unit, view_.trenches()));
    if (drag_slot_ >= 0 && hover_ && hover_valid_ && view_.hand()[drag_slot_].type) {
        const tt::Ghost preview{0, 0, (uint8_t)drag_slot_, *view_.hand()[drag_slot_].type,
                                (uint8_t)hover_col_, (uint8_t)hover_row_};
        DrawGhost(sprites_, preview, view_.side());
    }
    for (const tt::ViewProjectile& p : view_.projectiles()) DrawProjectile(sprites_, view_.ProjectilePos(p), p.vel);
    for (const auto& effect : view_.combat_fx()) DrawBattleEffect(effect, view_.playback(), false);
    for (const auto& smoke : view_.tactics().smokes) DrawSmoke(smoke, view_.playback());
    DrawTacticTarget();
    EndMode2D();

    for (const auto& trench : view_.trenches())
        DrawTrenchProgress(trench, GetWorldToScreen2D(ToRay(tt::CellCenter(trench.col, trench.row)), camera_));
    for (const tt::WeaponState& weapon : view_.weapons()) {
        const Vector2 center = GetWorldToScreen2D(ToRay(tt::CellCenter(weapon.col, weapon.row)), camera_);
        DrawWeaponHealth(weapon, view_.side(), center);
    }

    DrawHud();
    bool has_release_target = false;
    const bool show_release_targets = !Over() && !selected && !selected_tactic_;
    for (const auto& unit : view_.infantry()) {
        const Vector2 center = GetWorldToScreen2D(ToRay(view_.InfantryPos(unit)), camera_);
        DrawInfantryHealth(unit, view_.side(), center);
        if (show_release_targets && unit.side == view_.side() && tt::IsInTrench(unit, view_.trenches())) {
            has_release_target = true;
            DrawTrenchReleaseIndicator(center, view_.TrenchReleasePending(unit.id),
                                       trench_tap_ && trench_tap_->soldier_id == unit.id);
        }
    }
    deck_.Draw(view_.hand(), drag_slot_, view_.AvailableElixir(), setup);
    deck_.DrawTactics(view_, selected_tactic_);
    DrawSupplies();
    if (drag_slot_ >= 0 && view_.hand()[drag_slot_].type) deck_.DrawDragged(*view_.hand()[drag_slot_].type, GetMousePosition());

    if (lost_) {
        DrawOverlay("Connection lost", lost_reason_);
        return;
    }
    if (const auto result = view_.result()) {
        const tt::Side me = view_.side();
        const bool draw = result->winner == tt::Winner::Draw;
        const bool won = !draw && (result->winner == tt::Winner::White) == (me == tt::Side::White);
        const int mine = me == tt::Side::White ? result->white : result->black;
        const int theirs = me == tt::Side::White ? result->black : result->white;
        const char* title = result->reason == tt::EndReason::Cancelled ? "Cancelled" : draw ? "Draw" : won ? "Victory" : "Defeat";
        std::string detail = TextFormat("Your HQ: %d  |  Enemy HQ: %d", mine, theirs);
        if (result->reason == tt::EndReason::Timer) detail = "Time expired. Both headquarters held.";
        if (result->reason == tt::EndReason::Forfeit) detail = won ? "Your opponent left the match" : "You left the match";
        if (result->reason == tt::EndReason::Cancelled) detail = "A player left before the start";
        DrawOverlay(title, detail);
        return;
    }

    if (setup) {
        DrawRectangle(28, 298, kScreenW - 56, 79, Color{24, 29, 27, 225});
        DrawCentered(TextFormat("PREPARE DEFENSES  %ds", (int)ceilf(view_.CountdownLeft())), 310, 23, supply_ui::kKhaki);
        DrawCentered("Place guns and trenches in your blue rear zone", 340, 16, supply_ui::kInk);
        DrawCentered("Infantry and resupply begin when battle starts", 361, 13, supply_ui::kMuted);
    }
    if (selected_tactic_) {
        DrawRectangle(12, 8, kScreenW - 24, 61, Color{24, 29, 27, 235});
        const auto type = *selected_tactic_;
        DrawCentered(TextFormat("%s  |  %d SUPPLIES  |  %ds", tt::TacticName(type), tt::TacticCost(type),
                                tt::TacticDuration(type) / tt::kTickRate), 13, 17, supply_ui::kKhaki);
        const char* detail = type == tt::TacticType::Smoke ? "Blocks sight for both sides" :
                             type == tt::TacticType::Assault ? "Faster movement and rifle fire" :
                             type == tt::TacticType::Hold ? "Nearby troops defend their positions" :
                             "Nearby troops regroup at this point";
        if (hover_ && !hover_valid_) detail = tt::TacticErrorText(view_.CheckTactic(type, hover_col_, hover_row_));
        DrawCentered(detail, 36, 13, hover_ && !hover_valid_ ? Color{239, 136, 108, 255} : supply_ui::kInk);
        DrawCentered("Click / arrows + Enter to use | Right-click to cancel", 55, 10, supply_ui::kMuted);
    } else if (selected) {
        DrawRectangle(12, 8, kScreenW - 24, 43, Color{24, 29, 27, 225});
        DrawCentered(*selected == tt::WeaponType::Infantry ? "INFANTRY: REAR ZONE" : "BUILD ON SUPPLIED GROUND", 13, 16, supply_ui::kInk);
        DrawText("DOT: SUPPLIED", 27, 35, 11, Color{150, 210, 255, 255});
        DrawText("X: CONTESTED", 201, 35, 11, supply_ui::kKhaki);
        DrawText("/: CUT OFF", 382, 35, 11, supply_ui::kMuted);
    } else if (view_.phase() == tt::MatchView::Phase::Running) {
        DrawSupplyDropStatus(view_.tactics().drop, view_.side(), {kScreenW / 2.0f, 24}, view_.playback());
    }
    if (has_release_target && !trench_hint_dismissed_ && now_ >= toast_until_) {
        const char* hint = "Tap a soldier to advance";
        const int width = MeasureText(hint, 15) + 24;
        DrawRectangle((kScreenW - width) / 2, kHudY - 30, width, 24, Color{24, 29, 27, 225});
        DrawCentered(hint, kHudY - 26, 15, supply_ui::kInk);
    }
    if (now_ < toast_until_ && !toast_.empty()) {
        const int width = MeasureText(toast_.c_str(), 20) + 24;
        DrawRectangle((kScreenW - width) / 2, kHudY - 48, width, 34, Color{0, 0, 0, 170});
        DrawCentered(toast_.c_str(), kHudY - 41, 20, RAYWHITE);
    }
}

void MatchScreen::DrawSupplies() const {
    using namespace supply_ui;
    DrawRectangle(0, kSuppliesY, kScreenW, kSuppliesH, kSteel);
    DrawLine(10, kSuppliesY, kScreenW - 10, kSuppliesY, kEdge);
    const tt::ElixirPoints points = view_.AvailableElixir();
    const int whole = points / tt::kElixirTicks;
    const bool setup = view_.phase() == tt::MatchView::Phase::Setup;
    const int capacity = setup ? 6 : tt::kMaxElixir;

    DrawCrate({16, kSuppliesY + 8.0f, 22, 16}, kKhaki);
    DrawText(TextFormat("%s  %d / %d", setup ? "SETUP ALLOWANCE" : "SUPPLIES", whole, capacity), 46, kSuppliesY + 8, 18, kInk);
    const bool doubled = view_.DoubleElixir();
    const char* status = setup ? "NO RESUPPLY" : Over() || view_.phase() != tt::MatchView::Phase::Running ? "STANDBY" :
                         doubled ? "RESUPPLY x2" : points == tt::kMaxElixirPoints ? "DEPOT FULL" : "RESUPPLY";
    DrawText(status, kScreenW - 16 - MeasureText(status, 14), kSuppliesY + 10, 14, doubled ? kKhaki : kMuted);

    // Each crate is one supply. The next crate fills smoothly from the bottom,
    // using the same predicted balance that reserves pending deployments.
    constexpr float gap = 5;
    const float width = (kScreenW - 32.0f - gap * (capacity - 1)) / capacity;
    for (int i = 0; i < capacity; i++) {
        const Rectangle crate = {16 + i * (width + gap), kSuppliesY + 31.0f, width, 19};
        const float fill = std::clamp(points / (float)tt::kElixirTicks - i, 0.0f, 1.0f);
        DrawCrate(crate, doubled ? kKhaki : kOlive, fill);
        DrawRectangleLinesEx(crate, 1, fill >= 1 ? kKhaki : kEdge);
    }
}

void MatchScreen::DrawHud() const {
    DrawRectangle(0, kHudY, kScreenW, kHudH, supply_ui::kSteel);
    const tt::Side me = view_.side(), them = tt::Opponent(me);
    const int mine = view_.bases()[(int)me].health, theirs = view_.bases()[(int)them].health;
    const Color friendly = {150, 210, 255, 255}, enemy = {255, 115, 115, 255};
    DrawText(TextFormat("YOUR HQ  %d", mine), 10, kHudY + 6, 17, friendly);
    const char* right = TextFormat("ENEMY HQ  %d", theirs);
    const int right_w = MeasureText(right, 17);
    DrawText(right, kScreenW - 10 - right_w, kHudY + 6, 17, enemy);

    const int seconds = (int)ceilf(view_.SecondsLeft() - view_.CountdownLeft());
    DrawCentered(TextFormat("%d:%02d", seconds / 60, seconds % 60), kHudY + 4, 20, supply_ui::kInk);
    if (rtt_ms_ > 0) DrawCentered(TextFormat("%d ms", rtt_ms_), kHudY + 27, 10, supply_ui::kMuted);
    DrawRectangle(10, kHudY + 29, 174, 5, supply_ui::kShadow);
    DrawRectangle(10, kHudY + 29, 174 * mine / tt::kBaseMaxHealth, 5, friendly);
    DrawRectangle(kScreenW - 184, kHudY + 29, 174, 5, supply_ui::kShadow);
    DrawRectangle(kScreenW - 184, kHudY + 29, 174 * theirs / tt::kBaseMaxHealth, 5, enemy);
}

void MatchScreen::DrawOverlay(const char* title, const std::string& detail) const {
    DrawRectangle(0, 0, kScreenW, kHudY, Color{0, 0, 0, 170});
    DrawCentered(title, 300, 56, RAYWHITE);
    DrawCentered(detail.c_str(), 380, 22, LIGHTGRAY);
    const Rectangle button = MenuButton();
    const bool hovered = CheckCollisionPointRec(GetMousePosition(), button);
    DrawRectangleRounded(button, 0.3f, 16, hovered ? Color{39, 174, 96, 255} : Color{46, 204, 113, 255});
    DrawText("Back to menu", (int)(button.x + (button.width - MeasureText("Back to menu", 22)) / 2),
             (int)(button.y + (button.height - 22) / 2), 22, RAYWHITE);
}
