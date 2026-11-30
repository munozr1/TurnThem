#include "deck.h"
#include "supply_theme.h"
#include <algorithm>
#include <cmath>

Deck::Deck(const GameSprites& sprites, float y) : sprites_(sprites), position_{10.0f, y} {}

Rectangle Deck::SlotRect(int slot) const {
    return {position_.x + 4 + slot * 125.0f, position_.y + 4, 117, 94};
}

Rectangle Deck::TacticRect(int slot) const {
    return {position_.x + 4 + slot * 125.0f, position_.y + 102, 117, 44};
}

std::optional<tt::TacticType> Deck::TacticAt(Vector2 point) const {
    for (int i = 0; i < tt::kTacticCount; i++)
        if (CheckCollisionPointRec(point, TacticRect(i))) return (tt::TacticType)i;
    return std::nullopt;
}

bool Deck::Contains(Vector2 point) const {
    const Rectangle deck = sprites_.deck();
    return CheckCollisionPointRec(point, {position_.x, position_.y, deck.width, deck.height});
}

int Deck::SlotAt(Vector2 point, const Hand& hand) const {
    for (int i = 0; i < tt::kHandSize; i++) {
        if (hand[i].type && !hand[i].pending && CheckCollisionPointRec(point, SlotRect(i))) return i;
    }
    return -1;
}

void Deck::Draw(const Hand& hand, int dragging, tt::ElixirPoints available, bool setup) const {
    using namespace supply_ui;
    const Rectangle deck = sprites_.deck();
    const Rectangle tray = {position_.x, position_.y, deck.width, deck.height};
    DrawRectangleRec({0, position_.y, (float)kScreenW, deck.height}, kSteel);
    DrawRectangleRec(tray, kShadow);
    DrawRectangleLinesEx(tray, 2, kEdge);
    // Riveted steel surrounds the same four deployment slots and hitboxes.
    for (float x : {tray.x + 6, tray.x + tray.width - 6}) {
        for (float y : {tray.y + 6, tray.y + tray.height - 6}) {
            DrawCircleV({x, y}, 2, kKhaki);
        }
    }
    for (int i = 0; i < tt::kHandSize; i++) {
        const Rectangle slot = SlotRect(i);
        DrawRectangleRec(slot, kSteel);
        DrawRectangleLinesEx(slot, 2, kEdge);
        if (!hand[i].type || i == dragging) continue;
        // a spent card stays dimmed until the server deals its replacement; an
        // unaffordable one until the supplies arrive
        const bool affordable = available >= tt::CardCostPoints(*hand[i].type);
        const bool infantry = *hand[i].type == tt::WeaponType::Infantry;
        const bool trench = *hand[i].type == tt::WeaponType::Trench;
        const bool locked = setup && infantry;
        const bool ready = affordable && !hand[i].pending && !locked;
        DrawRectangleRec({slot.x + 3, slot.y + 3, slot.width - 6, slot.height - 6}, ready ? kOlive : kSteel);
        // Reuse the atlas silhouette on a field-equipment plate.
        if (infantry) {
            DrawSquadIcon({slot.x + slot.width / 2, slot.y + 43}, tt::Side::White, ready ? 1.0f : 0.45f);
            DrawText("3 RIFLEMEN", (int)(slot.x + (slot.width - MeasureText("3 RIFLEMEN", 10)) / 2),
                     (int)slot.y + 61, 10, kMuted);
        } else if (trench) {
            DrawTrenchIcon({slot.x + slot.width / 2, slot.y + 41}, slot.width - 25, ready ? 1.0f : 0.45f);
            DrawText("3 COVER SLOTS", (int)(slot.x + (slot.width - MeasureText("3 COVER SLOTS", 9)) / 2),
                     (int)slot.y + 62, 9, kMuted);
        } else {
            const Rectangle frame = sprites_.weapon(*hand[i].type).frames[0];
            const float scale = 51.0f / frame.height;
            const Rectangle dest = {slot.x + (slot.width - frame.width * scale) / 2, slot.y + 21,
                                    frame.width * scale, 51};
            DrawTexturePro(sprites_.texture(), frame, dest, {0, 0}, 0, ready ? kInk : Color{125, 133, 120, 170});
        }

        const Rectangle badge = {slot.x + 4, slot.y + 3, 35, 18};
        DrawRectangleRec(badge, ready ? kKhaki : kMuted);
        DrawCrate({badge.x + 3, badge.y + 4, 13, 10}, kOlive);
        const char* cost = TextFormat("%d", tt::CardCost(*hand[i].type));
        DrawText(cost, (int)badge.x + 22, (int)badge.y + 2, 14, kShadow);
        const char* label = hand[i].pending ? "PENDING" : locked ? "IN BATTLE" :
                            !affordable ? (setup ? "NO ALLOWANCE" : "RESUPPLY") :
                            infantry ? "RIFLE SQUAD" : trench ? "TRENCH" :
                            *hand[i].type == tt::WeaponType::Cannon ? "CANNON" : "S-CANNON";
        DrawRectangleRec({slot.x + 3, slot.y + slot.height - 19, slot.width - 6, 16}, kShadow);
        const int label_size = 12;
        DrawText(label, (int)(slot.x + (slot.width - MeasureText(label, label_size)) / 2),
                 (int)(slot.y + slot.height - 17), label_size, ready ? kInk : kMuted);
    }
}

void Deck::DrawTactics(const tt::MatchView& view, std::optional<tt::TacticType> selected) const {
    using namespace supply_ui;
    constexpr const char* keys[] = {"Q", "W", "E", "R"};
    for (int i = 0; i < tt::kTacticCount; i++) {
        const auto type = (tt::TacticType)i;
        const Rectangle box = TacticRect(i);
        const bool pending = view.TacticPending(type);
        const float cooldown = view.TacticCooldownLeft(type);
        const bool combat = view.phase() == tt::MatchView::Phase::Running;
        const bool affordable = view.AvailableElixir() >= tt::ElixirToPoints(tt::TacticCost(type));
        const bool ready = combat && affordable && cooldown <= 0 && !pending;
        DrawRectangleRec(box, selected == type ? kOlive : kSteel);
        DrawRectangleLinesEx(box, selected == type ? 2 : 1, selected == type ? kKhaki : kEdge);
        DrawRectangleRec({box.x + 4, box.y + 4, 17, 17}, kShadow);
        DrawText(keys[i], (int)box.x + 8, (int)box.y + 6, 12, ready ? kKhaki : kMuted);
        DrawText(tt::TacticName(type), (int)box.x + 26, (int)box.y + 6, 13, ready ? kInk : kMuted);
        const char* status = pending ? "PENDING" : !combat ? "IN BATTLE" : cooldown > 0 ? TextFormat("%.0fs", std::ceil(cooldown)) :
                             !affordable ? "RESUPPLY" : "READY";
        DrawCrate({box.x + 5, box.y + 28, 11, 9}, ready ? kKhaki : kMuted);
        DrawText(TextFormat("%d", tt::TacticCost(type)), (int)box.x + 20, (int)box.y + 27, 11, kMuted);
        DrawText(status, (int)(box.x + box.width - MeasureText(status, 10) - 5), (int)box.y + 28, 10, ready ? kKhaki : kMuted);
        if (cooldown > 0) {
            const float fraction = std::min(1.0f, cooldown * tt::kTickRate / tt::TacticCooldown(type));
            DrawRectangleRec({box.x + 2, box.y + box.height - 3, (box.width - 4) * (1 - fraction), 2}, kKhaki);
        }
    }
}

void Deck::DrawDragged(tt::WeaponType type, Vector2 mouse) const {
    if (type == tt::WeaponType::Trench) {
        DrawTrenchIcon(mouse, tt::kCell * 3.0f, 0.6f);
        return;
    }
    if (type == tt::WeaponType::Infantry) {
        DrawSquadIcon(mouse, tt::Side::White, 0.6f);
        return;
    }
    const Rectangle frame = sprites_.weapon(type).frames[0];
    const Vector2 pos = {mouse.x - frame.width / 2.0f, mouse.y - frame.height / 2.0f};
    DrawTextureRec(sprites_.texture(), frame, pos, Color{255, 255, 255, 128});
}
